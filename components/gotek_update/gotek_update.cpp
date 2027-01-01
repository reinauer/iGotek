#include "igotek/gotek_update.h"

#include <cstring>

#include "esp_ota_ops.h"
#include "esp_partition.h"

namespace igotek {
namespace {

constexpr size_t kBlock = 4096;        // the first one is the header
constexpr char kMagic[8] = "igotkup";

struct Header {
    char magic[8];
    uint32_t size;
    char version[16];
};

// A small board has no room of its own for it. There it goes where the next version of
// iGotek will be, which then overwrites it
const esp_partition_t *place() {
    static const esp_partition_t *const own = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_ANY, "storage");
    return own ? own : esp_ota_get_next_update_partition(nullptr);
}

// The old version of iGotek is in that place until the new one has proven itself
bool needed() {
    esp_ota_img_states_t state;
    return place() && place()->type == ESP_PARTITION_TYPE_APP &&
           esp_ota_get_state_partition(esp_ota_get_running_partition(), &state) == ESP_OK && state == ESP_OTA_IMG_PENDING_VERIFY;
}

class FlashFile : public ImageStore {
public:
    explicit FlashFile(uint32_t size) : size_(size) {}
    uint32_t size() const override { return size_; }
    bool read_only() const override { return true; }
    bool read(uint32_t offset, uint8_t *data, size_t length) override {
        return offset <= size_ && length <= size_ - offset &&
               esp_partition_read(place(), kBlock + offset, data, length) == ESP_OK;
    }
    bool write(uint32_t, const uint8_t *, size_t) override { return false; }

private:
    const uint32_t size_;
};

}  // namespace

bool GotekUpdateStore::begin(size_t size) {
    size_ = size, done_ = 0;
    if (!place() || needed() || !size || size > kMaxSize) return false;
    return esp_partition_erase_range(place(), 0, kBlock + (size + kBlock - 1) / kBlock * kBlock) == ESP_OK;
}

bool GotekUpdateStore::write(const uint8_t *data, size_t length) {
    if (length > size_ - done_ || esp_partition_write(place(), kBlock + done_, data, length) != ESP_OK) return false;
    done_ += length;
    return true;
}

bool GotekUpdateStore::finish(const std::string &version) {
    Header h = {};
    if (done_ != size_ || version.empty() || version.size() >= sizeof(h.version)) return false;
    std::memcpy(h.magic, kMagic, sizeof(kMagic));
    h.size = size_;
    std::memcpy(h.version, version.data(), version.size());
    return esp_partition_write(place(), 0, &h, sizeof(h)) == ESP_OK;
}

std::optional<GotekUpdate> GotekUpdateStore::load() const {
    Header h;
    if (!place() || esp_partition_read(place(), 0, &h, sizeof(h)) != ESP_OK) return std::nullopt;
    if (std::memcmp(h.magic, kMagic, sizeof(kMagic)) || h.size > kMaxSize || h.version[sizeof(h.version) - 1]) return std::nullopt;
    return GotekUpdate{h.version, std::make_shared<FlashFile>(h.size)};
}

void GotekUpdateStore::clear() {
    if (load()) esp_partition_erase_range(place(), 0, kBlock);
}

}  // namespace igotek
