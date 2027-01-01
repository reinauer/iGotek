#include "igotek/fat_files.h"

#include "ff.h"

// See components/fatfs/adjust.py
extern "C" DWORD ff_look_here;

namespace igotek {
namespace {

// Only makes it faster: FatFs looks everywhere if the file is not there
class LookHere {
public:
    explicit LookHere(uint32_t place) { ff_look_here = place; }
    ~LookHere() { ff_look_here = 0; }
};

// Whole sectors go straight to the card. As the size of a file never changes,
// nothing is lost if the power goes before the file is closed.
class ImageOnCard : public ImageStore {
public:
    ~ImageOnCard() override {
        if (open_) f_close(&file_);
    }
    bool open(const std::string &path, uint32_t place) {
        const LookHere look(place);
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
    FileOnCard(std::shared_ptr<FatVolume> volume, const std::string &path)
        : volume_(std::move(volume)), path_(volume_->drive + path), temporary_(path_ + ".tmp") {
        for (size_t i = path_.find('/') + 1; (i = path_.find('/', i)) != std::string::npos; i++)
            f_mkdir(path_.substr(0, i).c_str());
        open_ = f_open(&file_, temporary_.c_str(), FA_WRITE | FA_CREATE_ALWAYS) == FR_OK;
    }
    ~FileOnCard() override {
        if (!open_ || volume_->gone) return;
        f_close(&file_);
        f_unlink(temporary_.c_str());
    }
    bool is_open() const { return open_; }
    bool write(const uint8_t *data, size_t length) override {
        UINT done;
        return !volume_->gone && f_write(&file_, data, length, &done) == FR_OK && done == length;
    }
    bool finish() override {
        if (volume_->gone || f_close(&file_) != FR_OK) return false;
        open_ = false;
        f_unlink(path_.c_str());
        return f_rename(temporary_.c_str(), path_.c_str()) == FR_OK;
    }

private:
    const std::shared_ptr<FatVolume> volume_;
    const std::string path_, temporary_;
    FIL file_ = {};
    bool open_ = false;
};

class FolderOnCard : public FolderReader {
public:
    FolderOnCard(std::shared_ptr<FatVolume> volume, const std::string &path) : volume_(std::move(volume)) {
        open_ = f_opendir(&folder_, (volume_->drive + path).c_str()) == FR_OK;
    }
    ~FolderOnCard() override {
        if (open_ && !volume_->gone) f_closedir(&folder_);
    }
    bool is_open() const { return open_; }
    bool next(CardEntry &e) override {
        uint32_t place;
        do {
            place = folder_.dptr;
            failed_ = volume_->gone || f_readdir(&folder_, &info_) != FR_OK;
            if (failed_ || !info_.fname[0]) return false;
        } while (info_.fattrib & (AM_HID | AM_SYS));
        // Larger ones are of no use to the Gotek
        e = {info_.fname, info_.fsize > UINT32_MAX ? 0 : (uint32_t)info_.fsize, (info_.fattrib & AM_DIR) != 0, {}, place};
        return true;
    }
    bool failed() const override { return failed_; }

private:
    const std::shared_ptr<FatVolume> volume_;
    FF_DIR folder_ = {};
    FILINFO info_ = {};
    bool open_ = false, failed_ = false;
};

}  // namespace

std::unique_ptr<FolderReader> FatFiles::read_folder(const std::string &path) {
    if (!ready()) return nullptr;
    auto folder = std::make_unique<FolderOnCard>(volume_, path);
    return folder->is_open() ? std::move(folder) : nullptr;
}

std::shared_ptr<ImageStore> FatFiles::open(const std::string &path, uint32_t place) {
    if (!ready()) return nullptr;
    auto image = std::make_shared<ImageOnCard>();
    return image->open(volume_->drive + path, place) ? image : nullptr;
}

bool FatFiles::exists(const std::string &path) {
    FILINFO info;
    return ready() && f_stat((volume_->drive + path).c_str(), &info) == FR_OK;
}

std::unique_ptr<NewFile> FatFiles::create(const std::string &path) {
    if (!ready()) return nullptr;
    auto file = std::make_unique<FileOnCard>(volume_, path);
    return file->is_open() ? std::move(file) : nullptr;
}

bool FatFiles::remove(const std::string &path) { return ready() && f_unlink((volume_->drive + path).c_str()) == FR_OK; }

}  // namespace igotek
