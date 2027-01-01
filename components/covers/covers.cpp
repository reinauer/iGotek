#include "igotek/covers.h"

#include <algorithm>
#include <cstring>

#include "esp_crt_bundle.h"
#include "esp_heap_caps.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/task.h"
#include "igotek/cover_names.h"
#include "jpeg.h"

namespace igotek {
namespace {

constexpr char kTag[] = "covers";
constexpr char kCollection[] =
    "https://raw.githubusercontent.com/libretro-thumbnails/Commodore_-_Amiga/master/Named_Boxarts/";
extern "C" const char names_start[] asm("_binary_names_txt_start");
constexpr size_t kMaxFile = 2 << 20;
constexpr size_t kPiece = 16384;       // other users of the card wait for that long
constexpr int64_t kRetryAfter = 60'000'000;

using File = std::vector<uint8_t>;

CoverCalls *calls;
std::mutex mutex;
std::shared_ptr<const Cover> current;  // protected by the mutex

// The disks of a set share their cover
std::string owner(const std::string &folder, const std::string &disk) { return folder + "/" + parse_disk_name(disk).title; }

std::string owner(const DriveState &d, const LibraryView &l) {
    return l.disk_from_card && d.current >= 0 ? owner(l.drive_folder, d.disks[d.current]) : "";
}

// The user's pictures in the folder of the last disk. FatFs would go through a large
// folder from its start for each name we try, and nobody else gets to the card meanwhile
struct Pictures {
    std::string folder;
    Listing files;
    bool complete = false;
} pictures;

bool is_picture_name(const std::string &name) {
    const std::string extension = fold(name.substr(std::min(name.rfind('.'), name.size())));
    return extension == ".png" || extension == ".jpg" || extension == ".jpeg";
}

void find_pictures(const std::string &folder) {
    if (pictures.complete && pictures.folder == folder) return;
    pictures = {folder, {}, false};
    std::unique_ptr<FolderReader> reader;
    calls->run([&] { reader = calls->card.read_folder(folder.empty() ? "/" : folder); });
    for (bool more = reader != nullptr; more;) {
        calls->run([&] {
            CardEntry e;
            for (int i = 0; more && i < 32; i++) {
                more = reader->next(e);
                if (more && !e.folder && e.name[0] != '.' && is_picture_name(e.name)) more = pictures.files.add(e.name, e.size, false, e.place);
            }
            if (!more) pictures.complete = !reader->failed(), reader.reset();
        });
    }
}

File read_file(const std::string &path, uint32_t place = 0) {
    std::shared_ptr<ImageStore> file;
    File data;
    calls->run([&] {
        if (place || calls->card.exists(path)) file = calls->card.open(path, place);
        if (file && file->size() <= kMaxFile) data.resize(file->size());
    });
    bool ok = true;
    for (size_t at = 0; ok && at < data.size(); at += kPiece)
        calls->run([&] { ok = file->read(at, &data[at], std::min(kPiece, data.size() - at)); });
    calls->run([&] { file.reset(); });
    return ok ? data : File();
}

void write_file(const std::string &path, const File &data) {
    std::unique_ptr<NewFile> file;
    calls->run([&] { file = calls->card.create(path); });
    bool ok = file != nullptr;
    for (size_t at = 0; ok && at < data.size(); at += kPiece)
        calls->run([&] { ok = file->write(&data[at], std::min(kPiece, data.size() - at)); });
    calls->run([&] {
        ok = ok && file->finish();
        file.reset();
    });
    if (!ok) ESP_LOGW(kTag, "Cannot keep %s", path.c_str());
}

enum class Download { kDone, kNotThere, kFailed };

Download download(const std::string &name, File &data) {
    std::string url = kCollection;
    for (const char c : name + ".png") {
        char code[4];
        std::snprintf(code, sizeof(code), "%%%02X", (unsigned char)c);
        url += std::isalnum((unsigned char)c) ? std::string(1, c) : code;
    }
    esp_http_client_config_t config = {};
    config.url = url.c_str();
    config.user_agent = "iGotek";
    config.timeout_ms = 15000;
    config.crt_bundle_attach = esp_crt_bundle_attach;
    config.buffer_size = 4096;
    config.buffer_size_tx = 1024;
    const std::unique_ptr<esp_http_client, decltype(&esp_http_client_cleanup)> client(esp_http_client_init(&config), esp_http_client_cleanup);
    if (!client || esp_http_client_open(client.get(), 0) != ESP_OK) return Download::kFailed;
    const int64_t length = esp_http_client_fetch_headers(client.get());
    const int status = esp_http_client_get_status_code(client.get());
    if (status == 404) return Download::kNotThere;
    if (status != 200 || length <= 0 || length > (int64_t)kMaxFile) return Download::kFailed;
    data.resize(length);
    for (size_t have = 0; have < data.size();) {
        const int n = esp_http_client_read(client.get(), (char *)&data[have], std::min(kPiece, data.size() - have));
        if (n <= 0) return Download::kFailed;
        have += n;
    }
    return Download::kDone;
}

std::shared_ptr<Cover> make_cover(File file) {
    if (file.empty()) return nullptr;
    const bool jpeg = file.size() > 2 && file[0] == 0xff && file[1] == 0xd8;
    const int64_t start = esp_timer_get_time();
    auto picture = jpeg ? read_jpeg(file.data(), file.size(), Cover::kWidth, Cover::kHeight)
                        : read_png(file.data(), file.size(), Cover::kWidth, Cover::kHeight);
    if (!picture) return nullptr;
    ESP_LOGI(kTag, "%u bytes, shrunk in %d ms", (unsigned)file.size(), (int)((esp_timer_get_time() - start) / 1000));
    static uint32_t number;
    auto cover = std::make_shared<Cover>();
    cover->number = ++number;
    cover->type = jpeg ? "image/jpeg" : "image/png";
    cover->file = std::move(file);
    cover->small = std::move(*picture);
    return cover;
}

// False if it may work later
bool find(const std::string &folder, const std::string &disk, bool online, std::shared_ptr<Cover> &cover) {
    find_pictures(folder);
    for (const std::string &name : {without_extension(disk), parse_disk_name(disk).title})
        for (const char *extension : {".png", ".jpg", ".jpeg"})
            for (size_t i = 0; i < pictures.files.size(); i++)
                if (same_name(pictures.files.name(i), name + extension) &&
                    (cover = make_cover(read_file(folder + "/" + pictures.files.name(i), pictures.files.place(i))))) return true;

    const std::string name = find_cover(names_start, disk);
    if (name.empty()) return true;
    const std::string kept = std::string(Library::kFolder) + "/Covers/" + name + ".png";
    if ((cover = make_cover(read_file(kept)))) return true;
    if (!online) return false;
    ESP_LOGI(kTag, "Fetching %s", name.c_str());
    File data;
    const Download result = download(name, data);
    if (result != Download::kDone) {
        ESP_LOGW(kTag, "%s", result == Download::kNotThere ? "It is not there any more" : "No connection to the collection");
        return result == Download::kNotThere;
    }
    if ((cover = make_cover(data))) write_file(kept, data);
    else ESP_LOGW(kTag, "This is not a picture we can read");
    return true;
}

void covers_task(void *) {
    std::string done;                  // the owner we have looked for
    int64_t retry_at = 0;              // 0: no need to
    bool was_online = false;
    for (;; vTaskDelay(pdMS_TO_TICKS(300))) {
        const View v = calls->view();
        const std::string now = v.library.inserting.empty() ? owner(v.drive, v.library) : done;
        const bool online = v.network.mode == NetworkState::Mode::kConnected;
        const bool again = retry_at && online && (!was_online || esp_timer_get_time() > retry_at);
        was_online = online;
        if (v.library.card != Card::State::kReady) pictures = {};
        if (now == done && !again) continue;
        done = now;
        retry_at = 0;
        std::shared_ptr<Cover> cover;
        if (!now.empty() && !find(v.library.drive_folder, v.drive.disks[v.drive.current], online, cover))
            retry_at = esp_timer_get_time() + kRetryAfter;
        if (cover) cover->owner = now;
        const std::lock_guard lock(mutex);
        current = cover;
    }
}

}  // namespace

void start_covers(CoverCalls c) {
    calls = new CoverCalls(std::move(c));
    // Its stack is in external RAM, as the internal one is scarce
    if (xTaskCreatePinnedToCoreWithCaps(covers_task, "covers", 12288, nullptr, 1, nullptr, 0, MALLOC_CAP_SPIRAM) != pdPASS)
        ESP_LOGE(kTag, "No memory");
}

std::shared_ptr<const Cover> find_cover_of(const DriveState &drive, const LibraryView &library) {
    std::shared_ptr<const Cover> cover;
    {
        const std::lock_guard lock(mutex);
        cover = current;
    }
    return cover && cover->owner == owner(drive, library) ? cover : nullptr;
}

}  // namespace igotek
