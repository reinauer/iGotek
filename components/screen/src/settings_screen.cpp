#include "igotek/settings_screen.h"

#include <algorithm>
#include <cstdlib>
#include <iterator>

#include "widgets.h"

namespace igotek {
namespace {

constexpr int kRowHeight = 60, kButtonWidth = 104, kButtonHeight = 44;

lv_obj_t *scrolling_part(lv_obj_t *page) {
    lv_obj_t *o = box(page, 0, kBarHeight, page_width(), page_height() - kBarHeight, list_color(), false);
    style_scroll_bar(o);
    return o;
}

}  // namespace

SettingsScreen::Row SettingsScreen::add_row(lv_obj_t *parent, const char *name, const char *button_text, lv_event_cb_t clicked) {
    Row r;
    r.box = box(parent, 0, next_row_, page_width() - 6, kRowHeight, kGrey, false);
    next_row_ += kRowHeight;
    const int width = page_width() - kButtonWidth - 44;
    r.name = label(r.box, &kFont16, LV_ALIGN_TOP_LEFT, 16, 11);
    r.info = label(r.box, &kFont14, LV_ALIGN_TOP_LEFT, 16, 32);
    for (auto *o : {r.name, r.info}) lv_label_set_long_mode(o, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_size(r.name, width, 19);
    lv_obj_set_size(r.info, width, 17);
    lv_label_set_text(r.name, name);
    r.button = text_button(r.box, page_width() - kButtonWidth - 16, 8, kButtonWidth, kButtonHeight, button_text, clicked, this);
    r.text = lv_obj_get_child(r.button, 0);
    add_line(r.box);
    return r;
}

SettingsScreen::SettingsScreen(lv_obj_t *page, const std::string &version, SettingsCalls calls)
    : version_(version), calls_(std::move(calls)) {
    prepare_page(page);
    page_bar(page, "Settings", [](lv_event_t *e) { ((SettingsScreen *)lv_event_get_user_data(e))->calls_.back(); }, this);
    lv_obj_t *list = scrolling_part(page);
    next_row_ = 4;
    wifi_ = add_row(list, "Wi-Fi", "Set up", [](lv_event_t *e) {
        ((SettingsScreen *)lv_event_get_user_data(e))->calls_.set_up_wifi();
    });
    gotek_ = add_row(list, "Gotek", "Settings", [](lv_event_t *e) {
        ((SettingsScreen *)lv_event_get_user_data(e))->calls_.gotek_page();
    });
    set_text(add_row(list, "Picture", "Turn", [](lv_event_t *e) {
        ((SettingsScreen *)lv_event_get_user_data(e))->calls_.turn();
    }).info, "Upright or lying");
    set_text(add_row(list, "Style", "Change", [](lv_event_t *e) {
        ((SettingsScreen *)lv_event_get_user_data(e))->calls_.set_gel(!gel);
    }).info, gel ? "Gel" : "AmigaOS");
    igotek_ = add_row(list, ("iGotek " + version_).c_str(), "Look", [](lv_event_t *e) {
        auto *self = (SettingsScreen *)lv_event_get_user_data(e);
        self->calls_.update(self->newer_ ? SettingsCalls::Update::kIgotek : SettingsCalls::Update::kCheck);
    });
    gotek_update_ = add_row(list, "", "Install", [](lv_event_t *e) {
        ((SettingsScreen *)lv_event_get_user_data(e))->calls_.update(SettingsCalls::Update::kGotek);
    });
    set_blue(gotek_update_.button, true);
    const Row install = add_row(list, "Install mode", "Enter", [](lv_event_t *e) {
        auto *self = (SettingsScreen *)lv_event_get_user_data(e);
        // Stays visible while the software is not running
        lv_obj_t *page = lv_obj_create(nullptr);
        prepare_page(page);
        lv_label_set_text(label(box(page, 0, 0, page_width(), kBarHeight, kBlue, true), &kFont20, LV_ALIGN_LEFT_MID, 16, 0),
                          "Install mode");
        lv_obj_t *text = label(page, &kFont20, LV_ALIGN_TOP_LEFT, 16, 64);
        lv_obj_set_width(text, page_width() - 32);
        lv_label_set_text(text, "Ready for the web installer.\n\nTo leave, unplug iGotek and plug it in again.");
        lv_screen_load(page);
        self->calls_.install_mode();
    });
    set_text(install.info, "For the web installer");
    update({});
}

void SettingsScreen::update(const View &v) {
    using Mode = NetworkState::Mode;
    using Busy = OnlineUpdateState::Busy;
    const NetworkState &n = v.network;
    const bool known = n.mode == Mode::kConnected || n.mode == Mode::kConnecting;
    set_text(wifi_.name, known ? ("Wi-Fi: " + n.network).c_str() : "Wi-Fi is off");
    set_text(wifi_.info, n.mode == Mode::kConnected ? (n.host + ".local" + (page_width() < 400 ? "" : ", " + n.address)).c_str() : known ? "Connecting..." : "");

    const OnlineUpdateState &u = v.update;
    const bool connected = v.usb_connected && v.gotek && v.gotek->connected;
    set_text(gotek_.info, !v.gotek ? "Not known yet" : connected ? ("FlashFloppy " + v.gotek->version).c_str() : "Not connected");
    show(gotek_.button, v.gotek && !v.gotek->settings.empty());

    newer_ = !u.version.empty() && u.version != version_;
    const bool busy = u.busy != Busy::kNo, newer_gotek = connected && !u.gotek_version.empty() && u.gotek_version != v.gotek->version;
    set_text(igotek_.info, u.busy == Busy::kChecking ? "Looking for updates..."
                           : busy ? ("Installing... " + std::to_string(u.progress) + " %").c_str()
                           : newer_ ? (u.version + " is available").c_str()
                           : !u.error.empty() ? u.error.c_str() : u.version.empty() ? "" : "Up to date");
    set_text(igotek_.text, newer_ ? "Install" : "Look");
    set_blue(igotek_.button, newer_);
    show(igotek_.button, !busy && n.mode == Mode::kConnected);
    show(gotek_update_.box, newer_gotek && !busy);
    set_text(gotek_update_.name, ("FlashFloppy " + u.gotek_version).c_str());
    const bool in_use = v.gotek && v.gotek->selected;
    set_text(gotek_update_.info, in_use ? "The Amiga is using the drive" : "For the Gotek");
    show(gotek_update_.button, !in_use);
    // The last row moves up if there is nothing above it
    lv_obj_t *last = lv_obj_get_child(lv_obj_get_parent(wifi_.box), -1);
    lv_obj_set_y(last, lv_obj_get_style_y(gotek_update_.box, LV_PART_MAIN) + (newer_gotek && !busy ? kRowHeight : 0));
}

namespace {

struct Choice { const char *value, *text; };
constexpr Choice kDisplays[] = {{"auto", "Automatic"}, {"oled-128x32", "128 x 32"}, {"oled-128x64", "128 x 64"},
                                {"lcd-16x02", "LCD 16 x 2"}, {"lcd-20x04", "LCD 20 x 4"}};
constexpr Choice kOffTimes[] = {{"0", "Always off"}, {"10", "10 s"}, {"20", "20 s"}, {"30", "30 s"}, {"60", "1 min"},
                                {"120", "2 min"}, {"255", "Stays on"}};
constexpr char kTurn[] = "-rotate";

// "oled-128x64-rotate-slow" is the kind, and flags
std::string kind_of(const std::string &type) {
    if (!type.starts_with("oled-") && !type.starts_with("lcd-")) return type;
    return type.substr(0, type.find('-', type.find('-') + 1));
}

}  // namespace

GotekScreen::GotekScreen(lv_obj_t *page, std::function<void(const GotekSettings &)> change, std::function<void()> back)
    : change_(std::move(change)), back_(std::move(back)) {
    prepare_page(page);
    lv_obj_t *bar = page_bar(page, "Gotek", [](lv_event_t *e) {
        auto *self = (GotekScreen *)lv_event_get_user_data(e);
        self->changes_.clear();
        self->show_values();
        self->back_();
    }, this);
    save_ = text_button(bar, page_width() - 96, gel ? 5 : 0, gel ? 90 : 96, gel ? 34 : kBarHeight, "Save", [](lv_event_t *e) {
        auto *self = (GotekScreen *)lv_event_get_user_data(e);
        const GotekSettings changes(self->changes_.begin(), self->changes_.end());
        // Shown until the Gotek tells what it made of it
        for (auto &[name, value] : self->known_)
            if (const auto c = self->changes_.find(name); c != self->changes_.end()) value = c->second;
        self->changes_.clear();
        self->show_values();
        self->change_(changes);
    }, this);
    lv_obj_set_ext_click_area(save_, 6);
    set_blue(save_, true);
    list_ = scrolling_part(page);
    static constexpr const char *kNames[] = {"Display", "Turned by 180°", "Brightness", "Display off after", "Head sound", "Write-protect"};
    static_assert(std::size(kNames) == kItems);
    const int width = page_width();
    for (int i = 0; i < kItems; i++) {
        Row &r = rows_[i];
        r = {this, (Item)i, box(list_, 0, 4 + i * 52, width - 6, 52, kGrey, false), nullptr};
        lv_label_set_text(label(r.box, &kFont16, LV_ALIGN_LEFT_MID, 16, 0), kNames[i]);
        text_button(r.box, width - 176, 4, 40, kButtonHeight, LV_SYMBOL_LEFT, [](lv_event_t *e) {
            const auto *row = (Row *)lv_event_get_user_data(e);
            row->screen->step(row->item, -1);
        }, &r);
        text_button(r.box, width - 56, 4, 40, kButtonHeight, LV_SYMBOL_RIGHT, [](lv_event_t *e) {
            const auto *row = (Row *)lv_event_get_user_data(e);
            row->screen->step(row->item, 1);
        }, &r);
        r.value = label(r.box, &kFont14, LV_ALIGN_LEFT_MID, width - 136, 0);
        lv_obj_set_width(r.value, 80);
        lv_obj_set_style_text_align(r.value, LV_TEXT_ALIGN_CENTER, 0);
        add_line(r.box);
    }
    note_ = label(list_, &kFont14, LV_ALIGN_TOP_LEFT, 16, 4 + kItems * 52 + 8);
    lv_obj_set_width(note_, width - 32);
    show_values();
}

std::string GotekScreen::value(const char *option) const {
    if (const auto c = changes_.find(option); c != changes_.end()) return c->second;
    for (const auto &[name, v] : known_)
        if (name == option) return v;
    return "";
}

std::string GotekScreen::text(Item item) const {
    const std::string type = value("display-type");
    const auto named = [](const auto &list, const std::string &v) {
        for (const Choice &c : list)
            if (v == c.value) return std::string(c.text);
        return v;
    };
    switch (item) {
    case kDisplay: return named(kDisplays, kind_of(type));
    case kTurned: return type.find(kTurn) != type.npos ? "Yes" : "No";
    case kBrightness: return value("oled-contrast");
    case kDisplayOff: {
        const std::string v = value("display-off-secs"), t = named(kOffTimes, v);
        return t == v ? v + " s" : t;
    }
    case kSound: return value("step-volume") == "0" ? "Off" : value("step-volume");
    default: return value("write-protect") == "yes" ? "Yes" : "No";
    }
}

void GotekScreen::step(Item item, int by) {
    const std::string type = value("display-type");
    const auto next = [&](const auto &list, const std::string &v) {
        const int n = std::size(list);
        for (int i = 0; i < n; i++)
            if (v == list[i].value) return std::string(list[(i + by + n) % n].value);
        // One that is not in the list: the nearest
        const int number = std::atoi(v.c_str());
        for (int i = 0; i < n; i++)
            if (std::atoi(list[i].value) > number) return std::string(list[by > 0 ? i : std::max(0, i - 1)].value);
        return std::string(list[0].value);
    };
    const auto number = [&](const char *option, int step, int max) {
        return std::to_string(std::clamp(std::atoi(value(option).c_str()) + by * step, 0, max));
    };
    const auto set = [&](const char *option, const std::string &v) {
        changes_.erase(option);
        if (v != value(option)) changes_[option] = v;
    };
    switch (item) {
    case kDisplay: {
        const std::string kind = next(kDisplays, kind_of(type)), flags = type.substr(kind_of(type).size());
        set("display-type", kind.starts_with("oled") ? kind + flags : kind);
        break;
    }
    case kTurned:
        // Only OLEDs can do it
        if (!type.starts_with("oled")) return;
        if (const auto at = type.find(kTurn); at != type.npos) set("display-type", std::string(type).erase(at, sizeof(kTurn) - 1));
        else set("display-type", std::string(type).insert(kind_of(type).size(), kTurn));
        break;
    case kBrightness: set("oled-contrast", number("oled-contrast", 16, 255)); break;
    case kDisplayOff: set("display-off-secs", next(kOffTimes, value("display-off-secs"))); break;
    case kSound: set("step-volume", number("step-volume", 1, 20)); break;
    default: set("write-protect", value("write-protect") == "yes" ? "no" : "yes");
    }
    show_values();
}

void GotekScreen::show_values() {
    for (const Row &r : rows_) set_text(r.value, text(r.item).c_str());
    show(save_, !changes_.empty());
    set_text(note_, !changes_.empty() ? "The Gotek loses the disk for a few seconds while its settings change."
                                      : "All other settings are on the web page of iGotek.");
}

void GotekScreen::update(const View &v) {
    // It knows better than we do, but only once it has seen the changes
    if (!v.gotek || !v.gotek->connected || v.gotek->settings == known_) return;
    known_ = v.gotek->settings;
    show_values();
}

}  // namespace igotek
