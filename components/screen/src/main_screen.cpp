#include "igotek/main_screen.h"

#include <algorithm>

#include "widgets.h"

namespace igotek {
namespace {

const lv_color_t kMetal = LV_COLOR_MAKE(0xd4, 0xd6, 0xda), kDark = LV_COLOR_MAKE(0x43, 0x46, 0x4e);
const lv_color_t kPaper = LV_COLOR_MAKE(0xf6, 0xf6, 0xf4), kLine = LV_COLOR_MAKE(0xc3, 0xc5, 0xca);
const lv_color_t kRed = LV_COLOR_MAKE(0xc2, 0x3b, 0x22);
constexpr int kTracks = 80;
constexpr int kRowHeight = 48;
constexpr int kLettersWidth = 28;

// Where things are. The drive is on the left, or on top if the screen stands upright
struct Place { int x, y; };
struct Layout {
    int list_x, list_y, list_width, list_height;   // with its bar
    Place title, note, bar, set, buttons;
};
Layout layout() {
    const int w = page_width(), h = page_height();
    if (w > h) return {168, 0, w - 168, h, {12, 116}, {12, 158}, {12, 178}, {12, 204}, {12, 260}};
    return {0, 174, w, h - 174, {166, 12}, {166, 54}, {166, 74}, {12, 118}, {166, 118}};
}
constexpr int kWidth = 142;            // of everything beside or below the picture
constexpr int kMoreWidth = 44;

// Disks of one title have the same colour
lv_color_t disk_color(const std::string &title) {
    static constexpr lv_color_t kColors[] = {
        LV_COLOR_MAKE(0x3a, 0x3e, 0x48), LV_COLOR_MAKE(0xe8, 0xb1, 0x0c), LV_COLOR_MAKE(0x23, 0x41, 0x8c),
        LV_COLOR_MAKE(0x0f, 0x9f, 0x8f), LV_COLOR_MAKE(0xb8, 0xbc, 0xc6)};
    unsigned sum = 0;
    for (const char c : title) sum += (unsigned char)c;
    return kColors[sum % 5];
}

std::string base(const std::string &path) { return path.substr(path.rfind('/') + 1); }

std::string size_text(uint32_t bytes) {
    return bytes < 10240 * 1024 ? std::to_string((bytes + 512) / 1024) + " KB" : std::to_string(bytes >> 20) + " MB";
}

// A floppy made of gel
void draw_gel_floppy(lv_layer_t *l, int x, int y, int size, lv_color_t color) {
    const auto at = [=](int left, int top, int width, int height) -> lv_area_t {
        return {x + left * size / 96, y + top * size / 96, x + (left + width) * size / 96 - 1, y + (top + height) * size / 96 - 1};
    };
    const bool small = size < 48;
    const int radius = small ? 3 : 6;
    const lv_area_t all = at(0, 0, 96, 96);
    round_fill(l, all, radius, lv_color_darken(color, 130));
    gradient(l, inside(all, 1), radius, {{lv_color_lighten(color, 90), 0}, {color, 128}, {lv_color_darken(color, 70), 255}});
    gradient(l, at(26, 2, 44, 30), small ? 1 : 3, {{LV_COLOR_MAKE(0xf4, 0xf4, 0xf4), 0}, {LV_COLOR_MAKE(0xb9, 0xbe, 0xc8), 255}});
    round_fill(l, at(54, 7, 9, 20), 0, kDark);
    round_fill(l, at(15, 44, 66, small ? 46 : 51), small ? 1 : 4, LV_COLOR_MAKE(0xfb, 0xfb, 0xfa));
    if (small) return;
    round_fill(l, at(15, 44, 66, 11), 4, LV_COLOR_MAKE(0x5b, 0x82, 0xc4));
    round_fill(l, at(15, 50, 66, 5), 0, LV_COLOR_MAKE(0x5b, 0x82, 0xc4));
    for (const auto &[top, width] : {std::pair{63, 50}, {73, 50}, {83, 32}}) round_fill(l, at(23, top, width, 2), 0, LV_COLOR_MAKE(0x9a, 0xa5, 0xbb));
    gradient(l, at(4, 3, 88, 38), 5, {{kWhite, 0, 130}, {kWhite, 255, 15}});
}

// A magnifying glass, which the font does not have
void draw_glass(lv_event_t *e) {
    lv_layer_t *l = lv_event_get_layer(e);
    const lv_area_t a = area_of(e);
    const int x = (a.x1 + a.x2) / 2 - 2, y = (a.y1 + a.y2) / 2 - 2, size = gel ? 6 : 8;
    lv_draw_arc_dsc_t ring;
    lv_draw_arc_dsc_init(&ring);
    ring.color = kBlack;
    ring.width = gel ? 2 : 3;
    ring.center = {x, y};
    ring.radius = size;
    ring.start_angle = 0;
    ring.end_angle = 360;
    lv_draw_arc(l, &ring);
    lv_draw_line_dsc_t handle;
    lv_draw_line_dsc_init(&handle);
    handle.color = kBlack;
    handle.width = gel ? 3 : 4;
    handle.p1 = {(lv_value_precise_t)(x + size - 2), (lv_value_precise_t)(y + size - 2)};
    handle.p2 = {(lv_value_precise_t)(x + size + 4 - 2 * gel), (lv_value_precise_t)(y + size + 4 - 2 * gel)};
    lv_draw_line(l, &handle);
}

}  // namespace

// The box of the game, or else a floppy
void MainScreen::draw_disk(lv_event_t *e) {
    const auto *self = (MainScreen *)lv_event_get_user_data(e);
    lv_layer_t *l = lv_event_get_layer(e);
    const lv_area_t all = area_of(e);
    if (self->view_.cover) {
        const int w = self->cover_.header.w, h = self->cover_.header.h;
        const int left = all.x1 + (Cover::kWidth - w) / 2, top = all.y1 + (Cover::kHeight - h) / 2;
        const lv_area_t place = {left, top, left + w - 1, top + h - 1};
        lv_draw_image_dsc_t image;
        lv_draw_image_dsc_init(&image);
        image.src = &self->cover_;
        lv_draw_image(l, &image, &place);
        return;
    }
    const int x = all.x1 + 23, y = all.y1;
    const lv_area_t a = {x, y, x + 95, y + 95};
    const DriveState &d = self->view_.drive;
    if (gel && d.current < 0) {
        // An empty slot
        round_fill(l, a, 8, kEdge);
        return gradient(l, inside(a, 1), 7, {{LV_COLOR_MAKE(0xa5, 0xa6, 0xa5), 0}, {LV_COLOR_MAKE(0xbd, 0xbe, 0xbd), 255}});
    }
    if (gel) return draw_gel_floppy(l, x, y, 96, disk_color(parse_disk_name(d.disks[d.current]).title));
    if (d.current < 0) return frame(l, a, kBlack, kBlack);
    fill(l, x, y, 96, 96, disk_color(parse_disk_name(d.disks[d.current]).title));
    for (int i = 0; i < 10; i++) fill(l, x + 86 + i, y, 1, i, kGrey);  // cut corner
    fill(l, x + 24, y, 50, 33, kMetal);
    fill(l, x + 55, y + 5, 11, 22, kDark);
    fill(l, x + 12, y + 43, 72, 53, kPaper);
    fill(l, x + 12, y + 43, 72, 6, kBlue);
    fill(l, x + 19, y + 58, 58, 2, kLine);
    fill(l, x + 19, y + 70, 58, 2, kLine);
    fill(l, x + 19, y + 82, 41, 2, kLine);
}

void MainScreen::draw_bar(lv_event_t *e) {
    const auto *self = (MainScreen *)lv_event_get_user_data(e);
    lv_layer_t *l = lv_event_get_layer(e);
    const lv_area_t a = area_of(e);
    const int w = lv_area_get_width(&a), h = lv_area_get_height(&a);
    if (gel) {
        round_fill(l, {a.x1, a.y1 + 1, a.x2, a.y2}, LV_RADIUS_CIRCLE, kWhite);
        gradient(l, {a.x1, a.y1, a.x2, a.y2 - 1}, LV_RADIUS_CIRCLE, {{LV_COLOR_MAKE(0x63, 0x65, 0x63), 0}, {LV_COLOR_MAKE(0xbd, 0xbe, 0xbd), 255}});
        // Where the head is. Not a bar that fills: nothing is done at the end
        constexpr int kWide = 24;
        const int x = a.x1 + 2 + std::min(self->track_, kTracks - 1) * (w - 4 - kWide) / (kTracks - 1);
        const lv_area_t puck = {x, a.y1 + 2, x + kWide - 1, a.y2 - 2};
        if (self->writing_) gradient(l, puck, LV_RADIUS_CIRCLE, {{LV_COLOR_MAKE(0xe3, 0x8a, 0x7a), 0}, {LV_COLOR_MAKE(0xa5, 0x2a, 0x17), 140}, {LV_COLOR_MAKE(0xdd, 0x6a, 0x55), 255}});
        else draw_blue(l, puck, LV_RADIUS_CIRCLE);
        return draw_gloss(l, {puck.x1 + 3, puck.y1, puck.x2 - 3, puck.y2}, LV_RADIUS_CIRCLE);
    }
    fill(l, a.x1, a.y1, w, h, kBlue);
    const int at = std::min(self->track_, kTracks - 1) * (w - 4) / (kTracks - 1);
    fill(l, a.x1 + at, a.y1, 4, h, self->writing_ ? kRed : kWhite);
    frame(l, a, kBlack, kWhite);
}

void MainScreen::draw_icon(lv_event_t *e) {
    const auto *row = (Row *)lv_event_get_user_data(e);
    const auto &lists = row->screen->lists_;
    if (row->index < 0) return;
    lv_layer_t *l = lv_event_get_layer(e);
    const lv_area_t a = area_of(e);
    const int x = a.x1 + 12, y = a.y1 + 13;
    if (gel && row->entry.here) {
        draw_blue(l, a, 0);
        draw_gloss(l, a, 0);
    } else if (gel && row->index % 2) {
        fill(l, a.x1, a.y1, lv_area_get_width(&a), lv_area_get_height(&a), kOddRow);
    }
    if (row->index < (int)lists.size()) return;
    const FolderRow &entry = row->entry;
    const bool folder = entry.tap == FolderRow::Tap::kFolder;
    const lv_color_t color = disk_color(entry.game.empty() ? entry.name : entry.game);
    if (gel && folder) {
        const Stop top = {LV_COLOR_MAKE(0xa9, 0xc6, 0xf5), 0}, bottom = {LV_COLOR_MAKE(0x3a, 0x62, 0xb4), 255};
        round_fill(l, {x, y + 1, x + 10, y + 8}, 2, kDeepBlue);
        round_fill(l, {x, y + 4, x + 23, y + 20}, 3, kDeepBlue);
        gradient(l, {x + 1, y + 2, x + 9, y + 8}, 1, {top, top});
        gradient(l, {x + 1, y + 5, x + 22, y + 19}, 2, {top, bottom});
        return fill(l, x + 2, y + 8, 20, 1, LV_COLOR_MAKE(0xd8, 0xe5, 0xfb));
    }
    if (gel) return draw_gel_floppy(l, x - 1, y - 1, 24, color);
    if (folder) {
        fill(l, x, y + 2, 10, 4, kBlack);
        fill(l, x, y + 5, 22, 15, kBlack);
        fill(l, x + 1, y + 3, 8, 4, kBlue);
        fill(l, x + 1, y + 6, 20, 13, kBlue);
        return;
    }
    fill(l, x, y, 22, 22, kBlack);
    fill(l, x + 1, y + 1, 20, 20, color);
    fill(l, x + 6, y + 1, 10, 6, kPaper);
    fill(l, x + 4, y + 12, 14, 9, kPaper);
}

MainScreen::MainScreen(lv_obj_t *parent, MainCalls calls) : calls_(std::move(calls)) {
    view_.library.folder = std::make_shared<Folder>();
    prepare_page(parent);
    build_drive(parent);
    build_list(parent);
    update(view_);
}

MainScreen::~MainScreen() { lv_image_cache_drop(&cover_); }

void MainScreen::build_drive(lv_obj_t *parent) {
    const Layout at = layout();
    if (at.list_x) {
        box(parent, at.list_x - 2, 0, 1, page_height(), gel ? kEdge : kBlack, false);
        box(parent, at.list_x - 1, 0, 1, page_height(), kWhite, false);
    }
    floppy_ = box(parent, 12, 12, Cover::kWidth, Cover::kHeight, kGrey, false);
    lv_obj_add_event_cb(floppy_, draw_disk, LV_EVENT_DRAW_MAIN_END, this);
    title_ = label(parent, &kFont16, LV_ALIGN_TOP_LEFT, at.title.x, at.title.y);
    lv_obj_set_size(title_, kWidth, 38);
    lv_label_set_long_mode(title_, LV_LABEL_LONG_MODE_DOTS);
    note_ = label(parent, &kFont14, LV_ALIGN_TOP_LEFT, at.note.x, at.note.y);
    lv_obj_set_size(note_, kWidth, 34);
    activity_ = label(parent, &kFont14, LV_ALIGN_TOP_LEFT, at.note.x + kWidth - 70, at.note.y);
    lv_obj_set_width(activity_, 70);
    lv_obj_set_style_text_align(activity_, LV_TEXT_ALIGN_RIGHT, 0);
    bar_ = box(parent, at.bar.x, at.bar.y, kWidth, gel ? 17 : 12, gel ? kGrey : kBlue, false);
    lv_obj_add_event_cb(bar_, draw_bar, LV_EVENT_DRAW_MAIN_END, this);

    set_box_ = box(parent, at.set.x, at.set.y, kWidth, 44, kGrey, false);
    lv_obj_t *previous = button(set_box_, 0, 0, 40, 44, [](lv_event_t *e) {
        ((MainScreen *)lv_event_get_user_data(e))->calls_.step(-1);
    }, this);
    lv_label_set_text(label(previous, &kFont16, LV_ALIGN_CENTER, 0, 0), LV_SYMBOL_LEFT);
    lv_obj_t *next = button(set_box_, 102, 0, 40, 44, [](lv_event_t *e) {
        ((MainScreen *)lv_event_get_user_data(e))->calls_.step(1);
    }, this);
    lv_label_set_text(label(next, &kFont16, LV_ALIGN_CENTER, 0, 0), LV_SYMBOL_RIGHT);
    set_text_ = label(set_box_, &kFont14, LV_ALIGN_CENTER, 0, 0);

    button_ = button(parent, at.buttons.x, at.buttons.y, kWidth, page_width() > page_height() ? 48 : 44, [](lv_event_t *e) {
        auto *self = (MainScreen *)lv_event_get_user_data(e);
        if (self->view_.drive.current >= 0) self->calls_.eject();
        else self->calls_.insert_test_disk();
    }, this);
    button_text_ = label(button_, &kFont16, LV_ALIGN_CENTER, 0, 0);
    set_blue(button_, true);
    more_ = button(parent, at.buttons.x + kWidth - kMoreWidth, at.buttons.y, kMoreWidth, lv_obj_get_style_height(button_, LV_PART_MAIN),
                   [](lv_event_t *e) { ((MainScreen *)lv_event_get_user_data(e))->calls_.disk_page(); }, this);
    lv_obj_add_event_cb(more_, [](lv_event_t *e) {
        const lv_area_t a = area_of(e);
        for (int i = -1; i <= 1; i++)
            fill(lv_event_get_layer(e), (a.x1 + a.x2) / 2 + i * 8 - 1, (a.y1 + a.y2) / 2 - 1, 3, 3, kBlack);
    }, LV_EVENT_DRAW_MAIN_END, nullptr);
}

void MainScreen::build_list(lv_obj_t *parent) {
    const Layout at = layout();
    list_width_ = at.list_width;
    list_height_ = at.list_height - kBarHeight;
    lv_obj_t *bar = box(parent, at.list_x, at.list_y, list_width_, kBarHeight, kBlue, true);
    folder_ = label(bar, &kFont20, LV_ALIGN_LEFT_MID, 12, 0);
    lv_label_set_long_mode(folder_, LV_LABEL_LONG_MODE_DOTS);
    back_ = invisible_button(bar, 0, 0, 200, kBarHeight, [](lv_event_t *e) {
        auto *self = (MainScreen *)lv_event_get_user_data(e);
        const auto &folder = *self->view_.library.folder;
        if (folder.list != LibraryView::List::kFolder) self->calls_.open_folder("", "", false);
        else if (folder.all_files) self->calls_.open_folder(folder.path, folder.game, false);
        else if (!folder.game.empty()) self->calls_.open_folder(folder.path, "", false);
        else self->calls_.open_folder(folder.path.substr(0, folder.path.rfind('/')), "", false);
    }, this);
    back_arrow(back_);
    lv_obj_t *settings = invisible_button(bar, list_width_ - 52, 0, 52, kBarHeight, [](lv_event_t *e) {
        ((MainScreen *)lv_event_get_user_data(e))->calls_.settings();
    }, this);
    make_round(settings);
    lv_label_set_text(label(settings, gel ? &kFont16 : &kFont20, LV_ALIGN_CENTER, 0, 0), LV_SYMBOL_SETTINGS);
    glass_ = invisible_button(bar, list_width_ - 96, 0, 44, kBarHeight, [](lv_event_t *e) {
        ((MainScreen *)lv_event_get_user_data(e))->calls_.search_page();
    }, this);
    make_round(glass_);
    lv_obj_add_event_cb(glass_, draw_glass, LV_EVENT_DRAW_MAIN_END, nullptr);

    // Only the rows in sight exist. They move along while the list scrolls
    list_ = box(parent, at.list_x, at.list_y + kBarHeight, list_width_, list_height_, list_color(), false);
    style_scroll_bar(list_);
    lv_obj_add_event_cb(list_, [](lv_event_t *e) {
        auto *self = (MainScreen *)lv_event_get_user_data(e);
        self->last_scroll_ = lv_tick_get();
        self->place_rows(false);
        if (self->letter_in_sight() == self->letter_) return;
        self->letter_ = self->letter_in_sight();
        lv_obj_invalidate(self->strip_);
    }, LV_EVENT_SCROLL, this);
    end_ = box(list_, 0, 0, 1, 1, kGrey, false);
    for (Row &row : rows_) {
        row.screen = this;
        row.box = box(list_, 0, 0, list_width_ - (gel ? 0 : 6), kRowHeight, kBlue, false);
        lv_obj_set_clickable(row.box, true);
        lv_obj_add_event_cb(row.box, draw_icon, LV_EVENT_DRAW_MAIN_END, &row);
        lv_obj_add_event_cb(row.box, [](lv_event_t *e) {
            auto *self = ((Row *)lv_event_get_user_data(e))->screen;
            self->stopped_list_ = self->last_scroll_ && lv_tick_elaps(self->last_scroll_) < 100;
        }, LV_EVENT_PRESSED, &row);
        lv_obj_add_event_cb(row.box, [](lv_event_t *e) {
            const auto *r = (Row *)lv_event_get_user_data(e);
            r->screen->tap(*r);
        }, LV_EVENT_CLICKED, &row);
        row.name = label(row.box, &kFont16, LV_ALIGN_LEFT_MID, 44, 0);
        lv_label_set_long_mode(row.name, LV_LABEL_LONG_MODE_DOTS);
        row.from = label(row.box, &kFont14, LV_ALIGN_TOP_LEFT, 44, 27);
        lv_label_set_long_mode(row.from, LV_LABEL_LONG_MODE_DOTS);
        row.info = label(row.box, &kFont14, LV_ALIGN_RIGHT_MID, gel ? -14 : -8, 0);
        lv_obj_set_hidden(row.box, true);
    }
    message_ = label(parent, &kFont16, LV_ALIGN_TOP_LEFT, at.list_x + 14, at.list_y + kBarHeight + 16);
    lv_obj_set_width(message_, list_width_ - 28);
    build_letters(parent);
}

// --- The letters beside a long list ---

void MainScreen::build_letters(lv_obj_t *parent) {
    const Layout at = layout();
    strip_ = box(parent, at.list_x + list_width_ - kLettersWidth, at.list_y + kBarHeight, kLettersWidth, list_height_, kGrey, false);
    lv_obj_set_clickable(strip_, true);
    lv_obj_add_event_cb(strip_, draw_letters, LV_EVENT_DRAW_MAIN_END, this);
    for (const auto event : {LV_EVENT_PRESSED, LV_EVENT_PRESSING, LV_EVENT_RELEASED, LV_EVENT_PRESS_LOST})
        lv_obj_add_event_cb(strip_, [](lv_event_t *e) { ((MainScreen *)lv_event_get_user_data(e))->slide(e); }, event, this);
    big_ = box(parent, at.list_x + list_width_ - kLettersWidth - 76, 0, 60, 60, kBlue, false);
    lv_obj_set_style_bg_opa(big_, LV_OPA_TRANSP, 0);
    lv_obj_add_event_cb(big_, [](lv_event_t *e) {
        lv_layer_t *l = lv_event_get_layer(e);
        const lv_area_t a = area_of(e);
        if (gel) return draw_gel_button(l, a, 14, true, false);
        fill(l, a.x1, a.y1, lv_area_get_width(&a), lv_area_get_height(&a), kBlue);
        frame(l, a, kWhite, kBlack);
    }, LV_EVENT_DRAW_MAIN_END, nullptr);
    big_text_ = label(big_, &lv_font_montserrat_28, LV_ALIGN_CENTER, 0, 0);
    lv_obj_set_style_text_color(big_text_, kWhite, 0);
    show(strip_, false);
    show(big_, false);
}

// The last letter whose games have begun above or in the first row
int MainScreen::letter_in_sight() const {
    if (letters_.empty()) return -1;
    const uint32_t row = std::max<int>(0, lv_obj_get_scroll_y(list_) / kRowHeight - (int)lists_.size());
    int letter = 0;
    for (size_t i = 1; i < Folder::kLetters; i++)
        if (letters_[i] <= row && letters_[i] < letters_[i + 1]) letter = (int)i;
    return letter;
}

void MainScreen::draw_letters(lv_event_t *e) {
    const auto *self = (MainScreen *)lv_event_get_user_data(e);
    lv_layer_t *l = lv_event_get_layer(e);
    const lv_area_t a = area_of(e);
    const int height = lv_area_get_height(&a);
    if (self->letters_.empty()) return;
    fill(l, a.x1, a.y1, 1, height, gel ? kSeparator : kBlack);
    for (int i = 0; i < (int)Folder::kLetters; i++) {
        const int top = a.y1 + i * height / (int)Folder::kLetters, middle = top + height / (int)Folder::kLetters / 2;
        const bool now = i == self->letter_, any = !i || self->letters_[i] < self->letters_[i + 1];
        const lv_area_t mark = {a.x1 + 4, middle - 6, a.x2 - 3, middle + 7};
        if (now && gel) draw_blue(l, mark, 7);
        else if (now) fill(l, mark.x1, mark.y1, lv_area_get_width(&mark), 14, kBlue);
        const char text[2] = {i ? (char)('A' + i - 1) : '#', 0};
        lv_draw_label_dsc_t d;
        lv_draw_label_dsc_init(&d);
        d.font = &lv_font_montserrat_10;
        d.text = text;
        d.text_local = true;
        d.align = LV_TEXT_ALIGN_CENTER;
        static const lv_color_t kNone = LV_COLOR_MAKE(0x84, 0x86, 0x84);
        d.color = now ? kWhite : !any ? kNone : gel ? kDeepBlue : kBlack;
        const int line = lv_font_get_line_height(d.font);
        const lv_area_t place = {a.x1 + 1, middle - line / 2, a.x2, middle - line / 2 + line - 1};
        lv_draw_label(l, &d, &place);
    }
}

void MainScreen::slide(lv_event_t *e) {
    const auto event = lv_event_get_code(e);
    if (letters_.empty() || event == LV_EVENT_RELEASED || event == LV_EVENT_PRESS_LOST) return show(big_, false);
    lv_point_t p;
    lv_indev_get_point(lv_indev_active(), &p);
    lv_area_t a;
    lv_obj_get_coords(strip_, &a);
    const int letter = std::clamp<int>((p.y - a.y1) * (int)Folder::kLetters / lv_area_get_height(&a), 0, Folder::kLetters - 1);
    const char text[2] = {letter ? (char)('A' + letter - 1) : '#', 0};
    const bool same = !lv_obj_is_hidden(big_) && !lv_strcmp(lv_label_get_text(big_text_), text);
    if (same) return;
    set_text(big_text_, text);
    lv_obj_set_y(big_, std::clamp<int>(p.y - 30, a.y1 + 4, a.y2 - 64));
    show(big_, true);
    // The lists on top belong to the first one
    const int row = letter ? (int)(letters_[letter] + lists_.size()) : 0, count = (int)(lists_.size() + view_.library.folder->rows());
    lv_obj_scroll_to_y(list_, std::clamp(row * kRowHeight, 0, std::max(0, count * kRowHeight - list_height_)), LV_ANIM_OFF);
}

void MainScreen::tap(const Row &row) {
    using Tap = FolderRow::Tap;
    if (stopped_list_ || row.index < 0) return;
    if (row.index < (int)lists_.size()) return calls_.open_list(lists_[row.index]);
    const FolderRow &e = row.entry;
    if (e.tap != Tap::kInsert) calls_.open_folder(e.path, e.game, e.tap == Tap::kAllFiles);
    else if (!e.here) calls_.insert(e.path);
}

void MainScreen::fill_row(Row &row) {
    using Tap = FolderRow::Tap;
    const bool special = row.index < (int)lists_.size();
    const auto &folder = *view_.library.folder;
    const bool from_card = view_.library.disk_from_card && view_.drive.current >= 0;
    if (special) row.entry = {.tap = Tap::kFolder, .name = lists_[row.index] == LibraryView::List::kRecent ? "Recent disks" : "Favorites", .path = ""};
    else row.entry = folder.row(row.index - lists_.size(), from_card ? view_.library.drive_path : "");
    const FolderRow &e = row.entry;
    // Lists from all over the card also tell the folder
    const bool with_folder = folder.list != LibraryView::List::kFolder;
    const bool version = !folder.game.empty() && e.tap == Tap::kInsert;
    lv_obj_set_style_bg_opa(row.box, e.here && !gel ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
    for (auto *o : {row.name, row.from, row.info}) lv_obj_set_style_text_color(o, e.here && gel ? kWhite : kBlack, 0);
    set_text(row.name, e.name.c_str());
    // Long names lose their end, so the number of the disk has its own place
    std::string info;
    if (e.tap == Tap::kFolder) info = LV_SYMBOL_RIGHT;
    else if (e.tap == Tap::kAllFiles || (e.tap == Tap::kGame && e.versions > 1)) info = std::to_string(e.versions) + " " LV_SYMBOL_RIGHT;
    else if (e.number == DiskName::kSave) info = "Save";
    else if (e.number != DiskName::kNone) info = "Disk " + std::to_string(e.number);
    else if (e.disks > 1) info = std::to_string(e.disks) + " disks";
    else if (e.here) info = "In drive";
    // All floppies have the same size
    else if (e.size > 2048 * 1024) info = size_text(e.size);
    set_text(row.info, info.c_str());
    lv_obj_update_layout(row.info);
    const int width = lv_obj_get_width(row.box) - 44 - 18 - lv_obj_get_width(row.info);
    lv_obj_set_style_text_font(row.name, version ? &kFont14 : &kFont16, 0);
    lv_obj_set_size(row.name, width, version ? 34 : 19);
    // In the middle, also if it needs one line only
    if (version) {
        lv_point_t size;
        lv_text_get_size(&size, e.name.c_str(), &kFont14, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
        if (size.x <= width) lv_obj_set_height(row.name, 17);
    }
    lv_obj_align(row.name, LV_ALIGN_LEFT_MID, special ? 14 : 44, with_folder ? -9 : 0);
    lv_obj_set_size(row.from, width, 17);
    set_text(row.from, !with_folder ? "" : e.from.empty() ? "SD card" : e.from.c_str() + 1);
    lv_obj_invalidate(row.box);
}

void MainScreen::place_rows(bool refresh) {
    const int count = (int)(lists_.size() + view_.library.folder->rows());
    const int first = std::max<int>(0, lv_obj_get_scroll_y(list_) / kRowHeight);
    for (int i = first; i < first + kRows; i++) {
        Row &row = rows_[i % kRows];
        show(row.box, i < count);
        if (i >= count) {
            row.index = -1;
            continue;
        }
        if (row.index == i && !refresh) continue;
        row.index = i;
        lv_obj_set_y(row.box, i * kRowHeight);
        fill_row(row);
    }
}

void MainScreen::show_folder(const Folder *previous) {
    const auto &folder = *view_.library.folder;
    using List = LibraryView::List;
    const bool deep = folder.list != List::kFolder || !folder.path.empty() || !folder.game.empty(), ready = view_.library.card == Card::State::kReady;
    const int old_special = (int)lists_.size();
    lists_.clear();
    if (!deep && ready && view_.library.any_favorites) lists_.push_back(List::kFavorites);
    if (!deep && ready && view_.library.any_recent) lists_.push_back(List::kRecent);
    const int special = (int)lists_.size(), count = special + (int)folder.rows();
    show(back_, deep);
    show(glass_, ready);
    const std::string name = folder.list == List::kFavorites ? "Favorites" : folder.list == List::kRecent ? "Recent disks"
                             : !folder.game.empty() ? folder.game : deep ? base(folder.path) : "SD card";
    set_text(folder_, (folder.list != List::kFolder ? name : folder.reading ? "Reading " + name + "..." : folder.cut_off ? "Only part of " + name : name).c_str());
    const int left = !deep ? 12 : gel ? kRoundWidth + 2 : 36;
    lv_obj_align(folder_, LV_ALIGN_LEFT_MID, left, 0);
    lv_obj_set_size(folder_, list_width_ - 100 - left, 23);

    int at = 0;
    const auto row_of_folder = [&](const std::string &wanted) {
        for (int i = special; i < count && folder.row(i - special).tap == FolderRow::Tap::kFolder; i++)
            if (folder.row(i - special).name == wanted) return i;
        return -1;
    };
    if (previous && previous->same_place(folder)) {
        // The same list with more in it: what is on top stays there
        const int y = lv_obj_get_scroll_y(list_), top = y / kRowHeight - old_special;
        at = y ? y + (special - old_special) * kRowHeight : 0;
        if (folder.list == List::kFolder && folder.game.empty() && top > 0 && top < (int)previous->rows()) {
            const FolderRow r = previous->row(top);
            const int now = r.tap == FolderRow::Tap::kFolder ? row_of_folder(r.name) : special + (int)folder.row_of(r.game);
            if (now >= 0) at = now * kRowHeight + y % kRowHeight;
        }
    } else if (previous && previous->list == List::kFolder && folder.list == List::kFolder && folder.game.empty()) {
        // On the way up, show the game or the folder we came from
        if (previous->path == folder.path) at = (special + (int)folder.row_of(previous->game) - 2) * kRowHeight;
        else if (previous->path.size() > folder.path.size() && previous->path.starts_with(folder.path + "/")) {
            const std::string rest = previous->path.substr(folder.path.size() + 1);
            at = (row_of_folder(rest.substr(0, rest.find('/'))) - 2) * kRowHeight;
        }
    }
    letters_ = folder.letters();
    show(strip_, !letters_.empty());
    if (letters_.empty()) show(big_, false);
    const int width = list_width_ - (letters_.empty() ? 0 : kLettersWidth);
    lv_obj_set_width(list_, width);
    lv_obj_set_scrollbar_mode(list_, letters_.empty() ? LV_SCROLLBAR_MODE_AUTO : LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_y(end_, std::max(0, count * kRowHeight - 1));
    // The rows of the old list must not make the new one longer
    for (Row &row : rows_) {
        row.index = -1;
        lv_obj_set_y(row.box, 0);
        lv_obj_set_width(row.box, width - (gel || !letters_.empty() ? 0 : 6));
    }
    lv_obj_update_layout(list_);
    lv_obj_scroll_to_y(list_, std::clamp(at, 0, std::max(0, count * kRowHeight - list_height_)), LV_ANIM_OFF);
    last_scroll_ = 0;
    letter_ = letter_in_sight();
    lv_obj_invalidate(strip_);
    place_rows(true);
}

void MainScreen::update(const View &v) {
    const auto old_folder = view_.library.folder;
    const bool new_drive = view_.drive != v.drive || view_.library.drive_path != v.library.drive_path ||
                           view_.library.disk_from_card != v.library.disk_from_card;
    const bool new_cover = view_.cover != v.cover;
    const bool new_lists = view_.library.any_favorites != v.library.any_favorites || view_.library.any_recent != v.library.any_recent;
    if (new_cover) lv_image_cache_drop(&cover_);
    view_ = v;
    if (new_cover && v.cover) {
        const Picture &p = v.cover->small;
        cover_.header.magic = LV_IMAGE_HEADER_MAGIC;
        cover_.header.cf = LV_COLOR_FORMAT_RGB565;
        cover_.header.w = p.width;
        cover_.header.h = p.height;
        cover_.header.stride = p.width * 2;
        cover_.data_size = p.pixels.size() * 2;
        cover_.data = (const uint8_t *)p.pixels.data();
    }
    const DriveState &d = view_.drive;
    const LibraryView &l = view_.library;
    const bool full = d.current >= 0;

    if (old_folder != l.folder || new_lists || !rows_[0].box) show_folder(old_folder.get());
    else if (new_drive) place_rows(true);
    if (new_drive || new_cover) lv_obj_invalidate(floppy_);
    set_text(message_, l.card == Card::State::kMissing      ? "No SD card.\n\nPut one in to see your disks here."
                       : l.card == Card::State::kUnreadable ? "This SD card cannot be read.\n\nIt must be formatted as FAT32 or exFAT."
                       : l.folder->failed                   ? "This folder cannot be read."
                       : l.folder->rows() || !lists_.empty() ? ""
                       : l.folder->list == LibraryView::List::kFound ? (l.folder->reading ? "Searching..." : "Nothing found.")
                       : l.folder->reading ? ""
                       : "No disks here.");

    // The drive
    const std::string name = full ? d.disks[d.current] : "";
    const bool set = full && d.disks.size() > 1;
    if (!l.inserting.empty()) set_text(title_, without_extension(l.inserting).c_str());
    else if (!full) set_text(title_, "Drive empty");
    else set_text(title_, (set ? parse_disk_name(name).title : without_extension(name)).c_str());
    show(set_box_, set);
    if (set) set_text(set_text_, (std::to_string(d.current + 1) + " of " + std::to_string(d.disks.size())).c_str());
    const bool test_disk = !full && l.card != Card::State::kReady;
    show(button_, full || test_disk);
    const bool more = full && l.disk_from_card;
    show(more_, more);
    lv_obj_set_width(button_, more ? kWidth - kMoreWidth - 6 : kWidth);
    set_text(button_text_, l.ejecting ? "Eject now" : full ? "Eject" : "Test disk");

    const bool quiet = l.inserting.empty() && !l.ejecting && l.waiting.empty() && l.error.empty() && !l.backup_failed;
    const bool live = quiet && full && v.usb_connected && v.gotek && v.gotek->connected && !v.gotek->ejected;
    std::string note;
    if (!l.inserting.empty()) note = "Inserting...";
    else if (l.ejecting) note = "Ejecting after writing";
    else if (!l.waiting.empty()) note = "Next disk after writing";
    else if (!l.error.empty()) note = "Could not insert " + without_extension(l.error);
    else if (!full) note = test_disk ? "" : "Tap a disk";
    else if (!v.usb_connected) note = "USB not connected";
    else if (l.backup_failed) note = "No room for a backup";
    else if (live) note = "Track " + std::to_string(v.gotek->track) + "." + std::to_string(v.gotek->side);
    else if (v.gotek && v.gotek->connected && v.gotek->ejected) note = "Ejected on the Gotek";
    set_text(note_, note.c_str());
    show(bar_, live);
    set_text(activity_, !live ? "" : v.gotek->error ? "Error" : v.gotek->writing ? "Writing" : v.gotek->selected ? "Reading" : "");
    if (live && (track_ != v.gotek->track || writing_ != v.gotek->writing)) {
        track_ = v.gotek->track;
        writing_ = v.gotek->writing;
        lv_obj_invalidate(bar_);
    }
}

}  // namespace igotek
