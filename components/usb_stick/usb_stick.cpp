#include "igotek/usb_stick.h"

#include <cstring>

#include "esp_check.h"
#include "esp_log.h"
#include "esp_private/periph_ctrl.h"
#include "esp_private/usb_phy.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "soc/rtc_cntl_reg.h"
#include "tusb.h"

namespace {

// How long the stick is away when the disk changes
constexpr TickType_t kUnpluggedTime = pdMS_TO_TICKS(500);

static_assert(CFG_TUD_MSC_EP_BUFSIZE <= 127 * 64 && CFG_TUD_MSC_EP_BUFSIZE % 512 == 0);

// If nobody uses the stick though it is plugged in: when to plug it in again, and
// when to start all of USB again, in seconds
constexpr int kPlugAgain = 10, kStartAgain = 25, kStartAgainEvery = 60;

igotek::DiskService *service;
usb_phy_handle_t phy;
SemaphoreHandle_t stack;               // held while TinyUSB works
bool plugged;

const tusb_desc_device_t kDevice = {
    .bLength = sizeof(tusb_desc_device_t),
    .bDescriptorType = TUSB_DESC_DEVICE,
    .bcdUSB = 0x0200,
    .bDeviceClass = 0,
    .bDeviceSubClass = 0,
    .bDeviceProtocol = 0,
    .bMaxPacketSize0 = CFG_TUD_ENDPOINT0_SIZE,
    .idVendor = 0x303a,                    // Espressif, storage device
    .idProduct = 0x4002,
    .bcdDevice = 0x0100,
    .iManufacturer = 1,
    .iProduct = 2,
    .iSerialNumber = 0,
    .bNumConfigurations = 1,
};

constexpr uint8_t kConfiguration[] = {
    TUD_CONFIG_DESCRIPTOR(1, 1, 0, TUD_CONFIG_DESC_LEN + TUD_MSC_DESC_LEN, 0, 500),
    TUD_MSC_DESCRIPTOR(0, 0, 0x01, 0x81, 64),
};

void usb_task(void *) {
    for (;;) {
        xSemaphoreTake(stack, portMAX_DELAY);
        tud_task_ext(20, false);
        xSemaphoreGive(stack);
        taskYIELD();
    }
}

void start_stack() {
    usb_phy_config_t config = {};
    config.controller = USB_PHY_CTRL_OTG;
    config.target = USB_PHY_TARGET_INT;
    config.otg_mode = USB_OTG_MODE_DEVICE;
    config.otg_speed = USB_PHY_SPEED_FULL;
    ESP_ERROR_CHECK(usb_new_phy(&config, &phy));
    const tusb_rhport_init_t init = {.role = TUSB_ROLE_DEVICE, .speed = TUSB_SPEED_FULL};
    ESP_ERROR_CHECK(tusb_init(0, &init) ? ESP_OK : ESP_FAIL);
    if (!plugged) tud_disconnect();
}

bool no_disk(uint8_t lun) {
    tud_msc_set_sense(lun, SCSI_SENSE_NOT_READY, 0x3a, 0x00);  // medium not present
    return false;
}

}  // namespace

namespace igotek {

void UsbStick::start(DiskService &disks) {
    service = &disks;
    stack = xSemaphoreCreateMutex();
    start_stack();
    xTaskCreatePinnedToCore(usb_task, "usb", 6144, nullptr, 20, nullptr, 1);
}

void UsbStick::connect() {
    plugged = true;
    tud_connect();
}

void UsbStick::start_again() {
    xSemaphoreTake(stack, portMAX_DELAY);
    tud_disconnect();
    vTaskDelay(kUnpluggedTime);
    tusb_deinit(0);
    usb_del_phy(phy);
    start_stack();
    xSemaphoreGive(stack);
}

void UsbStick::every_second() {
    static int unused;
    if (!plugged || in_use()) {
        unused = 0;
        return;
    }
    unused++;
    const bool again = unused >= kStartAgain && (unused - kStartAgain) % kStartAgainEvery == 0;
    if (unused != kPlugAgain && !again) return;
    // More than once is not news: the Gotek may just have no power
    if (unused <= kStartAgain)
        ESP_LOGW("usb", "The Gotek does not answer%s. %s", tud_connected() ? ", though it has looked" : "",
                 again ? "Starting USB again" : "Plugging in again");
    if (again) return start_again();
    disconnect();
    connect();
}

// TinyUSB does not notice that we have unplugged
bool UsbStick::in_use() const { return plugged && tud_mounted(); }

void UsbStick::restart_for_install() {
    tud_disconnect();
    vTaskDelay(kUnpluggedTime);
    // Our USB controller lets go of the port, and the chip's own installer gets
    // it. A restart resets neither of these registers.
    periph_module_reset(PERIPH_USB_MODULE);
    periph_module_disable(PERIPH_USB_MODULE);
    REG_CLR_BIT(RTC_CNTL_USB_CONF_REG, RTC_CNTL_SW_HW_USB_PHY_SEL | RTC_CNTL_SW_USB_PHY_SEL | RTC_CNTL_USB_PAD_ENABLE);
    REG_WRITE(RTC_CNTL_OPTION1_REG, RTC_CNTL_FORCE_DOWNLOAD_BOOT);
    esp_restart();
}

void UsbStick::disconnect() {
    plugged = false;
    tud_disconnect();
    vTaskDelay(kUnpluggedTime);
}

void UsbStick::pause() { vTaskDelay(pdMS_TO_TICKS(10)); }

}  // namespace igotek

// ---- Called by TinyUSB ----

extern "C" {

const uint8_t *tud_descriptor_device_cb() { return (const uint8_t *)&kDevice; }

const uint8_t *tud_descriptor_configuration_cb(uint8_t) { return kConfiguration; }

const uint16_t *tud_descriptor_string_cb(uint8_t index, uint16_t) {
    static uint16_t out[16];
    const char *text = index == 1 ? "iGotek" : index == 2 ? "iGotek disk" : nullptr;
    size_t n = 1;
    if (index == 0) out[n++] = 0x0409;     // English
    else if (text) while (*text) out[n++] = *text++;
    else return nullptr;
    out[0] = TUSB_DESC_STRING << 8 | n * 2;
    return out;
}

void tud_msc_inquiry_cb(uint8_t, uint8_t vendor[8], uint8_t product[16], uint8_t revision[4]) {
    std::memcpy(vendor, "iGotek  ", 8);
    std::memcpy(product, "Disk            ", 16);
    std::memcpy(revision, "1.0 ", 4);
}

bool tud_msc_test_unit_ready_cb(uint8_t lun) {
    return service->sector_count() ? true : no_disk(lun);
}

void tud_msc_capacity_cb(uint8_t, uint32_t *count, uint16_t *size) {
    *count = service->sector_count();
    *size = igotek::VirtualVolume::kSectorSize;
}

int32_t tud_msc_read10_cb(uint8_t, uint32_t sector, uint32_t offset, void *data, uint32_t length) {
    constexpr uint32_t kSize = igotek::VirtualVolume::kSectorSize;
    if (offset % kSize || length % kSize) return -1;
    if (!service->ready(sector + offset / kSize, length / kSize)) {
        vTaskDelay(1);
        return TUD_MSC_RET_BUSY;
    }
    return service->read(sector + offset / kSize, (uint8_t *)data, length / kSize) ? length : -1;
}

int32_t tud_msc_write10_cb(uint8_t, uint32_t sector, uint32_t offset, uint8_t *data, uint32_t length) {
    constexpr uint32_t kSize = igotek::VirtualVolume::kSectorSize;
    if (offset % kSize || length % kSize) return -1;
    return service->write(sector + offset / kSize, data, length / kSize) ? length : -1;
}

int32_t tud_msc_scsi_cb(uint8_t lun, const uint8_t *, void *, uint16_t) {
    tud_msc_set_sense(lun, SCSI_SENSE_ILLEGAL_REQUEST, 0x20, 0x00);  // unknown command
    return -1;
}

}  // extern "C"
