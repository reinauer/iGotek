#include "igotek/screen.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cstring>
#include <memory>

#include "driver/gpio.h"
#include "driver/i2c_master.h"
#include "driver/ledc.h"
#include "driver/spi_master.h"
#include "esp_check.h"
#include "esp_heap_caps.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_ops.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "igotek/look.h"
#include "igotek/setup_screen.h"
#include "panel_commands.h"

namespace igotek {
namespace {

constexpr char kTag[] = "screen";

constexpr gpio_num_t kCs = GPIO_NUM_45, kClock = GPIO_NUM_47, kBacklight = GPIO_NUM_1;
constexpr int kData[4] = {21, 48, 40, 39};
constexpr gpio_num_t kTouchData = GPIO_NUM_4, kTouchClock = GPIO_NUM_8;
constexpr uint8_t kTouchAddress = 0x3b;

// The panel stands upright
constexpr int kPanelWidth = 320, kPanelHeight = 480;

// Where a point of the picture is on the panel, for each direction of the picture
struct Turn {
    int start, right, down;          // in pixels of the panel
    ScreenSize size;
};
constexpr int kLast = kPanelWidth * kPanelHeight - 1;
constexpr Turn kTurns[4] = {
    {(kPanelHeight - 1) * kPanelWidth, -kPanelWidth, 1, {kPanelHeight, kPanelWidth}},
    {0, 1, kPanelWidth, {kPanelWidth, kPanelHeight}},
    {kPanelWidth - 1, kPanelWidth, -1, {kPanelHeight, kPanelWidth}},
    {kLast, -1, -kPanelWidth, {kPanelWidth, kPanelHeight}},
};
std::atomic<int> direction;
constexpr int kStripRows = 24;       // sent to the panel in one go
constexpr int kDrawRows = 40;        // drawn by LVGL in one go

esp_lcd_panel_handle_t panel;
i2c_master_dev_handle_t touch;
uint16_t *picture;                   // the whole panel, in its byte order
uint16_t *strips[2];
std::string version;
ScreenCalls calls;

struct RemoteTouch {
    int16_t x, y;
    bool down;
};
QueueHandle_t remote_touches;
bool last_was_remote;

esp_err_t start_panel() {
    spi_bus_config_t bus = {};
    bus.sclk_io_num = kClock;
    bus.data0_io_num = kData[0];
    bus.data1_io_num = kData[1];
    bus.data2_io_num = kData[2];
    bus.data3_io_num = kData[3];
    bus.max_transfer_sz = kPanelWidth * kStripRows * 2;
    ESP_RETURN_ON_ERROR(spi_bus_initialize(SPI2_HOST, &bus, SPI_DMA_CH_AUTO), kTag, "bus");

    esp_lcd_panel_io_spi_config_t io_config = {};
    io_config.cs_gpio_num = kCs;
    io_config.dc_gpio_num = GPIO_NUM_NC;
    io_config.spi_mode = 3;
    io_config.pclk_hz = 40'000'000;
    io_config.trans_queue_depth = 1;
    io_config.lcd_cmd_bits = 32;
    io_config.lcd_param_bits = 8;
    io_config.flags.quad_mode = true;
    esp_lcd_panel_io_handle_t io;
    ESP_RETURN_ON_ERROR(esp_lcd_new_panel_io_spi((esp_lcd_spi_bus_handle_t)SPI2_HOST, &io_config, &io), kTag, "io");

    axs15231b_vendor_config_t vendor = {};
    vendor.init_cmds = kPanelCommands;
    vendor.init_cmds_size = kPanelCommandCount;
    vendor.flags.use_qspi_interface = 1;
    esp_lcd_panel_dev_config_t config = {};
    config.reset_gpio_num = GPIO_NUM_NC;
    config.rgb_ele_order = LCD_RGB_ELEMENT_ORDER_RGB;
    config.bits_per_pixel = 16;
    config.vendor_config = &vendor;
    ESP_RETURN_ON_ERROR(esp_lcd_new_panel_axs15231b(io, &config, &panel), kTag, "panel");
    ESP_RETURN_ON_ERROR(esp_lcd_panel_reset(panel), kTag, "reset");
    return esp_lcd_panel_init(panel);
}

esp_err_t start_touch() {
    i2c_master_bus_config_t config = {};
    config.i2c_port = I2C_NUM_0;
    config.sda_io_num = kTouchData;
    config.scl_io_num = kTouchClock;
    config.clk_source = I2C_CLK_SRC_DEFAULT;
    config.glitch_ignore_cnt = 7;
    config.flags.enable_internal_pullup = true;
    i2c_master_bus_handle_t bus;
    ESP_RETURN_ON_ERROR(i2c_new_master_bus(&config, &bus), kTag, "touch bus");
    i2c_device_config_t device = {};
    device.dev_addr_length = I2C_ADDR_BIT_LEN_7;
    device.device_address = kTouchAddress;
    device.scl_speed_hz = 400'000;
    return i2c_master_bus_add_device(bus, &device, &touch);
}

void backlight_on() {
    ledc_timer_config_t timer = {};
    timer.speed_mode = LEDC_LOW_SPEED_MODE;
    timer.duty_resolution = LEDC_TIMER_8_BIT;
    timer.freq_hz = 5000;
    timer.clk_cfg = LEDC_AUTO_CLK;
    ledc_timer_config(&timer);
    ledc_channel_config_t channel = {};
    channel.gpio_num = kBacklight;
    channel.speed_mode = LEDC_LOW_SPEED_MODE;
    channel.duty = 200;
    ledc_channel_config(&channel);
}

// The panel only accepts whole pictures, from the top
void send_picture() {
    for (int row = 0, n = 0; row < kPanelHeight; row += kStripRows, n ^= 1) {
        // The driver waits for the previous strip before it sends the next, so
        // the other buffer is always free
        std::memcpy(strips[n], picture + row * kPanelWidth, kPanelWidth * kStripRows * 2);
        esp_lcd_panel_draw_bitmap(panel, 0, row, kPanelWidth, row + kStripRows, strips[n]);
    }
}

void flush(lv_display_t *display, const lv_area_t *area, uint8_t *data) {
    const auto *from = (const uint16_t *)data;
    const int width = lv_area_get_width(area), height = lv_area_get_height(area);
    const Turn &t = kTurns[direction];
    uint16_t *const start = picture + t.start + area->x1 * t.right + area->y1 * t.down;
    // Along the rows of the panel, as jumping around in its memory is slow
    const bool lying = t.right != 1 && t.right != -1;
    const int outer = lying ? width : height, inner = lying ? height : width;
    const int to_next = lying ? t.right : t.down, to_step = lying ? t.down : t.right;
    const int from_next = lying ? 1 : width, from_step = lying ? width : 1;
    for (int i = 0; i < outer; i++) {
        uint16_t *to = start + i * to_next;
        const uint16_t *p = from + i * from_next;
        for (int k = 0; k < inner; k++, to += to_step, p += from_step) *to = __builtin_bswap16(*p);
    }
    if (lv_display_flush_is_last(display)) send_picture();
    lv_display_flush_ready(display);
}

// Returns false if there is none
bool read_remote_touch(lv_indev_data_t *out) {
    // The connection may break while the finger is down
    constexpr uint32_t kLost = 3000;
    static RemoteTouch now;
    static uint32_t since;
    if (xQueueReceive(remote_touches, &now, 0)) since = lv_tick_get();
    else if (!now.down) return false;
    else if (lv_tick_elaps(since) > kLost) now.down = false;
    out->point = {now.x, now.y};
    out->state = now.down ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
    last_was_remote = true;
    return true;
}

void read_touch(lv_indev_t *, lv_indev_data_t *out) {
    if (read_remote_touch(out)) return;
    static constexpr uint8_t kAsk[11] = {0xb5, 0xab, 0xa5, 0x5a, 0, 0, 0, 8, 0, 0, 0};
    uint8_t b[8];
    out->state = LV_INDEV_STATE_RELEASED;
    if (!touch) return;
    if (i2c_master_transmit(touch, kAsk, sizeof(kAsk), 20) != ESP_OK ||
        i2c_master_receive(touch, b, sizeof(b), 20) != ESP_OK) return;
    const int x = (b[2] & 15) << 8 | b[3], y = (b[4] & 15) << 8 | b[5];
    // Without a finger the first byte is not 0, or the position is nonsense
    if (b[0] || !b[1] || x >= kPanelWidth || y >= kPanelHeight) return;
    const int points[4][2] = {{kPanelHeight - 1 - y, x}, {x, y}, {y, kPanelWidth - 1 - x},
                              {kPanelWidth - 1 - x, kPanelHeight - 1 - y}};
    out->point = {points[direction][0], points[direction][1]};
    out->state = LV_INDEV_STATE_PRESSED;
    last_was_remote = false;
}

// How long the logo stays
constexpr uint32_t kSplashTime = 2500;

lv_obj_t *splash_page;
bool turn_wanted;

// Everything but the logo. Made anew when the picture is turned or looks different
struct Pages {
    lv_obj_t *main_page = lv_obj_create(nullptr), *settings_page = lv_obj_create(nullptr);
    lv_obj_t *setup_page = lv_obj_create(nullptr), *disk_page = lv_obj_create(nullptr);
    lv_obj_t *search_page = lv_obj_create(nullptr), *gotek_page = lv_obj_create(nullptr);
    std::unique_ptr<MainScreen> main;
    std::unique_ptr<SettingsScreen> settings;
    std::unique_ptr<GotekScreen> gotek;
    std::unique_ptr<DiskScreen> disk;
    std::unique_ptr<SearchScreen> search;
    std::unique_ptr<SetupScreen> setup;

    Pages() {
        const auto show_main = [this] { lv_screen_load(main_page); };
        const auto show_settings = [this] { lv_screen_load(settings_page); };
        MainCalls m = calls.main;
        m.settings = show_settings;
        m.disk_page = [this] { lv_screen_load(disk_page); };
        m.search_page = [this] { lv_screen_load(search_page); };
        main = std::make_unique<MainScreen>(main_page, std::move(m));
        SettingsCalls s = calls.settings;
        s.back = show_main;
        s.gotek_page = [this] { lv_screen_load(gotek_page); };
        // Not now: the button that was tapped goes, too
        s.turn = [] { turn_wanted = true; };
        s.install_mode = [] { if (!last_was_remote) calls.settings.install_mode(); };
        settings = std::make_unique<SettingsScreen>(settings_page, version, std::move(s));
        gotek = std::make_unique<GotekScreen>(gotek_page, calls.settings.change_gotek, show_settings);
        DiskCalls d = calls.disk;
        d.back = show_main;
        disk = std::make_unique<DiskScreen>(disk_page, std::move(d));
        search = std::make_unique<SearchScreen>(search_page, [this](const std::string &words) {
            calls.search(words);
            lv_screen_load(main_page);
        }, show_main);
        setup = std::make_unique<SetupScreen>(setup_page, calls.on_leave_setup);
    }
    ~Pages() {
        for (auto *page : all()) lv_obj_delete(page);
    }
    std::array<lv_obj_t *, 6> all() const { return {main_page, settings_page, setup_page, disk_page, search_page, gotek_page}; }
    void update(const View &view) {
        main->update(view);
        settings->update(view);
        gotek->update(view);
        disk->update(view);
        setup->update(view.network);
    }
};
std::unique_ptr<Pages> pages;

void make_pages_anew(const View &view) {
    // Something must be shown while the pages go. The logo and the install mode just stay
    const auto old = pages->all();
    const size_t shown = std::find(old.begin(), old.end(), lv_screen_active()) - old.begin();
    lv_obj_t *between = lv_obj_create(nullptr);
    if (shown < old.size()) lv_screen_load(between);
    pages.reset();
    if (turn_wanted) direction = (direction + 1) & 3;
    gel = view.gel;
    const ScreenSize size = screen_size();
    lv_display_set_resolution(nullptr, size.width, size.height);
    pages = std::make_unique<Pages>();
    pages->update(view);
    if (shown < old.size()) lv_screen_load(pages->all()[shown]);
    lv_obj_delete(between);
    if (turn_wanted) calls.save_direction(direction);
    turn_wanted = false;
}

// Runs every 50 ms
void update_screens(lv_timer_t *) {
    const View view = calls.view();
    if (!pages) {
        gel = view.gel;
        pages = std::make_unique<Pages>();
    }
    if (turn_wanted || gel != view.gel) make_pages_anew(view);
    pages->update(view);

    lv_obj_t *const shown = lv_screen_active();
    const bool in_setup = view.network.mode == NetworkState::Mode::kSetup;
    if (shown == splash_page) {
        if (lv_tick_get() < kSplashTime) return;
        lv_screen_load(in_setup ? pages->setup_page : pages->main_page);
        lv_obj_delete(splash_page);
        splash_page = nullptr;
    } else if (in_setup && (shown == pages->main_page || shown == pages->settings_page)) {
        lv_screen_load(pages->setup_page);
    } else if (!in_setup && shown == pages->setup_page) {
        // On success, show the address
        lv_screen_load(view.network.mode == NetworkState::Mode::kConnected ? pages->settings_page : pages->main_page);
    }
}

void screen_task(void *) {
    splash_page = lv_screen_active();
    draw_splash(splash_page);
    lv_refr_now(nullptr);
    backlight_on();
    lv_timer_create(update_screens, 50, nullptr);
    for (;;) vTaskDelay(std::max<TickType_t>(1, pdMS_TO_TICKS(std::min<uint32_t>(lv_timer_handler(), 50))));
}

}  // namespace

bool start_screen(const std::string &version_name, ScreenCalls screen_calls) {
    gpio_hold_dis(kBacklight);       // see keep_screen_on()
    constexpr size_t kStrip = kPanelWidth * kStripRows * 2, kDraw = kPanelHeight * kDrawRows * 2;
    constexpr uint32_t kFast = MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA;
    picture = (uint16_t *)heap_caps_calloc(kPanelWidth * kPanelHeight, 2, MALLOC_CAP_SPIRAM);
    void *draw = heap_caps_malloc(kDraw, kFast);
    for (auto &s : strips) s = (uint16_t *)heap_caps_malloc(kStrip, kFast);
    if (!picture || !draw || !strips[0] || !strips[1]) return false;
    if (start_panel() != ESP_OK) return false;
    if (start_touch() != ESP_OK) touch = nullptr;
    remote_touches = xQueueCreate(64, sizeof(RemoteTouch));
    if (!remote_touches) return false;

    version = version_name;
    calls = std::move(screen_calls);
    lv_init();
    lv_tick_set_cb([] { return (uint32_t)(esp_timer_get_time() / 1000); });
    direction = calls.direction & 3;
    const ScreenSize size = screen_size();
    lv_display_t *display = lv_display_create(size.width, size.height);
    lv_display_set_color_format(display, LV_COLOR_FORMAT_RGB565);
    lv_display_set_buffers(display, draw, nullptr, kDraw, LV_DISPLAY_RENDER_MODE_PARTIAL);
    lv_display_set_flush_cb(display, flush);
    lv_indev_t *input = lv_indev_create();
    lv_indev_set_type(input, LV_INDEV_TYPE_POINTER);
    lv_indev_set_read_cb(input, read_touch);
    return xTaskCreatePinnedToCore(screen_task, "screen", 12288, nullptr, 2, nullptr, 0) == pdPASS;
}

ScreenSize screen_size() { return kTurns[direction].size; }

void read_screen(int row, uint16_t *out, int width) {
    // It may have been turned since the caller asked for the size
    const Turn &t = kTurns[direction];
    for (int x = 0; x < width; x++)
        out[x] = x < t.size.width && row < t.size.height ? __builtin_bswap16(picture[t.start + x * t.right + row * t.down]) : 0;
}

void touch_screen(int x, int y, bool down) {
    const ScreenSize size = screen_size();
    const RemoteTouch t = {(int16_t)std::clamp(x, 0, size.width - 1), (int16_t)std::clamp(y, 0, size.height - 1), down};
    xQueueSend(remote_touches, &t, pdMS_TO_TICKS(500));
}

void keep_screen_on() {
    ledc_stop(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0, 1);
    gpio_hold_en(kBacklight);
}

}  // namespace igotek
