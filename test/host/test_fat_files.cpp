// The files on the SD card, with the same FatFs as on the board, on cards made here.
// test_fat_files exfat|fat32, or to read a real one or its image: <device> <folder>
#include <fcntl.h>
#include <unistd.h>

#include <chrono>
#include <cstdio>
#include <set>
#include <unordered_map>

#include "../../components/sd_card/read_ahead.h"
#include "igotek/fat_files.h"

extern "C" {
#include "diskio.h"
#include "ff.h"
}

using namespace igotek;

#define CHECK(x) do { if (!(x)) { std::printf("%s:%d: %s\n", __FILE__, __LINE__, #x); failures++; } } while (0)
static int failures;

// --- The card ---

static std::unordered_map<uint64_t, std::vector<uint8_t>> sectors;    // that were written
static uint64_t card_size;
static int device = -1;
static uint64_t commands, sectors_read;
static uint8_t buffer[ReadAhead::kSectors * ReadAhead::kSector];
static std::unique_ptr<ReadAhead> ahead;

static bool read_sectors(uint8_t *data, uint32_t sector, uint32_t count) {
    commands++, sectors_read += count;
    if (sector + (uint64_t)count > card_size) return false;
    if (device >= 0) return pread(device, data, count * 512, (off_t)sector * 512) == (ssize_t)count * 512;
    for (uint32_t i = 0; i < count; i++) {
        const auto s = sectors.find(sector + i);
        if (s == sectors.end()) std::memset(data + i * 512, 0, 512);
        else std::memcpy(data + i * 512, s->second.data(), 512);
    }
    return true;
}

extern "C" {
PARTITION VolToPart[FF_VOLUMES] = {{0, 0}, {1, 0}};
DSTATUS disk_initialize(BYTE) { return 0; }
DSTATUS disk_status(BYTE) { return 0; }
DRESULT disk_read(BYTE, BYTE *data, LBA_t sector, UINT count) { return ahead->read(data, sector, count) ? RES_OK : RES_ERROR; }
DRESULT disk_write(BYTE, const BYTE *data, LBA_t sector, UINT count) {
    if (device >= 0) return RES_WRPRT;
    ahead->forget(sector, count);
    for (UINT i = 0; i < count; i++) sectors[sector + i].assign(data + i * 512, data + i * 512 + 512);
    return RES_OK;
}
DRESULT disk_ioctl(BYTE, BYTE command, void *data) {
    if (command == GET_SECTOR_COUNT) *(LBA_t *)data = card_size;
    if (command == GET_SECTOR_SIZE) *(WORD *)data = 512;
    if (command == GET_BLOCK_SIZE) *(DWORD *)data = 1;
    return RES_OK;
}
DWORD get_fattime(void) { return (DWORD)(2027 - 1980) << 25 | 1 << 21 | 1 << 16; }
}

struct TestCard : FatFiles {
    FATFS fs = {};
    State check() override { return ready() ? State::kReady : State::kMissing; }
    FRESULT mount(bool reading_ahead = true) {
        ahead = std::make_unique<ReadAhead>(reading_ahead ? buffer : nullptr, card_size, read_sectors);
        const FRESULT result = f_mount(&fs, "0:", 1);
        if (result == FR_OK) volume_ = std::make_shared<FatVolume>(FatVolume{"0:"});
        return result;
    }
    void unmount() {
        if (volume_) volume_->gone = true;
        volume_.reset();
        f_mount(nullptr, "0:", 0);
    }
};

static std::vector<uint8_t> pattern(size_t size, unsigned seed) {
    std::vector<uint8_t> data(size);
    for (auto &b : data) b = (seed = seed * 1103515245 + 12345) >> 16;
    return data;
}

static bool write(Card &card, const std::string &path, const std::vector<uint8_t> &data) {
    auto f = card.create(path);
    for (size_t at = 0; f && at < data.size(); at += 16384)
        if (!f->write(&data[at], std::min<size_t>(16384, data.size() - at))) return false;
    return f && f->finish();
}

static bool holds(Card &card, const std::string &path, const std::vector<uint8_t> &data, size_t piece, uint32_t place = 0) {
    const auto f = card.open(path, place);
    if (!f || f->size() != data.size()) return false;
    std::vector<uint8_t> got(piece);
    for (size_t at = 0; at < data.size(); at += piece) {
        const size_t n = std::min(piece, data.size() - at);
        if (!f->read(at, got.data(), n) || std::memcmp(got.data(), &data[at], n)) return false;
    }
    return true;
}

static std::vector<CardEntry> read_all(Card &card, const std::string &path, bool *failed = nullptr) {
    std::vector<CardEntry> out;
    const auto reader = card.read_folder(path);
    CardEntry e;
    while (reader && reader->next(e)) out.push_back(e);
    if (failed) *failed = !reader || reader->failed();
    return out;
}

static std::string name_of(int i) {
    static const char *const titles[] = {"Lemmings", "Turrican II - The Final Fight", "Ägypten", "A", "Simon the Sorcerer"};
    return std::string(titles[i % 5]) + " " + std::to_string(i) + " (1991)(Psygnosis)(M4)(Disk 1 of 3)[cr FLT]" + std::string(i * 7 % 90, 'x') + ".adf";
}

// --- Tests ---

static void test_card(const char *what, int type, uint64_t size_in_mb, int kind, bool reading_ahead, int count) {
    std::printf("%s, %s\n", what, reading_ahead ? "reading ahead" : "one by one");
    sectors.clear();
    card_size = size_in_mb * 2048;
    ahead = std::make_unique<ReadAhead>(nullptr, card_size, read_sectors);
    static BYTE work[65536];
    const MKFS_PARM options = {(BYTE)type, 0, 0, 0, 0};
    CHECK(f_mkfs("0:", &options, work, sizeof(work)) == FR_OK);
    TestCard card;
    CHECK(card.mount(reading_ahead) == FR_OK);
    CHECK(card.fs.fs_type == kind);

    const auto disk = pattern(901120, 1);
    CHECK(write(card, "/Spiele/Größe (Disk 1 of 2).adf", disk));
    CHECK(holds(card, "/Spiele/Größe (Disk 1 of 2).adf", disk, 512));
    CHECK(holds(card, "/spiele/GRÖSSE (disk 1 of 2).ADF", disk, 512) == false);
    CHECK(holds(card, "/spiele/GRÖßE (disk 1 of 2).ADF", disk, 11 * 512));
    CHECK(holds(card, "/Spiele/Größe (Disk 1 of 2).adf", disk, 901));
    CHECK(!card.exists("/Spiele/Größe (Disk 1 of 2).adf.tmp"));
    // The Amiga writes, and reads at once what it has written
    auto changed = disk;
    {
        const auto f = card.open("/Spiele/Größe (Disk 1 of 2).adf");
        uint8_t got[512];
        for (uint32_t at = 5120; at < 200000; at += 512) {
            CHECK(f->read(at, got, 512) && !std::memcmp(got, &changed[at], 512));
            const auto piece = pattern(512, at);
            if (at % 1536 == 0) {
                std::copy(piece.begin(), piece.end(), &changed[at + 512]);
                CHECK(f->write(at + 512, piece.data(), 512));
            }
        }
        CHECK(!f->write(901120 - 256, got, 512));
    }
    CHECK(holds(card, "/Spiele/Größe (Disk 1 of 2).adf", changed, 512));
    // Replaces, and an unfinished one leaves nothing
    CHECK(write(card, "/Spiele/Größe (Disk 1 of 2).adf", disk));
    { auto f = card.create("/Spiele/half.adf"); CHECK(f && f->write(disk.data(), 5000)); }
    CHECK(read_all(card, "/Spiele").size() == 1);
    CHECK(!card.read_folder("/Nothing") && !card.open("/Nothing.adf") && !card.exists("/Nothing/x.adf"));

    // A large folder, and another that grows at the same time: its parts are all over the card
    for (int i = 0; i < count; i++) {
        FIL f;
        const std::string path = "0:/TOSEC/" + name_of(i);
        if (!i) CHECK(f_mkdir("0:/TOSEC") == FR_OK && f_mkdir("0:/Other") == FR_OK);
        UINT n;
        CHECK(f_open(&f, path.c_str(), FA_WRITE | FA_CREATE_NEW) == FR_OK);
        CHECK(f_write(&f, &i, 4, &n) == FR_OK && f_close(&f) == FR_OK);
        if (i % 3 == 0) CHECK(f_open(&f, ("0:/Other/" + name_of(i)).c_str(), FA_WRITE | FA_CREATE_NEW) == FR_OK && f_close(&f) == FR_OK);
    }
    card.unmount();
    CHECK(card.mount(reading_ahead) == FR_OK);
    commands = 0;
    bool failed;
    const auto entries = read_all(card, "/TOSEC", &failed);
    const uint64_t for_all = commands;
    CHECK(!failed && (int)entries.size() == count);
    std::set<std::string> there;
    for (const auto &e : entries) there.insert(e.name);
    for (int i = 0; i < count; i++) CHECK(there.count(name_of(i)));
    // With its place each is found at once, with a wrong one it is found anyway
    uint64_t most = 0, without = 0;
    for (size_t i = 0; i < entries.size(); i += 37) {
        int number = -1;
        commands = 0;
        const auto f = card.open("/TOSEC/" + entries[i].name, entries[i].place);
        most = std::max(most, commands);
        CHECK(f && f->read(0, (uint8_t *)&number, 4) && name_of(number) == entries[i].name);
        if (i % 5) continue;
        commands = 0;
        CHECK(card.open("/TOSEC/" + entries[i].name));
        without = std::max(without, commands);
        for (const uint32_t wrong : {(uint32_t)(entries.size() - 1 - i) * 32, entries[i].place + 32, 7u, 0x7fffffe0u, 0xffffffffu})
            CHECK(card.open("/TOSEC/" + entries[i].name, wrong));
        CHECK(!card.open("/TOSEC/Not " + entries[i].name, entries[i].place));
    }
    std::printf("  reading the folder: %d, opening a file: %d, with its place: %d\n", (int)for_all, (int)without, (int)most);
    CHECK(most < 40);
    // After others were removed, and new ones took their places
    for (size_t i = 0; i < entries.size(); i += 2) CHECK(card.remove("/TOSEC/" + entries[i].name));
    for (size_t i = 0; i < entries.size(); i += 64) CHECK(write(card, "/TOSEC/new " + std::to_string(i) + ".adf", pattern(700, i)));
    for (size_t i = 1; i < entries.size(); i += 74) CHECK(card.open("/TOSEC/" + entries[i].name, entries[i].place));
    for (size_t i = 0; i < entries.size(); i += 74) CHECK(!card.open("/TOSEC/" + entries[i].name, entries[i].place));
    CHECK(holds(card, "/TOSEC/new 64.adf", pattern(700, 64), 512, entries[1].place));
    CHECK(read_all(card, "/TOSEC").size() == entries.size() / 2 + (entries.size() + 63) / 64);
    CHECK(holds(card, "/Spiele/Größe (Disk 1 of 2).adf", disk, 4096));

    // The card goes while something is open
    const auto reader = card.read_folder("/TOSEC");
    CardEntry e;
    CHECK(reader->next(e));
    card.unmount();
    CHECK(!reader->next(e) && reader->failed());
    CHECK(!card.open("/Spiele/Größe (Disk 1 of 2).adf") && !card.exists("/TOSEC"));
}

static int look_at(const char *path, const std::string &folder) {
    device = ::open(path, O_RDONLY);
    if (device < 0) return std::perror(path), 1;
    card_size = UINT32_MAX;
    for (const bool reading_ahead : {false, true}) {
        TestCard card;
        if (const FRESULT r = card.mount(reading_ahead); r != FR_OK) return std::printf("cannot be mounted: %d\n", r), 1;
        commands = sectors_read = 0;
        bool failed;
        const auto entries = read_all(card, folder, &failed);
        size_t usable_ones = 0;
        for (const auto &e : entries) usable_ones += usable(e);
        std::printf("type %d, %zu entries, %zu usable, %s: %d commands, %d sectors\n", card.fs.fs_type, entries.size(), usable_ones, failed ? "FAILED" : "ok",
                    (int)commands, (int)sectors_read);
        if (entries.empty()) return 1;
        for (const size_t i : {entries.size() / 2, entries.size() - 1}) {
            for (const uint32_t place : {0u, entries[i].place}) {
                commands = sectors_read = 0;
                const auto f = entries[i].folder ? nullptr : card.open(folder + "/" + entries[i].name, place);
                std::printf("  %s %s: %d commands, %d sectors\n", f ? "open" : "NOT OPEN", place ? "with its place" : "", (int)commands, (int)sectors_read);
            }
        }
        if (entries.size() < 20) for (const auto &e : entries) std::printf("  %s %u %d\n", e.name.c_str(), (unsigned)e.size, e.folder);
        card.unmount();
    }
    return 0;
}

int main(int argc, char **argv) {
    if (argc == 3) return look_at(argv[1], argv[2]);
    const std::string what = argc > 1 ? argv[1] : "";
    for (const bool reading_ahead : {false, true}) {
        if (what != "fat32") test_card("exFAT, 64 GB", FM_EXFAT, 64 << 10, FS_EXFAT, reading_ahead, 1500);
        if (what != "exfat") test_card("FAT32, 16 GB", FM_FAT32, 16 << 10, FS_FAT32, reading_ahead, 1500);
    }
    // Has a GUID partition table
    if (what != "fat32") test_card("exFAT, 256 GB", FM_EXFAT, 256 << 10, FS_EXFAT, true, 200);
    if (what != "exfat") test_card("FAT16, 1 GB", FM_FAT, 1 << 10, FS_FAT16, true, 200);
    std::printf(failures ? "%d failures\n" : "ok\n", failures);
    return failures != 0;
}
