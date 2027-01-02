#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <string>
#include <vector>

#include "igotek/disk_screen.h"
#include "igotek/look.h"
#include "igotek/main_screen.h"
#include "igotek/settings_screen.h"
#include "igotek/setup_screen.h"

using namespace igotek;

static std::vector<uint8_t> frame(480 * 320 * 2);
static lv_point_t finger;
static bool touching;

#define CHECK(x) do { if (!(x)) { std::printf("%d: %s\n", __LINE__, #x); std::exit(1); } } while (0)

static void run() { for (int i = 0; i < 10; i++) { lv_tick_inc(20); lv_timer_handler(); } }

static void save(const std::string &path) {
    run();
    std::ofstream f(path, std::ios::binary);
    f << "P6 " << lv_display_get_horizontal_resolution(nullptr) << " " << lv_display_get_vertical_resolution(nullptr) << " 255\n";
    for (size_t i = 0; i < frame.size(); i += 2) {
        const unsigned c = frame[i] | frame[i + 1] << 8;
        const char rgb[] = {(char)((c >> 11) * 255 / 31), (char)((c >> 5 & 63) * 255 / 63), (char)((c & 31) * 255 / 31)};
        f.write(rgb, 3);
    }
}

int main(int argc, char **argv) {
    const std::string out = argc > 1 ? argv[1] : ".";
    gel = argc > 2 && std::string(argv[2]) == "gel";
    lv_init();
    lv_display_t *d = lv_display_create(480, 320);
    lv_display_set_color_format(d, LV_COLOR_FORMAT_RGB565);
    lv_display_set_buffers(d, frame.data(), nullptr, frame.size(), LV_DISPLAY_RENDER_MODE_DIRECT);
    lv_display_set_flush_cb(d, [](lv_display_t *x, const lv_area_t *, uint8_t *) { lv_display_flush_ready(x); });
    lv_indev_t *touch = lv_indev_create();
    lv_indev_set_type(touch, LV_INDEV_TYPE_POINTER);
    lv_indev_set_read_cb(touch, [](lv_indev_t *, lv_indev_data_t *data) {
        data->point = finger;
        data->state = touching ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
    });

    std::string calls;
    lv_obj_t *main_page = lv_screen_active(), *settings = lv_obj_create(nullptr);
    MainScreen screen(main_page, {
        .open_folder = [&](const std::string &p, const std::string &g, bool all) {
            calls += "open " + p + (g.empty() ? "" : " game " + g) + (all ? " all" : "") + ";"; },
        .insert = [&](const std::string &p) { calls += "insert " + p + ";"; },
        .step = [&](int by) { calls += "step " + std::to_string(by) + ";"; },
        .eject = [&] { calls += "eject;"; },
        .insert_test_disk = [&] { calls += "test;"; },
        .open_list = [&](LibraryView::List l) { calls += "list " + std::to_string((int)l) + ";"; },
        .settings = [&] { lv_screen_load(settings); },
        .disk_page = [&] { calls += "disk;"; },
        .search_page = [&] { calls += "search;"; }});
    const SettingsCalls settings_calls = {
        .set_up_wifi = [&] { calls += "wifi;"; },
        .turn = [&] { calls += "turn;"; },
        .set_gel = [&](bool on) { calls += on ? "gel;" : "amiga;"; },
        .update = [&](SettingsCalls::Update u) { calls += "update " + std::to_string((int)u) + ";"; },
        .install_mode = [&] { calls += "install;"; },
        .change_gotek = [&](const GotekSettings &s) { for (const auto &[n, v] : s) calls += n + "=" + v + ";"; },
        .back = [&] { lv_screen_load(main_page); },
        .gotek_page = [&] { calls += "gotek;"; }};
    SettingsScreen settings_screen(settings, "81e9c20", settings_calls);
    const auto tap = [&](int x, int y) {
        calls.clear();
        finger = {x, y}; touching = true; run(); touching = false; run();
        return calls;
    };
    const auto swipe = [&](int from, int to) {
        calls.clear();
        finger = {300, from}; touching = true; run();
        for (int i = 1; i <= 5; i++) { finger.y = from + (to - from) * i / 5; lv_tick_inc(20); lv_timer_handler(); }
        touching = false; lv_tick_inc(20); lv_timer_handler();
    };

    View v;
    v.library.folder = std::make_shared<Folder>();
    screen.update(v);
    save(out + "/no_card.ppm");
    CHECK(tap(80, 280) == "test;" && tap(300, 100).empty());
    v.library.card = Card::State::kUnreadable;
    screen.update(v);
    save(out + "/unreadable.ppm");

    const auto folder = [&](const std::string &path, std::vector<CardEntry> entries) {
        auto f = std::make_shared<Folder>();
        f->path = path;
        for (const auto &e : entries) f->files.add(e.name, e.size, e.folder);
        f->files.sort();
        f->make_rows();
        v.library.card = Card::State::kReady;
        v.library.folder = f;
        screen.update(v);
    };
    const auto file = [](const std::string &name) { return CardEntry{name, 901120, false}; };
    std::vector<CardEntry> root = {file("Workbench 1.3.adf"), {"Harddisk.img", 41943040, false}};
    for (int i = 1; i <= 30; i++) root.push_back({"Folder " + std::to_string(i), 0, true});
    folder("", root);
    save(out + "/folders.ppm");
    CHECK(tap(300, 60) == "open /Folder 1;" && tap(80, 280).empty());
    CHECK(tap(300, 44 + 48 * 3 + 5) == "open /Folder 4;");
    // A swipe opens nothing, and a touch only stops the list
    swipe(290, 90);
    CHECK(calls.empty());
    CHECK(tap(300, 150).empty());
    for (int i = 0; i < 20; i++) run();
    CHECK(tap(300, 150).starts_with("open /Folder "));
    for (int i = 0; i < 12; i++) { swipe(300, 60); for (int k = 0; k < 20; k++) run(); }
    save(out + "/end.ppm");
    CHECK(tap(300, 310) == "insert /Workbench 1.3.adf;");

    const std::string monkey = "Monkey Island 2 - LeChuck's Revenge (1992)(LucasArts)(Disk ";
    std::vector<CardEntry> games = {file("Another World.adf"), file("Pinball Dreams (Disk 1 of 2)[cr A].adf"), file("Pinball Dreams (Disk 2 of 2)[cr A].adf")};
    for (int i = 1; i <= 11; i++) games.push_back(file(monkey + std::to_string(i) + " of 11).adf"));
    folder("/Folder 20/Games", games);
    CHECK(tap(200, 20) == "open /Folder 20;" && tap(300, 60) == "insert /Folder 20/Games/Another World.adf;");
    v.library.inserting = "Another World.adf";
    screen.update(v);
    save(out + "/inserting.ppm");
    v.library.inserting.clear();
    v.drive = {{"Another World.adf"}, 0};
    v.library.disk_from_card = true;
    v.library.drive_folder = "/Folder 20/Games";
    v.library.drive_path = "/Folder 20/Games/Another World.adf";
    screen.update(v);
    save(out + "/one_disk.ppm");
    const auto cover = [&](int w, int h) {
        auto c = std::make_shared<Cover>();
        c->small = {w, h, {}};
        for (int i = 0; i < w * h; i++) c->small.pixels.push_back(i / w == 0 || i / w == h - 1 || i % w == 0 || i % w == w - 1 ? 0xffff : i / w * 31 / h << 11 | i % w * 31 / w);
        v.cover = c;
        screen.update(v);
        run();
        const auto pixel = [](int x, int y) { return frame[(y * 480 + x) * 2] | frame[(y * 480 + x) * 2 + 1] << 8; };
        const int left = 12 + (142 - w) / 2, top = 12 + (98 - h) / 2;
        CHECK(pixel(left, top) == 0xffff && pixel(left + w - 1, top + h - 1) == 0xffff);
        CHECK(pixel(left - 1, top) != 0xffff && pixel(left, top - 1) != 0xffff && pixel(left + w, top) != 0xffff);
    };
    cover(77, 98);
    save(out + "/cover.ppm");
    cover(142, 60);
    save(out + "/wide_cover.ppm");
    v.cover = nullptr;
    CHECK(tap(300, 60).empty() && tap(80, 280) == "eject;" && tap(30, 220).empty());
    v.usb_connected = true;
    v.drive = {};
    for (int i = 1; i <= 11; i++) v.drive.disks.push_back(monkey + std::to_string(i) + " of 11).adf");
    v.drive.current = 1;
    v.library.drive_path = v.library.drive_folder + "/" + v.drive.disks[1];
    GotekStatus g;
    g.track = 40, g.side = 1, g.selected = true;
    v.gotek = g;
    screen.update(v);
    save(out + "/set.ppm");
    CHECK(tap(30, 220) == "step -1;" && tap(135, 220) == "step 1;");
    v.gotek->track = 79, v.gotek->writing = true;
    screen.update(v);
    finger = {80, 280}, touching = true;
    save(out + "/writing.ppm");
    touching = false;
    run();
    v.library.error = "Broken disk.adf";
    screen.update(v);
    save(out + "/error.ppm");
    v.library.error.clear();
    // Back up: the folder we came from is in sight
    folder("", root);
    save(out + "/back.ppm");
    CHECK(tap(300, 44 + 48 * 2 + 5) == "open /Folder 20;");
    folder("/Folder 3", {});
    save(out + "/nothing.ppm");

    // Lists from all over the card
    v.library.any_favorites = v.library.any_recent = true;
    folder("/gone", {});
    folder("", root);
    save(out + "/lists.ppm");
    CHECK(tap(300, 60) == "list 1;" && tap(300, 44 + 48 + 5) == "list 2;" && tap(300, 44 + 48 * 2 + 5) == "open /Folder 1;");
    v.library.any_favorites = false;
    screen.update(v);
    CHECK(tap(300, 60) == "list 2;" && tap(300, 44 + 48 + 5) == "open /Folder 1;" && tap(404, 20) == "search;");
    auto found = std::make_shared<Folder>();
    found->list = LibraryView::List::kFound;
    found->path = "gar";
    found->reading = true;
    v.library.folder = found;
    screen.update(v);
    save(out + "/searching.ppm");
    found = std::make_shared<Folder>(*found);
    found->reading = false;
    found->found = {{.tap = FolderRow::Tap::kFolder, .name = "Garçons", .path = "/Größe/Garçons", .from = "/Größe"},
                    disk_row("/Größe/Ελ/Příliš žluťoučký Garçon (Disk 2 of 3).adf"), disk_row("/Ça va, Łódź, Ñandú, Ærø.adf")};
    v.library.folder = found;
    v.library.drive_folder = "";
    v.library.drive_path = "/Ça va, Łódź, Ñandú, Ærø.adf";
    v.library.disk_from_card = true;
    v.drive = {{"Ça va, Łódź, Ñandú, Ærø.adf"}, 0};
    screen.update(v);
    save(out + "/found.ppm");
    CHECK(tap(300, 60) == "open /Größe/Garçons;" && tap(300, 44 + 48 + 5) == "insert /Größe/Ελ/Příliš žluťoučký Garçon (Disk 2 of 3).adf;");
    CHECK(tap(300, 44 + 48 * 2 + 5).empty() && tap(200, 20) == "open ;" && tap(131, 284) == "disk;" && tap(60, 284) == "eject;");

    // A large folder: one row for each game, and letters beside them
    std::vector<CardEntry> many = {{"Demos", 0, true}, file("1943 (1988)(Capcom).zip"), file("Lemmings (1991)(Psygnosis).zip")};
    for (const char *tags : {"(Disk 1 of 2)", "(Disk 2 of 2)", "(Disk 1 of 2)[cr ABC][t +3]", "(Disk 2 of 2)[cr ABC][t +3]",
                             "(GB)(en)(Disk 1 of 2)[cr A Very Long Name of a Group][t +3 Another One][b]"})
        many.push_back(file(std::string("Lemmings (1991)(Psygnosis)") + tags + ".zip"));
    for (char c = 'A'; c <= 'Z'; c++)
        for (int i = 1; i <= 9 && c != 'Q'; i++)
            for (int d = 1; d <= 1 + i % 3; d++)
                many.push_back(file(std::string(1, c) + "ame Number " + std::to_string(i) + " (1990)(Firm)(Disk " + std::to_string(d) + " of " + std::to_string(1 + i % 3) + ").zip"));
    v.drive = {};
    v.library.drive_path.clear();
    folder("/TOSEC", many);
    const auto touch_letter = [&](int letter, const std::string &picture) {
        finger = {470, 44 + (2 * letter + 1) * 276 / 54}, touching = true;
        if (picture.empty()) run();
        else save(out + picture);
        touching = false;
        run();
        return tap(300, 60);
    };
    save(out + "/large.ppm");
    CHECK(tap(300, 60) == "open /TOSEC/Demos;" && tap(300, 44 + 48 + 5) == "insert /TOSEC/1943 (1988)(Capcom).zip;");
    CHECK(touch_letter(19, "/letters.ppm") == "insert /TOSEC/Same Number 1 (1990)(Firm)(Disk 1 of 2).zip;");
    CHECK(touch_letter(17, "") == "insert /TOSEC/Rame Number 1 (1990)(Firm)(Disk 1 of 2).zip;");   // there is no Q
    CHECK(touch_letter(0, "") == "open /TOSEC/Demos;");
    CHECK(touch_letter(12, "") == "insert /TOSEC/Lame Number 1 (1990)(Firm)(Disk 1 of 2).zip;");
    save(out + "/large_l.ppm");
    touch_letter(26, "");
    for (int i = 0; i < 20; i++) run();
    CHECK(tap(300, 310) == "insert /TOSEC/Zame Number 6 (1990)(Firm)(Disk 1 of 1).zip;");
    // Its versions, and the way back
    const auto large = v.library.folder;
    const size_t lemmings = large->row_of("Lemmings");
    CHECK(large->row(lemmings).tap == FolderRow::Tap::kGame);
    v.library.folder = std::make_shared<Folder>(large->only("Lemmings", false));
    v.drive = {{"Lemmings (1991)(Psygnosis)(Disk 1 of 2)[cr ABC][t +3].adf", "b"}, 1};
    v.library.drive_path = "/TOSEC/Lemmings (1991)(Psygnosis)(Disk 2 of 2)[cr ABC][t +3].zip";
    screen.update(v);
    save(out + "/versions.ppm");
    CHECK(tap(200, 20) == "open /TOSEC;");
    int versions = 0, in_drive = 0;
    for (int i = 0; i < 5; i++) {
        const std::string c = tap(300, 44 + 48 * i + 5);
        versions += c.starts_with("insert /TOSEC/Lemmings (1991)(Psygnosis)");
        in_drive += c.empty();
        if (i == 4) CHECK(c == "open /TOSEC game Lemmings all;");
    }
    CHECK(versions == 3 && in_drive == 1);
    v.library.folder = std::make_shared<Folder>(large->only("Lemmings", true));
    screen.update(v);
    save(out + "/all_files.ppm");
    CHECK(tap(200, 20) == "open /TOSEC game Lemmings;" && tap(300, 60).starts_with("insert "));
    v.library.folder = large;
    screen.update(v);
    save(out + "/large_back.ppm");
    CHECK(tap(300, 44 + 48 * 2 + 5) == "open /TOSEC game Lemmings;");
    // More of it arrives: what is on top stays there
    auto more = std::make_shared<Folder>(*large);
    for (int i = 0; i < 30; i++) more->files.add("Aaa " + std::to_string(i) + ".adf", 901120, false);
    more->files.sort();
    more->make_rows();
    v.library.folder = more;
    screen.update(v);
    CHECK(tap(300, 44 + 48 * 2 + 5) == "open /TOSEC game Lemmings;");
    auto reading = std::make_shared<Folder>(*more);
    reading->reading = true;
    v.library.folder = reading;
    screen.update(v);
    save(out + "/reading.ppm");
    auto cut = std::make_shared<Folder>(*more);
    cut->cut_off = true;
    v.library.folder = cut;
    screen.update(v);
    save(out + "/cut_off.ppm");
    v.library.folder = found;
    v.library.drive_path = "/Ça va, Łódź, Ñandú, Ærø.adf";
    v.drive = {{"Ça va, Łódź, Ñandú, Ærø.adf"}, 0};
    screen.update(v);

    CHECK(tap(450, 20).empty() && lv_screen_active() == settings);
    save(out + "/settings_off.ppm");
    v.network.mode = NetworkState::Mode::kConnected;
    v.network.network = "HomeNet", v.network.address = "192.168.1.50", v.network.host = "igotek-7f3a";
    v.gotek->version = "967177c";
    v.gotek->connected = true;
    v.gotek->selected = false;
    v.gotek->settings = {{"display-type", "oled-128x64-slow"}, {"oled-contrast", "143"}, {"display-off-secs", "45"},
                         {"step-volume", "1"}, {"write-protect", "no"}};
    settings_screen.update(v);
    save(out + "/settings.ppm");
    CHECK(tap(410, 78) == "wifi;" && tap(410, 138) == "gotek;" && tap(410, 198) == "turn;" && tap(410, 258) == (gel ? "amiga;" : "gel;"));
    v.update.version = "a1b2c3d", v.update.gotek_version = "7654321";
    settings_screen.update(v);
    swipe(300, 60);
    for (int k = 0; k < 20; k++) run();
    save(out + "/settings_update.ppm");
    CHECK(tap(410, 160) == "update 1;" && tap(410, 220) == "update 2;");
    v.update.busy = OnlineUpdateState::Busy::kInstalling, v.update.progress = 40;
    settings_screen.update(v);
    CHECK(tap(410, 160).empty() && tap(410, 210) == "install;");
    save(out + "/install.ppm");
    CHECK(lv_screen_active() != settings);

    // Settings of the Gotek
    lv_obj_t *gotek = lv_obj_create(nullptr);
    GotekScreen gotek_screen(gotek, settings_calls.change_gotek, [&] { calls += "back;"; });
    gotek_screen.update(v);
    lv_screen_load(gotek);
    save(out + "/gotek.ppm");
    CHECK(tap(440, 20).empty());       // nothing to save
    const auto row = [](int i) { return 44 + 4 + 26 + i * 52; };
    tap(444, row(1)); tap(444, row(0)); tap(444, row(2)); tap(324, row(3)); tap(324, row(4)); tap(324, row(4));
    save(out + "/gotek_changed.ppm");
    CHECK(tap(440, 20) == "display-off-secs=30;display-type=lcd-16x02;oled-contrast=159;step-volume=0;");
    CHECK(tap(440, 20).empty());
    gotek_screen.update(v);            // it did not accept them
    tap(444, row(1));
    CHECK(tap(440, 20) == "display-type=oled-128x64-rotate-slow;");
    gotek_screen.update(v);
    tap(444, row(1)); tap(444, row(1));
    CHECK(tap(440, 20).empty());       // as it was
    tap(444, row(2));
    CHECK(tap(20, 20) == "back;" && tap(440, 20).empty());

    lv_obj_t *disk = lv_obj_create(nullptr), *search = lv_obj_create(nullptr);
    DiskScreen disk_screen(disk, {[&](const std::string &p, bool on) { calls += p + (on ? " on;" : " off;"); },
                                  [&] { calls += "restore;"; }, [&] { calls += "back;"; }});
    v.library.changed = v.library.favorite = false;
    disk_screen.update(v);
    lv_screen_load(disk);
    CHECK(tap(100, 180) == "/Ça va, Łódź, Ñandú, Ærø.adf on;" && tap(100, 280).empty());
    v.library.changed = v.library.favorite = true;
    disk_screen.update(v);
    save(out + "/disk.ppm");
    CHECK(tap(100, 180) == "/Ça va, Łódź, Ñandú, Ærø.adf off;" && tap(100, 280).empty());
    disk_screen.update(v);
    save(out + "/disk_restore.ppm");
    CHECK(tap(100, 280) == "back;restore;" && tap(100, 280).empty());
    lv_tick_inc(6000);                 // too late
    disk_screen.update(v);
    CHECK(tap(100, 280).empty() && tap(20, 20) == "back;");

    SearchScreen search_screen(search, [&](const std::string &w) { calls += "find " + w + ";"; }, [&] { calls += "back;"; });
    lv_screen_load(search);
    CHECK(tap(400, 300).empty());      // nothing typed
    tap(100, 300);                     // no space at the start
    tap(24, 165); tap(24, 122); tap(456, 165); tap(400, 254); tap(100, 300); tap(456, 122);
    save(out + "/search.ppm");
    CHECK(tap(400, 300) == "find q1 0;" && tap(20, 20) == "back;");

    v.network = {};
    v.update = {};
    lv_obj_t *setup = lv_obj_create(nullptr), *splash = lv_obj_create(nullptr);
    SetupScreen setup_screen(setup, [&] { calls += "skip;"; });
    NetworkState n;
    n.mode = NetworkState::Mode::kSetup;
    n.setup_name = "iGotek-7F3A", n.setup_password = "amiga-4821";
    setup_screen.update(n);
    lv_screen_load(setup);
    save(out + "/setup.ppm");
    CHECK(tap(360, 276) == "skip;");
    n.error = "The password is wrong.";
    setup_screen.update(n);
    save(out + "/setup_error.ppm");
    draw_splash(splash);
    lv_screen_load(splash);
    save(out + "/splash.ppm");

    // Upright
    lv_display_set_resolution(d, 320, 480);
    lv_display_set_buffers(d, frame.data(), nullptr, frame.size(), LV_DISPLAY_RENDER_MODE_DIRECT);
    lv_obj_t *pages[7];
    for (auto *&p : pages) p = lv_obj_create(nullptr);
    {
        MainScreen m(pages[0], {
            .open_folder = [&](const std::string &p, const std::string &g, bool all) {
            calls += "open " + p + (g.empty() ? "" : " game " + g) + (all ? " all" : "") + ";"; },
            .insert = [&](const std::string &p) { calls += "insert " + p + ";"; },
            .step = [&](int by) { calls += "step " + std::to_string(by) + ";"; },
            .eject = [&] { calls += "eject;"; },
            .insert_test_disk = [&] { calls += "test;"; },
            .open_list = [&](LibraryView::List l) { calls += "list " + std::to_string((int)l) + ";"; },
            .settings = [&] { calls += "settings;"; },
            .disk_page = [&] { calls += "disk;"; },
            .search_page = [&] { calls += "search;"; }});
        lv_screen_load(pages[0]);
        View nothing;
        nothing.library.folder = std::make_shared<Folder>();
        m.update(nothing);
        save(out + "/upright_no_card.ppm");
        CHECK(tap(240, 140) == "test;");
        v.library.any_recent = v.library.any_favorites = true;
        folder("", root);
        v.drive = {{}, 1};
        for (int i = 1; i <= 11; i++) v.drive.disks.push_back(monkey + std::to_string(i) + " of 11).adf");
        v.gotek->connected = v.gotek->writing = true;
        m.update(v);
        save(out + "/upright.ppm");
        CHECK(tap(100, 230) == "list 1;" && tap(100, 230 + 48) == "list 2;" && tap(100, 230 + 96) == "open /Folder 1;");
        CHECK(tap(30, 140) == "step -1;" && tap(130, 140) == "step 1;" && tap(200, 140) == "eject;" && tap(290, 140) == "disk;");
        CHECK(tap(290, 196) == "settings;" && tap(245, 196) == "search;");
        finger = {100, 460}; touching = true; run();
        for (int i = 1; i <= 5; i++) { finger.y = 460 - 40 * i; lv_tick_inc(20); lv_timer_handler(); }
        touching = false;
        for (int k = 0; k < 20; k++) run();
        save(out + "/upright_scrolled.ppm");
        v.network.mode = NetworkState::Mode::kConnected, v.network.network = "HomeNet", v.network.address = "192.168.1.50", v.network.host = "igotek-7f3a";
        v.update.version = "a1b2c3d", v.update.gotek_version = "7654321";
        SettingsScreen se(pages[1], "81e9c20", settings_calls);
        se.update(v);
        lv_screen_load(pages[1]);
        save(out + "/upright_settings.ppm");
        CHECK(tap(250, 78) == "wifi;" && tap(250, 438) == "install;");
        GotekScreen go(pages[2], settings_calls.change_gotek, [] {});
        go.update(v);
        lv_screen_load(pages[2]);
        tap(284, row(5));
        save(out + "/upright_gotek.ppm");
        CHECK(tap(280, 20) == "write-protect=yes;");
        DiskScreen di(pages[3], {});
        di.update(v);
        lv_screen_load(pages[3]);
        save(out + "/upright_disk.ppm");
        SearchScreen sr(pages[4], [&](const std::string &w) { calls += "find " + w + ";"; }, [] {});
        lv_screen_load(pages[4]);
        tap(16, 290);
        save(out + "/upright_search.ppm");
        CHECK(tap(260, 460) == "find q;");
        SetupScreen su(pages[5], [&] { calls += "skip;"; });
        su.update(n);
        lv_screen_load(pages[5]);
        save(out + "/upright_setup.ppm");
        CHECK(tap(160, 450) == "skip;");
        draw_splash(pages[6]);
        lv_screen_load(pages[6]);
        save(out + "/upright_splash.ppm");
        // Turning the picture throws all pages away
        lv_screen_load(splash);
        for (auto *p : pages) lv_obj_delete(p);
        run();
    }
    std::printf("screens, %s: all tests passed\n", gel ? "gel" : "AmigaOS");
}
