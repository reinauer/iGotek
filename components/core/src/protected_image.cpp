#include "igotek/protected_image.h"

#include <algorithm>
#include <cstring>

namespace igotek {

bool ProtectedImage::read(uint32_t offset, uint8_t *data, size_t length) {
    std::lock_guard lock(mutex_);
    return image_->read(offset, data, length);
}

bool ProtectedImage::write(uint32_t offset, const uint8_t *data, size_t length) {
    std::lock_guard lock(mutex_);
    if (keep_ && length) {
        for (uint32_t at = offset / kSector * kSector; at < offset + length; at += kSector) {
            if (at < copied_ || at >= size() || overwritten_.count(at)) continue;
            std::vector<uint8_t> old(std::min(kSector, size() - at));
            if (!image_->read(at, old.data(), old.size())) return false;
            overwritten_.emplace(at, std::move(old));
        }
        written_ = true;
    }
    return image_->write(offset, data, length);
}

bool ProtectedImage::copy_needed() const {
    std::lock_guard lock(mutex_);
    return keep_ && written_;
}

int ProtectedImage::copy_next(uint8_t *data, size_t length) {
    std::lock_guard lock(mutex_);
    const uint32_t from = copied_, n = std::min<uint32_t>(length, size() - from);
    if (!n) return 0;
    if (!image_->read(from, data, n)) return -1;
    const auto end = overwritten_.lower_bound(from + n);
    for (auto i = overwritten_.begin(); i != end; i = overwritten_.erase(i))
        std::memcpy(data + i->first - from, i->second.data(), i->second.size());
    copied_ += n;
    return (int)n;
}

void ProtectedImage::stop_copying() {
    std::lock_guard lock(mutex_);
    keep_ = false;
    overwritten_.clear();
}

}  // namespace igotek
