#include "igotek/firmware_writer.h"

#include <cstring>

#include "esp_app_desc.h"
#include "esp_app_format.h"

namespace igotek {

FirmwareWriter::~FirmwareWriter() {
    if (update_) esp_ota_abort(update_);
}

bool FirmwareWriter::write(const uint8_t *data, size_t length) {
    if (!to_) {
        constexpr size_t kMark = sizeof(esp_image_header_t) + sizeof(esp_image_segment_header_t) + sizeof(esp_app_desc_t);
        BoardMark mark = {};
        if (length >= kMark + sizeof(mark)) std::memcpy(&mark, data + kMark, sizeof(mark));
        mark.board[sizeof(mark.board) - 1] = 0;
        if (!length || data[0] != ESP_IMAGE_HEADER_MAGIC || std::memcmp(mark.magic, kBoardMagic, sizeof(kBoardMagic))) {
            problem_ = "This is not an iGotek update";
            return false;
        }
        if (board_ != mark.board) {
            problem_ = "This update is for another board";
            return false;
        }
        to_ = esp_ota_get_next_update_partition(nullptr);
        if (!to_ || esp_ota_begin(to_, OTA_WITH_SEQUENTIAL_WRITES, &update_) != ESP_OK) return false;
    }
    return update_ && esp_ota_write(update_, data, length) == ESP_OK;
}

bool FirmwareWriter::finish() {
    if (!update_) return false;
    const esp_ota_handle_t update = update_;
    update_ = 0;
    if (esp_ota_end(update) == ESP_OK && esp_ota_set_boot_partition(to_) == ESP_OK) return true;
    problem_ = "The update is damaged";
    return false;
}

}  // namespace igotek
