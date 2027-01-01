// Disks in ZIP files, as the collections on the internet have them
#pragma once

#include <atomic>
#include <mutex>
#include <optional>

#include "igotek/virtual_volume.h"

namespace igotek {

// A file the Gotek can use, by its name
bool is_disk_name(std::string_view name);
bool is_zip_name(std::string_view name);

struct ZippedDisk {
    std::string name;                  // without folders
    uint32_t size = 0, packed = 0, crc = 0;
    uint32_t header = 0;               // where it is in the ZIP file
    bool stored = false;               // not compressed
};
// The first disk in it that can be unpacked
std::optional<ZippedDisk> find_zipped_disk(ImageStore &zip);

class Unzipper {
public:
    Unzipper(std::shared_ptr<ImageStore> zip, const ZippedDisk &disk);
    ~Unzipper();
    // The next piece. It is valid until the next call, and empty at the end or after
    // an error
    struct Piece { const uint8_t *data = nullptr; size_t size = 0; };
    Piece next();
    // All of it has come, and it is what was packed
    bool complete() const { return made_ == disk_.size && crc_ == disk_.crc; }

private:
    struct State;
    bool refill();
    const std::shared_ptr<ImageStore> zip_;
    const ZippedDisk disk_;
    std::unique_ptr<State> state_;
    uint32_t at_ = 0, left_ = 0;       // packed data that has not been read
    uint32_t made_ = 0, crc_ = 0;
};

// A disk out of a ZIP file, which may still have to be unpacked
class UnpackedImage : public ImageStore {
public:
    explicit UnpackedImage(uint32_t size) : size_(size) {}
    uint32_t size() const override { return size_; }
    bool ready() override;
    bool read(uint32_t offset, uint8_t *data, size_t length) override;
    bool write(uint32_t offset, const uint8_t *data, size_t length) override;

    // Null: it cannot be unpacked, or the file has to be closed
    void set_file(std::shared_ptr<ImageStore> file);
    bool has_file() const;
    bool waiting() const;              // for the file
    bool wanted() const { return wanted_; }    // the Gotek is waiting, too
    bool written() const { return written_; }

private:
    const uint32_t size_;
    mutable std::mutex mutex_;         // protects the next two
    std::shared_ptr<ImageStore> file_;
    bool waiting_ = true;
    std::atomic<bool> wanted_ = false, written_ = false;
};

uint32_t add_crc(uint32_t crc, const uint8_t *data, size_t size);

}  // namespace igotek
