#include "igotek/picture.h"

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <memory>

#include "miniz.h"

namespace igotek {
namespace {

constexpr uint32_t kMaxSide = 4096;
constexpr uint8_t kBackground = 0xaa;

uint32_t number(const uint8_t *p) { return (uint32_t)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3]; }

uint8_t blend(uint8_t c, uint8_t alpha) { return (c * alpha + kBackground * (255 - alpha)) / 255; }

int paeth(int a, int b, int c) {
    const int p = a + b - c, pa = std::abs(p - a), pb = std::abs(p - b), pc = std::abs(p - c);
    return pa <= pb && pa <= pc ? a : pb <= pc ? b : c;
}

struct Unpacker {
    tinfl_decompressor state;
    uint8_t window[TINFL_LZ_DICT_SIZE];
};

}  // namespace

Shrinker::Shrinker(int width, int height, int max_width, int max_height) : column_(width), row_(height) {
    int w = std::min(width, max_width), h = std::max(1, height * w / width);
    if (h > max_height) h = max_height, w = std::clamp(width * h / height, 1, max_width);
    picture_.width = w;
    picture_.height = h;
    for (int x = 0; x < width; x++) column_[x] = x * w / width;
    for (int y = 0; y < height; y++) row_[y] = y * h / height;
    sums_.resize(w * h);
}

Picture Shrinker::finish() {
    picture_.pixels.reserve(sums_.size());
    for (const Sum &s : sums_) {
        const uint32_t n = std::max<uint32_t>(s.count, 1);
        picture_.pixels.push_back((s.r / n >> 3) << 11 | (s.g / n >> 2) << 5 | s.b / n >> 3);
    }
    return std::move(picture_);
}

std::optional<Picture> read_png(const uint8_t *data, size_t size, int max_width, int max_height) {
    if (size < 33 || std::memcmp(data, "\x89PNG\r\n\x1a\n\0\0\0\rIHDR", 16)) return std::nullopt;
    const uint32_t width = number(data + 16), height = number(data + 20);
    const uint8_t kind = data[25];
    const size_t channels = kind == 0 || kind == 3 ? 1 : kind == 2 ? 3 : kind == 4 ? 2 : kind == 6 ? 4 : 0;
    if (!width || !height || width > kMaxSide || height > kMaxSide || data[24] != 8 || !channels || data[28]) return std::nullopt;

    uint8_t palette[256][4] = {};
    for (auto &color : palette) color[3] = 255;
    Shrinker out(width, height, max_width, max_height);
    const auto unpacker = std::make_unique<Unpacker>();
    tinfl_init(&unpacker->state);
    size_t window_at = 0;
    // Each line has its filter in front
    std::vector<uint8_t> line(1 + width * channels), above(line.size());
    size_t have = 0;
    uint32_t y = 0;

    const auto finish_line = [&] {
        uint8_t *p = &line[1];
        const uint8_t *up = &above[1];
        if (line[0] > 4) return false;
        for (size_t i = 0; line[0] && i < width * channels; i++) {
            const int a = i >= channels ? p[i - channels] : 0, b = up[i], c = i >= channels ? up[i - channels] : 0;
            p[i] += line[0] == 1 ? a : line[0] == 2 ? b : line[0] == 3 ? (a + b) / 2 : paeth(a, b, c);
        }
        for (uint32_t x = 0; x < width; x++, p += channels) {
            const uint8_t *color = kind == 3 ? palette[*p] : p;
            const uint8_t alpha = kind == 3 || kind == 6 ? color[3] : kind == 4 ? color[1] : 255;
            const bool grey = kind == 0 || kind == 4;
            out.add(x, y, blend(color[0], alpha), blend(color[grey ? 0 : 1], alpha), blend(color[grey ? 0 : 2], alpha));
        }
        line.swap(above);
        have = 0;
        y++;
        return true;
    };

    for (size_t at = 33; size - at >= 12;) {
        const uint32_t length = number(data + at);
        const uint8_t *const name = data + at + 4, *in = data + at + 8;
        if (length > size - at - 12) return std::nullopt;
        at += 12 + length;
        if (!std::memcmp(name, "PLTE", 4)) {
            for (uint32_t i = 0; i < std::min<uint32_t>(length / 3, 256); i++) std::memcpy(palette[i], in + i * 3, 3);
        } else if (!std::memcmp(name, "tRNS", 4) && kind == 3) {
            for (uint32_t i = 0; i < std::min<uint32_t>(length, 256); i++) palette[i][3] = in[i];
        } else if (!std::memcmp(name, "IDAT", 4)) {
            size_t left = length;
            for (tinfl_status status = TINFL_STATUS_HAS_MORE_OUTPUT; left || status == TINFL_STATUS_HAS_MORE_OUTPUT;) {
                size_t used = left, made = sizeof(unpacker->window) - window_at;
                status = tinfl_decompress(&unpacker->state, in, &used, unpacker->window, unpacker->window + window_at, &made,
                                          TINFL_FLAG_PARSE_ZLIB_HEADER | TINFL_FLAG_HAS_MORE_INPUT);
                if (status < TINFL_STATUS_DONE) return std::nullopt;
                in += used;
                left -= used;
                const uint8_t *fresh = unpacker->window + window_at;
                window_at = (window_at + made) % sizeof(unpacker->window);
                while (made && y < height) {
                    const size_t n = std::min(made, line.size() - have);
                    std::memcpy(&line[have], fresh, n);
                    have += n, fresh += n, made -= n;
                    if (have == line.size() && !finish_line()) return std::nullopt;
                }
                if (y == height) return out.finish();
                if (status == TINFL_STATUS_DONE) return std::nullopt;   // too short
            }
        }
    }
    return std::nullopt;
}

}  // namespace igotek
