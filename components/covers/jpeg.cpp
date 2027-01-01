#include "jpeg.h"

#include <algorithm>
#include <cstring>

// The decoder is in the chip
#include "rom/tjpgd.h"

namespace igotek {
namespace {

struct Job {
    const uint8_t *data;
    size_t left;
    Shrinker *out;
};

}  // namespace

std::optional<Picture> read_jpeg(const uint8_t *data, size_t size, int max_width, int max_height) {
    Job job = {data, size, nullptr};
    std::vector<uint8_t> work(4096);
    JDEC decoder;
    const auto input = [](JDEC *d, BYTE *to, UINT length) -> UINT {
        Job &j = *(Job *)d->device;
        const size_t n = std::min<size_t>(length, j.left);
        if (to) std::memcpy(to, j.data, n);
        j.data += n;
        j.left -= n;
        return n;
    };
    if (jd_prepare(&decoder, input, work.data(), work.size(), &job) != JDR_OK) return std::nullopt;
    if (!decoder.width || !decoder.height || decoder.width > 4096 || decoder.height > 4096) return std::nullopt;
    // Large ones are read at half the size or less, which is quicker
    BYTE scale = 0;
    while (scale < 3 && (int)(decoder.width >> (scale + 1)) >= max_width && (int)(decoder.height >> (scale + 1)) >= max_height) scale++;
    Shrinker out(std::max(1u, decoder.width >> scale), std::max(1u, decoder.height >> scale), max_width, max_height);
    job.out = &out;
    const auto output = [](JDEC *d, void *pixels, JRECT *r) -> UINT {
        const auto *p = (const uint8_t *)pixels;
        const int width = std::max(1u, d->width >> d->scale), height = std::max(1u, d->height >> d->scale);
        for (int y = r->top; y <= r->bottom; y++)
            for (int x = r->left; x <= r->right; x++, p += 3)
                if (x < width && y < height) ((Job *)d->device)->out->add(x, y, p[0], p[1], p[2]);
        return 1;
    };
    if (jd_decomp(&decoder, output, scale) != JDR_OK) return std::nullopt;
    return out.finish();
}

}  // namespace igotek
