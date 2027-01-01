// Pictures people put on the card themselves
#pragma once

#include "igotek/picture.h"

namespace igotek {

// Not progressive ones
std::optional<Picture> read_jpeg(const uint8_t *data, size_t size, int max_width, int max_height);

}  // namespace igotek
