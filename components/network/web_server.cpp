#include "igotek/web_server.h"

#include <cctype>
#include <cstring>
#include <memory>
#include <string_view>

#include <netinet/in.h>
#include <sys/socket.h>

#include "cJSON.h"
#include "esp_heap_caps.h"
#include "esp_http_server.h"
#include "esp_log.h"
#include "esp_random.h"
#include "esp_rom_md5.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "igotek/firmware_writer.h"
#include "igotek/log_buffer.h"
#include "igotek/online_update.h"
#include "igotek/web_login.h"
#include "igotek/wifi.h"
#include "miniz.h"

extern const char index_html[] asm("_binary_index_html_start");
extern const char setup_html[] asm("_binary_setup_html_start");

namespace igotek {
namespace {

constexpr char kTag[] = "web";
constexpr size_t kPiece = 8192;        // of an upload
constexpr size_t kMaxText = 2048;

WebCalls *web;

std::string hex(const uint8_t *data, size_t length) {
    std::string out;
    for (size_t i = 0; i < length; i++) out += "0123456789abcdef"[data[i] >> 4], out += "0123456789abcdef"[data[i] & 15];
    return out;
}
WebLogin login([](const std::string &text) {
    md5_context_t md5;
    uint8_t digest[ESP_ROM_MD5_DIGEST_LEN];
    esp_rom_md5_init(&md5);
    esp_rom_md5_update(&md5, text.data(), text.size());
    esp_rom_md5_final(digest, &md5);
    return hex(digest, sizeof(digest));
}, [] {
    uint8_t number[16];
    esp_fill_random(number, sizeof(number));
    return hex(number, sizeof(number));
});

using Json = std::unique_ptr<cJSON, decltype(&cJSON_Delete)>;
Json object() { return {cJSON_CreateObject(), cJSON_Delete}; }
void add(cJSON *o, const char *name, const std::string &v) { cJSON_AddStringToObject(o, name, v.c_str()); }
void add(cJSON *o, const char *name, const char *v) { cJSON_AddStringToObject(o, name, v); }
void add(cJSON *o, const char *name, bool v) { cJSON_AddBoolToObject(o, name, v); }
void add(cJSON *o, const char *name, double v) { cJSON_AddNumberToObject(o, name, v); }

esp_err_t send(httpd_req_t *r, const Json &json) {
    const std::unique_ptr<char, decltype(&cJSON_free)> text(cJSON_PrintUnformatted(json.get()), cJSON_free);
    if (!text) return httpd_resp_send_500(r);
    httpd_resp_set_type(r, "application/json");
    httpd_resp_set_hdr(r, "Cache-Control", "no-store");
    return httpd_resp_sendstr(r, text.get());
}

esp_err_t fail(httpd_req_t *r, const char *status, const char *text) {
    // A browser only looks at the answer once it has sent everything
    for (char piece[256]; httpd_req_recv(r, piece, sizeof(piece)) > 0;) {}
    httpd_resp_set_status(r, status);
    httpd_resp_set_hdr(r, "Connection", "close");
    httpd_resp_sendstr(r, text);
    return ESP_FAIL;
}

std::string header(httpd_req_t *r, const char *name) {
    std::string v(httpd_req_get_hdr_value_len(r, name), '\0');
    if (!v.empty()) httpd_req_get_hdr_value_str(r, name, v.data(), v.size() + 1);
    return v;
}

// Other web pages, open in the same browser, must not be able to use the API.
// They cannot add a header of their own, and not pretend to be us by giving
// their name our address.
bool allowed(httpd_req_t *r) {
    std::string host = header(r, "Host");
    host = host.substr(0, host.find(':'));
    const std::string ours = wifi_state().host;
    const bool is_address = !host.empty() && host.find_first_not_of("0123456789.") == std::string::npos;
    const bool ok = (is_address || host == ours || host == ours + ".local") &&
                    (r->method == HTTP_GET || !header(r, "X-iGotek").empty());
    if (!ok) fail(r, "403 Forbidden", "Not allowed");
    return ok;
}

// Whoever is in iGotek's own network, to choose the Wi-Fi
bool in_setup(httpd_req_t *r) {
    sockaddr_in6 ours = {};
    socklen_t length = sizeof(ours);
    if (getsockname(httpd_req_to_sockfd(r), (sockaddr *)&ours, &length) != 0) return false;
    uint32_t address;
    if (ours.sin6_family == AF_INET6) std::memcpy(&address, (const uint8_t *)&ours.sin6_addr + 12, 4);
    else address = ((const sockaddr_in *)&ours)->sin_addr.s_addr;
    return ntohl(address) == 0xc0a80401;     // 192.168.4.1
}

// False: has asked for the password
bool logged_in(httpd_req_t *r) {
    if (!login.needed()) return true;
    const std::string given = header(r, "Authorization");
    const auto answer = login.check(http_method_str((http_method)r->method), r->uri, given);
    if (answer == WebLogin::Answer::kYes) return true;
    if (answer == WebLogin::Answer::kNo && !given.empty()) ESP_LOGW(kTag, "Somebody came with a wrong password");
    const std::string challenge = login.challenge(answer);
    httpd_resp_set_hdr(r, "WWW-Authenticate", challenge.c_str());
    httpd_resp_set_type(r, "text/plain; charset=utf-8");
    fail(r, "401 Unauthorized", "iGotek needs the user name and the password");
    return false;
}

std::string query(httpd_req_t *r, const char *key) {
    std::string all(httpd_req_get_url_query_len(r), '\0'), out;
    if (all.empty() || httpd_req_get_url_query_str(r, all.data(), all.size() + 1) != ESP_OK) return "";
    std::string value(all.size(), '\0');
    if (httpd_query_key_value(all.c_str(), key, value.data(), value.size() + 1) != ESP_OK) return "";
    value.resize(std::strlen(value.c_str()));
    for (size_t i = 0; i < value.size(); i++) {
        if (value[i] == '%' && i + 2 < value.size() && std::isxdigit((unsigned char)value[i + 1]) &&
            std::isxdigit((unsigned char)value[i + 2])) {
            out += (char)std::stoi(value.substr(i + 1, 2), nullptr, 16);
            i += 2;
        } else {
            out += value[i] == '+' ? ' ' : value[i];
        }
    }
    return out;
}

// "" or "/A/B", nothing that leads elsewhere
bool valid_path(const std::string &p) {
    if (p.empty()) return true;
    if (p[0] != '/' || p.back() == '/' || p.find("//") != std::string::npos || p.size() > 1000) return false;
    if (p.find('\0') != std::string::npos || p.find_first_of("\\:*?\"<>|") != std::string::npos) return false;
    return (p + "/").find("/../") == std::string::npos && (p + "/").find("/./") == std::string::npos;
}

// The body of a small request
std::string field(const Json &json, const char *name) {
    const cJSON *f = cJSON_GetObjectItemCaseSensitive(json.get(), name);
    return cJSON_IsString(f) ? f->valuestring : "";
}
Json body(httpd_req_t *r) {
    std::string text;
    while (r->content_len <= kMaxText && text.size() < r->content_len) {
        char piece[256];
        const int n = httpd_req_recv(r, piece, std::min(sizeof(piece), r->content_len - text.size()));
        if (n <= 0) break;
        text.append(piece, n);
    }
    return {cJSON_ParseWithLength(text.data(), text.size()), cJSON_Delete};
}

// Hands the whole body to a function, piece by piece
bool receive(httpd_req_t *r, const std::function<bool(const uint8_t *, size_t)> &use) {
    const WifiInUse in_use;
    std::vector<uint8_t> piece(kPiece);
    size_t left = r->content_len;
    int timeouts = 0;
    while (left) {
        size_t have = 0;
        const size_t want = std::min(left, piece.size());
        while (have < want) {
            const int n = httpd_req_recv(r, (char *)piece.data() + have, want - have);
            if (n == HTTPD_SOCK_ERR_TIMEOUT && ++timeouts < 5) continue;
            if (n <= 0) return false;
            have += n;
        }
        if (!use(piece.data(), have)) return false;
        left -= have;
    }
    return true;
}

Json state_json() {
    const View v = web->view();
    Json j = object();
    add(j.get(), "version", web->version);
    add(j.get(), "board", web->board);
    add(j.get(), "screen", (bool)web->read_screen);
    add(j.get(), "style", v.gel ? "gel" : "amiga");
    add(j.get(), "password", login.needed());
    add(j.get(), "user", login.user());
    add(j.get(), "uptime", (double)(esp_timer_get_time() / 1000000));
    add(j.get(), "reset_reason", (double)esp_reset_reason());
    add(j.get(), "free_memory", (double)esp_get_free_internal_heap_size());
    add(j.get(), "least_free_memory", (double)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT | MALLOC_CAP_DMA));
    static constexpr const char *kCard[] = {"missing", "unreadable", "ready"};
    add(j.get(), "card", kCard[(int)v.library.card]);
    add(j.get(), "usb", v.usb_connected);
    cJSON *drive = cJSON_AddObjectToObject(j.get(), "drive");
    cJSON *disks = cJSON_AddArrayToObject(drive, "disks");
    for (const auto &d : v.drive.disks) cJSON_AddItemToArray(disks, cJSON_CreateString(d.c_str()));
    add(drive, "current", (double)v.drive.current);
    add(drive, "from_card", v.library.disk_from_card);
    add(drive, "folder", v.library.drive_folder);
    add(drive, "path", v.library.drive_path);
    add(drive, "inserting", v.library.inserting);
    add(drive, "waiting", v.library.waiting);
    add(drive, "ejecting", v.library.ejecting);
    add(drive, "error", v.library.error);
    add(drive, "backup_failed", v.library.backup_failed);
    add(drive, "changed", v.library.changed);
    add(drive, "favorite", v.library.favorite);
    add(j.get(), "cover", (double)(v.cover ? v.cover->number : 0));
    if (v.kept) {
        static constexpr const char *kProblem[] = {"", "no memory", "lost", "incomplete", "not saved"};
        cJSON *k = cJSON_AddObjectToObject(j.get(), "kept");
        add(k, "name", v.kept->size ? v.kept->name : "");
        add(k, "size", (double)v.kept->size);
        add(k, "room", (double)KeptDisk::kMaxSize);
        add(k, "saved", v.kept->saved);
        add(k, "changed", v.kept->changed);
        add(k, "problem", kProblem[(int)v.kept->problem]);
        add(k, "lost", v.kept->lost);
    }
    if (v.gotek) {
        cJSON *g = cJSON_AddObjectToObject(j.get(), "gotek");
        add(g, "connected", v.usb_connected && v.gotek->connected);
        add(g, "version", v.gotek->version);
        add(g, "chip", v.gotek->chip);
        add(g, "reports", (double)v.gotek->sequence);
        add(g, "track", (double)v.gotek->track);
        add(g, "side", (double)v.gotek->side);
        add(g, "selected", v.gotek->selected);
        add(g, "writing", v.gotek->writing);
        add(g, "ejected", v.gotek->ejected);
        add(g, "error", (double)v.gotek->error);
        add(g, "uptime", (double)v.gotek->uptime);
        add(g, "reset", v.gotek->reset);
        cJSON *settings = cJSON_AddObjectToObject(g, "settings");
        for (const auto &[name, value] : v.gotek->settings) add(settings, name.c_str(), value);
    }
    static constexpr const char *kMode[] = {"off", "setup", "connecting", "connected"};
    cJSON *network = cJSON_AddObjectToObject(j.get(), "network");
    add(network, "mode", kMode[(int)v.network.mode]);
    add(network, "name", v.network.network);
    add(network, "address", v.network.address);
    add(network, "device", v.network.name);
    add(network, "host", v.network.host);
    add(network, "error", v.network.error);
    static constexpr const char *kBusy[] = {"", "checking", "installing"};
    cJSON *update = cJSON_AddObjectToObject(j.get(), "update");
    add(update, "busy", kBusy[(int)v.update.busy]);
    add(update, "progress", (double)v.update.progress);
    add(update, "checked", v.update.checked);
    add(update, "test", v.update.test_versions);
    add(update, "version", v.update.version);
    add(update, "gotek", v.update.gotek_version);
    const auto waiting = web->disks.gotek_update();
    add(update, "waiting", waiting ? waiting->version : "");
    add(update, "error", v.update.error);
    return j;
}

esp_err_t get_state(httpd_req_t *r) { return send(r, state_json()); }

// The box of the game in the drive, in its full size
esp_err_t get_cover(httpd_req_t *r) {
    const auto cover = web->view().cover;
    if (!cover) return fail(r, "404 Not Found", "There is no picture for this disk");
    httpd_resp_set_type(r, cover->type);
    httpd_resp_set_hdr(r, "Cache-Control", "no-store");
    return httpd_resp_send(r, (const char *)cover->file.data(), cover->file.size());
}

// Some rows of a list, as asked for with "from" and "count". Or those around the game
// "top", which the user is looking at while more of them come
esp_err_t send_rows(httpd_req_t *r, const Folder &folder) {
    const std::string wanted = query(r, "count"), game = query(r, "top");
    const size_t rows = folder.rows(), count = wanted.empty() ? 100 : std::strtoul(wanted.c_str(), nullptr, 10);
    const size_t top = game.empty() ? 0 : folder.row_of(game);
    const size_t from = std::min<size_t>(game.empty() || !count ? std::strtoul(query(r, "from").c_str(), nullptr, 10) : top - top % count, rows);
    const size_t end = from + std::min(count, rows - from);
    const auto v = web->view();
    const std::string drive = v.library.disk_from_card && v.drive.current >= 0 ? v.library.drive_path : "";
    // In pieces, as it may be long
    httpd_resp_set_type(r, "application/json");
    httpd_resp_set_hdr(r, "Cache-Control", "no-store");
    std::string text = std::string("{\"complete\":") + (folder.reading ? "false" : "true") + ",\"total\":" + std::to_string(rows) +
                       (folder.cut_off ? ",\"cut_off\":true" : "") + ",\"from\":" + std::to_string(from) + ",\"top\":" + std::to_string(top) + ",\"letters\":[";
    for (const uint32_t l : folder.letters()) text += std::to_string(l) + ",";
    if (text.back() == ',') text.pop_back();
    text += "],\"entries\":[";
    for (size_t i = from; i < end; i++) {
        static constexpr const char *kTypes[] = {"disk", "folder", "game", "files"};
        const FolderRow row = folder.row(i, drive);
        Json e = object();
        add(e.get(), "type", kTypes[(int)row.tap]);
        add(e.get(), "name", row.name);
        add(e.get(), "path", row.path);
        if (!row.game.empty()) add(e.get(), "game", row.game);
        if (folder.list != LibraryView::List::kFolder) add(e.get(), "from", row.from);
        if (row.size) add(e.get(), "size", (double)row.size);
        if (row.number == DiskName::kSave) add(e.get(), "disk", "Save");
        else if (row.number != DiskName::kNone) add(e.get(), "disk", (double)row.number);
        if (row.disks > 1) add(e.get(), "disks", (double)row.disks);
        if (row.versions > 1) add(e.get(), "versions", (double)row.versions);
        if (row.here) add(e.get(), "here", true);
        const std::unique_ptr<char, decltype(&cJSON_free)> one(cJSON_PrintUnformatted(e.get()), cJSON_free);
        if (!one) return ESP_FAIL;
        if (i > from) text += ',';
        text += one.get();
        if (text.size() < 4096) continue;
        if (httpd_resp_send_chunk(r, text.data(), text.size()) != ESP_OK) return ESP_FAIL;
        text.clear();
    }
    text += "]}";
    if (httpd_resp_send_chunk(r, text.data(), text.size()) != ESP_OK) return ESP_FAIL;
    return httpd_resp_send_chunk(r, nullptr, 0);
}

// With "game" only its versions, and with "all" each of its files. Not complete: ask
// again, as iGotek is still reading
esp_err_t get_folder(httpd_req_t *r) {
    const std::string path = query(r, "path"), game = query(r, "game");
    if (!valid_path(path)) return fail(r, "400 Bad Request", "Not a valid folder");
    std::shared_ptr<const Folder> folder;
    web->run([&] { folder = web->library.folder(path, game, !query(r, "all").empty()); });
    if (folder->failed) return fail(r, "404 Not Found", "This folder cannot be read");
    return send_rows(r, *folder);
}

// Disks from all over the card. "from" is the folder of each
esp_err_t send_list(httpd_req_t *r, LibraryView::List list) {
    Folder folder;
    folder.list = list;
    web->run([&] { folder.found = web->library.list(list); });
    return send_rows(r, folder);
}
esp_err_t get_favorites(httpd_req_t *r) { return send_list(r, LibraryView::List::kFavorites); }
esp_err_t get_recent(httpd_req_t *r) { return send_list(r, LibraryView::List::kRecent); }
esp_err_t get_search(httpd_req_t *r) {
    Folder folder;
    folder.list = LibraryView::List::kFound;
    const std::string words = query(r, "words");
    web->run([&] { folder.reading = !web->library.search(words, folder.found); });
    return send_rows(r, folder);
}

esp_err_t post_favorite(httpd_req_t *r) {
    const Json json = body(r);
    const std::string path = field(json, "path");
    if (path.empty() || !valid_path(path) || path.find_first_of("\r\n") != std::string::npos)
        return fail(r, "400 Bad Request", "Not a valid disk");
    const bool on = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(json.get(), "on"));
    web->run([&] { web->library.set_favorite(path, on); });
    return send(r, state_json());
}

// Undoes all that the Amiga has written to the disk in the drive
esp_err_t post_restore(httpd_req_t *r) {
    bool changed = false, ok = false;
    web->run([&] {
        changed = web->library.view().changed;
        ok = changed && web->library.restore_original();
    });
    if (!changed) return fail(r, "409 Conflict", "The Amiga has not changed this disk");
    if (!ok) return fail(r, "500 Internal Server Error", "The original cannot be restored");
    return send(r, state_json());
}

// False: the Amiga does not stop writing to the disk
bool wait_for_writes() {
    for (int i = 0; i < 100 && web->disks.just_written(); i++) vTaskDelay(pdMS_TO_TICKS(100));
    return !web->disks.just_written();
}

esp_err_t still_writing(httpd_req_t *r) {
    return fail(r, "409 Conflict", "The Amiga is writing to the disk. Try again when it has finished");
}

bool insert_kept() {
    bool ok = false;
    web->run([&] {
        const auto store = web->kept->store();
        ok = store && web->library.insert_other(web->kept->view().name, store);
    });
    return ok;
}

esp_err_t post_insert(httpd_req_t *r) {
    const std::string path = field(body(r), "path");
    if (path.empty() || !valid_path(path)) return fail(r, "400 Bad Request", "Not a valid disk");
    if (web->kept) {
        if (!wait_for_writes()) return still_writing(r);
        if (path != "/" + web->kept->view().name || !insert_kept()) return fail(r, "404 Not Found", "This disk is not here");
        return send(r, state_json());
    }
    web->run([&] { web->library.insert(path); });
    return send(r, state_json());
}

esp_err_t post_step(httpd_req_t *r) {
    const Json json = body(r);
    const cJSON *by = cJSON_GetObjectItemCaseSensitive(json.get(), "by");
    if (!cJSON_IsNumber(by)) return fail(r, "400 Bad Request", "Needs a number");
    web->run([&] { web->library.step(by->valueint < 0 ? -1 : 1); });
    return send(r, state_json());
}

esp_err_t post_eject(httpd_req_t *r) {
    web->run([] { web->library.eject(); });
    return send(r, state_json());
}

// Options of FF.CFG by name. FlashFloppy keeps them, also without power.
esp_err_t post_gotek_settings(httpd_req_t *r) {
    const Json json = body(r);
    GotekSettings changes;
    for (const cJSON *o = json ? json->child : nullptr; o; o = o->next)
        if (cJSON_IsString(o) && o->string) changes.push_back({o->string, o->valuestring});
    if (changes.empty()) return fail(r, "400 Bad Request", "Needs options of FF.CFG and their values");
    bool ok = false;
    web->run([&] { ok = web->disks.change_gotek_settings(changes); });
    if (!ok) return fail(r, "409 Conflict", "The Gotek does not know these settings");
    return send(r, state_json());
}

// Takes the place of the only disk
esp_err_t replace_kept(httpd_req_t *r, const std::string &name) {
    KeptDisk &kept = *web->kept;
    if (kept.view().problem == KeptDiskView::Problem::kNoMemory)
        return fail(r, "409 Conflict", "This board has no external memory (PSRAM), so it cannot have a disk");
    if (r->content_len > KeptDisk::kMaxSize)
        return fail(r, "413 Content Too Large", "This disk is too large. There is room for a normal one with 880 KB, but not for HD");
    if (name.size() > 255) return fail(r, "400 Bad Request", "This name is too long");
    if (!wait_for_writes()) return still_writing(r);
    web->run([] { web->library.eject(true); });
    // The old one comes back if the new one does not arrive. In steps, as it may
    // take a while, and others want something, too
    for (bool ok = true; ok && !kept.view().saved;) web->run([&] { ok = kept.save_some(); });
    bool ok = false;
    web->run([&] { ok = kept.begin(name, r->content_len); });
    // Nobody else touches its memory meanwhile
    ok = ok && receive(r, [&](const uint8_t *data, size_t n) { return kept.receive(data, n); });
    web->run([&] { ok = ok && kept.finish(); });
    if (ok && insert_kept()) return send(r, state_json());
    web->run([&] { if (!kept.load()) kept.make_blank(); });
    insert_kept();
    return fail(r, "400 Bad Request", ok ? "The Gotek cannot use this file" : "The disk did not arrive completely");
}

// The only disk, with all that the Amiga has written to it
esp_err_t get_disk(httpd_req_t *r) {
    std::shared_ptr<ImageStore> store;
    if (web->kept) web->run([&] { store = web->kept->store(); });
    if (!store) return fail(r, "404 Not Found", "There is no disk");
    httpd_resp_set_type(r, "application/octet-stream");
    httpd_resp_set_hdr(r, "Cache-Control", "no-store");
    const WifiInUse in_use;
    std::vector<uint8_t> piece(kPiece);
    for (uint32_t at = 0; at < store->size(); at += piece.size()) {
        const size_t n = std::min<size_t>(piece.size(), store->size() - at);
        if (!store->read(at, piece.data(), n) || httpd_resp_send_chunk(r, (const char *)piece.data(), n) != ESP_OK) return ESP_FAIL;
    }
    return httpd_resp_send_chunk(r, nullptr, 0);
}

// A new disk for the card
esp_err_t post_file(httpd_req_t *r) {
    const std::string path = query(r, "path");
    if (path.empty() || !valid_path(path)) return fail(r, "400 Bad Request", "Not a valid name");
    std::vector<CardEntry> usable = {{path.substr(path.rfind('/') + 1), (uint32_t)r->content_len, false}};
    tidy(usable);
    if (usable.empty()) return fail(r, "415 Unsupported Media Type", "The Gotek cannot use this file");
    if (web->kept) {
        // The web page unpacks them itself
        if (is_zip_name(usable[0].name)) return fail(r, "415 Unsupported Media Type", "This board cannot unpack ZIP files");
        return replace_kept(r, usable[0].name);
    }
    std::unique_ptr<NewFile> file;
    bool exists = false;
    web->run([&] {
        exists = web->card.exists(path);
        if (!exists) file = web->card.create(path);
    });
    if (exists) return fail(r, "409 Conflict", "There is already a disk with this name");
    bool ok = file && receive(r, [&](const uint8_t *data, size_t n) {
        bool written = false;
        web->run([&] { written = file->write(data, n); });
        return written;
    });
    web->run([&] {
        ok = ok && file->finish();
        file.reset();
        if (!ok) return;
        web->library.add_file(path, (uint32_t)r->content_len);
    });
    if (!ok) return fail(r, "507 Insufficient Storage", "The card did not take it");
    return send(r, state_json());
}

esp_err_t get_log(httpd_req_t *r) {
    httpd_resp_set_type(r, "text/plain; charset=utf-8");
    httpd_resp_set_hdr(r, "Cache-Control", "no-store");
    const std::string text = recent_log();
    return httpd_resp_send(r, text.data(), text.size());
}

// The picture on the screen, as a BMP file. Compressed on the way, which makes
// it many times smaller
esp_err_t get_screen(httpd_req_t *r) {
    if (!web->read_screen) return fail(r, "404 Not Found", "This board has no screen");
    int width, height;
    web->screen_size(width, height);
    const uint32_t w = width, h = height, size = w * h * 2;
    struct __attribute__((packed)) {
        char magic[2] = {'B', 'M'};
        uint32_t file_size, reserved = 0, data_at = 66, info_size = 40, width, height;
        uint16_t planes = 1, bits = 16;
        uint32_t masks_follow = 3, data_size, more[4] = {}, red = 0xf800, green = 0x7e0, blue = 0x1f;
    } header;
    static_assert(sizeof(header) == 66);
    header.file_size = sizeof(header) + size, header.data_size = size;
    header.width = w, header.height = h;
    httpd_resp_set_type(r, "image/bmp");
    httpd_resp_set_hdr(r, "Cache-Control", "no-store");
    httpd_resp_set_hdr(r, "Content-Encoding", "deflate");
    const std::unique_ptr<tdefl_compressor, decltype(&heap_caps_free)> packer(
        (tdefl_compressor *)heap_caps_malloc(sizeof(tdefl_compressor), MALLOC_CAP_SPIRAM), heap_caps_free);
    if (!packer) return httpd_resp_send_500(r);
    const auto send_piece = [](const void *data, int n, void *request) -> mz_bool {
        return httpd_resp_send_chunk((httpd_req_t *)request, (const char *)data, n) == ESP_OK;
    };
    tdefl_init(packer.get(), send_piece, r, TDEFL_WRITE_ZLIB_HEADER | 16);
    tdefl_compress_buffer(packer.get(), &header, sizeof(header), TDEFL_NO_FLUSH);
    // From the bottom up
    constexpr uint32_t kRows = 8;
    std::vector<uint16_t> rows(w * kRows);
    for (uint32_t done = 0; done < h;) {
        const uint32_t n = std::min(kRows, h - done);
        for (uint32_t i = 0; i < n; i++) web->read_screen(h - 1 - done - i, &rows[i * w], w);
        done += n;
        const auto status = tdefl_compress_buffer(packer.get(), rows.data(), n * w * 2,
                                                  done < h ? TDEFL_NO_FLUSH : TDEFL_FINISH);
        if (status != (done < h ? TDEFL_STATUS_OKAY : TDEFL_STATUS_DONE)) return ESP_FAIL;
    }
    return httpd_resp_send_chunk(r, nullptr, 0);
}

// {"touches": [[x, y, 1], [x, y, 0]]}: a finger comes down, moves, and lifts
esp_err_t post_touch(httpd_req_t *r) {
    if (!web->touch_screen) return fail(r, "404 Not Found", "This board has no screen");
    const Json json = body(r);
    const cJSON *t;
    cJSON_ArrayForEach(t, cJSON_GetObjectItemCaseSensitive(json.get(), "touches")) {
        const cJSON *x = cJSON_GetArrayItem(t, 0), *y = cJSON_GetArrayItem(t, 1), *down = cJSON_GetArrayItem(t, 2);
        if (!cJSON_IsNumber(x) || !cJSON_IsNumber(y) || !cJSON_IsNumber(down))
            return fail(r, "400 Bad Request", "Needs x, y and 1 or 0");
        web->touch_screen(x->valueint, y->valueint, down->valueint);
    }
    return send(r, object());
}

void restart_soon() {
    // Not from here: the answer must get out first
    esp_timer_create_args_t args = {};
    args.name = "restart";
    args.callback = [](void *) {
        web->run([] {
            web->prepare_restart();
            esp_restart();
        });
    };
    esp_timer_handle_t timer;
    if (esp_timer_create(&args, &timer) == ESP_OK) esp_timer_start_once(timer, 500'000);
}

esp_err_t post_restart(httpd_req_t *r) {
    restart_soon();
    return send(r, object());
}

// New software for iGotek itself: the file igotek.bin
esp_err_t post_update(httpd_req_t *r) {
    FirmwareWriter writer(web->board);
    if (!receive(r, [&](const uint8_t *data, size_t n) { return writer.write(data, n); }) || !writer.finish())
        return fail(r, "400 Bad Request", writer.problem());
    ESP_LOGI(kTag, "Update installed, restarting");
    restart_soon();
    return send(r, object());
}

// {"what": "check", "igotek" or "gotek"}, for updates from GitHub. The state
// tells how it goes. With "test": true or false it looks for experimental builds, or not.
// "other": true is for a Gotek that never reported, as it has another firmware
esp_err_t post_online_update(httpd_req_t *r) {
    const Json json = body(r);
    const std::string what = field(json, "what");
    if (const cJSON *test = cJSON_GetObjectItemCaseSensitive(json.get(), "test"); cJSON_IsBool(test))
        use_test_versions(cJSON_IsTrue(test));
    const View v = web->view();
    if (what == "gotek" && !v.gotek && cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(json.get(), "other"))) {
        if (!v.usb_connected || v.drive.current < 0) return fail(r, "409 Conflict", "Needs a Gotek, and a disk in the drive");
    } else if (what == "gotek") {
        if (!v.gotek || !v.gotek->connected || v.drive.current < 0)
            return fail(r, "409 Conflict", "Needs a Gotek with our FlashFloppy, and a disk in the drive");
        if (v.gotek->selected) return fail(r, "409 Conflict", "The Amiga is using the drive");
    }
    if (!(what == "check" ? check_online_update() : (what == "igotek" || what == "gotek") && install_online_update(what == "gotek")))
        return fail(r, "409 Conflict", "Not possible now");
    return send(r, state_json());
}

// New firmware for the Gotek: the file flashfloppy-<version>.upd
esp_err_t post_gotek_update(httpd_req_t *r) {
    const std::string version = query(r, "version");
    if (version.empty() || version.size() > 15 ||
        version.find_first_not_of("0123456789abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ.-") != std::string::npos)
        return fail(r, "400 Bad Request", "Not a valid version");
    const View v = web->view();
    const bool force = !query(r, "force").empty();     // also if the Gotek has never reported
    if (v.drive.current < 0 || (!force && (!v.gotek || !v.gotek->connected)))
        return fail(r, "409 Conflict", "Needs a Gotek with our FlashFloppy, and a disk in the drive");
    if (!force && v.gotek->selected) return fail(r, "409 Conflict", "The Amiga is using the drive");
    GotekUpdateStore &store = web->gotek_update;
    if (!store.begin(r->content_len) || !receive(r, [&](const uint8_t *d, size_t n) { return store.write(d, n); }) ||
        !store.finish(version))
        return fail(r, "400 Bad Request", "The update did not arrive completely");
    ESP_LOGI(kTag, "Offering FlashFloppy %s to the Gotek", version.c_str());
    web->run([&] {
        web->disks.offer_gotek_update(store.load());
        web->disks.plug_in_again();
    });
    return send(r, object());
}

esp_err_t get_networks(httpd_req_t *r) {
    Json j = object();
    cJSON *list = cJSON_AddArrayToObject(j.get(), "networks");
    for (const auto &n : scan_wifi()) {
        cJSON *o = cJSON_CreateObject();
        add(o, "name", n.name);
        add(o, "signal", (double)n.signal);
        add(o, "open", n.open);
        cJSON_AddItemToArray(list, o);
    }
    return send(r, j);
}

esp_err_t post_network(httpd_req_t *r) {
    const Json json = body(r);
    const std::string name = field(json, "name"), password = field(json, "password");
    if (name.empty() || name.size() > 32 || password.size() > 63 || (!password.empty() && password.size() < 8))
        return fail(r, "400 Bad Request", "A Wi-Fi password has 8 to 63 characters");
    if (wifi_state().mode != NetworkState::Mode::kSetup) return fail(r, "409 Conflict", "Not in setup");
    join_wifi(name, password);
    return send(r, state_json());
}

esp_err_t post_setup(httpd_req_t *r) {
    const esp_err_t sent = send(r, object());
    set_up_wifi();
    return sent;
}

esp_err_t post_name(httpd_req_t *r) {
    const Json json = body(r);
    if (!cJSON_IsString(cJSON_GetObjectItemCaseSensitive(json.get(), "name"))) return fail(r, "400 Bad Request", "No name");
    const std::string name = field(json, "name");
    if (name.size() > 32) return fail(r, "400 Bad Request", "The name is too long");
    if (const char *problem = rename_device(name)) return fail(r, "409 Conflict", problem);
    return send(r, state_json());
}

// {"style": "gel"} or "amiga", for these pages and the screen
esp_err_t post_style(httpd_req_t *r) {
    const std::string style = field(body(r), "style");
    if (style != "gel" && style != "amiga") return fail(r, "400 Bad Request", "There is gel and amiga");
    web->set_gel(style == "gel");
    return send(r, state_json());
}

// {"user": "...", "password": "..."}, or an empty password for none
esp_err_t post_password(httpd_req_t *r) {
    const Json json = body(r);
    if (!cJSON_IsString(cJSON_GetObjectItemCaseSensitive(json.get(), "password"))) return fail(r, "400 Bad Request", "No password");
    const std::string password = field(json, "password"), name = field(json, "user"), user = name.empty() ? WebLogin::kUser : name;
    if (const char *problem = password.empty() ? nullptr : WebLogin::problem(user, password)) return fail(r, "400 Bad Request", problem);
    const std::string key = password.empty() ? "" : login.key(user, password);
    web->run([&] { web->save_login_key(key); });
    login.set_key(key);
    ESP_LOGI(kTag, "The web page has %s password now", key.empty() ? "no" : "a");
    return send(r, state_json());
}

esp_err_t get_page(httpd_req_t *r) {
    const NetworkState n = wifi_state();
    // Whatever address a phone tries in our network, it ends up here
    const std::string host = header(r, "Host");
    if (n.mode == NetworkState::Mode::kSetup && host != "192.168.4.1" && !host.starts_with(n.host)) {
        httpd_resp_set_status(r, "302 Found");
        httpd_resp_set_hdr(r, "Location", "http://192.168.4.1/");
        return httpd_resp_send(r, nullptr, 0);
    }
    const std::string path = std::string(r->uri).substr(0, std::strcspn(r->uri, "?"));
    if (path != "/") return httpd_resp_send_404(r);
    const bool setup = n.mode == NetworkState::Mode::kSetup || host == "192.168.4.1";
    if (!setup && !logged_in(r)) return ESP_FAIL;
    httpd_resp_set_type(r, "text/html; charset=utf-8");
    httpd_resp_set_hdr(r, "Cache-Control", "no-cache");
    httpd_resp_set_hdr(r, "X-Frame-Options", "DENY");
    const char *const html = setup ? setup_html : index_html;
    if (!web->view().gel) return httpd_resp_sendstr(r, html);
    // Says so at the start, or it would look like AmigaOS for a moment
    static constexpr std::string_view kStart = "<!doctype html>\n<html lang=\"en\"";
    if (httpd_resp_send_chunk(r, kStart.data(), kStart.size()) != ESP_OK || httpd_resp_sendstr_chunk(r, " class=\"gel\"") != ESP_OK ||
        httpd_resp_sendstr_chunk(r, html + kStart.size()) != ESP_OK) return ESP_FAIL;
    return httpd_resp_send_chunk(r, nullptr, 0);
}

struct Route {
    const char *path;
    httpd_method_t method;
    esp_err_t (*handler)(httpd_req_t *);
    bool for_setup = false;            // needs no password there
};
constexpr Route kRoutes[] = {
    {"/api/v1/state", HTTP_GET, get_state, true},       {"/api/v1/folder", HTTP_GET, get_folder},
    {"/api/v1/insert", HTTP_POST, post_insert},   {"/api/v1/step", HTTP_POST, post_step},
    {"/api/v1/eject", HTTP_POST, post_eject},     {"/api/v1/file", HTTP_POST, post_file},
    {"/api/v1/favorites", HTTP_GET, get_favorites}, {"/api/v1/recent", HTTP_GET, get_recent},
    {"/api/v1/search", HTTP_GET, get_search},     {"/api/v1/favorite", HTTP_POST, post_favorite},
    {"/api/v1/restore", HTTP_POST, post_restore}, {"/api/v1/cover", HTTP_GET, get_cover},
    {"/api/v1/log", HTTP_GET, get_log},           {"/api/v1/restart", HTTP_POST, post_restart},
    {"/api/v1/update", HTTP_POST, post_update},   {"/api/v1/networks", HTTP_GET, get_networks, true},
    {"/api/v1/network", HTTP_POST, post_network, true}, {"/api/v1/setup", HTTP_POST, post_setup},
    {"/api/v1/gotek-update", HTTP_POST, post_gotek_update}, {"/api/v1/online-update", HTTP_POST, post_online_update},
    {"/api/v1/gotek-settings", HTTP_POST, post_gotek_settings}, {"/api/v1/disk", HTTP_GET, get_disk},
    {"/api/v1/screen", HTTP_GET, get_screen},      {"/api/v1/touch", HTTP_POST, post_touch},
    {"/api/v1/name", HTTP_POST, post_name},        {"/api/v1/style", HTTP_POST, post_style},
    {"/api/v1/password", HTTP_POST, post_password},
};

}  // namespace

void start_web_server(WebCalls calls) {
    web = new WebCalls(std::move(calls));
    login.set_key(web->login_key);
    httpd_config_t config = HTTPD_DEFAULT_CONFIG();
    config.stack_size = 12288;
    config.max_uri_handlers = std::size(kRoutes) + 1;
    config.lru_purge_enable = true;
    config.uri_match_fn = httpd_uri_match_wildcard;
    httpd_handle_t server;
    if (httpd_start(&server, &config) != ESP_OK) {
        ESP_LOGE(kTag, "The web server does not start");
        return;
    }
    for (const Route &route : kRoutes) {
        const httpd_uri_t uri = {route.path, route.method, [](httpd_req_t *r) {
            const Route &route = *(const Route *)r->user_ctx;
            return allowed(r) && ((route.for_setup && in_setup(r)) || logged_in(r)) ? route.handler(r) : ESP_FAIL;
        }, (void *)&route};
        httpd_register_uri_handler(server, &uri);
    }
    const httpd_uri_t page = {"/*", HTTP_GET, get_page, nullptr};
    httpd_register_uri_handler(server, &page);
}

bool web_has_password() { return login.needed(); }

void remove_web_password() {
    web->save_login_key("");
    login.set_key("");
    ESP_LOGW(kTag, "The password of the web page is removed");
}

}  // namespace igotek
