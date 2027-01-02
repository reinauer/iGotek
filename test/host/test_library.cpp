#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <set>
#include <thread>

#include "igotek/library.h"
#include "miniz.h"

using namespace igotek;

#define CHECK(x) do { if (!(x)) { std::printf("%s:%d: %s\n", __FILE__, __LINE__, #x); std::exit(1); } } while (0)

using Bytes = std::vector<uint8_t>;

struct Store : ImageStore {
    std::shared_ptr<Bytes> data = std::make_shared<Bytes>(901120);
    bool locked = false;
    uint32_t size() const override { return data->size(); }
    bool read_only() const override { return locked; }
    bool read(uint32_t at, uint8_t *p, size_t n) override { std::memcpy(p, &(*data)[at], n); return true; }
    bool write(uint32_t at, const uint8_t *p, size_t n) override { std::memcpy(&(*data)[at], p, n); return true; }
};

struct Link : UsbLink {
    void connect() override {}
    void disconnect() override { plugged_out++; }
    void pause() override { if (gotek) gotek(); }
    int plugged_out = 0;
    std::function<void()> gotek;       // what it does meanwhile
};

struct FakeCard : Card {
    State state = State::kMissing;
    std::map<std::string, std::vector<CardEntry>> folders;
    std::set<std::string> broken;
    std::map<std::string, size_t> cut;                     // folders that end with an error after so many
    std::map<std::string, std::shared_ptr<Bytes>> files;   // those with content
    std::map<std::string, uint32_t> places;                // it was asked for
    size_t space = 100 << 20;
    State check() override { return state; }
    struct Reader : FolderReader {
        std::vector<CardEntry> entries;
        size_t at = 0;
        bool cut = false;
        bool next(CardEntry &e) override { return at < entries.size() ? e = entries[at++], true : false; }
        bool failed() const override { return cut && at == entries.size(); }
    };
    std::unique_ptr<FolderReader> read_folder(const std::string &path) override {
        if (!folders.count(path)) return nullptr;
        auto r = std::make_unique<Reader>();
        r->entries = folders[path];
        if (cut.count(path)) r->entries.resize(cut[path]), r->cut = true;
        return r;
    }
    std::shared_ptr<ImageStore> open(const std::string &path, uint32_t place = 0) override {
        if (broken.count(path)) return nullptr;
        places[path] = place;
        auto s = std::make_shared<Store>();
        if (auto &f = files[path]) s->data = f;
        else f = s->data;
        return s;
    }
    bool exists(const std::string &path) override { return files.count(path); }
    struct Writer : NewFile {
        FakeCard &card;
        std::string path;
        Bytes data;
        Writer(FakeCard &c, const std::string &p) : card(c), path(p) {}
        bool write(const uint8_t *p, size_t n) override {
            data.insert(data.end(), p, p + n);
            return data.size() <= card.space;
        }
        bool finish() override { card.files[path] = std::make_shared<Bytes>(data); return true; }
    };
    bool remove(const std::string &path) override { return files.erase(path); }
    std::unique_ptr<NewFile> create(const std::string &path) override { return std::make_unique<Writer>(*this, path); }
};

static CardEntry file(const std::string &name) { return {name, 901120, false}; }

static std::string names(const std::vector<CardEntry> &entries) {
    std::string s;
    for (const auto &e : entries) s += e.name + "|";
    return s;
}

static std::string names(const Folder &f, const std::string &drive = "") {
    std::string s;
    for (size_t i = 0; i < f.rows(); i++) {
        const FolderRow r = f.row(i, drive);
        s += (r.here ? "*" : "") + r.name + (r.tap == FolderRow::Tap::kGame ? ">" : r.tap == FolderRow::Tap::kFolder ? "/" : "") + "|";
    }
    return s;
}

static std::string names(const std::vector<FolderRow> &rows) {
    std::string s;
    for (const auto &r : rows) s += r.path + (r.tap == FolderRow::Tap::kGame ? ">" + r.game : "") + "|";
    return s;
}

static void test_names() {
    const auto check = [](const char *name, const char *title, int number, const char *version = "") {
        const DiskName d = parse_disk_name(name);
        if (d.title == title && d.number == number && d.version == version) return;
        std::printf("%s: got %s, %d\n", name, d.title.c_str(), d.number);
        std::exit(1);
    };
    check("Lemmings (Disk 1 of 2).adf", "Lemmings", 1);
    check("Monkey Island 2 - LeChuck's Revenge (1992)(LucasArts)(Disk 11 of 11)[a].adf",
          "Monkey Island 2 - LeChuck's Revenge (1992)(LucasArts)", 11, "[a]");
    check("X (Disk 1 of 2)(Side A)[cr ABC].adf", "X", 1, "(Side A)[cr ABC]");
    check("X Disk 1 of adventure.adf", "X", 1, "of adventure");
    check("Turrican_II_Disk2.adf", "Turrican_II", 2);
    check("Elite - disk 3.ADF", "Elite", 3);
    check("Lemmings_Disk2of4.adf", "Lemmings", 2);
    check("X Disk 1of.adf", "X Disk 1of", DiskName::kNone);
    check("Disk 1.adf", "Disk 1", DiskName::kNone);
    check("Diskmaster 2.adf", "Diskmaster 2", DiskName::kNone);
    check("Floppydisk 2.adf", "Floppydisk 2", DiskName::kNone);
    check("Boot Disk.adf", "Boot Disk", DiskName::kNone);
    check("Speedball 2.adf", "Speedball 2", DiskName::kNone);
    check("Disk 99999999999.adf", "Disk 99999999999", DiskName::kNone);
    check("x Disk 99999999999.adf", "x Disk 99999999999", DiskName::kNone);
    check("Game Disk 0.adf", "Game", 0);
    check("MortalKombat (0).adf", "MortalKombat", 0);
    check("Fate Of Atlantis (11).adf", "Fate Of Atlantis", 11);
    check("Fate Of Atlantis (Save).adf", "Fate Of Atlantis", DiskName::kSave);
    check("Lotus (1990).adf", "Lotus (1990)", DiskName::kNone);
    check("(1).adf", "(1)", DiskName::kNone);
    check("X ().adf", "X ()", DiskName::kNone);
    check("X (1", "X (1", DiskName::kNone);
    check("disk", "disk", DiskName::kNone);
    check(".adf", ".adf", DiskName::kNone);
    check("", "", DiskName::kNone);
}

static void test_order_and_sets() {
    std::vector<CardEntry> e = {file("game Disk 10.adf"), file("Game Disk 2.adf"), file("Game Disk 1.adf"), {"Zoo", 0, true},
        {"apps", 0, true}, {".Trashes", 0, true}, {"System Volume Information", 0, true}, file("._Game Disk 1.adf"),
        file("readme.txt"), {"empty.adf", 0, false}, file("B.HFE"), file("no extension"), file("Game Disk 2.hfe"), file("Game.adf")};
    tidy(e);
    CHECK(names(e) == "apps|Zoo|B.HFE|Game Disk 1.adf|Game Disk 2.adf|Game Disk 2.hfe|game Disk 10.adf|Game.adf|");
    CHECK(names(find_set(e, "Game Disk 1.adf")) == "Game Disk 1.adf|Game Disk 2.adf|game Disk 10.adf|");
    CHECK(names(find_set(e, "Game Disk 2.hfe")) == "Game Disk 1.adf|Game Disk 2.hfe|game Disk 10.adf|");
    CHECK(names(find_set(e, "Game.adf")) == "Game.adf|");
    CHECK(find_set(e, "apps").empty() && find_set(e, "nothing Disk 1.adf").empty());

    const std::vector<CardEntry> versions = {file("G (Disk 1 of 2).adf"), file("G (Disk 1 of 2)[a].adf"),
        file("G (Disk 2 of 2).adf"), file("G (Disk 2 of 2)[a].adf"), file("G (Disk 2 of 2)[b].adf")};
    CHECK(names(find_set(versions, "G (Disk 1 of 2)[a].adf")) == "G (Disk 1 of 2)[a].adf|G (Disk 2 of 2)[a].adf|");
    CHECK(names(find_set(versions, "G (Disk 1 of 2).adf")) == "G (Disk 1 of 2).adf|G (Disk 2 of 2).adf|");
    CHECK(names(find_set(versions, "G (Disk 2 of 2)[b].adf")) == "G (Disk 1 of 2).adf|G (Disk 2 of 2)[b].adf|");

    const std::vector<CardEntry> swap = {file("Monkey 1 (01).adf"), file("Monkey 1 (02).adf"), file("Monkey 1 (Save).adf"), file("Monkey 1.adf")};
    CHECK(names(find_set(swap, "Monkey 1 (01).adf")) == "Monkey 1 (01).adf|Monkey 1 (02).adf|Monkey 1 (Save).adf|");
    CHECK(names(find_set(swap, "Monkey 1.adf")) == "Monkey 1.adf|");

    std::vector<CardEntry> many;
    for (int i = 1; i <= 40; i++) many.push_back(file("Fish Disk " + std::to_string(i) + ".adf"));
    CHECK(names(find_set(many, "Fish Disk 33.adf")) == "Fish Disk 33.adf|");
}

// As TOSEC has them: many versions of the same game
static void test_versions() {
    const std::vector<CardEntry> all = {
        file("B (M4)(Disk 1 of 3)[cr CPY][t +32 LGD].zip"), file("B (M4)(Disk 1 of 3)[cr FLT][f A3000 FLT][t +1 FLT].zip"),
        file("B (M4)(Disk 1 of 3)[cr FLT][t +1 FLT].zip"), file("B (M4)(Disk 1 of 4)(Intro)[cr SR][!].zip"),
        file("B (M4)(Disk 2 of 3)[cr CPY].zip"), file("B (M4)(Disk 2 of 3)[cr FLT][f A3000 FLT][t +1 FLT][bootable].zip"),
        file("B (M4)(Disk 2 of 3)[cr FLT][t +1 FLT][bootable].zip"), file("B (M4)(Disk 2 of 4)(1)[cr SR].zip"),
        file("B (M4)(Disk 3 of 3)[cr CPY].zip"), file("B (M4)(Disk 3 of 3)[cr FLT].zip"), file("B (M4)(Disk 3 of 4)(2)[cr SR].zip"),
        file("B (M4)(Disk 4 of 4)(3)[cr SR].zip"), file("C (Disk 1 of 2)[a].adf"), file("C (Disk 2 of 2).adf"), file("C (Disk 2 of 2)[b].adf"),
        file("D (Disk 1).adf"), file("D (Disk 2 of 2).adf")};
    const auto set = [&](int i) { return names(find_set(all, all[i].name)); };
    const auto want = [&](std::vector<int> numbers) { std::vector<CardEntry> e; for (int i : numbers) e.push_back(all[i]); return names(e); };
    CHECK(set(0) == want({0, 4, 8}));
    CHECK(set(1) == want({1, 5, 9}));
    CHECK(set(2) == want({2, 6, 9}));
    CHECK(set(3) == want({3, 7, 10, 11}) && set(11) == want({3, 7, 10, 11}));
    CHECK(set(12) == want({12, 13}));   // rather the good one than another bad one
    CHECK(set(15) == want({15, 16}));
}

static void test_library() {
    Link link;
    DiskService disks(link);
    disks.set_write_pause(std::chrono::milliseconds(0));
    FakeCard card;
    Library lib(card, disks);
    card.folders["/"] = {{"Games", 0, true}, file("Workbench.adf")};
    card.folders["/Games"] = {file("L (Disk 2 of 3).adf"), file("L (Disk 1 of 3).adf"), file("L (Disk 3 of 3).adf"), file("Bad.adf")};
    lib.check_card();
    CHECK(lib.view().card == Card::State::kMissing && lib.view().folder->rows() == 0);
    card.state = Card::State::kReady;
    lib.check_card();
    CHECK(lib.view().card == Card::State::kReady && names(*lib.view().folder) == "Games/|Workbench|");

    lib.insert("/Workbench.adf");
    CHECK(disks.state().disks == std::vector<std::string>{"Workbench.adf"} && lib.view().drive_folder.empty());
    lib.step(1);                       // no set: nothing happens
    CHECK(disks.state().current == 0 && lib.view().inserting.empty() && lib.view().error.empty());

    // Without opening its folder first
    lib.insert("/Games/L (Disk 2 of 3).adf");
    CHECK(disks.state().disks.size() == 3 && disks.state().current == 1 && lib.view().drive_folder == "/Games");
    CHECK(lib.view().folder->path.empty());
    lib.step(1);
    CHECK(disks.state().current == 2);
    lib.step(1);
    CHECK(disks.state().current == 0);
    lib.step(-1);
    CHECK(disks.state().current == 2);

    // What fails leaves the drive as it is
    lib.open_folder("/Games");
    card.broken = {"/Games/Bad.adf"};
    lib.insert("/Games/Bad.adf");
    CHECK(lib.view().error == "Bad.adf" && lib.view().inserting.empty() && disks.state().current == 2);
    lib.insert("/Games/Gone.adf");
    lib.insert("/Nowhere/x.adf");
    CHECK(lib.view().error == "x.adf" && disks.state().current == 2);
    lib.open_folder("/Nowhere");
    CHECK(lib.view().folder->failed && lib.view().error.empty());

    // A disk of the set that cannot be opened is left out
    card.broken = {"/Games/L (Disk 2 of 3).adf"};
    lib.insert("/Games/L (Disk 3 of 3).adf");
    CHECK(disks.state().disks.size() == 2 && disks.state().current == 1);

    // Taking the card out takes the disk out
    card.state = Card::State::kMissing;
    lib.check_card();
    CHECK(disks.state().current == -1 && lib.view().folder->rows() == 0 && lib.view().drive_folder.empty());
    // but not a disk that is not on the card
    CHECK(lib.insert_other("Other.adf", std::make_shared<Store>()) && !lib.view().disk_from_card);
    card.state = Card::State::kReady;
    lib.check_card();
    lib.step(1);
    card.state = Card::State::kUnreadable;
    lib.check_card();
    CHECK(disks.state().current == 0 && lib.view().card == Card::State::kUnreadable);
}

// Writes come in while the original is being copied
static void test_protected_image() {
    std::srand(1);
    for (int round = 0; round < 300; round++) {
        auto store = std::make_shared<Store>();
        store->data->resize(20000 + std::rand() % 60000);
        for (auto &b : *store->data) b = std::rand();
        const Bytes original = *store->data;
        Bytes expected = original, copy, piece(4096);
        ProtectedImage image(store, true);
        const auto write = [&] {
            const uint32_t at = std::rand() % (original.size() / 512) * 512;
            Bytes d(std::min<size_t>((1 + std::rand() % 8) * 512, original.size() - at));
            for (auto &b : d) b = std::rand();
            CHECK(image.write(at, d.data(), d.size()));
            std::copy(d.begin(), d.end(), expected.begin() + at);
        };
        CHECK(!image.copy_needed());
        write();
        for (;;) {
            for (int i = std::rand() % 4; i--;) write();
            CHECK(image.copy_needed());
            const int n = image.copy_next(piece.data(), piece.size());
            CHECK(n >= 0);
            if (!n) break;
            copy.insert(copy.end(), piece.begin(), piece.begin() + n);
        }
        image.stop_copying();
        write();
        CHECK(!image.copy_needed() && copy == original && *store->data == expected);
    }
}

static void test_backup_and_memory() {
    Link link;
    DiskService disks(link);
    disks.set_write_pause(std::chrono::milliseconds(0));
    FakeCard card;
    card.state = Card::State::kReady;
    card.folders["/"] = {{"Games", 0, true}, {"iGotek", 0, true}, file("One.adf")};
    card.folders["/Games"] = {file("L (Disk 1 of 2).adf"), file("L (Disk 2 of 2).adf")};
    std::string saved = "-";
    Library lib(card, disks);
    lib.remember("", false, [&](const std::string &p, bool e) { saved = p + (e ? " ejected" : ""); });
    lib.check_card();
    CHECK(names(*lib.view().folder) == "Games/|One|" && disks.state().current < 0 && saved == "-");

    // Finds the first sector of a disk on the stick by its content and changes it
    const auto amiga_writes = [&](const std::string &path) {
        auto &data = *card.files[path];
        std::memcpy(data.data(), "FINDME", 6);
        uint8_t b[512];
        for (uint32_t i = 0; i < disks.sector_count(); i++) {
            CHECK(disks.read(i, b, 1));
            if (std::memcmp(b, "FINDME", 6)) continue;
            std::memcpy(b, "CHANGED", 7);
            CHECK(disks.write(i, b, 1));
            CHECK(!std::memcmp(data.data(), "CHANGED", 7));   // on the card at once
            return;
        }
        CHECK(!"not found");
    };
    lib.insert("/Games/L (Disk 1 of 2).adf");
    CHECK(saved == "/Games/L (Disk 1 of 2).adf" && !lib.poll());
    amiga_writes("/Games/L (Disk 2 of 2).adf");
    int pieces = 0;
    while (lib.poll()) pieces++;
    CHECK(pieces > 20);
    const std::string backup = "/iGotek/Originals/Games/L (Disk 2 of 2).adf";
    CHECK(card.files.count(backup) && !std::memcmp(card.files[backup]->data(), "FINDME", 6));
    CHECK(!card.files.count("/iGotek/Originals/Games/L (Disk 1 of 2).adf"));
    CHECK(card.files[backup]->size() == 901120 && !lib.view().backup_failed);

    // Only the first change makes a copy, also after another insert
    amiga_writes("/Games/L (Disk 2 of 2).adf");
    CHECK(!lib.poll());
    lib.insert("/Games/L (Disk 2 of 2).adf");
    amiga_writes("/Games/L (Disk 2 of 2).adf");
    CHECK(!lib.poll() && saved == "/Games/L (Disk 2 of 2).adf");
    lib.step(1);
    CHECK(!lib.poll() && saved == "/Games/L (Disk 1 of 2).adf");

    // Changing the disk waits for the copy
    amiga_writes("/Games/L (Disk 1 of 2).adf");
    CHECK(lib.poll());
    lib.insert("/One.adf");
    CHECK(card.files.count("/iGotek/Originals/Games/L (Disk 1 of 2).adf"));
    // No space
    card.space = 100000;
    amiga_writes("/One.adf");
    while (lib.poll()) {}
    CHECK(lib.view().backup_failed && !card.files.count("/iGotek/Originals/One.adf"));

    // Card out and in: the disk is back. Ejected: it stays out
    card.state = Card::State::kMissing;
    lib.check_card();
    CHECK(disks.state().current < 0 && saved == "/One.adf");
    card.state = Card::State::kReady;
    lib.check_card();
    CHECK(disks.state().disks == std::vector<std::string>{"One.adf"});
    lib.prepare_restart();
    CHECK(disks.state().current < 0 && saved == "/One.adf");
    {
        DiskService d2(link);
        Library again(card, d2);
        again.remember(saved, false, nullptr);
        again.check_card();
        CHECK(d2.state().current == 0);
        DiskService d3(link);
        Library other(card, d3);
        other.remember("/Not/here.adf", false, nullptr);
        other.check_card();
        CHECK(d3.state().current < 0 && other.view().error.empty() && other.view().inserting.empty());
    }
    lib.insert("/One.adf");
    lib.eject();
    CHECK(saved == "/One.adf ejected");
}

static void test_restore() {
    Link link;
    DiskService disks(link);
    disks.set_write_pause(std::chrono::milliseconds(0));
    FakeCard card;
    card.state = Card::State::kReady;
    card.folders["/"] = {file("G (Disk 1 of 2).adf"), file("G (Disk 2 of 2).adf")};
    Library lib(card, disks);
    lib.check_card();
    CHECK(!lib.restore_original());
    lib.insert("/G (Disk 1 of 2).adf");
    const auto content = [&](const std::string &path) -> Bytes & { return *card.files[path]; };
    for (size_t i = 0; i < 901120; i++) content("/G (Disk 1 of 2).adf")[i] = i / 512 + i;
    const Bytes original = content("/G (Disk 1 of 2).adf");
    CHECK(!lib.view().changed && !lib.restore_original());
    // Changes many sectors of the first disk, by way of the stick
    uint8_t b[512];
    for (uint32_t i = 0, n = 0; i < disks.sector_count(); i++) {
        CHECK(disks.read(i, b, 1));
        if (std::memcmp(b, &original[n * 512], 512)) continue;
        n = (n + 1) % 1760;
        if (i % 3) continue;
        std::memset(b, 0xee, sizeof(b));
        CHECK(disks.write(i, b, 1));
    }
    while (lib.poll()) {}
    CHECK(content("/G (Disk 1 of 2).adf") != original && lib.view().changed);
    const std::string backup = "/iGotek/Originals/G (Disk 1 of 2).adf";
    CHECK(content(backup) == original);
    lib.step(1);
    CHECK(!lib.view().changed && !lib.restore_original() && disks.state().current == 1);
    lib.step(1);
    CHECK(lib.view().changed && lib.restore_original());
    CHECK(content("/G (Disk 1 of 2).adf") == original && !card.files.count(backup));
    CHECK(!lib.view().changed && lib.view().error.empty() && lib.view().inserting.empty());
    CHECK(disks.state().current == 0 && disks.state().disks.size() == 2);
    // A copy that does not fit is not used, and not lost
    card.files[backup] = std::make_shared<Bytes>(1000);
    lib.insert("/G (Disk 1 of 2).adf");
    CHECK(lib.view().changed && !lib.restore_original() && card.files.count(backup));
    CHECK(content("/G (Disk 1 of 2).adf") == original && lib.view().error == "G (Disk 1 of 2).adf" && disks.state().current == 0);
}

// Another disk goes in when the Amiga has finished writing
static void test_wait(Library &lib, DiskService &disks, FakeCard &card) {
    const std::string set = "/Games/S (Disk ";
    card.folders["/Games"] = {file("One.adf"), file("S (Disk 1 of 3).adf"), file("S (Disk 2 of 3).adf"), file("S (Disk 3 of 3).adf")};
    for (const auto &e : card.folders["/Games"]) lib.add_file("/Games/" + e.name, e.size);
    lib.open_folder("/Games");
    card.files["/Games/One.adf"] = std::make_shared<Bytes>(901120, 0x55);
    for (char n : {'1', '2', '3'}) card.files[set + n + " of 3).adf"] = std::make_shared<Bytes>(901120, 0x60 + n);
    const auto amiga_writes = [&](uint8_t content) {
        std::string all(disks.sector_count() * 512, 0);
        CHECK(disks.read(0, (uint8_t *)all.data(), disks.sector_count()));
        const std::string changed(512, 'x');
        CHECK(disks.write(all.find(std::string(512, (char)content)) / 512, (const uint8_t *)changed.data(), 1));
    };
    const auto wait = [&] {
        while (disks.just_written()) { while (lib.poll()) {} std::this_thread::sleep_for(std::chrono::milliseconds(10)); }
        while (lib.poll()) {}
    };
    lib.insert("/Games/One.adf");
    amiga_writes(0x55);
    lib.insert(set + "1 of 3).adf");
    while (lib.poll()) {}
    CHECK(disks.state().disks[0] == "One.adf" && lib.view().waiting == "S (Disk 1 of 3).adf" && lib.view().inserting.empty());
    wait();
    CHECK(disks.state().disks.size() == 3 && disks.state().current == 0 && lib.view().waiting.empty() && lib.view().error.empty());
    CHECK((*card.files["/iGotek/Originals/Games/One.adf"])[0] == 0x55 && (*card.files["/Games/One.adf"])[0] == 'x');
    // Next, next; back to where it was; or eject instead
    amiga_writes(0x60 + '1');
    lib.step(1);
    lib.step(1);
    CHECK(disks.state().current == 0 && lib.view().waiting == "S (Disk 3 of 3).adf");
    wait();
    CHECK(disks.state().current == 2 && lib.view().waiting.empty());
    amiga_writes(0x60 + '3');
    lib.step(1);
    lib.step(-1);
    CHECK(lib.view().waiting.empty());
    wait();
    CHECK(disks.state().current == 2);
    amiga_writes(0x60 + '3');
    lib.step(1);
    lib.eject();
    CHECK(lib.view().waiting.empty() && lib.view().ejecting);
    wait();
    CHECK(disks.state().current < 0 && !lib.view().ejecting);
    // The card goes: no more disk that could go in
    lib.insert("/Games/One.adf");
    amiga_writes(0x55);
    lib.insert(set + "1 of 3).adf");
    lib.take_out();
    wait();
    CHECK(disks.state().current < 0 && lib.view().waiting.empty());
}

// It was ejected when the power went: the Gotek gets it, the Amiga does not
static void test_ejected_before(FakeCard &card) {
    card.files["/Games/One.adf"] = std::make_shared<Bytes>(901120, 0x55);
    for (const bool other : {false, true}) {
        Link link;
        DiskService disks(link);
        Library lib(card, disks);
        std::string saved = "-";
        lib.remember("/Games/One.adf", true, [&](const std::string &p, bool e) { saved = p + (e ? " ejected" : ""); });
        if (other) CHECK(lib.insert_other("One.adf", card.open("/Games/One.adf"), true));
        else lib.check_card();
        while (lib.poll()) {}
        LibraryView v = lib.view();
        CHECK(disks.state().current < 0 && disks.sector_count() && saved == "-" && !v.disk_from_card && v.error.empty() && v.inserting.empty());
        std::string all(disks.sector_count() * 512, 0);
        CHECK(disks.read(0, (uint8_t *)all.data(), disks.sector_count()));
        const size_t name_at = all.find(std::string("One.adf\\EJ") + '\0') / 512, link_at = all.find("USBLINK2") / 512;
        CHECK(name_at < disks.sector_count());
        const auto write = [&](size_t at, std::string b) { b.resize(512); CHECK(disks.write(at, (const uint8_t *)b.data(), 1)); };
        write(link_at + 1, "report = 1\nejected = yes\nrequest = 0\nreload = no\n");
        disks.poll();
        while (lib.poll()) {}
        CHECK(disks.state().current < 0 && saved == "-");
        // Put in with the Gotek's buttons: it cuts the mark off
        const size_t entry = all.find("IMAGE_A CFG");
        all[entry + 28] = 7;
        CHECK(disks.write(entry / 512, (const uint8_t *)&all[entry / 512 * 512], 1));
        write(name_at, "One.adf");
        write(link_at + 1, "report = 2\nejected = no\nrequest = 0\nreload = no\n");
        disks.poll();
        while (lib.poll()) {}
        CHECK(disks.state().current == 0 && saved == "/Games/One.adf" && lib.view().disk_from_card == !other);
        // and out again
        write(link_at + 1, "report = 3\nejected = yes\nrequest = 0\nreload = no\n");
        disks.poll();
        while (lib.poll()) {}
        CHECK(saved == "/Games/One.adf ejected");
        // iGotek puts it in
        if (other) CHECK(lib.insert_other("One.adf", card.open("/Games/One.adf")));
        else lib.insert("/Games/One.adf");
        CHECK(disks.state().current == 0 && saved == "/Games/One.adf");
    }
}

// The Gotek keeps its stick though there is no disk for it
static void test_spare_disk(FakeCard &card) {
    card.files["/Games/One.adf"] = std::make_shared<Bytes>(901120, 0x55);
    card.files["/spare"] = std::make_shared<Bytes>(901120, 0x66);
    const auto make = [&] { return card.open("/spare"); };
    for (const std::string last : {"", "/Not/here.adf", "/Games/One.adf"}) {
        const bool here = last == "/Games/One.adf";
        card.state = Card::State::kReady;
        Link link;
        DiskService disks(link);
        Library lib(card, disks);
        std::string saved = "-";
        lib.remember(last, false, [&](const std::string &p, bool e) { saved = p + (e ? " ejected" : ""); });
        const auto spare = [&] {
            while (lib.poll()) {}
            std::string all(disks.sector_count() * 512, 0);
            return !all.empty() && disks.state().current < 0 && lib.view().error.empty() && !lib.view().disk_from_card &&
                   disks.read(0, (uint8_t *)all.data(), disks.sector_count()) && all.find(std::string("Spare.adf\\EJ") + '\0') != all.npos;
        };
        lib.check_card();
        CHECK((disks.sector_count() != 0) == here);
        lib.set_spare_disk("Spare.adf", make);
        CHECK(here ? disks.state().current == 0 : spare());
        // The card comes out, and back in
        card.state = Card::State::kMissing;
        lib.check_card();
        CHECK(spare());
        card.state = Card::State::kReady;
        lib.check_card();
        CHECK(here ? disks.state().disks == std::vector<std::string>{"One.adf"} : spare());
        CHECK(saved == "-");       // it still knows the disk from the card
        lib.insert("/Games/One.adf");
        CHECK(disks.state().current == 0 && saved == (here ? "-" : "/Games/One.adf"));
        // Before a restart the stick stays out
        lib.prepare_restart();
        lib.check_card();
        CHECK(!disks.sector_count());
    }
}

// The Gotek takes the disk out while the stick stays plugged in
static void test_eject() {
    Link link;
    DiskService disks(link);
    FakeCard card;
    card.state = Card::State::kReady;
    card.folders["/"] = {{"Games", 0, true}};
    card.folders["/Games"] = {file("One.adf")};
    std::string saved;
    disks.set_write_pause(std::chrono::milliseconds(0));
    Library lib(card, disks);
    lib.remember("", false, [&](const std::string &p, bool e) { saved = p + (e ? " ejected" : ""); });
    lib.check_card();
    card.files["/Games/One.adf"] = std::make_shared<Bytes>(901120, 0x55);
    size_t link_at = 0, name_at = 0, disk_at = 0;
    const auto insert = [&] {
        lib.insert("/Games/One.adf");
        std::string all(disks.sector_count() * 512, 0);
        CHECK(disks.read(0, (uint8_t *)all.data(), disks.sector_count()));
        link_at = all.find("USBLINK2") / 512, name_at = all.find("One.adf") / 512, disk_at = all.find(std::string(512, 0x55)) / 512;
        link.plugged_out = 0;
    };
    const auto write = [&](size_t at, std::string b) { b.resize(512); CHECK(disks.write(at, (const uint8_t *)b.data(), 1)); };
    int request = 0;
    link.gotek = [&] {
        write(disk_at, "Last change");
        write(link_at + 1, "report = 2\nejected = yes\nrequest = " + std::to_string(++request) + "\n");
    };
    const auto eject = [&] {
        write(link_at + 1, "report = 1\nejected = no\nrequest = 0\n");
        lib.eject();
        CHECK(!link.plugged_out && disks.state().current < 0 && saved == "/Games/One.adf ejected");
        const LibraryView v = lib.view();
        CHECK(!v.disk_from_card && v.drive_folder.empty() && !v.changed && !v.favorite && v.error.empty());
    };
    insert();
    eject();
    // The original was kept, also from what came at the last moment
    CHECK(*card.files["/iGotek/Originals/Games/One.adf"] == Bytes(901120, 0x55));
    CHECK((*card.files["/Games/One.adf"])[0] == 'L');
    while (lib.poll()) {}
    CHECK(!lib.view().disk_from_card && saved == "/Games/One.adf ejected");
    // Put back with the Gotek's buttons
    write(link_at + 1, "report = 3\nejected = no\nrequest = 1\n");
    disks.poll();
    while (lib.poll()) {}
    CHECK(disks.state().current == 0 && saved == "/Games/One.adf" && !link.plugged_out);
    CHECK(lib.view().disk_from_card && lib.view().drive_folder == "/Games" && lib.view().changed);
    // Ejected, and then its card goes, or the place is needed: closed for good
    eject();
    card.state = Card::State::kMissing;
    lib.check_card();
    CHECK(link.plugged_out && disks.sector_count() == 0);
    card.state = Card::State::kReady;
    lib.check_card();
    CHECK(disks.state().current < 0);
    card.files["/Games/One.adf"] = std::make_shared<Bytes>(901120, 0x55);
    request = 2;
    insert();
    eject();
    lib.take_out();
    CHECK(link.plugged_out && disks.sector_count() == 0);
    // Not while the Amiga writes, nor shortly after
    card.files["/Games/One.adf"] = std::make_shared<Bytes>(901120, 0x55);
    request = 3;
    insert();
    disks.set_write_pause(std::chrono::milliseconds(200));
    write(link_at + 1, "report = 1\nejected = no\nrequest = 0\n");
    write(disk_at, "Change");
    CHECK(disks.just_written());
    lib.eject();
    for (int i = 0; i < 5; i++) {
        while (lib.poll()) {}
        CHECK(disks.state().current == 0 && lib.view().ejecting);
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    write(disk_at + 1, "Another change");
    std::this_thread::sleep_for(std::chrono::milliseconds(120));
    lib.poll();
    CHECK(lib.view().ejecting);
    std::this_thread::sleep_for(std::chrono::milliseconds(120));
    lib.poll();
    CHECK(!lib.view().ejecting && disks.state().current < 0 && !link.plugged_out);
    // Unless somebody asks twice, or for another disk
    link.gotek = nullptr;
    insert();
    write(disk_at + 2, "Change");
    lib.eject();
    CHECK(lib.view().ejecting && disks.state().current == 0);
    lib.eject();
    CHECK(!lib.view().ejecting && disks.state().current < 0);
    insert();
    write(disk_at + 2, "Change");
    lib.eject();
    lib.insert("/Games/One.adf");
    CHECK(!lib.view().ejecting && lib.view().waiting == "One.adf" && disks.just_written());
    lib.insert("/Games/One.adf");
    CHECK(lib.view().waiting.empty() && !disks.just_written());
    while (lib.poll()) {}
    CHECK(disks.state().current == 0);
    lib.take_out();
    test_wait(lib, disks, card);
    // A Gotek without this: unplugged as ever
    link.gotek = nullptr;
    card.files["/Games/One.adf"] = std::make_shared<Bytes>(901120, 0x55);
    insert();
    lib.eject();
    CHECK(link.plugged_out && disks.sector_count() == 0 && saved == "/Games/One.adf ejected");
    test_ejected_before(card);
    test_spare_disk(card);
}

static void test_lists_and_search() {
    using List = LibraryView::List;
    Link link;
    DiskService disks(link);
    FakeCard card;
    card.state = Card::State::kReady;
    card.folders["/"] = {{"Games", 0, true}, {"iGotek", 0, true}, file("Workbench 1.3.adf")};
    card.folders["/Games"] = {{"Adventure", 0, true}, file("Pinball Dreams (Disk 1 of 2).adf"), file("Pinball Dreams (Disk 2 of 2).adf"), file("Garçon.adf")};
    card.folders["/Games/Adventure"] = {file("GARÇON 2.adf"), file("Monkey Island.adf")};
    card.folders["/iGotek"] = {file("Hidden Pinball.adf")};
    card.files["/iGotek/Favorites.txt"] = std::make_shared<Bytes>(Bytes{'/', 'O', '.', 'a', 'd', 'f', '\n', 'x', '\n', '\r', '\n'});
    {
        Library lib(card, disks);
        lib.check_card();
        CHECK(names(lib.list(List::kFavorites)) == "/O.adf|" && lib.list(List::kRecent).empty());
        lib.set_favorite("/O.adf", false);
        lib.insert("/Workbench 1.3.adf");
        CHECK(!lib.view().favorite);
        lib.open_list(List::kFavorites);
        lib.set_favorite("/Workbench 1.3.adf", true);
        lib.set_favorite("/Games/Pinball Dreams (Disk 2 of 2).adf", true);
        lib.set_favorite("/Games/Pinball Dreams (Disk 1 of 2).adf", true);
        CHECK(lib.view().favorite && names(*lib.view().folder) == "Pinball Dreams|Workbench 1.3|");
        CHECK(lib.view().folder->row(0).path == "/Games/Pinball Dreams (Disk 1 of 2).adf");
        lib.insert("/Games/Pinball Dreams (Disk 2 of 2).adf");
        CHECK(lib.view().favorite);
        lib.step(1);
        lib.poll();
        CHECK(lib.view().favorite);     // the set is
        lib.insert("/Games/Pinball Dreams (Disk 1 of 2).adf");
        CHECK(names(lib.list(List::kRecent)) == "/Games/Pinball Dreams (Disk 1 of 2).adf|/Workbench 1.3.adf|");
        lib.insert("/Games/Garçon.adf");
        CHECK(!lib.view().favorite);
    }
    // They are still there after a restart, and after a change of cards
    Library lib(card, disks);
    lib.check_card();
    CHECK(names(lib.list(List::kRecent)) == "/Games/Garçon.adf|/Games/Pinball Dreams (Disk 1 of 2).adf|/Workbench 1.3.adf|");
    lib.set_favorite("/Workbench 1.3.adf", false);
    CHECK(names(lib.list(List::kFavorites)) == "/Games/Pinball Dreams (Disk 1 of 2).adf|");
    for (int i = 0; i < 30; i++) {
        const std::string name = "New " + std::string(1, 'A' + i) + ".adf";
        card.folders["/"].push_back(file(name));
        lib.add_file("/" + name, 901120);
        lib.insert("/" + name);
    }
    CHECK(lib.list(List::kRecent).size() == Library::kMaxRecent);

    std::vector<FolderRow> found;
    CHECK(!lib.search("pinball", found) && found.empty());
    lib.open_search("pinball");
    CHECK(lib.view().folder->reading);
    while (lib.poll()) {}
    CHECK(!lib.view().folder->reading && names(*lib.view().folder) == "Pinball Dreams|");
    const auto find = [&](const char *words) { found.clear(); CHECK(lib.search(words, found)); return names(found); };
    CHECK(find("dreams PIN") == "/Games/Pinball Dreams (Disk 1 of 2).adf|" && find("garçon") == "/Games/Adventure/GARÇON 2.adf|/Games/Garçon.adf|");
    CHECK(find("games monkey") == "/Games/Adventure/Monkey Island.adf|" && find("games") == "/Games|" && find("  ").empty() && find("xyz").empty());
    CHECK(find("advent") == "/Games/Adventure|" && found[0].tap == FolderRow::Tap::kFolder && found[0].from == "/Games");
    // A new file
    card.folders["/"].push_back(file("Pinball Fantasies.adf"));
    lib.add_file("/Pinball Fantasies.adf", 901120);
    lib.search("pinball", found);
    while (lib.poll()) {}
    CHECK(find("pinball") == "/Games/Pinball Dreams (Disk 1 of 2).adf|/Pinball Fantasies.adf|");
    CHECK(lib.view().any_favorites && lib.view().any_recent);
    card.state = Card::State::kMissing;
    lib.check_card();
    CHECK(lib.list(List::kFavorites).empty() && !lib.poll());
    CHECK(!lib.view().any_favorites && !lib.view().any_recent);
}

// A ZIP file with one file in it, after a text file
static std::shared_ptr<Bytes> make_zip(const std::string &name, const Bytes &data, bool store = false) {
    Bytes zip, directory;
    const auto add = [](Bytes &b, uint32_t v, int bytes) { for (; bytes--; v >>= 8) b.push_back(v); };
    const auto pack = [&](const std::string &name, const Bytes &data, bool store) {
        Bytes packed = data;
        if (!store) {
            size_t n = 0;
            void *p = tdefl_compress_mem_to_heap(data.data(), data.size(), &n, 128);
            packed.assign((uint8_t *)p, (uint8_t *)p + n);
            std::free(p);
        }
        const uint32_t at = zip.size();
        const auto common = [&](Bytes &b) {
            add(b, 20, 2), add(b, 0, 2), add(b, store ? 0 : 8, 2), add(b, 0, 4), add(b, add_crc(0, data.data(), data.size()), 4);
            add(b, packed.size(), 4), add(b, data.size(), 4), add(b, name.size(), 2), add(b, 0, 2);
        };
        add(zip, 0x04034b50, 4), common(zip);
        zip.insert(zip.end(), name.begin(), name.end());
        zip.insert(zip.end(), packed.begin(), packed.end());
        add(directory, 0x02014b50, 4), add(directory, 20, 2), common(directory);
        add(directory, 0, 2), add(directory, 0, 2), add(directory, 0, 2), add(directory, 0, 4), add(directory, at, 4);
        directory.insert(directory.end(), name.begin(), name.end());
    };
    pack("ReadMe.txt", Bytes(5000, 'x'), false);
    pack(name, data, store);
    const uint32_t at = zip.size();
    zip.insert(zip.end(), directory.begin(), directory.end());
    add(zip, 0x06054b50, 4), add(zip, 0, 4), add(zip, 2, 2), add(zip, 2, 2), add(zip, directory.size(), 4), add(zip, at, 4);
    add(zip, 7, 2);
    for (const char c : std::string("comment")) zip.push_back(c);
    return std::make_shared<Bytes>(zip);
}

static Bytes some_disk(unsigned seed) {
    Bytes b(901120);
    for (size_t i = 0; i < b.size(); i++) b[i] = i / 7 * seed >> (i % 3000 < 1500 ? 2 : 11);
    return b;
}

static void test_zip() {
    const Bytes one = some_disk(77777), two = some_disk(99991), three = some_disk(12347);
    FakeCard card;
    card.state = Card::State::kReady;
    card.folders["/"] = {{"T", 0, true}};
    auto &files = card.files;
    files["/T/X (Disk 1 of 3).zip"] = make_zip("dir/X1.adf", one);
    files["/T/X (Disk 2 of 3).zip"] = make_zip("X2.ADF", two);
    files["/T/X (Disk 3 of 3).zip"] = make_zip("X3.adf", three, true);
    files["/T/Text.zip"] = make_zip("a.txt", one);
    files["/T/Short.zip"] = std::make_shared<Bytes>(files["/T/X (Disk 1 of 3).zip"]->begin(), files["/T/X (Disk 1 of 3).zip"]->end() - 9000);
    files["/T/Broken.zip"] = std::make_shared<Bytes>(*files["/T/X (Disk 1 of 3).zip"]);
    (*files["/T/Broken.zip"])[files["/T/Broken.zip"]->size() / 2] ^= 0x10;
    files["/T/Junk.zip"] = std::make_shared<Bytes>(3000, 'P');
    files["/T/Tiny.zip"] = std::make_shared<Bytes>(5, 'P');
    files["/T/Plain.adf"] = std::make_shared<Bytes>(two);
    const auto originals = files;
    for (const auto &[path, data] : files) card.folders["/T"].push_back({path.substr(3), (uint32_t)data->size(), false});
    const std::string kU = "/iGotek/Unpacked/T/X (Disk ";
    const auto unpacked = [&] { int n = 0; for (const auto &f : files) n += f.first.starts_with("/iGotek/Unpacked"); return n; };
    const auto path = [](int n) { return "/T/X (Disk " + std::to_string(n) + " of 3).zip"; };

    Link link;
    DiskService disks(link);
    Library lib(card, disks);
    std::string saved;
    const auto save = [&](const std::string &p, bool) { saved = p; };
    lib.remember("", false, save);
    lib.check_card();
    lib.open_folder("/T");
    CHECK(names(*lib.view().folder) == "Broken|Junk|Plain|Short|Text|Tiny|X|");
    // What the Gotek sees: where the disks begin on the stick
    const auto find = [&](const Bytes &disk) {
        Bytes piece(4096);
        for (size_t s = 0; s + 8 <= disks.sector_count(); s++)
            if (disks.ready(s, 8) && disks.read(s, piece.data(), 8) && std::equal(piece.begin(), piece.end(), disk.begin())) return s;
        return (size_t)0;
    };

    lib.insert(path(1));
    LibraryView v = lib.view();
    CHECK(v.error.empty() && v.drive_path == path(1) && v.drive_folder == "/T" && !v.changed && saved == path(1));
    CHECK(disks.state().disks == std::vector<std::string>({"X (Disk 1 of 3).adf", "X (Disk 2 of 3).ADF", "X (Disk 3 of 3).adf"}));
    CHECK(unpacked() == 1 && *files[kU + "1 of 3).adf"] == one);
    // The Gotek wants the last one: this one is next
    const size_t first = find(one);
    CHECK(first && !disks.ready(first + 2 * (901120 / 512), 8));
    for (int i = 0; i < 400 && unpacked() < 2; i++) lib.poll();
    CHECK(files.count(kU + "3 of 3).adf") && !files.count(kU + "2 of 3).ADF"));
    while (lib.poll()) {}
    CHECK(unpacked() == 3 && *files[kU + "2 of 3).ADF"] == two && *files[kU + "3 of 3).adf"] == three && find(two) && find(three));
    lib.step(1);
    CHECK(disks.state().current == 1 && !lib.view().changed);
    while (lib.poll()) {}
    CHECK(lib.view().drive_path == path(2) && saved == path(2));

    // The Amiga writes to the second one: it stays, the others go
    const Bytes written(1024, 0xa5);
    CHECK(disks.write(find(two) + 100, written.data(), 2));
    while (lib.poll()) {}
    CHECK(lib.view().changed);
    lib.insert("/T/Plain.adf");
    lib.insert("/T/Plain.adf");        // does not wait
    CHECK(lib.view().drive_path == "/T/Plain.adf" && unpacked() == 1 && files.count(kU + "2 of 3).ADF"));
    Bytes changed = two;
    std::copy(written.begin(), written.end(), changed.begin() + 100 * 512);
    CHECK(*files[kU + "2 of 3).ADF"] == changed);

    // These do not go in, and leave nothing behind
    for (const char *bad : {"Text", "Short", "Broken", "Junk", "Tiny"}) {
        lib.insert(std::string("/T/") + bad + ".zip");
        v = lib.view();
        CHECK(v.error == std::string(bad) + ".zip" && v.drive_path == "/T/Plain.adf" && v.inserting.empty() && unpacked() == 1);
    }
    card.space = 500000;
    lib.insert(path(1));
    CHECK(!lib.view().error.empty() && unpacked() == 1);
    card.space = 100 << 20;

    // After a restart the change is still there, and noticed
    lib.insert(path(2));
    lib.prepare_restart();
    CHECK(unpacked() == 2 || unpacked() == 1);
    for (const bool pulled : {false, true}) {
        Link link;
        DiskService disks(link);
        Library lib(card, disks);
        lib.remember(path(2), false, save);
        lib.check_card();
        CHECK(disks.state().current == 1);
        while (lib.poll()) {}
        CHECK(lib.view().changed && unpacked() == 3 && *files[kU + "2 of 3).ADF"] == changed);
        if (pulled) {
            card.state = Card::State::kMissing;
            lib.check_card();
            CHECK(disks.state().current < 0);
            card.state = Card::State::kReady;
            lib.check_card();
            while (lib.poll()) {}
            CHECK(lib.view().changed && disks.state().current == 1);
            // The ZIP file has the original
            CHECK(lib.restore_original());
            while (lib.poll()) {}
            CHECK(!lib.view().changed && disks.state().current == 1 && *files[kU + "2 of 3).ADF"] == two);
            // Out with a Gotek that does not know our requests, and in again
            lib.eject();
            CHECK(unpacked() == 0 && disks.state().current < 0);
            lib.insert(path(3));
            CHECK(disks.state().current == 2 && unpacked() == 1);
            lib.insert(path(1));       // while the others are still to come
            while (lib.poll()) {}
            CHECK(disks.state().current == 0 && unpacked() == 3);
            lib.insert("/T/Plain.adf");
            CHECK(unpacked() == 0);
        } else {
            lib.prepare_restart();
        }
    }
    for (const auto &[path, data] : originals) CHECK(files.count(path) && *files[path] == *data);
}

static void test_rows() {
    Folder f;
    f.path = "/G";
    for (const char *n : {"B (1990)(X)(Disk 1 of 2).adf", "B (1990)(X)(Disk 2 of 2).adf", "B (1990)(X)(Disk 1 of 2)[a].adf",
                          "B (1990)(X)(Disk 2 of 2)[a].adf", "B (1991)(Y).adf", "b.adf", "B 2 (1992).adf", "Big.adf", "Éa.adf", "7 Up (1990).adf"})
        CHECK(f.files.add(n, 901120, false));
    f.files.add("Zoo", 0, true);
    f.files.sort();
    f.make_rows();
    CHECK(names(f) == "Zoo/|7 Up|B>|B 2|Big|Éa|");
    size_t at = f.row_of("B");
    CHECK(f.row(at).name == "B" && f.row(at).versions == 4 && f.row_of("big") == f.rows() - 2);
    const Folder game = f.only("B", false);
    CHECK(game.rows() == 5 && game.row(4).tap == FolderRow::Tap::kAllFiles);
    int sets = 0;
    for (size_t i = 0; i < 4; i++) sets += game.row(i).disks == 2;
    CHECK(sets == 2);
    // Only the version in the drive is marked, whichever of its disks that is
    int here = 0;
    for (size_t i = 0; i < 4; i++) here += game.row(i, "/G/B (1990)(X)(Disk 2 of 2)[a].adf").here;
    CHECK(here == 1 && f.row(at, "/G/B (1990)(X)(Disk 2 of 2)[a].adf").here && !f.row(at, "/H/B (1991)(Y).adf").here);
    CHECK(f.only("B", true).rows() == 6 && f.only("Nothing", false).rows() == 0);
    CHECK(f.letters().empty());

    for (int i = 0; i < 60; i++) f.files.add("M" + std::to_string(i) + ".adf", 1, false);
    f.files.sort();
    f.make_rows();
    const auto letters = f.letters();
    CHECK(letters.size() == Folder::kLetters + 1 && letters[0] == 0 && f.row(letters[2]).name.starts_with("B"));
    CHECK(f.row(letters[13]).name == "M0" && letters[3] == letters[13] && f.row(letters[14]).name == "Éa");
}

// More than what is read in one go
static void test_large_folder() {
    Link link;
    DiskService disks(link);
    disks.set_write_pause(std::chrono::milliseconds(0));
    FakeCard card;
    card.state = Card::State::kReady;
    card.folders["/"] = {{"T", 0, true}};
    auto &t = card.folders["/T"];
    for (int i = 0; i < 1500; i++) {
        const std::string n = "Game " + std::string(1, 'A' + i * 7 % 26) + std::to_string(i * 977 % 1500) + " (1990)(Disk ";
        for (int d = 1; d <= 2; d++) t.push_back(file(n + std::to_string(d) + " of 2).adf"));
    }
    const auto all = [&](const Folder &f) { return names(f.files.entries(0, f.files.size())); };
    for (size_t i = 0; i < t.size(); i++) t[i].place = 64 + i * 320;
    auto sorted = t;
    tidy(sorted);
    const std::string game = t[2001].name, title = game_title(game);
    std::string list;
    {
        Library lib(card, disks);
        lib.check_card();
        lib.open_folder("/T");
        // The first ones are there at once, in order
        auto f = lib.view().folder;
        CHECK(f->reading && f->rows() > 0 && f->files.size() < 3000);
        for (size_t i = 1; i < f->files.size(); i++) CHECK(!f->files.before(i, i - 1));
        while (lib.poll()) {}
        f = lib.view().folder;
        CHECK(!f->reading && f->rows() == 1500 && all(*f) == names(sorted));
        for (const auto &[path, data] : card.files)
            if (path.starts_with(Library::kLists)) { CHECK(list.empty()); list = path; }
        CHECK(!list.empty());
        lib.insert("/T/" + game);
        CHECK(card.places["/T/" + game] == t[2001].place && card.places["/T/" + t[2000].name] == t[2000].place);
        card.places.clear();
    }
    const Bytes saved = *card.files[list];
    {
        // Another start: a disk goes in without reading the folder, with its set
        Library lib(card, disks);
        lib.check_card();
        const auto hidden = std::move(card.folders["/T"]);
        card.folders.erase("/T");
        lib.insert("/T/" + game);
        CHECK(lib.view().error.empty() && disks.state().disks.size() == 2 && disks.state().current == 1);
        CHECK(card.places["/T/" + game] == hidden[2001].place && card.places["/T/" + hidden[2000].name] == hidden[2000].place);
        card.folders["/T"] = hidden;
        // Meanwhile somebody has changed the folder
        card.folders["/T"].push_back(file("Aaa.adf"));
        lib.open_folder("/T");
        while (lib.view().folder->reading) CHECK(lib.poll());
        CHECK(lib.view().folder->rows() == 1500);
        while (lib.poll()) {}
        CHECK(lib.view().folder->rows() == 1501 && lib.view().folder->row(0).name == "Aaa");
        CHECK(*card.files[list] != saved);
        lib.open_folder("/T", title);
        CHECK(lib.view().folder->files.size() == 2);
        lib.add_file("/T/Zzz.adf", 901120);
        lib.open_folder("/T");
        CHECK(lib.view().folder->rows() == 1502);
    }
    {
        // A single disk does not wait for a folder that was never read
        Library lib(card, disks);
        lib.check_card();
        card.files["/U/Single (1990).adf"] = std::make_shared<Bytes>(901120);
        lib.insert("/U/Single (1990).adf");
        CHECK(lib.view().error.empty() && disks.state().disks.size() == 1);
    }
    // Damaged, cut off or of something else: the folder itself counts
    for (int kind = 0; kind < 4; kind++) {
        Bytes bad = saved;
        if (kind == 0) bad[bad.size() / 3] ^= 1;
        if (kind == 1) bad.resize(bad.size() / 2);
        if (kind == 2) bad[33] = 'X';
        if (kind == 3) bad.resize(7);
        card.files[list] = std::make_shared<Bytes>(bad);
        Library lib(card, disks);
        lib.check_card();
        lib.open_folder("/T");
        while (lib.poll()) {}
        CHECK(lib.view().folder->rows() == 1501 && !lib.view().folder->failed);
        CHECK(*card.files[list] != bad);
    }
    // The card cannot be read to the end of the folder: show what there is, and say so
    for (const size_t n : {2000, 20, 0}) {
        card.files.erase(list);
        card.cut["/T"] = n;
        Library lib(card, disks);
        lib.check_card();
        lib.open_folder("/T");
        while (lib.poll()) {}
        const auto f = lib.view().folder;
        CHECK(!f->reading && f->cut_off == (n > 0) && f->failed == !n && (f->rows() > 0) == (n > 0));
        if (n) CHECK(f->only(f->row(f->rows() - 1).game, false).cut_off);
        CHECK(!card.files.count(list));
    }
    card.cut.clear();
    card.files[list] = std::make_shared<Bytes>(saved);
    // The search goes through it, too
    Library lib(card, disks);
    lib.check_card();
    std::vector<FolderRow> found;
    lib.search(title, found);
    while (lib.poll()) {}
    CHECK(lib.search(title, found) && !found.empty() && found[0].name == title && found[0].disks == 2);
    // The card goes while it is being read
    Library other(card, disks);
    card.files.erase(list);
    other.check_card();
    other.open_folder("/T");
    CHECK(other.view().folder->reading);
    card.state = Card::State::kMissing;
    other.check_card();
    CHECK(!other.poll() && other.view().folder->rows() == 0);
}

int main() {
    test_rows();
    test_large_folder();
    test_zip();
    test_versions();
    test_protected_image();
    test_backup_and_memory();
    test_names();
    test_order_and_sets();
    test_library();
    test_restore();
    test_eject();
    test_lists_and_search();
    std::puts("library: all tests passed");
}
