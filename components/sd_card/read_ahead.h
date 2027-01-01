// FatFs reads folders and its tables one sector at a time. Asking the card takes longer
// than the sector itself, so this reads some more of them if they follow each other.
#pragma once

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <functional>

namespace igotek {

class ReadAhead {
public:
    static constexpr uint32_t kSector = 512, kSectors = 32, kFirst = 4;
    using Read = std::function<bool(uint8_t *data, uint32_t sector, uint32_t count)>;

    // The buffer is for kSectors, or null. The card has this many
    ReadAhead(uint8_t *buffer, uint32_t sectors, Read read) : buffer_(buffer), sectors_(sectors), read_(std::move(read)) {}

    bool read(uint8_t *data, uint32_t sector, uint32_t count) {
        if (count != 1 || !buffer_) return read_(data, sector, count);
        if (sector - start_ >= count_) {
            const bool follows = sector == next_;
            next_ = sector + 1;
            ahead_ = follows ? std::min(ahead_ * 2, kSectors) : kFirst / 2;
            if (!follows) return read_(data, sector, 1);
            count_ = 0;
            // The parts of a folder begin and end at such multiples
            const uint32_t n = std::min({ahead_, kSectors - sector % kSectors, sectors_ - sector});
            if (sector >= sectors_ || !read_(buffer_, sector, n)) return read_(data, sector, 1);
            start_ = sector;
            count_ = n;
        }
        next_ = start_ + count_;
        std::memcpy(data, buffer_ + (sector - start_) * kSector, kSector);
        return true;
    }
    // Before these are written
    void forget(uint32_t sector, uint32_t count) {
        if (sector < start_ + count_ && start_ < sector + count) count_ = 0;
    }

private:
    uint8_t *const buffer_;
    const uint32_t sectors_;
    const Read read_;
    uint32_t start_ = 0, count_ = 0;   // in the buffer
    uint32_t next_ = UINT32_MAX;       // if this one comes, more are likely to follow
    uint32_t ahead_ = 0;
};

}  // namespace igotek
