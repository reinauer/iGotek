#include "igotek/sd_card.h"

#include "driver/sdmmc_host.h"
#include "esp_log.h"
#include "esp_vfs_fat.h"
#include "ff.h"
#include "sdmmc_cmd.h"
// Needs the ones above
#include "diskio_sdmmc.h"

namespace igotek {
namespace {

constexpr char kFolder[] = "/sd";
constexpr int kMaxOpenFiles = 2;       // through the C library, which we do not use

sdmmc_card_t *card;
bool gone;
unsigned generation;                   // counts the cards
std::string drive;                     // how FatFs calls it, "0:"

// Whole sectors go straight to the card. As the size of a file never changes,
// nothing is lost if the power goes before the file is closed.
class ImageOnCard : public ImageStore {
public:
    ~ImageOnCard() override {
        if (open_) f_close(&file_);
    }
    bool open(const std::string &path) {
        FRESULT result = f_open(&file_, path.c_str(), FA_READ | FA_WRITE);
        if (result == FR_DENIED) {
            read_only_ = true;
            result = f_open(&file_, path.c_str(), FA_READ);
        }
        return open_ = result == FR_OK;
    }
    uint32_t size() const override { return f_size(&file_); }
    bool read_only() const override { return read_only_; }
    bool read(uint32_t at, uint8_t *data, size_t length) override {
        UINT done;
        return f_lseek(&file_, at) == FR_OK && f_read(&file_, data, length, &done) == FR_OK && done == length;
    }
    bool write(uint32_t at, const uint8_t *data, size_t length) override {
        UINT done;
        if (read_only_ || at + length > size()) return false;
        return f_lseek(&file_, at) == FR_OK && f_write(&file_, data, length, &done) == FR_OK && done == length;
    }

private:
    FIL file_ = {};
    bool open_ = false, read_only_ = false;
};

// Has another name until it is complete
class FileOnCard : public NewFile {
public:
    explicit FileOnCard(const std::string &path) : path_(path), temporary_(path + ".tmp") {
        for (size_t i = path.find('/') + 1; (i = path.find('/', i)) != std::string::npos; i++)
            f_mkdir(path.substr(0, i).c_str());
        open_ = f_open(&file_, temporary_.c_str(), FA_WRITE | FA_CREATE_ALWAYS) == FR_OK;
    }
    ~FileOnCard() override {
        if (!open_ || !same_card()) return;
        f_close(&file_);
        f_unlink(temporary_.c_str());
    }
    bool is_open() const { return open_; }
    bool write(const uint8_t *data, size_t length) override {
        UINT done;
        return same_card() && f_write(&file_, data, length, &done) == FR_OK && done == length;
    }
    bool finish() override {
        if (!same_card() || f_close(&file_) != FR_OK) return false;
        open_ = false;
        f_unlink(path_.c_str());
        return f_rename(temporary_.c_str(), path_.c_str()) == FR_OK;
    }

private:
    bool same_card() const { return card && !gone && generation_ == generation; }

    const std::string path_, temporary_;
    const unsigned generation_ = generation;
    FIL file_ = {};
    bool open_ = false;
};

class FolderOnCard : public FolderReader {
public:
    explicit FolderOnCard(const std::string &path) { open_ = f_opendir(&folder_, path.c_str()) == FR_OK; }
    ~FolderOnCard() override {
        if (open_ && same_card()) f_closedir(&folder_);
    }
    bool is_open() const { return open_; }
    bool next(CardEntry &e) override {
        do {
            failed_ = !same_card() || f_readdir(&folder_, &info_) != FR_OK;
            if (failed_ || !info_.fname[0]) return false;
        } while (info_.fattrib & (AM_HID | AM_SYS));
        // Larger ones are of no use to the Gotek
        e = {info_.fname, info_.fsize > UINT32_MAX ? 0 : (uint32_t)info_.fsize, (info_.fattrib & AM_DIR) != 0};
        return true;
    }
    bool failed() const override { return failed_; }

private:
    bool same_card() const { return card && !gone && generation_ == generation; }

    const unsigned generation_ = generation;
    FF_DIR folder_ = {};
    FILINFO info_ = {};
    bool open_ = false, failed_ = false;
};

}  // namespace

Card::State SdCard::check() {
    if (card && !gone) {
        if (sdmmc_get_status(card) == ESP_OK || sdmmc_get_status(card) == ESP_OK) return State::kReady;
        // Others may still have files open. They close them before the next call
        gone = true;
        return State::kMissing;
    }
    if (card) {
        esp_vfs_fat_sdcard_unmount(kFolder, card);
        card = nullptr;
        gone = false;
    }
    // We come here every second as long as there is no card
    for (const char *tag : {"sdmmc_common", "sdmmc_sd", "sdmmc_init", "sdmmc_req", "vfs_fat_sdmmc", "sdmmc_periph"})
        esp_log_level_set(tag, ESP_LOG_NONE);
    sdmmc_host_t host = SDMMC_HOST_DEFAULT();
    host.flags = SDMMC_HOST_FLAG_1BIT;
    sdmmc_slot_config_t slot = SDMMC_SLOT_CONFIG_DEFAULT();
    slot.width = 1;
    slot.clk = GPIO_NUM_12;
    slot.cmd = GPIO_NUM_11;
    slot.d0 = GPIO_NUM_13;
    slot.flags |= SDMMC_SLOT_FLAG_INTERNAL_PULLUP;
    esp_vfs_fat_sdmmc_mount_config_t config = {};
    config.max_files = kMaxOpenFiles;
    const esp_err_t error = esp_vfs_fat_sdmmc_mount(kFolder, &host, &slot, &config, &card);
    if (error != ESP_OK) {
        card = nullptr;
        return error == ESP_FAIL ? State::kUnreadable : State::kMissing;
    }
    generation++;
    drive = std::string(1, (char)('0' + ff_diskio_get_pdrv_card(card))) + ":";
    return State::kReady;
}

std::unique_ptr<FolderReader> SdCard::read_folder(const std::string &path) {
    if (!card || gone) return nullptr;
    auto folder = std::make_unique<FolderOnCard>(drive + path);
    return folder->is_open() ? std::move(folder) : nullptr;
}

std::shared_ptr<ImageStore> SdCard::open(const std::string &path) {
    if (!card || gone) return nullptr;
    auto image = std::make_shared<ImageOnCard>();
    return image->open(drive + path) ? image : nullptr;
}

bool SdCard::exists(const std::string &path) {
    FILINFO info;
    return card && !gone && f_stat((drive + path).c_str(), &info) == FR_OK;
}

std::unique_ptr<NewFile> SdCard::create(const std::string &path) {
    if (!card || gone) return nullptr;
    auto file = std::make_unique<FileOnCard>(drive + path);
    return file->is_open() ? std::move(file) : nullptr;
}

bool SdCard::remove(const std::string &path) {
    return card && !gone && f_unlink((drive + path).c_str()) == FR_OK;
}

}  // namespace igotek
