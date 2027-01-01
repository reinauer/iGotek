#pragma once

#include <cstddef>
#include <cstdint>
#include <string_view>

namespace igotek {

constexpr size_t kAmigaDiskSize = 880 * 1024;

// Formats an empty 880 KB Amiga disk (OFS, so that any Kickstart reads it).
// The name is cut to what AmigaDOS allows: 30 characters, no '/' or ':'.
void format_amiga_disk(uint8_t *disk, std::string_view name);

}  // namespace igotek
