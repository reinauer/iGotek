// Keeps an update for the Gotek in flash until it is installed. The Gotek may
// cut our power when it restarts for the update.
#pragma once

#include "igotek/disk_service.h"

namespace igotek {

class GotekUpdateStore {
public:
    static constexpr size_t kMaxSize = 512 * 1024;
    // To store a new one. The old one is gone after begin()
    bool begin(size_t size);
    bool write(const uint8_t *data, size_t length);
    bool finish(const std::string &version);
    // The update that is waiting, if any
    std::optional<GotekUpdate> load() const;
    void clear();

private:
    size_t size_ = 0, done_ = 0;
};

}  // namespace igotek
