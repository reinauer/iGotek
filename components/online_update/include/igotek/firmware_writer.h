// Installs new firmware for iGotek, which arrives piece by piece
#pragma once

#include <string>

#include "esp_ota_ops.h"

namespace igotek {

// Every firmware carries the name of its board here, so that the wrong one is
// not installed. Goes into the section .rodata_custom_desc
struct BoardMark {
    char magic[16];
    char board[16];
};
inline constexpr char kBoardMagic[] = "iGotek board";

class FirmwareWriter {
public:
    explicit FirmwareWriter(std::string board) : board_(std::move(board)) {}
    ~FirmwareWriter();
    FirmwareWriter(const FirmwareWriter &) = delete;
    // The first piece must have at least 512 bytes. False: see problem()
    bool write(const uint8_t *data, size_t length);
    // It is used from the next start on
    bool finish();
    const char *problem() const { return problem_; }

private:
    const std::string board_;
    const esp_partition_t *to_ = nullptr;
    esp_ota_handle_t update_ = 0;
    const char *problem_ = "The update did not arrive completely";
};

}  // namespace igotek
