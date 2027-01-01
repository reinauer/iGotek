#include "igotek/wifi.h"

#include <algorithm>
#include <atomic>
#include <cstring>
#include <mutex>
#include <utility>

#include "esp_event.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_netif.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "igotek/host_name.h"
#include "igotek/online_update.h"
#include "mdns.h"
#include "setup_dns.h"

namespace igotek {
namespace {

constexpr char kTag[] = "wifi";
constexpr char kName[] = "wifi_name", kPassword[] = "wifi_key", kSetupPassword[] = "setup_key", kOff[] = "wifi_off", kDevice[] = "device_name";
constexpr int kTries = 3;              // with a new network, before we give up
// The setup page needs our network a little longer, to say that it worked
constexpr int64_t kSetupEndsAfter = 20'000'000, kRetryAfter = 5'000'000;
// If nobody comes to set up another network, go back to the known one
constexpr int64_t kSetupGivesUpAfter = 300'000'000;
// After a power cut, the access point that is far away may be back first. So while the signal
// is weaker than this (dBm), look for one that is better by that much (dB). Looking takes two
// seconds, in which others have to wait, so do it less often the longer there is none
constexpr int kWeak = -70, kBetter = 8;
constexpr int64_t kLookEvery = 60'000'000, kLookAtLeastEvery = 1800'000'000;

std::mutex mutex;                      // protects everything here
NetworkState state;
std::string usual_host;                // without a name
std::string password;                  // of state.network
bool trying;                           // a new network, not yet known to work
int failures;
WifiMemory memory;
esp_timer_handle_t retry_timer, setup_end_timer, give_up_timer, look_timer;
bool looking;                          // for a better access point
bool moving;                           // to it
wifi_ap_record_t better_one;
int64_t look_after = kLookEvery;
std::atomic<int> busy;                 // see WifiInUse
esp_netif_t *station;

void copy(uint8_t *to, size_t size, const std::string &from) {
    std::memset(to, 0, size);
    std::memcpy(to, from.data(), std::min(size, from.size()));
}

// All with mutex held

void announce() {
    esp_netif_set_hostname(station, state.host.c_str());     // the router sees it the next time we join
    mdns_hostname_set(state.host.c_str());
    mdns_instance_name_set(state.name.empty() ? "iGotek" : state.name.c_str());
}

// Tries again later if it is not even possible to start, as during a scan
void begin() {
    if (esp_wifi_connect() == ESP_OK) return;
    esp_timer_stop(retry_timer);
    esp_timer_start_once(retry_timer, kRetryAfter);
}

// better: to this access point only
void connect(const wifi_ap_record_t *better = nullptr) {
    wifi_config_t config = {};
    copy(config.sta.ssid, sizeof(config.sta.ssid), state.network);
    copy(config.sta.password, sizeof(config.sta.password), password);
    config.sta.scan_method = WIFI_ALL_CHANNEL_SCAN;
    config.sta.sort_method = WIFI_CONNECT_AP_BY_SIGNAL;
    config.sta.sae_pwe_h2e = WPA3_SAE_PWE_BOTH;
    if (better) {
        config.sta.bssid_set = true;
        std::copy(std::begin(better->bssid), std::end(better->bssid), config.sta.bssid);
        config.sta.channel = better->primary;
    }
    esp_wifi_set_config(WIFI_IF_STA, &config);
    begin();
}

void open_setup() {
    state.mode = NetworkState::Mode::kSetup;
    esp_wifi_set_mode(WIFI_MODE_APSTA);
    wifi_config_t config = {};
    copy(config.ap.ssid, sizeof(config.ap.ssid), state.setup_name);
    config.ap.ssid_len = state.setup_name.size();
    copy(config.ap.password, sizeof(config.ap.password), state.setup_password);
    config.ap.authmode = WIFI_AUTH_WPA2_PSK;
    config.ap.max_connection = 4;
    esp_wifi_set_config(WIFI_IF_AP, &config);
    esp_wifi_start();
    start_setup_dns();
}

void look_again_in(int64_t time) {
    looking = false;
    esp_timer_stop(look_timer);
    esp_timer_start_once(look_timer, time);
}

// Now and then while we are connected
void look_for_better() {
    wifi_ap_record_t now;
    if (state.mode != NetworkState::Mode::kConnected || trying || esp_wifi_sta_get_ap_info(&now) != ESP_OK) return;
    if (now.rssi >= kWeak) {
        look_after = kLookEvery;
        return look_again_in(kLookEvery);
    }
    wifi_scan_config_t scan = {};
    scan.ssid = now.ssid;
    if (busy || online_update_state().busy != OnlineUpdateState::Busy::kNo || esp_wifi_scan_start(&scan, false) != ESP_OK)
        return look_again_in(kLookEvery);
    looking = true;
}

void looked() {
    look_after = std::min(look_after * 2, kLookAtLeastEvery);
    look_again_in(look_after);
    uint16_t count = 20;
    std::vector<wifi_ap_record_t> found(count);
    wifi_ap_record_t now, best = {};
    if (esp_wifi_scan_get_ap_records(&count, found.data()) != ESP_OK || !count) return;
    if (state.mode != NetworkState::Mode::kConnected || busy || esp_wifi_sta_get_ap_info(&now) != ESP_OK) return;
    best.rssi = -128;
    for (uint16_t i = 0; i < count; i++) {
        const bool ours = !std::memcmp(found[i].bssid, now.bssid, sizeof(now.bssid));
        if (ours) now.rssi = found[i].rssi;
        else if (!std::strcmp((const char *)found[i].ssid, state.network.c_str()) && found[i].rssi > best.rssi) best = found[i];
    }
    if (best.rssi < now.rssi + kBetter) return;
    ESP_LOGI(kTag, "Changing to a better access point, %d instead of %d dBm", best.rssi, now.rssi);
    better_one = best;
    moving = esp_wifi_disconnect() == ESP_OK;
}

void lost(int reason) {
    if (state.mode == NetworkState::Mode::kOff) return;
    looking = false;
    if (std::exchange(moving, false) && state.mode == NetworkState::Mode::kConnected) {
        state.mode = NetworkState::Mode::kConnecting;
        return connect(&better_one);
    }
    state.address.clear();
    if (!trying) {
        if (state.network.empty()) return;
        if (state.mode == NetworkState::Mode::kConnected) ESP_LOGW(kTag, "Connection lost, reason %d", reason);
        state.mode = NetworkState::Mode::kConnecting;
        esp_timer_stop(retry_timer);
        esp_timer_start_once(retry_timer, kRetryAfter);
        return;
    }
    if (++failures < kTries) {
        begin();
        return;
    }
    ESP_LOGW(kTag, "Cannot join, reason %d", reason);
    trying = false;
    state.error = reason == WIFI_REASON_NO_AP_FOUND ? "The network was not found."
                : reason == WIFI_REASON_AUTH_FAIL || reason == WIFI_REASON_4WAY_HANDSHAKE_TIMEOUT ||
                  reason == WIFI_REASON_HANDSHAKE_TIMEOUT ? "The password is wrong." : "The network did not let iGotek in.";
    state.network.clear();
}

void on_event(void *, esp_event_base_t base, int32_t id, void *data) {
    std::unique_lock lock(mutex);
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_START) {
        if (state.mode == NetworkState::Mode::kConnecting) connect();
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_SCAN_DONE) {
        if (std::exchange(looking, false)) looked();
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_CONNECTED) {
        // Without an IPv6 address, a Mac waits 5 seconds for one whenever it
        // looks up our name
        esp_netif_create_ip6_linklocal(station);
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        lost(((wifi_event_sta_disconnected_t *)data)->reason);
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        char text[16];
        esp_ip4addr_ntoa(&((ip_event_got_ip_t *)data)->ip_info.ip, text, sizeof(text));
        state.address = text;
        state.error.clear();
        failures = 0;
        ESP_LOGI(kTag, "Connected to %s as %s, http://%s.local", state.network.c_str(), text, state.host.c_str());
        const bool is_new = std::exchange(trying, false);
        if (state.mode == NetworkState::Mode::kSetup) esp_timer_start_once(setup_end_timer, kSetupEndsAfter);
        state.mode = NetworkState::Mode::kConnected;
        look_again_in(kLookEvery);
        const std::string name = state.network, key = password;
        lock.unlock();
        if (is_new) {
            memory.save(kName, name);
            memory.save(kPassword, key);
        }
    }
}

}  // namespace

WifiInUse::WifiInUse() { busy++; }
WifiInUse::~WifiInUse() { busy--; }

NetworkState wifi_state() {
    std::lock_guard lock(mutex);
    return state;
}

void start_wifi(WifiMemory m, const std::string &setup_password) {
    memory = std::move(m);
    uint8_t mac[6];
    esp_read_mac(mac, ESP_MAC_WIFI_STA);
    char id[5];
    snprintf(id, sizeof(id), "%02x%02x", mac[4], mac[5]);
    {
        std::lock_guard lock(mutex);
        usual_host = std::string("igotek-") + id;
        state.name = memory.load(kDevice);
        state.host = host_name(state.name);
        if (state.host.empty()) state.host = usual_host;
        for (char *c = id; *c; c++) *c = std::toupper(*c);
        state.setup_name = std::string("iGotek-") + id;
        state.setup_password = setup_password.empty() ? memory.load(kSetupPassword) : setup_password;
        if (state.setup_password.empty()) {
            state.setup_password = "amiga-" + std::to_string(1000 + esp_random() % 9000);
            memory.save(kSetupPassword, state.setup_password);
        }
    }

    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    station = esp_netif_create_default_wifi_sta();
    esp_netif_create_default_wifi_ap();
    esp_netif_set_hostname(station, state.host.c_str());
    const wifi_init_config_t config = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&config));
    esp_wifi_set_ps(WIFI_PS_NONE);            // we have power, and want quick answers
    esp_wifi_set_storage(WIFI_STORAGE_RAM);   // we remember it ourselves
    esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, on_event, nullptr);
    esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, on_event, nullptr);
    esp_timer_create_args_t timer = {};
    timer.name = "wifi_retry";
    timer.callback = [](void *) {
        std::lock_guard lock(mutex);
        if (trying) begin();
        else if (state.mode == NetworkState::Mode::kConnecting) connect();
    };
    esp_timer_create(&timer, &retry_timer);
    timer.name = "wifi_look";
    timer.callback = [](void *) {
        std::lock_guard lock(mutex);
        look_for_better();
    };
    esp_timer_create(&timer, &look_timer);
    timer.name = "wifi_setup_end";
    timer.callback = [](void *) {
        std::lock_guard lock(mutex);
        if (state.mode == NetworkState::Mode::kSetup || state.mode == NetworkState::Mode::kOff) return;
        esp_wifi_set_mode(WIFI_MODE_STA);
        stop_setup_dns();
    };
    esp_timer_create(&timer, &setup_end_timer);
    timer.name = "wifi_give_up";
    timer.callback = [](void *) {
        wifi_sta_list_t guests = {};
        esp_wifi_ap_get_sta_list(&guests);
        if (guests.num) esp_timer_start_once(give_up_timer, kSetupGivesUpAfter);
        else leave_wifi_setup();
    };
    esp_timer_create(&timer, &give_up_timer);

    if (mdns_init() == ESP_OK) {
        announce();
        mdns_service_add(nullptr, "_http", "_tcp", 80, nullptr, 0);
    }

    const std::string name = memory.load(kName);
    const bool off = !memory.load(kOff).empty();
    std::lock_guard lock(mutex);
    if (!name.empty()) {
        state.network = name;
        password = memory.load(kPassword);
        state.mode = NetworkState::Mode::kConnecting;
        esp_wifi_set_mode(WIFI_MODE_STA);
        esp_wifi_start();
    } else if (!off) {
        open_setup();
    }
}

const char *rename_device(const std::string &name) {
    const std::string host = name.empty() ? usual_host : host_name(name);
    if (host.empty()) return "The name needs letters from A to Z, or digits";
    const NetworkState now = wifi_state();
    esp_ip4_addr_t other;
    if (host != now.host && now.mode == NetworkState::Mode::kConnected && mdns_query_a(host.c_str(), 1500, &other) == ESP_OK)
        return "Another device in this network has this name";
    memory.save(kDevice, name);
    std::lock_guard lock(mutex);
    state.name = name;
    state.host = host;
    announce();
    ESP_LOGI(kTag, "This is now %s, http://%s.local", name.empty() ? "iGotek" : name.c_str(), host.c_str());
    return nullptr;
}

std::vector<WifiNetwork> scan_wifi() {
    {
        std::lock_guard lock(mutex);
        if (state.mode != NetworkState::Mode::kSetup || trying) return {};
    }
    std::vector<WifiNetwork> out;
    if (esp_wifi_scan_start(nullptr, true) != ESP_OK) return out;
    uint16_t count = 0;
    esp_wifi_scan_get_ap_num(&count);
    std::vector<wifi_ap_record_t> found(count);
    esp_wifi_scan_get_ap_records(&count, found.data());
    // Strongest first. A network with several stations is listed once
    for (uint16_t i = 0; i < count; i++) {
        const std::string name = (const char *)found[i].ssid;
        if (name.empty() || std::any_of(out.begin(), out.end(), [&](const auto &n) { return n.name == name; })) continue;
        out.push_back({name, found[i].rssi, found[i].authmode == WIFI_AUTH_OPEN});
    }
    return out;
}

void join_wifi(const std::string &name, const std::string &key) {
    std::lock_guard lock(mutex);
    if (state.mode != NetworkState::Mode::kSetup || trying) return;
    state.network = name;
    state.error.clear();
    password = key;
    trying = true;
    failures = 0;
    connect();
}

void set_up_wifi() {
    const bool known = !memory.load(kName).empty();
    memory.save(kOff, "");
    std::lock_guard lock(mutex);
    if (state.mode == NetworkState::Mode::kSetup) return;
    esp_timer_stop(retry_timer);
    esp_timer_stop(setup_end_timer);
    state.network.clear();
    state.address.clear();
    state.error.clear();
    state.can_go_back = known;
    trying = looking = moving = false;
    state.mode = NetworkState::Mode::kSetup;
    esp_wifi_disconnect();
    open_setup();
    esp_timer_stop(give_up_timer);
    if (known) esp_timer_start_once(give_up_timer, kSetupGivesUpAfter);
}

void leave_wifi_setup() {
    const std::string name = memory.load(kName), key = memory.load(kPassword);
    if (name.empty()) memory.save(kOff, "1");
    std::lock_guard lock(mutex);
    if (state.mode != NetworkState::Mode::kSetup) return;
    esp_timer_stop(retry_timer);
    trying = false;
    state.error.clear();
    state.network = name;
    password = key;
    stop_setup_dns();
    if (name.empty()) {
        state.mode = NetworkState::Mode::kOff;
        esp_wifi_stop();
        return;
    }
    state.mode = NetworkState::Mode::kConnecting;
    esp_wifi_set_mode(WIFI_MODE_STA);
    connect();
}

}  // namespace igotek
