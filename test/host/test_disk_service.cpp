#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <functional>
#include <thread>

#include "igotek/amiga_disk.h"
#include "igotek/disk_service.h"

using namespace igotek;

#define CHECK(x) do { if (!(x)) { std::printf("%s:%d: %s\n", __FILE__, __LINE__, #x); std::exit(1); } } while (0)

struct Store : ImageStore {
    std::vector<uint8_t> data = std::vector<uint8_t>(kAmigaDiskSize);
    uint32_t size() const override { return data.size(); }
    bool read(uint32_t at, uint8_t *p, size_t n) override { std::memcpy(p, &data[at], n); return true; }
    bool write(uint32_t at, const uint8_t *p, size_t n) override { std::memcpy(&data[at], p, n); return true; }
};

struct Link : UsbLink {
    std::string log;
    void connect() override { log += '+'; }
    void disconnect() override { log += '-'; }
    void pause() override { pauses++; if (gotek) gotek(); }
    int pauses = 0;
    std::function<void()> gotek;       // what it does meanwhile
};

// Overwrites the content of IMAGE_A.CFG in place, as if the Gotek had done it
static void gotek_selects(DiskService &s, const std::string &from, const std::string &to) {
    std::vector<uint8_t> b(512);
    for (uint32_t i = 0; i < s.sector_count(); i++) {
        CHECK(s.read(i, b.data(), 1));
        if (from.size() != to.size() || std::memcmp(b.data(), from.data(), from.size()) || b[from.size()]) continue;
        std::memcpy(b.data(), to.data(), to.size());
        CHECK(s.write(i, b.data(), 1));
        return;
    }
    CHECK(!"not found");
}

static void test_service() {
    Link link;
    DiskService s(link);
    std::vector<DriveState> seen;
    s.add_listener([&](const DriveState &d) { CHECK(d == s.state()); seen.push_back(d); });
    CHECK(s.state().current == -1 && s.sector_count() == 0);
    uint8_t sector[512];
    CHECK(!s.read(0, sector, 1) && !s.write(100, sector, 1));

    auto store = std::make_shared<Store>();
    CHECK(s.insert({{"Game 1.adf", store}, {"Game 2.adf", store}}, 1));
    CHECK(link.log == "-+" && seen.size() == 1 && seen[0].current == 1);
    CHECK(s.sector_count() > 0 && s.read(0, sector, 1));

    // Refused inserts leave everything as it is
    CHECK(!s.insert({}, 0));
    CHECK(!s.insert({{"Game 1.adf", store}}, 1));
    CHECK(!s.insert({{"a:b.adf", store}}, 0));
    CHECK(link.log == "-+" && seen.size() == 1 && s.state().disks.size() == 2);

    s.poll();
    CHECK(seen.size() == 1);
    gotek_selects(s, "Game 2.adf", "Game 1.adf");
    s.poll();
    s.poll();
    CHECK(seen.size() == 2 && s.state().current == 0 && link.log == "-+");
    gotek_selects(s, "Game 1.adf", "Nonsense!!");
    s.poll();
    CHECK(seen.size() == 2 && s.state().current == 0);

    // An update for the Gotek is there from the next time the stick is plugged in
    auto has = [&](const std::string &text) {
        std::vector<uint8_t> all(s.sector_count() * 512);
        CHECK(s.read(0, all.data(), s.sector_count()));
        return std::string_view((char *)all.data(), all.size()).find(text) != std::string_view::npos;
    };
    link.log.clear();
    s.offer_gotek_update(GotekUpdate{"3.44-x", store});
    CHECK(!has("AUTOUPDTCFG") && link.log.empty());
    CHECK(s.plug_in_again() && link.log == "-+" && s.state().current == 0 && s.state().disks.size() == 2);
    CHECK(has("AUTOUPDTCFG") && has("UPD") && has("3.44-x"));
    CHECK(!has("FF_GO") && !old_update_file(store));

    // An old bootloader gets the part it knows, but never a broken one
    auto make = [](uint32_t chip, uint32_t start, uint32_t size) {
        auto f = std::make_shared<Store>();
        f->data.assign(200, 0);
        auto put = [&](size_t at, uint32_t n) { for (int i = 0; i < 4; i++) f->data[at + i] = (uint8_t)(n >> 8 * i); };
        std::copy_n("FFUP", 4, f->data.begin());
        put(4, 12), put(8, 2);
        put(12, 4), put(16, 40), put(20, 60);
        put(24, chip), put(28, start), put(32, size);
        std::copy_n("Firmware", 8, f->data.begin() + 100);
        std::copy_n("FY", 2, f->data.begin() + 176);
        return f;
    };
    const auto old = old_update_file(make(1, 100, 80));
    uint8_t text[8];
    CHECK(old && old->size() == 80 && old->read_only() && old->read(0, text, 8) && !std::memcmp(text, "Firmware", 8));
    CHECK(old && !old->read(76, text, 8) && !old->write(0, text, 1));
    CHECK(!old_update_file(make(2, 100, 80)) && !old_update_file(make(1, 100, 84)));
    CHECK(!old_update_file(make(1, 100, 101)) && !old_update_file(make(1, 0xfffffff0, 80)) && !old_update_file(make(1, 100, 0)));
    s.offer_gotek_update(GotekUpdate{"3.44-x", make(1, 100, 80)});
    CHECK(s.plug_in_again() && has("FF_GO") && has("Firmware"));
    s.offer_gotek_update(std::nullopt);
    CHECK(s.plug_in_again() && !has("AUTOUPDTCFG"));
    link.log = "-+";
    seen.resize(2);

    // No FF.CFG unless there are settings, or the Gotek would lose its own
    auto on_stick = [&](const std::string &text) {
        std::vector<uint8_t> all(s.sector_count() * 512);
        CHECK(s.read(0, all.data(), s.sector_count()));
        return std::string_view((char *)all.data(), all.size()).find(text) != std::string_view::npos;
    };
    CHECK(!on_stick("FF      CFG"));
    s.set_gotek_config("step-volume = 10\r\n");
    CHECK(s.insert({{"Game 1.adf", store}}, 0) && seen.size() == 3);
    CHECK(on_stick("FF      CFG") && on_stick("step-volume = 10\r\n") && on_stick("image-on-startup = last"));

    // A report from the Gotek: settings first, then the status which refers to them
    CHECK(!s.gotek() && !s.change_gotek_settings({{"step-volume", "3"}}));
    std::string all;
    size_t link_at = 0;
    const auto find_link = [&] {
        all.assign(s.sector_count() * 512, 0);
        CHECK(s.read(0, (uint8_t *)all.data(), s.sector_count()));
        link_at = all.find("USBLINK2");
        CHECK(link_at != std::string::npos && link_at % 512 == 0);
    };
    const auto send = [&](int sector, std::string text) {
        text.resize((text.size() / 512 + 1) * 512);
        CHECK(s.write(link_at / 512 + sector, (const uint8_t *)text.data(), text.size() / 512));
        s.poll();
    };
    const auto settings = [](const std::string &volume) {
        return "interface = amiga\nstep-volume = " + volume + "\nda-report-version = \"a = b\"\nnav-loop = no\n" +
               "new-option = " + std::string(700, 'x') + "\nlast = yes\n";      // more than a sector
    };
    find_link();
    CHECK(!s.gotek());
    send(2, settings("10"));
    CHECK(!s.gotek());
    send(1, "report = 5\nversion = 3.45\nnew-item = 1\ntrack = 79\nside = 1\nselected = yes\nwriting = yes\n"
            "ejected = no\nerror = 0\nuptime = 70\nreset = power\nsettings = 5\n");
    CHECK(s.gotek() && s.gotek()->track == 79 && s.gotek()->side == 1 && s.gotek()->selected);
    CHECK(s.gotek()->writing && !s.gotek()->ejected && s.gotek()->version == "3.45" && s.gotek()->connected);
    CHECK(s.gotek()->uptime == 70 && s.gotek()->reset == "power" && s.gotek()->settings.size() == 6);
    // Settings count once the status refers to them, not while they are written
    send(2, settings("7"));
    CHECK(s.gotek()->settings[1].second == "10");
    send(1, "report = 6\nsettings = 6\n");
    CHECK(s.gotek()->settings[1].second == "7" && s.gotek()->settings[2].second == "\"a = b\"");
    // The Gotek has restarted, and counts from 1 again
    send(2, settings("8"));
    send(1, "report = 1\nsettings = 1\n");
    CHECK(s.gotek()->settings[1].second == "8" && s.gotek()->settings[5].first == "last");

    const auto before = link.log.size();
    CHECK(!s.change_gotek_settings({{"no-such-setting", "1"}}));
    CHECK(!s.change_gotek_settings({{"host", "msx\r\ninterface = ibmpc"}}));
    CHECK(link.log.size() == before && !on_stick("interface = amiga\r\n"));
    CHECK(s.change_gotek_settings({{"step-volume", "3"}}) && link.log.substr(before) == "-+");
    CHECK(s.change_gotek_settings({{"nav-loop", "yes"}}) && s.state().current == 0);
    CHECK(on_stick("interface = amiga\r\n") && on_stick("step-volume = 3\r\n") && on_stick("nav-loop = yes\r\n"));
    CHECK(on_stick("\r\nlast = yes\r\n"));               // also those that we do not know
    CHECK(s.gotek_config().find("step-volume = 3\r\n") != std::string::npos && !s.gotek()->connected);
    // After a change of disk the settings are read again, whatever their number
    find_link();
    send(2, settings("4"));
    send(1, "report = 9\nsettings = 1\n");
    CHECK(s.gotek()->connected && s.gotek()->settings[1].second == "4");
    seen.resize(3);

    s.eject();
    s.eject();
    CHECK(seen.size() == 4 && s.state() == DriveState{} && s.sector_count() == 0);
}

static void test_eject() {
    Link link;
    DiskService s(link);
    std::vector<DriveState> seen;
    s.add_listener([&](const DriveState &d) { seen.push_back(d); });
    auto store = std::make_shared<Store>();
    const std::string one = "Game 1.adf", two = "Game 2.adf";
    const auto find = [&](const std::string &text) {
        std::string all(s.sector_count() * 512, 0);
        CHECK(s.read(0, (uint8_t *)all.data(), s.sector_count()));
        const size_t at = all.find(text);
        CHECK(at != std::string::npos && at % 512 == 0);
        return at / 512;
    };
    // Its sector must have been found before: the content changes
    size_t link_at = 0, name_at = 0;
    const auto insert = [&] {
        CHECK(s.insert({{one, store}, {two, store}}, 1));
        link_at = find("USBLINK2"), name_at = find(two);
        link.log.clear(), seen.clear(), link.pauses = 0;
    };
    const auto report = [&](const std::string &request, bool ejected) {
        std::string b = "report = 5\nversion = 3.45\n" + request + "ejected = " + (ejected ? "yes" : "no") + "\n";
        b.resize(512);
        CHECK(s.write(link_at + 1, (const uint8_t *)b.data(), 1));
    };
    const auto name = [&](std::string b) {
        const uint8_t size = b.size();
        b.resize(512);
        CHECK(s.write(name_at, (const uint8_t *)b.data(), 1));
        for (uint32_t i = 0; i < s.sector_count(); i++) {
            CHECK(s.read(i, (uint8_t *)b.data(), 1));
            const size_t entry = b.find("IMAGE_A CFG");
            if (entry == std::string::npos) continue;
            b[entry + 28] = size;
            CHECK(s.write(i, (const uint8_t *)b.data(), 1));
            return;
        }
        CHECK(!"not found");
    };
    const auto asked = [&] {
        char b[513] = {};
        CHECK(s.read(link_at, (uint8_t *)b, 1));
        return std::string(b);
    };

    // A Gotek that never reported, or does not know requests: unplug as ever
    insert();
    CHECK(!s.eject() && link.log == "-" && link.pauses == 0 && s.sector_count() == 0);
    insert();
    report("", false);
    CHECK(!s.eject() && link.log == "-" && link.pauses == 0);

    // It does it a little later
    insert();
    report("request = 0\n", false);
    link.gotek = [&] {
        if (link.pauses < 5) return;
        CHECK(asked() == "USBLINK2\nrequest = 1 eject\n");
        name(two + "\\EJ");
        report("request = 1\n", true);
    };
    CHECK(s.eject() && link.log.empty() && link.pauses == 5 && s.sector_count() > 0);
    CHECK(s.state() == DriveState{} && seen.size() == 1 && s.gotek()->connected && s.gotek()->ejected);
    link.gotek = nullptr;
    s.poll();
    CHECK(seen.size() == 1 && s.eject() && link.log.empty() && seen.size() == 1);
    // A Gotek that starts again may not say at once that it is ejected
    report("request = 1\n", false);
    s.poll();
    CHECK(seen.size() == 1);
    // Somebody puts the other disk back with its buttons
    name(one);
    report("request = 1\n", true);
    s.poll();
    CHECK(seen.size() == 1);
    report("request = 1\n", false);
    s.poll();
    CHECK(seen.size() == 2 && seen[1].current == 0 && seen[1].disks.size() == 2 && s.state() == seen[1] && link.log.empty());

    // The next request has another number. No answer: unplug
    CHECK(!s.eject() && link.log == "-" && link.pauses > 100 && s.state() == DriveState{} && s.sector_count() == 0);
    insert();
    report("request = 0\n", false);
    link.gotek = [&] { CHECK(asked() == "USBLINK2\nrequest = 3 eject\n"); report("request = 2\n", true); };
    CHECK(!s.eject() && link.log == "-");
    link.gotek = nullptr;

    // Ejected with its buttons before: nothing to ask for. And then for good
    insert();
    report("request = 0\n", true);
    CHECK(s.eject() && link.pauses == 0 && link.log.empty() && seen.size() == 1);
    CHECK(store.use_count() > 1);
    s.unplug();
    CHECK(link.log == "-" && store.use_count() == 1 && seen.size() == 1);
}

// Everything changes while the stick stays plugged in
static void test_reload() {
    Link link;
    DiskService s(link);
    std::vector<DriveState> seen;
    s.add_listener([&](const DriveState &d) { seen.push_back(d); });
    const auto filled = [](char c) { auto x = std::make_shared<Store>(); x->data.assign(kAmigaDiskSize, c); return x; };
    auto one = filled('1'), two = filled('2');
    const auto all = [&] {
        std::string b(s.sector_count() * 512, 0);
        CHECK(s.read(0, (uint8_t *)b.data(), s.sector_count()));
        return b;
    };
    const auto has = [&](const std::string &text) { return all().find(text) != std::string::npos; };
    // The Gotek
    size_t link_at = 0;
    int number = 0, reloads = 0;
    bool ejected = false, answers = true, back = true;
    std::string known = "0";
    const auto report = [&](const char *reload) {
        std::string b = "report = " + std::to_string(++number) + "\nversion = 3.45\nsettings = 1\nrequest = " + known +
                        "\nejected = " + (ejected ? "yes" : "no") + "\n" + reload;
        b.resize(512);
        CHECK(s.write(link_at + 1, (const uint8_t *)b.data(), 1));
    };
    const auto mount = [&] {
        link_at = all().find("USBLINK2") / 512;
        const std::string settings = ("step-volume = 1\n" + std::string(600, '\0')).substr(0, 512);
        CHECK(s.write(link_at + 2, (const uint8_t *)settings.data(), 1));
        ejected = false, known = "0";
        report("reload = no\n");
    };
    link.gotek = [&] {
        if (link.log.ends_with('-') || !answers) return;
        if (!s.gotek()->connected) { if (back) mount(); return; }
        char b[513] = {};
        CHECK(s.read(link_at, (uint8_t *)b, 1));
        const std::string text = b;
        if (text.size() < 20) return;
        const size_t at = text.find(" = ") + 3, end = text.find(' ', at);
        if (known == text.substr(at, end - at)) return;
        known = text.substr(at, end - at);
        if (text.substr(end) == " eject\n") ejected = true, report("reload = no\n");
        else {
            CHECK(ejected && text.substr(end) == " reload\n");
            const bool was_one = has(std::string(512, '1'));
            report("reload = yes\n");
            // It is there at once
            reloads++;
            CHECK(has(std::string(512, '1')) != was_one || has("step-volume = 3"));
        }
    };
    const auto start = [&] {
        CHECK(s.insert({{"One.adf", one}}, 0));
        mount();
        link.log.clear(), seen.clear(), reloads = 0;
    };
    start();
    CHECK(s.insert({{"Two.adf", two}}, 0) && link.log.empty() && reloads == 1);
    CHECK(seen.size() == 1 && seen[0] == s.state() && s.state().disks[0] == "Two.adf" && !s.gotek()->connected);
    CHECK(one.use_count() == 1 && has("Two.adf") && !has("One.adf"));
    // Right after that: waits until the Gotek is back
    CHECK(s.insert({{"One.adf", one}}, 0) && link.log.empty() && reloads == 2 && s.state().disks[0] == "One.adf");
    // Ejected before, and settings
    link.gotek();
    CHECK(s.eject() && s.insert({{"Two.adf", two}}, 0) && link.log.empty() && reloads == 3);
    link.gotek();
    CHECK(s.change_gotek_settings({{"step-volume", "3"}}) && link.log.empty() && reloads == 4 && has("step-volume = 3"));
    // But not while the Amiga writes
    link.gotek();
    s.set_write_pause(std::chrono::milliseconds(60));
    CHECK(s.write(all().find(std::string(512, '2')) / 512, (const uint8_t *)std::string(512, 'x').data(), 1) && s.just_written());
    CHECK(s.plug_in_again() && s.change_gotek_settings({{"step-volume", "3"}}));
    s.poll();
    CHECK(reloads == 4);
    std::this_thread::sleep_for(std::chrono::milliseconds(80));
    s.poll();
    CHECK(reloads == 5 && link.log.empty());
    s.poll();
    CHECK(reloads == 5);
    // It does not come back, or does not answer: unplug as ever
    back = false;
    CHECK(s.insert({{"One.adf", one}}, 0) && link.log == "-+" && s.state().disks[0] == "One.adf");
    back = true;
    start();
    answers = false;
    CHECK(s.insert({{"Two.adf", two}}, 0) && link.log == "-+" && s.state().disks[0] == "Two.adf" && one.use_count() == 1);
    // One without this
    mount();
    report("");
    link.log.clear(), link.pauses = 0;
    CHECK(s.insert({{"One.adf", one}}, 0) && link.log == "-+" && !link.pauses);

    // An update with a new bootloader is not offered as one that needs no buttons
    auto update = std::make_shared<Store>();
    s.offer_gotek_update(GotekUpdate{"3.45", update});
    CHECK(s.plug_in_again() && has("AUTOUPDTCFG") && !updates_bootloader(update));
    for (const size_t at : {(size_t)4090, (size_t)0, (size_t)8192, (size_t)kAmigaDiskSize - 16}) {
        update->data.assign(kAmigaDiskSize, 0);
        std::copy_n("New Bootloader..", 16, update->data.begin() + at);
        CHECK(updates_bootloader(update));
    }
    CHECK(s.plug_in_again() && !has("AUTOUPDTCFG") && has("UPD"));
}

// Ours says which chip it runs on. Before, it only said which firmware it needs
static void test_chip() {
    const auto chip = [](const std::string &lines) {
        std::string file = new_link_file();
        const std::string report = "report = 1\nversion = 1\n" + lines;
        const auto s = parse_link_file(file.replace(512, report.size(), report));
        CHECK(s);
        return s->chip;
    };
    CHECK(chip("mcu = stm32f105\nchip = AT32F415\n") == "AT32F415");
    CHECK(chip("mcu = stm32f105\n") == "STM32F105 or AT32F415");
    CHECK(chip("mcu = at32f435\n") == "AT32F435");
    CHECK(chip("").empty());
}

int main(int argc, char **argv) {
    test_chip();
    test_service();
    test_reload();
    test_eject();
    std::vector<uint8_t> disk(kAmigaDiskSize);
    format_amiga_disk(disk.data(), "iGotek: a/b and a name that is too long");
    CHECK(disk[880 * 512 + 432] == 30 && !std::memcmp(&disk[880 * 512 + 433], "iGotek ab and", 13));
    format_amiga_disk(disk.data(), "iGotek");
    if (argc > 1) std::ofstream(argv[1], std::ios::binary).write((const char *)disk.data(), disk.size());
    std::puts("disk service: all tests passed");
}
