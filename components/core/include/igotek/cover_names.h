// Which picture of a box belongs to a disk, going by their names
#pragma once

#include <string>
#include <string_view>

namespace igotek {

// boxes: names without extension, one per line, as in the collection of
// libretro: "Settlers, The (Europe)". Empty if there is none. Rather none than
// the picture of another game.
std::string find_cover(std::string_view boxes, const std::string &disk);

}  // namespace igotek
