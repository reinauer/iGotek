// Writes the virtual stick to a file, and shows what a Gotek wrote to it.
//   stick_tool make|make-other|make-ejected|show <image> [<file with FF.CFG lines> [<update for the Gotek>]]
#include <algorithm>
#include <cstdio>
#include <fstream>
#include <iterator>

#include "igotek/amiga_disk.h"
#include "igotek/disk_service.h"

using namespace igotek;

struct Store : ImageStore {
    std::vector<uint8_t> data = std::vector<uint8_t>(kAmigaDiskSize);
    uint32_t size() const override { return data.size(); }
    bool read(uint32_t at, uint8_t *p, size_t n) override { std::copy_n(&data[at], n, p); return true; }
    bool write(uint32_t at, const uint8_t *p, size_t n) override { std::copy_n(p, n, &data[at]); return true; }
};
struct File : Store {
    explicit File(const char *name) {
        std::ifstream f(name, std::ios::binary);
        data.assign(std::istreambuf_iterator<char>(f), {});
    }
};
struct Link : UsbLink { void connect() override {} void disconnect() override {} void pause() override {} };

int main(int argc, char **argv) {
    if (argc < 3) return 2;
    Link link;
    DiskService disks(link);
    auto store = std::make_shared<Store>();
    format_amiga_disk(store->data.data(), "iGotek");
    if (argc > 3) {
        std::ifstream cfg(argv[3], std::ios::binary);
        disks.set_gotek_config(std::string(std::istreambuf_iterator<char>(cfg), {}));
    }
    if (argc > 4) disks.offer_gotek_update(GotekUpdate{"test", std::make_shared<File>(argv[4])});
    const std::string what = argv[1];
    if (!disks.insert({{what == "make-other" ? "Another disk.adf" : "iGotek test disk.adf", store}}, 0, what == "make-ejected")) return 1;
    std::vector<uint8_t> all(disks.sector_count() * 512);
    if (!disks.read(0, all.data(), disks.sector_count())) return 1;
    if (what != "show") {
        std::ofstream(argv[2], std::ios::binary).write((const char *)all.data(), all.size());
        return 0;
    }
    // Only what the Gotek changed
    std::vector<uint8_t> after(all.size());
    std::ifstream(argv[2], std::ios::binary).read((char *)after.data(), after.size());
    for (size_t at = 0; at < all.size(); at += 512)
        if (!std::equal(&all[at], &all[at] + 512, &after[at]) && !disks.write(at / 512, &after[at], 1)) return 1;
    disks.poll();
    const auto s = disks.gotek();
    if (!s) { std::puts("no report"); return 0; }
    std::printf("version %s chip %s track %u side %u%s%s%s%s error %u\n", s->version.c_str(), s->chip.c_str(), s->track,
                s->side, s->selected ? " selected" : "", s->writing ? " writing" : "",
                s->direct_access ? " direct-access" : "", s->ejected ? " ejected" : "", s->error);
    std::fputs(to_ff_cfg(s->settings).c_str(), stdout);
}
