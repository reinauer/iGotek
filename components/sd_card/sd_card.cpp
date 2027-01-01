#include "igotek/sd_card.h"

#include "read_ahead.h"

#include "driver/sdmmc_host.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_vfs_fat.h"
#include "ff.h"
#include "sdmmc_cmd.h"
// Needs the ones above
#include "diskio_impl.h"
#include "diskio_sdmmc.h"

namespace igotek {
namespace {

constexpr char kFolder[] = "/sd";
constexpr int kMaxOpenFiles = 2;       // through the C library, which we do not use

sdmmc_card_t *card;

// Takes the place of ESP-IDF's functions. FatFs lets in one task at a time
uint8_t *buffer;
std::unique_ptr<ReadAhead> ahead;

DRESULT read_card(BYTE, BYTE *data, uint32_t sector, UINT count) {
    return ahead->read(data, sector, count) ? RES_OK : RES_ERROR;
}

DRESULT write_card(BYTE, const BYTE *data, uint32_t sector, UINT count) {
    ahead->forget(sector, count);
    return sdmmc_write_sectors(card, data, sector, count) == ESP_OK ? RES_OK : RES_ERROR;
}

DRESULT control_card(BYTE, BYTE command, void *) { return command == CTRL_SYNC ? RES_OK : RES_PARERR; }

void read_ahead(BYTE number) {
    buffer = (uint8_t *)heap_caps_malloc(ReadAhead::kSectors * ReadAhead::kSector, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
    ahead = std::make_unique<ReadAhead>(buffer, card->csd.capacity, [](uint8_t *data, uint32_t sector, uint32_t count) {
        return sdmmc_read_sectors(card, data, sector, count) == ESP_OK;
    });
    const auto ready = [](BYTE) -> DSTATUS { return 0; };
    const ff_diskio_impl_t functions = {.init = ready, .status = ready, .read = read_card, .write = write_card, .ioctl = control_card};
    ff_diskio_register(number, &functions);
}

}  // namespace

Card::State SdCard::check() {
    if (ready()) {
        if (sdmmc_get_status(card) == ESP_OK || sdmmc_get_status(card) == ESP_OK) return State::kReady;
        // Others may still have files open. They close them before the next call
        volume_->gone = true;
        return State::kMissing;
    }
    if (card) {
        esp_vfs_fat_sdcard_unmount(kFolder, card);
        card = nullptr;
        ahead.reset();
        heap_caps_free(buffer);
        buffer = nullptr;
    }
    // We come here every second as long as there is no card
    for (const char *tag : {"sdmmc_common", "sdmmc_sd", "sdmmc_init", "sdmmc_req", "vfs_fat_sdmmc", "sdmmc_periph"})
        esp_log_level_set(tag, ESP_LOG_NONE);
    sdmmc_host_t host = SDMMC_HOST_DEFAULT();
    // Not the others: one of them says how to close the slot, or there is no second card
    host.flags &= ~(SDMMC_HOST_FLAG_4BIT | SDMMC_HOST_FLAG_8BIT | SDMMC_HOST_FLAG_DDR);
    sdmmc_slot_config_t slot = SDMMC_SLOT_CONFIG_DEFAULT();
    slot.width = 1;
    slot.clk = GPIO_NUM_12;
    slot.cmd = GPIO_NUM_11;
    slot.d0 = GPIO_NUM_13;
    slot.flags |= SDMMC_SLOT_FLAG_INTERNAL_PULLUP;
    esp_vfs_fat_sdmmc_mount_config_t config = {};
    config.max_files = kMaxOpenFiles;
    const esp_err_t error = esp_vfs_fat_sdmmc_mount(kFolder, &host, &slot, &config, &card);
    static esp_err_t last_error;
    if (error != last_error && error != ESP_OK && error != ESP_ERR_TIMEOUT)
        ESP_LOGW("card", "The card cannot be read: %s", error == ESP_FAIL ? "neither FAT32 nor exFAT" : esp_err_to_name(error));
    last_error = error;
    if (error != ESP_OK) {
        card = nullptr;
        // Without a card nobody answers
        return error == ESP_ERR_TIMEOUT ? State::kMissing : State::kUnreadable;
    }
    const BYTE number = ff_diskio_get_pdrv_card(card);
    read_ahead(number);
    volume_ = std::make_shared<FatVolume>(FatVolume{std::string(1, (char)('0' + number)) + ":"});
    return State::kReady;
}

}  // namespace igotek
