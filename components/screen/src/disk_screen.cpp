#include "igotek/disk_screen.h"

#include <iterator>

#include "widgets.h"

namespace igotek {

DiskScreen::DiskScreen(lv_obj_t *page, DiskCalls calls) : calls_(std::move(calls)) {
    prepare_page(page);
    page_bar(page, "Disk", [](lv_event_t *e) { ((DiskScreen *)lv_event_get_user_data(e))->calls_.back(); }, this);
    const int width = page_width() - 32;
    title_ = label(page, &kFont20, LV_ALIGN_TOP_LEFT, 16, 58);
    lv_obj_set_size(title_, width, 70);
    folder_ = label(page, &kFont14, LV_ALIGN_TOP_LEFT, 16, 132);
    lv_obj_set_size(folder_, width, 17);
    for (auto *o : {title_, folder_}) lv_label_set_long_mode(o, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_t *favorite = button(page, 16, 160, 240, 44, [](lv_event_t *e) {
        auto *self = (DiskScreen *)lv_event_get_user_data(e);
        if (!self->path_.empty()) self->calls_.set_favorite(self->path_, !self->favorite_);
    }, this);
    favorite_text_ = label(favorite, &kFont16, LV_ALIGN_CENTER, 0, 0);
    changed_ = label(page, &kFont14, LV_ALIGN_TOP_LEFT, 16, 222);
    lv_obj_set_width(changed_, width);
    restore_ = button(page, 16, 260, 240, 44, [](lv_event_t *e) {
        auto *self = (DiskScreen *)lv_event_get_user_data(e);
        if (!self->asked_) {
            self->asked_ = lv_tick_get() | 1;
            return;
        }
        self->asked_ = 0;
        self->calls_.back();
        self->calls_.restore();
    }, this);
    restore_text_ = label(restore_, &kFont16, LV_ALIGN_CENTER, 0, 0);
    update({});
}

void DiskScreen::update(const View &v) {
    const DriveState &d = v.drive;
    const LibraryView &l = v.library;
    const std::string path = d.current >= 0 && l.disk_from_card ? l.drive_folder + "/" + d.disks[d.current] : "";
    if (path != path_ || !l.changed || (asked_ && lv_tick_elaps(asked_) > 5000)) asked_ = 0;
    path_ = path;
    favorite_ = l.favorite;
    set_text(title_, path.empty() ? "Drive empty" : without_extension(d.disks[d.current]).c_str());
    set_text(folder_, path.empty() ? "" : l.drive_folder.empty() ? "SD card" : l.drive_folder.c_str() + 1);
    set_text(favorite_text_, l.favorite ? "Remove from favorites" : "Add to favorites");
    show(lv_obj_get_parent(favorite_text_), !path.empty());
    show(restore_, l.changed);
    set_text(changed_, path.empty() ? "" : asked_ ? "Everything written to it since then will be lost."
                       : l.changed ? "The Amiga has changed this disk." : "The Amiga has not changed this disk.");
    set_text(restore_text_, asked_ ? "Tap again to restore" : "Restore original");
}

namespace {
struct Key { const char *text; int row, at, width; };   // in twentieths of the page
enum { kDelete = 36, kSpace, kGo };
constexpr Key kKeys[] = {
    {"1", 0, 0, 2}, {"2", 0, 2, 2}, {"3", 0, 4, 2}, {"4", 0, 6, 2}, {"5", 0, 8, 2}, {"6", 0, 10, 2}, {"7", 0, 12, 2},
    {"8", 0, 14, 2}, {"9", 0, 16, 2}, {"0", 0, 18, 2}, {"q", 1, 0, 2}, {"w", 1, 2, 2}, {"e", 1, 4, 2}, {"r", 1, 6, 2},
    {"t", 1, 8, 2}, {"y", 1, 10, 2}, {"u", 1, 12, 2}, {"i", 1, 14, 2}, {"o", 1, 16, 2}, {"p", 1, 18, 2}, {"a", 2, 1, 2},
    {"s", 2, 3, 2}, {"d", 2, 5, 2}, {"f", 2, 7, 2}, {"g", 2, 9, 2}, {"h", 2, 11, 2}, {"j", 2, 13, 2}, {"k", 2, 15, 2},
    {"l", 2, 17, 2}, {"z", 3, 1, 2}, {"x", 3, 3, 2}, {"c", 3, 5, 2}, {"v", 3, 7, 2}, {"b", 3, 9, 2}, {"n", 3, 11, 2},
    {"m", 3, 13, 2}, {LV_SYMBOL_BACKSPACE, 3, 15, 4}, {"Space", 4, 1, 11}, {"Search", 4, 12, 7}};
constexpr int kKeyRows = 5;
constexpr size_t kMaxWords = 40;
}  // namespace

SearchScreen::SearchScreen(lv_obj_t *page, std::function<void(const std::string &)> search, std::function<void()> back)
    : search_(std::move(search)), back_(std::move(back)) {
    prepare_page(page);
    page_bar(page, "Search", [](lv_event_t *e) { ((SearchScreen *)lv_event_get_user_data(e))->back_(); }, this);
    lv_obj_t *field = box(page, 8, kBarHeight + 8, page_width() - 16, 40, gel ? kGrey : kWhite, false);
    lv_obj_add_event_cb(field, [](lv_event_t *e) {
        if (!gel) return frame(lv_event_get_layer(e), area_of(e), kBlack, kWhite);
        round_fill(lv_event_get_layer(e), area_of(e), LV_RADIUS_CIRCLE, kEdge);
        round_fill(lv_event_get_layer(e), inside(area_of(e), 1), LV_RADIUS_CIRCLE, kWhite);
    }, LV_EVENT_DRAW_MAIN_END, nullptr);
    text_ = label(field, &kFont20, LV_ALIGN_LEFT_MID, gel ? 16 : 10, 0);
    const int top = kBarHeight + 56, height = std::min(page_height() - top - 4, 280);
    keys_ = box(page, 2, page_height() - height - 2, page_width() - 4, height, kGrey, false);
    lv_obj_set_clickable(keys_, true);
    lv_obj_add_event_cb(keys_, draw_keys, LV_EVENT_DRAW_MAIN_END, this);
    lv_obj_add_event_cb(keys_, [](lv_event_t *e) {
        auto *self = (SearchScreen *)lv_event_get_user_data(e);
        lv_point_t p;
        lv_indev_get_point(lv_indev_active(), &p);
        self->down_ = self->key_at(p);
        lv_obj_invalidate(self->keys_);
        if (self->down_ >= 0 && self->down_ != kGo) self->press(self->down_);
    }, LV_EVENT_PRESSED, this);
    for (const auto event : {LV_EVENT_RELEASED, LV_EVENT_PRESS_LOST})
        lv_obj_add_event_cb(keys_, [](lv_event_t *e) {
            auto *self = (SearchScreen *)lv_event_get_user_data(e);
            const int key = self->down_;
            self->down_ = -1;
            lv_obj_invalidate(self->keys_);
            // Not when it goes down: the finger would then tap on the next page
            if (key == kGo && lv_event_get_code(e) == LV_EVENT_RELEASED) self->press(key);
        }, event, this);
    press(-1);
}

lv_area_t SearchScreen::area_of_key(int key) const {
    lv_area_t all;
    lv_obj_get_coords(keys_, &all);
    const int w = lv_area_get_width(&all), h = lv_area_get_height(&all);
    const Key &k = kKeys[key];
    return {all.x1 + k.at * w / 20 + 1, all.y1 + k.row * h / kKeyRows + 1,
            all.x1 + (k.at + k.width) * w / 20 - 2, all.y1 + (k.row + 1) * h / kKeyRows - 2};
}

int SearchScreen::key_at(const lv_point_t &p) const {
    for (int i = 0; i < (int)std::size(kKeys); i++) {
        const lv_area_t a = area_of_key(i);
        if (p.x >= a.x1 - 1 && p.x <= a.x2 + 1 && p.y >= a.y1 - 1 && p.y <= a.y2 + 1) return i;
    }
    return -1;
}

void SearchScreen::draw_keys(lv_event_t *e) {
    const auto *self = (SearchScreen *)lv_event_get_user_data(e);
    lv_layer_t *l = lv_event_get_layer(e);
    for (int i = 0; i < (int)std::size(kKeys); i++) {
        const lv_area_t a = self->area_of_key(i);
        const bool down = i == self->down_;
        if (gel) {
            draw_gel_button(l, a, 7, i == kGo, down);
        } else {
            if (down || i == kGo) fill(l, a.x1, a.y1, lv_area_get_width(&a), lv_area_get_height(&a), kBlue);
            frame(l, a, down ? kBlack : kWhite, down ? kWhite : kBlack);
        }
        lv_draw_label_dsc_t text;
        lv_draw_label_dsc_init(&text);
        text.text = kKeys[i].text;
        text.text_static = 1;
        text.font = &kFont20;
        text.color = gel && i == kGo ? kWhite : kBlack;
        text.align = LV_TEXT_ALIGN_CENTER;
        const int h = lv_font_get_line_height(&kFont20), top = (a.y1 + a.y2 - h) / 2;
        const lv_area_t place = {a.x1, top, a.x2, top + h - 1};
        lv_draw_label(l, &text, &place);
    }
}

void SearchScreen::press(int key) {
    if (key == kGo) {
        if (!words_.empty()) search_(words_);
        return;
    }
    if (key == kDelete) {
        if (!words_.empty()) words_.pop_back();
    } else if (key >= 0 && words_.size() < kMaxWords && (key != kSpace || !words_.empty())) {
        words_ += key == kSpace ? " " : kKeys[key].text;
    }
    set_text(text_, (words_ + "|").c_str());
}

}  // namespace igotek
