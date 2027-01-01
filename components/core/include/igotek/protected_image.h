// A disk image whose original content can still be copied after the first write.
// Writes never wait for the copy: the Gotek would lose data.
#pragma once

#include <map>
#include <mutex>

#include "igotek/virtual_volume.h"

namespace igotek {

class ProtectedImage : public ImageStore {
public:
    // keep_original: false if there is nothing to protect
    ProtectedImage(std::shared_ptr<ImageStore> image, bool keep_original)
        : image_(std::move(image)), keep_(keep_original && !image_->read_only()) {}

    uint32_t size() const override { return image_->size(); }
    bool read_only() const override { return image_->read_only(); }
    bool ready() override { return image_->ready(); }
    bool read(uint32_t offset, uint8_t *data, size_t length) override;
    bool write(uint32_t offset, const uint8_t *data, size_t length) override;

    // Has been written to, and the original is not completely copied
    bool copy_needed() const;
    // Next piece of the original, 0 at the end, -1 if it cannot be read. The
    // length must be a multiple of 512.
    int copy_next(uint8_t *data, size_t length);
    // No more copying, because it is done or because it is not possible
    void stop_copying();

private:
    static constexpr uint32_t kSector = 512;
    const std::shared_ptr<ImageStore> image_;
    mutable std::mutex mutex_;         // protects everything below
    bool keep_, written_ = false;
    uint32_t copied_ = 0;
    std::map<uint32_t, std::vector<uint8_t>> overwritten_;  // original sectors
};

}  // namespace igotek
