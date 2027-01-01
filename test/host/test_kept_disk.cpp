#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>

#include "igotek/amiga_disk.h"
#include "igotek/kept_disk.h"

using namespace igotek;
using Problem = KeptDiskView::Problem;
using Bytes = std::vector<uint8_t>;

#define CHECK(x) ((x) ? (void)0 : (std::printf("%s:%d: %s\n", __FILE__, __LINE__, #x), std::exit(1)))

// Flash that may lose its power in the middle of any operation
struct FakeFlash : Flash {
    Bytes data = Bytes(240 * kBlock, 0x5a);    // whatever was there before
    std::vector<int> erased = std::vector<int>(240);
    int left = -1;                     // operations until the power goes, -1: never
    int operations = 0;
    bool dead = false, broken = false;
    std::mt19937 random{1};
    uint32_t size() const override { return data.size(); }
    // How much of the last operation happens
    size_t part(size_t n) {
        operations++;
        if (dead) return 0;
        if (left < 0 || left--) return n;
        dead = true;
        const int how = random() % 4;
        return how == 0 ? 0 : how == 1 ? n : random() % (n + 1);
    }
    bool erase(uint32_t at) override {
        CHECK(at % kBlock == 0 && at < data.size());
        if (broken) return false;
        erased[at / kBlock]++;
        const size_t n = part(kBlock);
        // Half erased is anything
        for (size_t i = 0; i < kBlock && !(dead && !n); i++) data[at + i] = i < n || !dead ? 0xff : data[at + i] | random();
        return !dead;
    }
    bool write(uint32_t at, const uint8_t *p, size_t n) override {
        CHECK(at + n <= data.size());
        if (broken) return false;
        const size_t done = part(n);
        for (size_t i = 0; i < done; i++) {
            CHECK((data[at + i] & p[i]) == p[i]);      // was it erased?
            data[at + i] &= p[i];
        }
        return !dead;
    }
    bool read(uint32_t at, uint8_t *p, size_t n) override {
        CHECK(at + n <= data.size());
        std::memcpy(p, &data[at], n);
        return !dead;
    }
};

struct Board {
    Bytes memory = Bytes(KeptDisk::kMaxSize, 0xee);
    KeptDisk disk;
    explicit Board(Flash &flash) : disk(flash, memory.data()) {}
};

static Bytes content(KeptDisk &d) {
    const auto s = d.store();
    CHECK(s);
    Bytes b(s->size());
    CHECK(s->read(0, b.data(), b.size()));
    return b;
}
static Bytes noise(size_t n, int seed) {
    std::mt19937 r(seed);
    Bytes b(n);
    for (auto &x : b) x = r();
    return b;
}
static void upload(KeptDisk &d, const std::string &name, const Bytes &b) {
    CHECK(d.begin(name, b.size()) && !d.store());
    for (size_t at = 0; at < b.size(); at += 8192) CHECK(d.receive(&b[at], std::min<size_t>(8192, b.size() - at)));
    CHECK(!d.receive(b.data(), 1) && d.finish());
}

static void test_basics() {
    FakeFlash flash;
    const Bytes one = noise(kAmigaDiskSize, 1), two = noise(KeptDisk::kMaxSize, 2);
    {
        Board b(flash);
        CHECK(!b.disk.load() && !b.disk.store() && b.disk.view().problem == Problem::kNone);
        CHECK(!b.disk.begin("Big.adf", KeptDisk::kMaxSize + 1) && !b.disk.begin("", 512) && !b.disk.begin(std::string(256, 'x'), 512));
        upload(b.disk, "One.adf", one);
        CHECK(!b.disk.view().saved && b.disk.view().name == "One.adf");
        CHECK(content(b.disk) == one && b.disk.save() && b.disk.view().saved);
    }
    {
        Board b(flash);
        CHECK(b.disk.load() && content(b.disk) == one);
        CHECK((b.disk.view() == KeptDiskView{.name = "One.adf", .size = kAmigaDiskSize}));
        // One that does not arrive changes nothing
        CHECK(b.disk.begin("Two.adf", two.size()) && b.disk.receive(two.data(), 5000) && !b.disk.finish());
        b.disk.poll(100000);
        CHECK(b.disk.load() && content(b.disk) == one && b.disk.view().name == "One.adf");
        upload(b.disk, "Two.adf", two);
        CHECK(b.disk.save());
    }
    {
        Board b(flash);
        CHECK(b.disk.load() && content(b.disk) == two);
        // Not a multiple of a block
        upload(b.disk, "Small.adf", noise(1000, 3));
        CHECK(b.disk.save());
    }
    Board b(flash);
    CHECK(b.disk.load() && content(b.disk) == noise(1000, 3));
    uint8_t x[16] = {};
    CHECK(!b.disk.store()->write(990, x, 16) && !b.disk.store()->read(1001, x, 0) && b.disk.view().saved);
}

static void test_no_memory() {
    FakeFlash flash;
    KeptDisk d(flash, nullptr);
    CHECK(!d.load() && !d.begin("One.adf", 512) && !d.finish() && !d.store());
    d.make_blank();
    d.poll(100000);
    CHECK(d.save() && d.view().problem == Problem::kNoMemory && !flash.operations);
}

static void test_blank() {
    FakeFlash flash;
    Board b(flash);
    CHECK(!b.disk.load());
    b.disk.make_blank();
    CHECK(b.disk.view().saved && b.disk.store()->size() == kAmigaDiskSize);
    for (int64_t t = 0; t < 60000; t += 50) b.disk.poll(t);
    CHECK(b.disk.save() && !flash.operations);
    // From the first write on it is a disk like others
    const Bytes sector = noise(512, 4);
    CHECK(b.disk.store()->write(5120, sector.data(), 512) && !b.disk.view().saved);
    for (int64_t t = 60000; t < 90000; t += 50) b.disk.poll(t);
    CHECK(b.disk.view().saved && b.disk.view().changed);
    Board again(flash);
    CHECK(again.disk.load() && content(again.disk) == content(b.disk) && again.disk.view().changed);
}

// When it saves, and how it treats the flash
static void test_timing() {
    FakeFlash flash;
    Board b(flash);
    const Bytes one = noise(kAmigaDiskSize, 1);
    upload(b.disk, "One.adf", one);
    CHECK(b.disk.save());
    const auto store = b.disk.store();
    int64_t t = 1000;
    const Bytes track = noise(5632, 5);
    b.disk.poll(t);
    flash.operations = 0;
    // Never while the Amiga is writing a file
    for (; t < 5000; t += 50) {
        CHECK(store->write(t / 50 * 512, track.data(), 512));
        b.disk.poll(t);
    }
    CHECK(!flash.operations && !b.disk.view().saved);
    for (; t < 6000; t += 50) b.disk.poll(t);
    CHECK(!flash.operations);
    int most = 0;
    for (; t < 9000; t += 50) {
        const int before = flash.operations;
        b.disk.poll(t);
        most = std::max(most, flash.operations - before);
    }
    CHECK(b.disk.view().saved && most == 2);   // an erase and a write
    // But not for ever, if it never stops. That does not wear out the flash either
    const int all = flash.operations;
    for (int i = 0; i < 4 * 3600 * 20; i++, t += 50) {
        CHECK(store->write(880 * 512, track.data(), 512));
        b.disk.poll(t);
    }
    const int saves = (flash.operations - all) / 2;
    CHECK(saves > 1000 && saves < 4000);
    CHECK(*std::max_element(flash.erased.begin(), flash.erased.end()) < 200);
    for (int i = 0; i < 200; i++, t += 50) b.disk.poll(t);
    CHECK(b.disk.view().saved);
    // While the Gotek reads, there are pauses
    CHECK(store->write(0, track.data(), track.size()));
    uint8_t x[512];
    int steps = 0;
    for (int i = 0; i < 3000; i += 10, t += 10) {
        CHECK(store->read(0, x, 512));
        const int before = flash.operations;
        b.disk.poll(t);
        if (flash.operations != before) steps++, CHECK(i >= 1500);
    }
    CHECK(steps == 3 && b.disk.view().saved);
    // Only what was changed
    Board again(flash);
    CHECK(again.disk.load() && content(again.disk) == content(b.disk));
}

static void test_broken() {
    FakeFlash flash;
    Board b(flash);
    upload(b.disk, "One.adf", noise(kAmigaDiskSize, 1));
    flash.broken = true;
    CHECK(!b.disk.save() && b.disk.view().problem == Problem::kNotSaved && !b.disk.view().saved);
    int64_t t = 0;
    for (; t < 30000; t += 50) b.disk.poll(t);
    CHECK(!b.disk.view().saved && content(b.disk) == noise(kAmigaDiskSize, 1));
    flash.broken = false;
    for (; t < 60000; t += 50) b.disk.poll(t);
    CHECK(b.disk.view().saved && b.disk.view().problem == Problem::kNone);
}

// The power goes at every single operation, and at different places in it
static void test_power_loss() {
    const Bytes one = noise(kAmigaDiskSize, 1), two = noise(40 * 4096, 2);
    FakeFlash start;
    {
        Board b(start);
        upload(b.disk, "One.adf", one);
        CHECK(b.disk.save());
    }
    int lost = 0, incomplete = 0, old = 0, complete = 0;
    // A new disk
    for (int at = 0;; at++) {
        FakeFlash flash = start;
        flash.left = at, flash.random.seed(at);
        Board b(flash);
        CHECK(b.disk.load());
        upload(b.disk, "Two.adf", two);
        const bool saved = b.disk.save();
        CHECK(saved == !flash.dead);
        flash.dead = false, flash.left = -1;
        Board after(flash);
        if (after.disk.load()) {
            const auto v = after.disk.view();
            CHECK(v.problem == Problem::kNone);
            if (v.name == "One.adf") old++, CHECK(content(after.disk) == one && !saved);
            else complete++, CHECK(v.name == "Two.adf" && content(after.disk) == two);
        } else {
            lost++;
            CHECK(after.disk.view().problem == Problem::kLost && after.disk.view().lost == "Two.adf");
            after.disk.make_blank();
            CHECK(after.disk.view().problem == Problem::kLost && after.disk.view().lost == "Two.adf");
        }
        // And it goes on from there
        upload(after.disk, "Three.adf", two);
        CHECK(after.disk.save());
        Board last(flash);
        CHECK(last.disk.load() && last.disk.view().name == "Three.adf" && content(last.disk) == two);
        if (saved) break;
    }
    CHECK(lost > 70 && old && complete);
    // Changes: few, and more than there are free blocks. Several saves in a row, so
    // that it goes through all places for records
    for (const int blocks : {3, 60}) {
        old = complete = 0;
        for (int at = 0;; at++) {
            FakeFlash flash = start;
            flash.left = at, flash.random.seed(at);
            Board b(flash);
            CHECK(b.disk.load());
            Bytes before = one, now = one;
            bool saved = true;
            for (int round = 0; saved && round < (blocks == 3 ? 36 : 2); round++) {
                before = now;
                for (int i = 0; i < blocks; i++) {
                    const uint32_t place = (i * 3 + round) * 4096 + 512;
                    const Bytes sector = noise(512, round * 1000 + i);
                    std::copy(sector.begin(), sector.end(), &now[place]);
                    CHECK(b.disk.store()->write(place, sector.data(), 512));
                }
                saved = b.disk.save();
            }
            CHECK(saved == !flash.dead);
            flash.dead = false, flash.left = -1;
            Board after(flash);
            CHECK(after.disk.load() && after.disk.view().name == "One.adf");
            const Bytes found = content(after.disk);
            if (after.disk.view().problem == Problem::kIncomplete) incomplete++, CHECK(found != now && blocks > 16);
            else if (found == now) complete++;
            else old++, CHECK(found == before && !saved);
            // The next change makes it whole
            const Bytes sector = noise(512, 77);
            CHECK(after.disk.store()->write(0, sector.data(), 512) && after.disk.save());
            Board last(flash);
            CHECK(last.disk.load() && content(last.disk) == content(after.disk) && last.disk.view().problem == Problem::kNone);
            if (saved) break;
        }
        CHECK(old && complete);
        std::printf("%d blocks: old %d, new %d, marked incomplete %d\n", blocks, old, complete, incomplete);
    }
    CHECK(incomplete > 50);
}

int main() {
    test_basics();
    test_no_memory();
    test_blank();
    test_timing();
    test_broken();
    test_power_loss();
    std::puts("kept disk: all tests passed");
}
