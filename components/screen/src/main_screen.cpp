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
        const int thick = h - 5, filled = thick + std::min(self->track_, kTracks - 1) * (w - 4 - thick) / (kTracks - 1);
        const lv_area_t full = {a.x1 + 2, a.y1 + 2, a.x1 + 1 + filled, a.y1 + 1 + thick};
        if (self->writing_) gradient(l, full, LV_RADIUS_CIRCLE, {{LV_COLOR_MAKE(0xe3, 0x8a, 0x7a), 0}, {LV_COLOR_MAKE(0xa5, 0x2a, 0x17), 140}, {LV_COLOR_MAKE(0xdd, 0x6a, 0x55), 255}});
        else draw_blue(l, full, LV_RADIUS_CIRCLE);
        return draw_gloss(l, {full.x1 + 3, full.y1, full.x2 - 3, full.y2}, LV_RADIUS_CIRCLE);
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
    if (gel && row->here) {
        draw_blue(l, a, 0);
        draw_gloss(l, a, 0);
    } else if (gel && row->index % 2) {
        fill(l, a.x1, a.y1, lv_area_get_width(&a), lv_area_get_height(&a), kOddRow);
    }
    if (row->index < (int)lists.size()) return;
    const auto &entries = row->screen->view_.library.folder->entries;
    if (row->index - lists.size() >= entries.size()) return;
    const CardEntry &entry = entries[row->index - lists.size()];
    if (gel && entry.folder) {
        const Stop top = {LV_COLOR_MAKE(0xa9, 0xc6, 0xf5), 0}, bottom = {LV_COLOR_MAKE(0x3a, 0x62, 0xb4), 255};
        round_fill(l, {x, y + 1, x + 10, y + 8}, 2, kDeepBlue);
        round_fill(l, {x, y + 4, x + 23, y + 20}, 3, kDeepBlue);
        gradient(l, {x + 1, y + 2, x + 9, y + 8}, 1, {top, top});
        gradient(l, {x + 1, y + 5, x + 22, y + 19}, 2, {top, bottom});
        return fill(l, x + 2, y + 8, 20, 1, LV_COLOR_MAKE(0xd8, 0xe5, 0xfb));
    }
    if (gel) return draw_gel_floppy(l, x - 1, y - 1, 24, disk_color(parse_disk_name(entry.name).title));
    if (entry.folder) {
        fill(l, x, y + 2, 10, 4, kBlack);
        fill(l, x, y + 5, 22, 15, kBlack);
        fill(l, x + 1, y + 3, 8, 4, kBlue);
        fill(l, x + 1, y + 6, 20, 13, kBlue);
        return;
    }
    fill(l, x, y, 22, 22, kBlack);
    fill(l, x + 1, y + 1, 20, 20, disk_color(parse_disk_name(entry.name).title));
    fill(l, x + 6, y + 1, 10, 6, kPaper);
    fill(l, x + 4, y + 12, 14, 9, kPaper);
}

MainScreen::MainScreen(lv_obj_t *parent, MainCalls calls) : calls_(std::move(calls)) {
    view_.library.folder = std::make_shared<LibraryView::Folder>();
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
        self->calls_.open_folder(folder.list == LibraryView::List::kFolder ? folder.path.substr(0, folder.path.rfind('/')) : "");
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
}

void MainScreen::tap(const Row &row) {
    const auto &folder = *view_.library.folder;
    if (stopped_list_ || row.index < 0) return;
    if (row.index < (int)lists_.size()) return calls_.open_list(lists_[row.index]);
    if (row.index - lists_.size() >= folder.entries.size()) return;
    const CardEntry &e = folder.entries[row.index - lists_.size()];
    if (e.folder) calls_.open_folder(folder.path_of(e));
    else if (!in_drive(e)) calls_.insert(folder.path_of(e));
}

bool MainScreen::in_drive(const CardEntry &e) const {
    const DriveState &d = view_.drive;
    return !e.folder && view_.library.disk_from_card && d.current >= 0 && d.disks[d.current] == e.name &&
           view_.library.drive_folder + "/" + e.name == view_.library.folder->path_of(e);
}

void MainScreen::fill_row(Row &row) {
    const bool special = row.index < (int)lists_.size();
    const auto &folder = *view_.library.folder;
    static const CardEntry kLists[] = {{"Favorites", 0, true}, {"Recent disks", 0, true}};
    const CardEntry &e = special ? kLists[lists_[row.index] == LibraryView::List::kRecent] : folder.entries[row.index - lists_.size()];
    // Lists from all over the card also tell the folder
    const bool with_folder = folder.list != LibraryView::List::kFolder;
    const bool here = row.here = in_drive(e);
    lv_obj_set_style_bg_opa(row.box, here && !gel ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
    for (auto *o : {row.name, row.from, row.info}) lv_obj_set_style_text_color(o, here && gel ? kWhite : kBlack, 0);
    const DiskName d = e.folder ? DiskName{e.name} : parse_disk_name(e.name);
    set_text(row.name, (d.version.empty() ? d.title : d.title + " " + d.version).c_str());
    // Long names lose their end, so the number of the disk has its own place
    set_text(row.info, e.folder ? LV_SYMBOL_RIGHT : d.number == DiskName::kSave ? "Save" : d.numbered() ? ("Disk " + std::to_string(d.number)).c_str()
                       : here ? "In drive" : e.size ? size_text(e.size).c_str() : "");
    lv_obj_update_layout(row.info);
    const int width = list_width_ - 6 - 44 - 18 - lv_obj_get_width(row.info);
    lv_obj_set_size(row.name, width, 19);
    lv_obj_align(row.name, LV_ALIGN_LEFT_MID, special ? 14 : 44, with_folder ? -9 : 0);
    lv_obj_set_size(row.from, width, 17);
    set_text(row.from, !with_folder ? "" : e.from.empty() ? "SD card" : e.from.c_str() + 1);
    lv_obj_invalidate(row.box);
}

void MainScreen::place_rows(bool refresh) {
    const int count = (int)(lists_.size() + view_.library.folder->entries.size());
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

void MainScreen::show_folder(const LibraryView::Folder *previous) {
    const auto &folder = *view_.library.folder;
    using List = LibraryView::List;
    const bool deep = folder.list != List::kFolder || !folder.path.empty(), ready = view_.library.card == Card::State::kReady;
    lists_.clear();
    if (!deep && ready && view_.library.any_favorites) lists_.push_back(List::kFavorites);
    if (!deep && ready && view_.library.any_recent) lists_.push_back(List::kRecent);
    const int special = (int)lists_.size(), count = special + (int)folder.entries.size();
    show(back_, deep);
    show(glass_, ready);
    set_text(folder_, folder.list == List::kFavorites ? "Favorites" : folder.list == List::kRecent ? "Recent disks"
                      : deep ? base(folder.path).c_str() : "SD card");
    const int left = !deep ? 12 : gel ? kRoundWidth + 2 : 36;
    lv_obj_align(folder_, LV_ALIGN_LEFT_MID, left, 0);
    lv_obj_set_size(folder_, list_width_ - 100 - left, 23);

    // On the way up, show the folder we came from
    int at = 0;
    if (previous && previous->list == List::kFolder && folder.list == List::kFolder && previous->path.size() > folder.path.size() && previous->path.starts_with(folder.path + "/")) {
        const std::string rest = previous->path.substr(folder.path.size() + 1), child = rest.substr(0, rest.find('/'));
        for (int i = special; i < count; i++)
            if (folder.entries[i - special].folder && folder.entries[i - special].name == child) at = (i - 2) * kRowHeight;
    }
    lv_obj_set_y(end_, std::max(0, count * kRowHeight - 1));
    // The same list with more in it stays where it is
    if (previous && previous->list == folder.list && previous->path == folder.path) at = lv_obj_get_scroll_y(list_);
    // The rows of the old list must not make the new one longer
    for (Row &row : rows_) row.index = -1, lv_obj_set_y(row.box, 0);
    lv_obj_update_layout(list_);
    lv_obj_scroll_to_y(list_, std::clamp(at, 0, std::max(0, count * kRowHeight - list_height_)), LV_ANIM_OFF);
    last_scroll_ = 0;
    place_rows(true);
}

void MainScreen::update(const View &v) {
    const auto old_folder = view_.library.folder;
    const bool new_drive = view_.drive != v.drive || view_.library.drive_folder != v.library.drive_folder ||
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
                       : l.card == Card::State::kUnreadable ? "This SD card cannot be read.\n\nIt must be formatted as FAT32."
                       : l.folder->failed                   ? "This folder cannot be read."
                       : !l.folder->entries.empty() || !lists_.empty() ? ""
                       : l.folder->list == LibraryView::List::kFound ? (l.folder->searching ? "Searching..." : "Nothing found.")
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
