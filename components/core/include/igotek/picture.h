// Makes small pictures for the screen out of large ones
#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

namespace igotek {

struct Picture {
    int width = 0, height = 0;
    std::vector<uint16_t> pixels;      // RGB565
};

// Takes the pixels of a large picture in any order
class Shrinker {
public:
    // The result keeps its shape and is never larger than this, or the original
    Shrinker(int width, int height, int max_width, int max_height);
    void add(int x, int y, uint8_t r, uint8_t g, uint8_t b) {
        Sum &s = sums_[row_[y] * picture_.width + column_[x]];
        s.r += r, s.g += g, s.b += b, s.count++;
    }
    Picture finish();

private:
    struct Sum { uint32_t r = 0, g = 0, b = 0, count = 0; };
    Picture picture_;
    std::vector<uint16_t> column_, row_;   // where a pixel goes
    std::vector<Sum> sums_;
};

// Transparent parts become grey, like the screen. Reads what box pictures are
// made of: 8 bits per channel, not interlaced.
std::optional<Picture> read_png(const uint8_t *data, size_t size, int max_width, int max_height);

}  // namespace igotek
