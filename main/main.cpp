#include <algorithm>
#include <atomic>
#include <cstdlib>
#include <cstring>
#include <functional>

#include "driver/gpio.h"
#include "esp_app_desc.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_ota_ops.h"
#include "esp_partition.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "igotek/amiga_disk.h"
#if CONFIG_IGOTEK_SD_CARD
#include "igotek/covers.h"
#endif
#include "igotek/disk_service.h"
#include "igotek/firmware_writer.h"
#include "igotek/gotek_update.h"
#include "igotek/kept_disk.h"
#include "igotek/library.h"
#include "igotek/log_buffer.h"
#include "igotek/online_update.h"
#include "igotek/screen.h"
#include "igotek/sd_card.h"
#include "igotek/usb_stick.h"
#include "igotek/web_server.h"
#include "igotek/wifi.h"
#include "nvs.h"
#include "nvs_flash.h"
#include "sdkconfig.h"

namespace {

constexpr char kTag[] = "igotek";

#if CONFIG_IGOTEK_SCREEN
#define BOARD "jc3248"
constexpr char kSetupPassword[] = "";  // made up, and shown on the screen
#else
#define BOARD "super-mini"
constexpr char kSetupPassword[] = "amiga-gotek";
#endif

// A disk that lives in external RAM and is gone when the power is
class RamDisk : public igotek::ImageStore {
public:
    explicit RamDisk(size_t size)
        : size_(size), data_((uint8_t *)heap_caps_malloc(size, MALLOC_CAP_SPIRAM)) {}
    ~RamDisk() override { heap_caps_free(data_); }
    uint8_t *data() { return data_; }
    uint32_t size() const override { return size_; }
    bool read(uint32_t at, uint8_t *out, size_t length) override {
        std::memcpy(out, data_ + at, length);
        return true;
    }
    bool write(uint32_t at, const uint8_t *in, size_t length) override {
        std::memcpy(data_ + at, in, length);
        return true;
    }

private:
    const size_t size_;
    uint8_t *const data_;
};

// For boards without a card slot
class NoCard : public igotek::Card {
public:
    State check() override { return State::kMissing; }
    std::unique_ptr<igotek::FolderReader> read_folder(const std::string &) override { return nullptr; }
    std::shared_ptr<igotek::ImageStore> open(const std::string &, uint32_t) override { return nullptr; }
    bool exists(const std::string &) override { return false; }
    std::unique_ptr<igotek::NewFile> create(const std::string &) override { return nullptr; }
    bool remove(const std::string &) override { return false; }
};

// They keep their disk here instead. All of iGotek stands still while the flash is
// erased or written, as its software is in there, too. A block takes about 50 ms
class DiskFlash : public igotek::Flash {
public:
    uint32_t size() const override { return place_ ? place_->size : 0; }
    bool erase(uint32_t at) override { return place_ && esp_partition_erase_range(place_, at, kBlock) == ESP_OK; }
    bool write(uint32_t at, const uint8_t *data, size_t length) override {
        // In small pieces, so that others get their turn. They come from internal RAM, as
        // the other one cannot be read meanwhile, and the system would copy 32 bytes at a time
        alignas(4) static uint8_t piece[1024];
        for (size_t n; length; at += n, data += n, length -= n) {
            n = std::min(length, sizeof(piece));
            std::memcpy(piece, data, n);
            if (!place_ || esp_partition_write(place_, at, piece, n) != ESP_OK) return false;
        }
        return true;
    }
    bool read(uint32_t at, uint8_t *data, size_t length) override {
        return place_ && esp_partition_read(place_, at, data, length) == ESP_OK;
    }

private:
    const esp_partition_t *const place_ = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_ANY, "disk");
};

std::shared_ptr<igotek::ImageStore> make_test_disk() {
    auto disk = std::make_shared<RamDisk>(igotek::kAmigaDiskSize);
    if (!disk->data()) {
        ESP_LOGE(kTag, "No memory for a disk. Is this the right firmware for the board?");
        return nullptr;
    }
    igotek::format_amiga_disk(disk->data(), "iGotek");
    return disk;
}

// Settings that survive a restart
std::string load(const char *key) {
    nvs_handle_t nvs;
    if (nvs_open(kTag, NVS_READONLY, &nvs) != ESP_OK) return "";
    std::string value;
    size_t length = 0;
    if (nvs_get_str(nvs, key, nullptr, &length) == ESP_OK && length) {
        value.resize(length);
        if (nvs_get_str(nvs, key, value.data(), &length) != ESP_OK) length = 1;
        value.resize(length - 1);
    }
    nvs_close(nvs);
    return value;
}

void save(const char *key, const std::string &value) {
    nvs_handle_t nvs;
    if (nvs_open(kTag, NVS_READWRITE, &nvs) != ESP_OK) return;
    if (nvs_set_str(nvs, key, value.c_str()) != ESP_OK || nvs_commit(nvs) != ESP_OK)
        ESP_LOGE(kTag, "Cannot save %s", key);
    nvs_close(nvs);
}

// For those who forgot the password of the web page: hold the button BOOT for five seconds,
// or put a file with this name on the card. Once a second
void look_for_forgotten_password(igotek::Card &card, bool card_ready) {
    static int held;
    static bool looked;                // at this card
    if (!igotek::web_has_password()) {
        looked = false;
        return;
    }
    held = gpio_get_level(GPIO_NUM_0) ? 0 : held + 1;
    bool found = held >= 5;
    if (card_ready && !looked)
        for (const char *name : {"/remove-password", "/remove-password.txt"})      // Windows hides the .txt
            if (card.exists(name)) found = true, card.remove(name);
    looked = card_ready;
    if (found) igotek::remove_web_password();
}

// Things that take too long for the screen are done by the main task
using Job = std::function<void()>;
QueueHandle_t jobs;

[[maybe_unused]] void do_later(Job job) {
    auto *copy = new Job(std::move(job));
    if (!xQueueSend(jobs, &copy, 0)) delete copy;
}

// For other tasks: waits until the main task has done it
void do_now(const Job &job) {
    const SemaphoreHandle_t done = xSemaphoreCreateBinary();
    auto *wrapped = new Job([&] { job(); xSemaphoreGive(done); });
    xQueueSend(jobs, &wrapped, portMAX_DELAY);
    xSemaphoreTake(done, portMAX_DELAY);
    vSemaphoreDelete(done);
}

}  // namespace

// Right behind the description of the firmware, where the update looks for it
extern "C" const __attribute__((section(".rodata_custom_desc"), used)) igotek::BoardMark board_mark = {"iGotek board", BOARD};

extern "C" void app_main() {
    igotek::start_log_buffer();
    // The lowest value so far is from the start of the system, when memory was not set up yet
    heap_caps_monitor_local_minimum_free_size_start();
    ESP_LOGI(kTag, "iGotek %s for %s, reset reason %d", esp_app_get_description()->version, BOARD, esp_reset_reason());
    static igotek::UsbStick usb;
    static igotek::DiskService disks(usb);
#if CONFIG_IGOTEK_SD_CARD
    static igotek::SdCard card;
#else
    static NoCard card;
    static DiskFlash disk_flash;
    static igotek::KeptDisk kept(disk_flash, (uint8_t *)heap_caps_malloc(igotek::KeptDisk::kMaxSize, MALLOC_CAP_SPIRAM));
#endif
    static igotek::Library library(card, disks);
    static std::shared_ptr<igotek::ImageStore> test_disk;
    jobs = xQueueCreate(8, sizeof(Job *));
    if (nvs_flash_init() != ESP_OK) {
        nvs_flash_erase();
        nvs_flash_init();
    }
    const bool ejected = load("ejected") == "1";
    library.remember(load("last_disk"), ejected, [](const std::string &path, bool ejected) {
        if (load("last_disk") != path) save("last_disk", path);
        save("ejected", ejected ? "1" : "");
    });
    disks.add_listener([](const igotek::DriveState &s) {
        ESP_LOGI(kTag, "In the drive: %s", s.current < 0 ? "nothing" : s.disks[s.current].c_str());
    });
    static igotek::GotekUpdateStore gotek_update;
    disks.offer_gotek_update(gotek_update.load());
    usb.start(disks);

    static std::atomic<bool> gel = load("style") == "gel";
    const auto set_gel = [](bool on) {
        gel = on;
        do_later([=] { save("style", on ? "gel" : "amiga"); });
    };
    const auto view = [] {
        igotek::View v{disks.state(), library.view(), usb.in_use(), disks.gotek(), igotek::wifi_state(), nullptr,
                       igotek::online_update_state()};
#if CONFIG_IGOTEK_SD_CARD
        v.cover = igotek::find_cover_of(v.drive, v.library);
#else
        v.kept = kept.view();
#endif
        v.gel = gel;
        return v;
    };
    // Without a card there is a freshly formatted disk to try things with. It
    // keeps what the Amiga writes until the power goes.
    [[maybe_unused]] constexpr const char *kTestDisk = "iGotek test disk.adf";
    [[maybe_unused]] const auto get_test_disk = [] {
        if (!test_disk) test_disk = make_test_disk();
        return test_disk;
    };
    [[maybe_unused]] const auto insert_test_disk = [=](bool ejected) {
        if (get_test_disk()) library.insert_other(kTestDisk, test_disk, ejected);
    };
    // Before the screen, which takes a second: The Amiga looks for its drive soon
    // after power-on, and a Gotek without a disk may not count as one
    library.check_card();
#if CONFIG_IGOTEK_SD_CARD
    if (library.view().card != igotek::Card::State::kReady) insert_test_disk(ejected);
    library.set_spare_disk(kTestDisk, get_test_disk);
#else
    if (!kept.load()) kept.make_blank();
    if (const auto k = kept.view(); k.problem == igotek::KeptDiskView::Problem::kNoMemory)
        ESP_LOGE(kTag, "This board has no external RAM (PSRAM), so it cannot have a disk");
    else if (k.problem == igotek::KeptDiskView::Problem::kLost)
        ESP_LOGW(kTag, "The power went before %s was saved", k.lost.c_str());
    else if (k.problem == igotek::KeptDiskView::Problem::kIncomplete)
        ESP_LOGW(kTag, "The power went before all changes to %s were saved", k.name.c_str());
    if (const auto store = kept.store()) library.insert_other(kept.view().name, store, ejected);
#endif
    const auto prepare_restart = [] {
        // Or a file on the disk is broken
        for (int i = 0; i < 100 && disks.just_written(); i++) vTaskDelay(pdMS_TO_TICKS(100));
        library.prepare_restart();
#if !CONFIG_IGOTEK_SD_CARD
        if (!kept.save()) ESP_LOGE(kTag, "The disk could not be saved");
#endif
    };

#if CONFIG_IGOTEK_SCREEN
    if (!igotek::start_screen(esp_app_get_description()->version, {
            .view = view,
            .main = {
                .open_folder = [](const std::string &path, const std::string &game, bool all_files) { do_later([=] { library.open_folder(path, game, all_files); }); },
                .insert = [](const std::string &path) { do_later([=] { library.insert(path); }); },
                .step = [](int by) { do_later([=] { library.step(by); }); },
                .eject = [] { do_later([] { library.eject(); }); },
                .insert_test_disk = [=] { do_later([=] { insert_test_disk(false); }); },
                .open_list = [](igotek::LibraryView::List list) { do_later([=] { library.open_list(list); }); }},
            .disk = {
                .set_favorite = [](const std::string &path, bool on) { do_later([=] { library.set_favorite(path, on); }); },
                .restore = [] { do_later([] { library.restore_original(); }); }},
            .settings = {
                .set_up_wifi = [] { do_later(igotek::set_up_wifi); },
                .set_gel = set_gel,
                .update = [](igotek::SettingsCalls::Update what) {
                    using Update = igotek::SettingsCalls::Update;
                    if (what == Update::kCheck) igotek::check_online_update();
                    else igotek::install_online_update(what == Update::kGotek);
                },
                .install_mode = [=] { do_later([=] {
                    prepare_restart();
                    igotek::keep_screen_on();
                    usb.restart_for_install();
                }); },
                .change_gotek = [](const igotek::GotekSettings &changes) {
                    do_later([=] { disks.change_gotek_settings(changes); });
                }},
            .search = [](const std::string &words) { do_later([=] { library.open_search(words); }); },
            .on_leave_setup = [] { do_later(igotek::leave_wifi_setup); },
            .direction = std::atoi(load("direction").c_str()),
            .save_direction = [](int d) { do_later([=] { save("direction", std::to_string(d)); }); }}))
        ESP_LOGE(kTag, "The screen does not work");
#endif

    igotek::start_wifi({load, save}, kSetupPassword);
    igotek::start_web_server({BOARD, esp_app_get_description()->version, view, do_now, prepare_restart, set_gel,
        load("web_password"), [](const std::string &key) { save("web_password", key); }, library, card, disks, gotek_update,
#if CONFIG_IGOTEK_SD_CARD
        nullptr,
#else
        &kept,
#endif
#if CONFIG_IGOTEK_SCREEN
        [](int &width, int &height) { const auto s = igotek::screen_size(); width = s.width, height = s.height; },
        igotek::read_screen, igotek::touch_screen
#endif
    });
    igotek::start_online_update({BOARD, esp_app_get_description()->version, view, do_now,
        [=] { prepare_restart(); esp_restart(); },
        [] { disks.offer_gotek_update(gotek_update.load()); disks.plug_in_again(); },
        gotek_update, load, save});
#if CONFIG_IGOTEK_SD_CARD
    igotek::start_covers({view, do_now, card});
#endif

    gpio_set_pull_mode(GPIO_NUM_0, GPIO_PULLUP_ONLY);
    gpio_set_direction(GPIO_NUM_0, GPIO_MODE_INPUT);

    // After an update, the old version comes back if we do not get this far
    bool confirmed = false;
    std::string last_news;
    [[maybe_unused]] auto last_problem = igotek::KeptDiskView::Problem::kNone;
    TickType_t offered_since = xTaskGetTickCount();
    TickType_t last_check = xTaskGetTickCount();
    for (;;) {
        disks.poll();
        bool busy = library.poll();
#if !CONFIG_IGOTEK_SD_CARD
        busy |= kept.poll(esp_timer_get_time() / 1000);
        if (const auto problem = kept.view().problem; problem != last_problem) {
            last_problem = problem;
            if (problem == igotek::KeptDiskView::Problem::kNotSaved) ESP_LOGE(kTag, "The flash did not take the disk");
        }
#endif
        // Not every track: it reports once a second
        const auto g = disks.gotek();
        const std::string news = !g ? "" : !usb.in_use() || !g->connected ? "not connected" : g->version +
            (g->error ? ", stopped with error " + std::to_string(g->error) : g->writing ? ", writing" :
             g->ejected ? ", ejected" : "");
        if (news != last_news) {
            last_news = news;
            ESP_LOGI(kTag, "FlashFloppy: %s", news.c_str());
        }
        // An update for the Gotek is offered until it reports the new version,
        // but not for ever if something is wrong with it. With another firmware it
        // reports nothing, and waits for somebody to press its buttons
        if (const auto update = disks.gotek_update(); !update) {
            offered_since = xTaskGetTickCount();
        } else if (const bool done = g && g->connected && g->version == update->version;
                   done || (g && xTaskGetTickCount() - offered_since > pdMS_TO_TICKS(900000))) {
            ESP_LOGI(kTag, "Update of the Gotek to %s %s", update->version.c_str(), done ? "installed" : "did not work");
            disks.offer_gotek_update(std::nullopt);
            gotek_update.clear();
        }
        if (xTaskGetTickCount() - last_check >= pdMS_TO_TICKS(1000)) {
            library.check_card();
            usb.every_second();
            look_for_forgotten_password(card, library.view().card == igotek::Card::State::kReady);
            last_check = xTaskGetTickCount();
            if (!confirmed && last_check >= pdMS_TO_TICKS(20000)) {
                esp_ota_mark_app_valid_cancel_rollback();
                confirmed = true;
            }
        }
        Job *job;
        if (!xQueueReceive(jobs, &job, busy ? 0 : pdMS_TO_TICKS(50))) continue;
        (*job)();
        delete job;
    }
}
