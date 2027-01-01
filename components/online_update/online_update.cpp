#include "igotek/online_update.h"

#include <mutex>

#include "cJSON.h"
#include "esp_crt_bundle.h"
#include "esp_heap_caps.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/task.h"
#include "igotek/firmware_writer.h"

namespace igotek {
namespace {

constexpr char kTag[] = "update";
constexpr char kReleases[] = "https://github.com/reinauer/iGotek/releases/latest/download/";
// Experimental builds: the last one of main, or the release if that is newer
constexpr char kTestVersions[] = "https://reinauer.github.io/iGotek/update/";
constexpr char kTestSetting[] = "test_versions";
constexpr size_t kPiece = 16384;       // the main task is busy for that long
constexpr size_t kMaxList = 4096;
// The first look, when everything else has settled
constexpr TickType_t kFirst = pdMS_TO_TICKS(60'000), kEvery = pdMS_TO_TICKS(24 * 3600 * 1000);

enum Wish : uint32_t { kCheck = 1, kInstall = 2, kInstallGotek = 4 };

OnlineUpdateCalls *calls;
TaskHandle_t task;
std::mutex mutex;
OnlineUpdateState current;             // protected by the mutex
std::string file, gotek_file;          // used by the task only

void change(const std::function<void(OnlineUpdateState &)> &f) {
    const std::lock_guard lock(mutex);
    f(current);
}

// Both go into addresses and file names
bool plain(const std::string &s, size_t longest) {
    return !s.empty() && s.size() <= longest && s[0] != '.' &&
           s.find_first_not_of("0123456789abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ.-_") == std::string::npos;
}

struct Transfer {
    std::function<bool(size_t size)> begin;
    std::function<bool(const uint8_t *, size_t)> use;
    std::vector<uint8_t> piece;
    size_t size = 0, done = 0;
    bool ok = true;
};

esp_err_t on_event(esp_http_client_event_t *e) {
    Transfer &t = *(Transfer *)e->user_data;
    // The answers on the way there have text, too
    if (e->event_id != HTTP_EVENT_ON_DATA || esp_http_client_get_status_code(e->client) != 200) return ESP_OK;
    if (!t.size) {
        const int64_t size = esp_http_client_get_content_length(e->client);
        t.size = size > 0 ? size : 0;
        t.ok = t.size && t.begin(t.size);
    }
    const auto *data = (const uint8_t *)e->data;
    for (size_t left = e->data_len; t.ok && left;) {
        const size_t n = std::min(left, kPiece - t.piece.size());
        t.piece.insert(t.piece.end(), data, data + n);
        data += n, left -= n, t.done += n;
        if (t.piece.size() < kPiece && t.done < t.size) break;
        t.ok = t.use(t.piece.data(), t.piece.size());
        t.piece.clear();
    }
    return t.ok ? ESP_OK : ESP_FAIL;
}

// Returns the HTTP status, 0 if there was no answer or it was cut short
int fetch(const std::string &name, Transfer t) {
    const std::string url = (online_update_state().test_versions ? kTestVersions : kReleases) + name;
    t.piece.reserve(kPiece);
    esp_http_client_config_t config = {};
    config.url = url.c_str();
    config.user_agent = "iGotek";
    config.timeout_ms = 15000;
    config.crt_bundle_attach = esp_crt_bundle_attach;
    // GitHub sends us on to addresses of a kilobyte
    config.buffer_size = 4096;
    config.buffer_size_tx = 4096;
    config.event_handler = on_event;
    config.user_data = &t;
    const std::unique_ptr<esp_http_client, decltype(&esp_http_client_cleanup)> client(esp_http_client_init(&config), esp_http_client_cleanup);
    if (!client || esp_http_client_perform(client.get()) != ESP_OK || !t.ok) return 0;
    const int status = esp_http_client_get_status_code(client.get());
    return status == 200 && t.done != t.size ? 0 : status;
}

void check() {
    std::string list;
    const int status = fetch("latest.json", {
        [](size_t size) { return size <= kMaxList; },
        [&](const uint8_t *data, size_t n) { list.append((const char *)data, n); return true; }, {}});
    const std::unique_ptr<cJSON, decltype(&cJSON_Delete)> json(cJSON_ParseWithLength(list.data(), list.size()), cJSON_Delete);
    const auto text = [](const cJSON *o, const char *name) -> std::string {
        const cJSON *v = cJSON_GetObjectItemCaseSensitive(o, name);
        return cJSON_IsString(v) ? v->valuestring : "";
    };
    const cJSON *files = cJSON_GetObjectItemCaseSensitive(json.get(), "files");
    std::string version = text(json.get(), "version"), gotek = text(json.get(), "gotek");
    file = text(files, calls->board.c_str()), gotek_file = text(files, "gotek");
    if (!plain(version, 31) || !plain(file, 63)) version.clear();
    if (!plain(gotek, 15) || !plain(gotek_file, 63)) gotek.clear();
    const char *problem = status == 200 ? (version.empty() ? "The list of updates cannot be read" : "") :
                          status == 404 ? "There is no release yet" : "GitHub does not answer";
    ESP_LOGI(kTag, "Latest: iGotek %s, FlashFloppy %s %s", version.c_str(), gotek.c_str(), problem);
    change([&](OnlineUpdateState &s) {
        s.checked = status == 200 || status == 404;
        s.version = version, s.gotek_version = gotek, s.error = problem;
    });
}

void install() {
    FirmwareWriter writer(calls->board);
    size_t size = 1, done = 0;
    bool ok = fetch(file, {
        [&](size_t s) { size = s; return true; },
        [&](const uint8_t *data, size_t n) {
            bool written = false;
            calls->run([&] { written = writer.write(data, n); });
            done += n;
            change([&](OnlineUpdateState &s) { s.progress = (int)(done * 100 / size); });
            return written;
        }, {}}) == 200;
    calls->run([&] { ok = ok && writer.finish(); });
    if (!ok) return change([&](OnlineUpdateState &s) { s.error = writer.problem(); });
    ESP_LOGI(kTag, "iGotek %s installed, restarting", online_update_state().version.c_str());
    calls->run(calls->restart);
}

void install_gotek() {
    GotekUpdateStore &store = calls->gotek_update;
    const auto run = [](const std::function<bool()> &f) {
        bool ok = false;
        calls->run([&] { ok = f(); });
        return ok;
    };
    size_t size = 1, done = 0;
    const bool ok = fetch(gotek_file, {
        [&](size_t s) { size = s; return run([&] { return store.begin(s); }); },
        [&](const uint8_t *data, size_t n) {
            done += n;
            change([&](OnlineUpdateState &s) { s.progress = (int)(done * 100 / size); });
            return run([&] { return store.write(data, n); });
        }, {}}) == 200 &&
        run([&] { return store.finish(online_update_state().gotek_version); });
    if (!ok) return change([](OnlineUpdateState &s) { s.error = "The update did not arrive completely"; });
    calls->run(calls->offer_gotek_update);
}

void update_task(void *) {
    TickType_t wait = kFirst;
    for (;;) {
        uint32_t wishes = 0;
        if (!xTaskNotifyWait(0, UINT32_MAX, &wishes, wait)) wishes = kCheck;
        if (calls->view().network.mode != NetworkState::Mode::kConnected) {
            change([](OnlineUpdateState &s) { s.busy = OnlineUpdateState::Busy::kNo; });
            wait = kFirst;
            continue;
        }
        change([&](OnlineUpdateState &s) {
            s.busy = wishes & kCheck ? OnlineUpdateState::Busy::kChecking : OnlineUpdateState::Busy::kInstalling;
            s.error.clear(), s.progress = 0;
        });
        if (wishes & kCheck) check();
        else if (wishes & kInstallGotek) install_gotek();
        else if (wishes & kInstall) install();
        change([](OnlineUpdateState &s) { s.busy = OnlineUpdateState::Busy::kNo; });
        wait = kEvery;
    }
}

bool wish(Wish w) {
    {
        const std::lock_guard lock(mutex);
        if (!task || current.busy != OnlineUpdateState::Busy::kNo) return false;
        if (w == kInstall && current.version.empty()) return false;
        if (w == kInstallGotek && current.gotek_version.empty()) return false;
        current.busy = w == kCheck ? OnlineUpdateState::Busy::kChecking : OnlineUpdateState::Busy::kInstalling;
    }
    xTaskNotify(task, w, eSetBits);
    return true;
}

}  // namespace

void start_online_update(OnlineUpdateCalls c) {
    calls = new OnlineUpdateCalls(std::move(c));
    current.test_versions = !calls->load(kTestSetting).empty();
    // Its stack is in external RAM. So only the main task writes to flash
    if (xTaskCreatePinnedToCoreWithCaps(update_task, "update", 12288, nullptr, 1, &task, 0, MALLOC_CAP_SPIRAM) != pdPASS)
        ESP_LOGE(kTag, "No memory");
}

OnlineUpdateState online_update_state() {
    const std::lock_guard lock(mutex);
    return current;
}

bool check_online_update() { return wish(kCheck); }
bool install_online_update(bool gotek) { return wish(gotek ? kInstallGotek : kInstall); }

void use_test_versions(bool on) {
    change([&](OnlineUpdateState &s) {
        s.test_versions = on, s.checked = false;
        s.version.clear(), s.gotek_version.clear(), s.error.clear();
    });
    calls->save(kTestSetting, on ? "1" : "");
}

}  // namespace igotek
