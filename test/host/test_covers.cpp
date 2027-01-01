#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <random>
#include <string>

#include "igotek/cover_names.h"
#include "igotek/picture.h"
#include "miniz.h"

using namespace igotek;

#define CHECK(x) do { if (!(x)) { std::printf("%s:%d: %s\n", __FILE__, __LINE__, #x); std::exit(1); } } while (0)

using Bytes = std::vector<uint8_t>;

static void test_names() {
    std::ifstream f(COVER_NAMES);
    const std::string boxes{std::istreambuf_iterator<char>(f), {}};
    CHECK(boxes.size() > 50000);
    const auto check = [&](const char *disk, const char *box) {
        const std::string found = find_cover(boxes, disk);
        if (found == box) return;
        std::printf("%s: got \"%s\"\n", disk, found.c_str());
        std::exit(1);
    };
    check("Lemmings (1991)(Psygnosis)(Disk 1 of 2)[cr].adf", "Lemmings");
    check("Lemmings_Disk1of2.adf", "Lemmings");
    check("SETTLERS.ADF", "Settlers, The");
    check("The Settlers (Disk 3 of 3).adf", "Settlers, The");
    check("Shadow of the Beast 2.adf", "Shadow of the Beast II");
    check("ShadowOfTheBeastII_Disk2.adf", "Shadow of the Beast II");
    check("Turrican II - The Final Fight AGA v1.00 (2022)(Disk 3 of 3).adf", "Turrican II - The Final Fight");
    check("Lemmings 2 (Disk 1 of 3).adf", "Lemmings 2 - The Tribes");
    check("Asterix im Morgenland.adf", "Astérix im Morgenland");
    check("Pool of Radiance (1990)(SSI)(Disk 1 of 3).adf", "Advanced Dungeons _ Dragons - Pool of Radiance - "
          "A Forgotten Realms Fantasy Role-Playing Epic, Vol.I (Europe) (v1.0)");
    check("Skull & Crossbones (Europe).adf", "Skull _ Crossbones (Europe)");
    check("Banshee - Trainer (1994)(Anthrox)(AGA).adf", "Banshee");
    // Tools, and names that say too little
    for (const char *none : {"iGotek-Test.adf", "xsysinfo-0.12.0-58-g92b6574.adf", "Workbench 3.1.adf", "Install3.2.adf", "Extras3.2.adf",
                             "AmigaTestKit-1.21.adf", "X-Copy Pro.adf", "Disk 1.adf", "blank.adf", "a.adf", "().adf", ".adf", ""})
        check(none, "");
    CHECK(find_cover("Xy - One\nXy - Two", "Xy.adf").empty() && find_cover("Xy - One II\nXy - One\nZ", "Xy.adf") == "Xy - One");
    CHECK(find_cover("", "Lemmings.adf").empty() && find_cover("Lemmings", "Lemmings.adf") == "Lemmings");
}

static void add_chunk(Bytes &png, const char *name, const Bytes &data) {
    const auto number = [&](uint32_t n) { for (int i = 24; i >= 0; i -= 8) png.push_back(n >> i); };
    number(data.size());
    png.insert(png.end(), name, name + 4);
    png.insert(png.end(), data.begin(), data.end());
    number(0);                         // nobody looks at the checksum
}

// 64 by 32, every line with another filter: left half red, right half blue
static Bytes make_png(int kind, size_t piece = 50) {
    const int channels = kind == 2 ? 3 : kind == 4 ? 2 : kind == 6 ? 4 : 1;
    std::vector<Bytes> lines;
    for (int y = 0; y < 32; y++) {
        Bytes line;
        for (int x = 0; x < 64; x++) {
            const bool left = x < 32;
            if (kind == 0) line.push_back(left ? 255 : 0);
            if (kind == 2) line.insert(line.end(), {(uint8_t)(left ? 255 : 0), 0, (uint8_t)(left ? 0 : 255)});
            if (kind == 3) line.push_back(left ? 1 : 2);
            if (kind == 4) line.insert(line.end(), {255, (uint8_t)(left ? 255 : 0)});
            if (kind == 6) line.insert(line.end(), {(uint8_t)(left ? 255 : 0), 0, (uint8_t)(left ? 0 : 255), 255});
        }
        lines.push_back(line);
    }
    Bytes raw;
    for (int y = 0; y < 32; y++) {
        raw.push_back(y % 5);
        for (int i = 0; i < 64 * channels; i++) {
            const int a = i >= channels ? lines[y][i - channels] : 0, b = y ? lines[y - 1][i] : 0;
            const int c = y && i >= channels ? lines[y - 1][i - channels] : 0;
            const int p = a + b - c, pa = std::abs(p - a), pb = std::abs(p - b), pc = std::abs(p - c);
            const int guess[] = {0, a, b, (a + b) / 2, pa <= pb && pa <= pc ? a : pb <= pc ? b : c};
            raw.push_back(lines[y][i] - guess[y % 5]);
        }
    }
    mz_ulong size = mz_compressBound(raw.size());
    Bytes packed(size);
    CHECK(mz_compress(packed.data(), &size, raw.data(), raw.size()) == MZ_OK);
    Bytes png = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1a, '\n'};
    add_chunk(png, "IHDR", {0, 0, 0, 64, 0, 0, 0, 32, 8, (uint8_t)kind, 0, 0, 0});
    add_chunk(png, "tEXt", {'x'});
    if (kind == 3) add_chunk(png, "PLTE", {0, 0, 0, 255, 0, 0, 0, 0, 255});
    for (size_t i = 0; i < size; i += piece) add_chunk(png, "IDAT", Bytes(&packed[i], packed.data() + std::min<size_t>(size, i + piece)));
    add_chunk(png, "IEND", {});
    return png;
}

static void test_pictures() {
    const auto check = [](int kind, uint16_t left, uint16_t right) {
        const Bytes png = make_png(kind);
        const auto p = read_png(png.data(), png.size(), 16, 16);
        CHECK(p && p->width == 16 && p->height == 8 && p->pixels.size() == 128);
        for (int i = 0; i < 128; i++) CHECK(p->pixels[i] == (i % 16 < 8 ? left : right));
    };
    check(0, 0xffff, 0);
    check(2, 0xf800, 0x001f);
    check(3, 0xf800, 0x001f);
    check(4, 0xffff, 0xad55);          // the right half is transparent
    check(6, 0xf800, 0x001f);
    const Bytes png = make_png(2);
    const auto size = [&](int w, int h) {
        const auto p = read_png(png.data(), png.size(), w, h);
        return std::make_pair(p->width, p->height);
    };
    CHECK(size(142, 98) == std::make_pair(64, 32) && size(64, 8) == std::make_pair(16, 8) && size(10, 98) == std::make_pair(10, 5));
    CHECK(size(1, 1) == std::make_pair(1, 1));
    // Damaged files must not do any harm
    std::mt19937 random(1);
    for (size_t n = 0; n < png.size() - 12; n++) read_png(Bytes(png.begin(), png.begin() + n).data(), n, 16, 16);
    for (int kind : {2, 3})
        for (const Bytes good = make_png(kind, 500); [[maybe_unused]] const int i : std::vector<int>(20000)) {
            Bytes bad = good;
            for (int k = 0; k < 3; k++) bad[random() % bad.size()] = random();
            bad[16] = bad[17] = bad[20] = bad[21] = 0;   // or it only gets slow
            read_png(bad.data(), bad.size(), 16, 16);
        }
}

int main(int argc, char **argv) {
    if (argc == 3) {                   // <picture.png> <result.ppm>, to look at
        std::ifstream f(argv[1], std::ios::binary);
        const Bytes png{std::istreambuf_iterator<char>(f), {}};
        const auto p = read_png(png.data(), png.size(), 142, 98);
        if (!p) return 1;
        std::ofstream out(argv[2], std::ios::binary);
        out << "P6 " << p->width << " " << p->height << " 255\n";
        for (const unsigned c : p->pixels)
            for (const unsigned v : {(c >> 11) * 255 / 31, (c >> 5 & 63) * 255 / 63, (c & 31) * 255 / 31}) out.put((char)v);
        return 0;
    }
    test_names();
    test_pictures();
    std::puts("OK");
}
