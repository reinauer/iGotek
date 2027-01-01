#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>

#include "igotek/virtual_volume.h"

extern "C" {
#include "ff.h"
#include "diskio.h"
}

using igotek::ImageStore;
using igotek::VirtualVolume;

static std::unique_ptr<VirtualVolume> volume;

extern "C" {
DSTATUS disk_initialize(BYTE) { return 0; }
DSTATUS disk_status(BYTE) { return 0; }
DRESULT disk_read(BYTE, BYTE *b, LBA_t s, UINT n) { return volume->read(s, b, n) ? RES_OK : RES_ERROR; }
DRESULT disk_write(BYTE, const BYTE *b, LBA_t s, UINT n) { return volume->write(s, b, n) ? RES_OK : RES_ERROR; }
DRESULT disk_ioctl(BYTE, BYTE, void *) { return RES_OK; }
DWORD get_fattime(void) { return 0; }
void F_die(FRESULT fr) { std::printf("FlashFloppy would stop with error %d\n", fr); std::exit(1); }
}

#define CHECK(x) do { if (!(x)) { std::printf("%s:%d: %s\n", __FILE__, __LINE__, #x); std::exit(1); } } while (0)

struct MemoryStore : ImageStore {
    std::vector<uint8_t> data;
    explicit MemoryStore(size_t n, unsigned seed) : data(n) {
        for (size_t i = 0; i < n; i++) data[i] = (uint8_t)((i * 31 + (i >> 9) * 7) ^ seed);
    }
    uint32_t size() const override { return data.size(); }
    bool read(uint32_t at, uint8_t *p, size_t n) override {
        CHECK(at + n <= data.size()); std::memcpy(p, &data[at], n); return true;
    }
    bool write(uint32_t at, const uint8_t *p, size_t n) override {
        CHECK(at + n <= data.size()); std::memcpy(&data[at], p, n); return true;
    }
};

static FATFS fatfs;
static constexpr uint32_t kAdf = 901120;

static void mount(std::vector<VirtualVolume::ImageFile> images,
                  std::vector<VirtualVolume::SmallFile> small) {
    volume = VirtualVolume::create(images, small, 0x12345678);
    CHECK(volume);
    CHECK(f_mount(&fatfs, "", 1) == FR_OK);
}

static std::vector<std::string> list() {
    DIR d; FILINFO f; std::vector<std::string> names;
    CHECK(f_opendir(&d, "") == FR_OK);
    while (f_readdir(&d, &f) == FR_OK && f.fname[0]) names.push_back(f.fname);
    return names;
}

static std::string slurp(const char *name) {
    FIL f; UINT n; std::string s;
    CHECK(f_open(&f, name, FA_READ) == FR_OK);
    s.resize(f_size(&f));
    CHECK(f_read(&f, s.data(), s.size(), &n) == FR_OK && n == s.size());
    f_close(&f);
    return s;
}

static void test_names_and_content() {
    const std::vector<std::string> names = {
        "GAME.ADF", "Turrican II - The Final Fight (1991)(Rainbow Arts)[cr].adf",
        "Turrican II - The Final Fight (1991)(Rainbow Arts)(Disk 2).adf", "Exactly13char",
        "readme.adf", "a.b.c.adf", "Monkey 1 (01).adf", std::string(251, 'x') + ".adf"};
    std::vector<VirtualVolume::ImageFile> images;
    std::vector<std::shared_ptr<MemoryStore>> stores;
    for (size_t i = 0; i < names.size(); i++) {
        stores.push_back(std::make_shared<MemoryStore>(kAdf + i * 777, i));  // odd sizes too
        images.push_back({names[i], stores[i], false});
    }
    mount(images, {{"FF.CFG", "interface = shugart\n"}, {"IMAGE_A.CFG", "GAME.ADF"}});
    auto expected = names;
    expected.insert(expected.begin(), {"FF.CFG", "IMAGE_A.CFG"});
    CHECK(list() == expected);
    for (size_t i = 0; i < names.size(); i++) {
        const std::string s = slurp(names[i].c_str());
        CHECK(s.size() == stores[i]->data.size() && !std::memcmp(s.data(), stores[i]->data.data(), s.size()));
    }
    CHECK(slurp("FF.CFG") == "interface = shugart\n");
}

static void test_accents_show_as_themselves() {
    mount({{"Die Höhle (Süd).adf", std::make_shared<MemoryStore>(kAdf, 1), false}}, {});
    CHECK(list()[0] == "Die H\x94hle (S\x81" "d).adf");                   // code page 437
}

static void test_disk_write_reaches_only_its_image() {
    auto a = std::make_shared<MemoryStore>(kAdf, 1), b = std::make_shared<MemoryStore>(kAdf, 2);
    const auto b_before = b->data;
    auto want = a->data;
    mount({{"Save disk.adf", a, false}, {"Other.adf", b, false}}, {});
    FIL f; UINT n; uint8_t track[5632];
    std::memset(track, 0x5a, sizeof track);
    CHECK(f_open(&f, "Save disk.adf", FA_READ | FA_WRITE) == FR_OK);
    for (uint32_t at : {0u, 5632u * 80, kAdf - 5632u}) {
        CHECK(f_lseek(&f, at) == FR_OK && f_write(&f, track, sizeof track, &n) == FR_OK && n == sizeof track);
        std::memcpy(&want[at], track, sizeof track);
    }
    CHECK(f_close(&f) == FR_OK);
    CHECK(a->data == want && b->data == b_before);
}

static void test_read_only_image() {
    auto a = std::make_shared<MemoryStore>(kAdf, 1);
    const auto before = a->data;
    mount({{"Protected.adf", a, true}}, {});
    FIL f;
    CHECK(f_open(&f, "Protected.adf", FA_READ | FA_WRITE) == FR_DENIED);
    CHECK(a->data == before);
}

// This is how FlashFloppy tells which disk it switched to
static void test_flashfloppy_rewrites_image_a() {
    mount({{"Disk 1.adf", std::make_shared<MemoryStore>(kAdf, 1), false},
           {"Disk 2.adf", std::make_shared<MemoryStore>(kAdf, 2), false}},
          {{"IMAGE_A.CFG", "Disk 1.adf"}});
    CHECK(volume->small_file("IMAGE_A.CFG") == "Disk 1.adf");
    for (const char *name : {"Disk 2.adf", "Disk 1.adf", "Disk 2.adf"}) {
        FIL f; UINT n;
        CHECK(f_open(&f, "IMAGE_A.CFG", FA_READ | FA_WRITE | FA_OPEN_ALWAYS) == FR_OK);
        CHECK(f_truncate(&f) == FR_OK);
        CHECK(f_write(&f, name, std::strlen(name), &n) == FR_OK);
        CHECK(f_close(&f) == FR_OK);
        CHECK(volume->small_file("IMAGE_A.CFG") == name);
    }
}

static void test_new_files_are_bounded() {
    mount({{"Disk.adf", std::make_shared<MemoryStore>(kAdf, 1), false}}, {});
    FIL f; UINT n; std::vector<uint8_t> big(4096, 1);
    CHECK(f_open(&f, "FLASH.DMP", FA_WRITE | FA_CREATE_ALWAYS) == FR_OK);
    CHECK(f_write(&f, big.data(), 2048, &n) == FR_OK && f_close(&f) == FR_OK);
    CHECK(volume->small_file("FLASH.DMP") == std::string(2048, 1));
    CHECK(!volume->small_file("ABSENT.TXT"));
    CHECK(volume->overwrite_small_file("FLASH.DMP", "abc"));
    CHECK(volume->small_file("FLASH.DMP") == "abc" + std::string(2045, 1));
    CHECK(!volume->overwrite_small_file("ABSENT.TXT", "abc") && !volume->overwrite_small_file("FLASH.DMP", std::string(2049, 'x')));
    CHECK(f_open(&f, "HUGE.BIN", FA_WRITE | FA_CREATE_ALWAYS) == FR_OK);
    FRESULT r = FR_OK;
    for (int i = 0; i < 100 && r == FR_OK; i++) r = f_write(&f, big.data(), big.size(), &n);
    CHECK(r == FR_DISK_ERR);                                              // memory is limited
}

static void test_update_file_is_found() {
    mount({{"flashfloppy-3.44-ig2.upd", std::make_shared<MemoryStore>(85416, 1), true}},
          {{"AUTOUPDT.CFG", "3.44-ig2"}});
    DIR d; FILINFO f;
    CHECK(f_findfirst(&d, &f, "", "flashfloppy-*.upd") == FR_OK);
    CHECK(!std::strcmp(f.fname, "flashfloppy-3.44-ig2.upd"));
    CHECK(f_findnext(&d, &f) == FR_OK && !f.fname[0]);
}

static void test_refused() {
    auto a = std::make_shared<MemoryStore>(kAdf, 1);
    auto make = [&](std::vector<VirtualVolume::ImageFile> i, std::vector<VirtualVolume::SmallFile> s = {}) {
        return VirtualVolume::create(i, s, 1) != nullptr;
    };
    CHECK(make({{"ok.adf", a, false}}));
    for (const char *bad : {"", "a/b.adf", "a:b.adf", "what?.adf", "dot.", " space.adf", "bad\xff.adf", "tab\t.adf"})
        CHECK(!make({{bad, a, false}}));
    CHECK(!make({{std::string(256, 'x'), a, false}}));
    CHECK(!make({{"Same.adf", a, false}, {"SAME.ADF", a, false}}));
    CHECK(!make({{"none.adf", nullptr, false}}));
    CHECK(!make({}, {{"long file name.cfg", ""}}));
    CHECK(make({}, {{"EMPTY.CFG", ""}}));
    uint8_t sector[512];
    auto v = VirtualVolume::create({}, {}, 1);
    CHECK(v->read(v->sector_count() - 1, sector, 1));
    CHECK(!v->read(v->sector_count(), sector, 1) && !v->read(v->sector_count() - 1, sector, 2));
    CHECK(!v->read(0xffffffff, sector, 1));
}

static void test_large_library() {
    struct Big : ImageStore {
        uint32_t size() const override { return 40u << 20; }
        bool read(uint32_t, uint8_t *p, size_t n) override { std::memset(p, 7, n); return true; }
        bool write(uint32_t, const uint8_t *, size_t) override { return false; }
    };
    auto big = std::make_shared<Big>();
    mount({{"One.img", big, true}, {"Two.img", big, true}}, {});
    CHECK(slurp("Two.img") == std::string(40u << 20, 7));
    std::vector<VirtualVolume::ImageFile> too_much;
    for (int i = 0; i < 7; i++) too_much.push_back({"Big " + std::to_string(i) + ".img", big, true});
    CHECK(!VirtualVolume::create(too_much, {}, 1));
}

int main(int argc, char **argv) {
    test_names_and_content();
    if (argc > 1) {                                                       // for fsck or mounting
        std::ofstream out(argv[1], std::ios::binary);
        std::vector<uint8_t> s(512);
        for (uint32_t i = 0; i < volume->sector_count(); i++) {
            CHECK(volume->read(i, s.data(), 1));
            out.write((const char *)s.data(), 512);
        }
    }
    test_accents_show_as_themselves();
    test_disk_write_reaches_only_its_image();
    test_read_only_image();
    test_flashfloppy_rewrites_image_a();
    test_new_files_are_bounded();
    test_update_file_is_found();
    test_refused();
    test_large_library();
    std::puts("virtual volume: all tests passed");
}
