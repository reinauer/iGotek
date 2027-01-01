// The parts our screens are made of
#pragma once

#include <initializer_list>

#include "igotek/look.h"
#include "letters.h"
#include "lvgl.h"

namespace igotek {

// AmigaOS 3.2
inline const lv_color_t kGrey = LV_COLOR_MAKE(0xaa, 0xaa, 0xaa), kBlue = LV_COLOR_MAKE(0x66, 0x88, 0xbb);
inline const lv_color_t kBlack = LV_COLOR_MAKE(0, 0, 0), kWhite = LV_COLOR_MAKE(0xff, 0xff, 0xff);
// Gel. The greys are some that the screen can show without a tint
inline const lv_color_t kPage = LV_COLOR_MAKE(0xc6, 0xc6, 0xc6), kStripe = LV_COLOR_MAKE(0xce, 0xce, 0xce);
inline const lv_color_t kEdge = LV_COLOR_MAKE(0x6b, 0x6d, 0x6b), kSeparator = LV_COLOR_MAKE(0xcc, 0xd5, 0xe5);
inline const lv_color_t kDeepBlue = LV_COLOR_MAKE(0x14, 0x27, 0x5a), kOddRow = LV_COLOR_MAKE(0xe7, 0xef, 0xf7);

// Montserrat, with more letters than LVGL has
inline lv_font_t with_letters(const lv_font_t &font, const lv_font_t &more) {
    lv_font_t f = font;
    f.fallback = &more;
    return f;
}
inline const lv_font_t kFont14 = with_letters(lv_font_montserrat_14, kLetters14);
inline const lv_font_t kFont16 = with_letters(lv_font_montserrat_16, kLetters16);
inline const lv_font_t kFont20 = with_letters(lv_font_montserrat_20, kLetters20);

constexpr int kBarHeight = 44;
inline int page_width() { return lv_display_get_horizontal_resolution(nullptr); }
inline int page_height() { return lv_display_get_vertical_resolution(nullptr); }

inline void fill(lv_layer_t *layer, int x, int y, int w, int h, lv_color_t color) {
    lv_draw_fill_dsc_t d;
    lv_draw_fill_dsc_init(&d);
    d.color = color;
    const lv_area_t a = {x, y, x + w - 1, y + h - 1};
    lv_draw_fill(layer, &d, &a);
}

inline void frame(lv_layer_t *layer, const lv_area_t &a, lv_color_t top_left, lv_color_t bottom_right) {
    const int w = lv_area_get_width(&a), h = lv_area_get_height(&a);
    fill(layer, a.x1, a.y2, w, 1, bottom_right);
    fill(layer, a.x2, a.y1, 1, h, bottom_right);
    fill(layer, a.x1, a.y1, w, 1, top_left);
    fill(layer, a.x1, a.y1, 1, h, top_left);
}

static_assert(LV_GRADIENT_MAX_STOPS >= 4, "An old build-*/sdkconfig? Delete it");
struct Stop { lv_color_t color; int at; lv_opa_t opa = LV_OPA_COVER; };   // at: from 0 to 255

// From top to bottom, with round corners
inline void gradient(lv_layer_t *layer, const lv_area_t &a, int radius, std::initializer_list<Stop> stops) {
    lv_draw_fill_dsc_t d;
    lv_draw_fill_dsc_init(&d);
    d.radius = radius;
    d.grad.dir = LV_GRAD_DIR_VER;
    for (const Stop &s : stops) d.grad.stops[d.grad.stops_count++] = {s.color, s.opa, (uint8_t)s.at};
    lv_draw_fill(layer, &d, &a);
}

inline void round_fill(lv_layer_t *layer, const lv_area_t &a, int radius, lv_color_t color, lv_opa_t opa = LV_OPA_COVER) {
    lv_draw_fill_dsc_t d;
    lv_draw_fill_dsc_init(&d);
    d.radius = radius;
    d.color = color;
    d.opa = opa;
    lv_draw_fill(layer, &d, &a);
}

inline lv_area_t inside(const lv_area_t &a, int by) { return {a.x1 + by, a.y1 + by, a.x2 - by, a.y2 - by}; }

// What makes it shine
inline void draw_gloss(lv_layer_t *layer, const lv_area_t &a, int radius) {
    const lv_area_t top = {a.x1, a.y1, a.x2, a.y1 + lv_area_get_height(&a) * 45 / 100};
    gradient(layer, top, radius, {{kWhite, 0, 166}, {kWhite, 255, 20}});
}

inline void draw_blue(lv_layer_t *layer, const lv_area_t &a, int radius) {
    gradient(layer, a, radius, {{LV_COLOR_MAKE(0x42, 0x6a, 0xb6), 0}, {LV_COLOR_MAKE(0x23, 0x41, 0x8c), 140}, {LV_COLOR_MAKE(0x4f, 0x7b, 0xcb), 255}});
}

inline void draw_gel_button(lv_layer_t *layer, lv_area_t a, int radius, bool blue, bool down) {
    a.y2--;
    round_fill(layer, {a.x1, a.y1 + 1, a.x2, a.y2 + 1}, radius, kBlack, 70);   // its shadow
    round_fill(layer, a, radius, blue ? kDeepBlue : kEdge);
    const lv_area_t body = inside(a, 1);
    if (blue) {
        draw_blue(layer, body, radius);
        draw_gloss(layer, {a.x1 + 5, a.y1 + 2, a.x2 - 5, a.y2}, radius);
    } else {
        gradient(layer, body, radius, {{LV_COLOR_MAKE(0xfd, 0xfd, 0xfd), 0}, {LV_COLOR_MAKE(0xd9, 0xd9, 0xd9), 130},
                                       {LV_COLOR_MAKE(0xc8, 0xc8, 0xc8), 135}, {LV_COLOR_MAKE(0xee, 0xee, 0xee), 255}});
    }
    if (down) round_fill(layer, body, radius, kBlack, 70);
}

inline lv_area_t area_of(lv_event_t *e) {
    lv_area_t a;
    lv_obj_get_coords(lv_event_get_target_obj(e), &a);
    return a;
}

inline void frame_bar(lv_layer_t *layer, const lv_area_t &a) {
    fill(layer, a.x1, a.y1, lv_area_get_width(&a), 1, LV_COLOR_MAKE(0xe2, 0xeb, 0xf8));
    fill(layer, a.x1, a.y2, lv_area_get_width(&a), 1, LV_COLOR_MAKE(0x3c, 0x54, 0x84));
}

// The raised edge of AmigaOS, pressed in while a button is down. Or gel, for a button or a bar
inline void draw_edge(lv_event_t *e) {
    lv_obj_t *o = lv_event_get_target_obj(e);
    const bool down = lv_obj_has_state(o, LV_STATE_PRESSED);
    if (gel && lv_obj_is_clickable(o))
        return draw_gel_button(lv_event_get_layer(e), area_of(e), LV_RADIUS_CIRCLE, lv_obj_has_state(o, LV_STATE_USER_1), down);
    if (gel) {
        const lv_area_t a = area_of(e);
        gradient(lv_event_get_layer(e), a, 0, {{LV_COLOR_MAKE(0xb4, 0xcb, 0xee), 0}, {LV_COLOR_MAKE(0x84, 0xa4, 0xd6), 127},
                                               {LV_COLOR_MAKE(0x74, 0x96, 0xca), 130}, {LV_COLOR_MAKE(0x9a, 0xb7, 0xe4), 255}});
        return frame_bar(lv_event_get_layer(e), a);
    }
    frame(lv_event_get_layer(e), area_of(e), down ? kBlack : kWhite, down ? kWhite : kBlack);
}

inline lv_obj_t *box(lv_obj_t *parent, int x, int y, int w, int h, lv_color_t color, bool raised) {
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_set_pos(o, x, y);
    lv_obj_set_size(o, w, h);
    lv_obj_set_style_bg_color(o, color, 0);
    // Grey is the page behind it, and gel has more than one color there
    lv_obj_set_style_bg_opa(o, gel && (raised || lv_color_eq(color, kGrey)) ? LV_OPA_TRANSP : LV_OPA_COVER, 0);
    lv_obj_set_scrollable(o, false);
    lv_obj_set_clickable(o, false);
    if (raised) lv_obj_add_event_cb(o, draw_edge, LV_EVENT_DRAW_MAIN_END, nullptr);
    return o;
}

inline lv_obj_t *label(lv_obj_t *parent, const lv_font_t *font, lv_align_t align, int x, int y) {
    lv_obj_t *o = lv_label_create(parent);
    lv_obj_set_style_text_font(o, font, 0);
    lv_obj_set_style_text_color(o, kBlack, 0);
    lv_label_set_text(o, "");
    lv_obj_align(o, align, x, y);
    return o;
}

inline void set_text(lv_obj_t *o, const char *text) {
    if (lv_strcmp(lv_label_get_text(o), text)) lv_label_set_text(o, text);
}

inline void redraw_when_pressed(lv_obj_t *o) {
    for (const auto event : {LV_EVENT_PRESSED, LV_EVENT_RELEASED, LV_EVENT_PRESS_LOST})
        lv_obj_add_event_cb(o, [](lv_event_t *e) { lv_obj_invalidate(lv_event_get_target_obj(e)); }, event, nullptr);
}

inline lv_obj_t *button(lv_obj_t *parent, int x, int y, int w, int h, lv_event_cb_t clicked, void *data) {
    lv_obj_t *o = box(parent, x, y, w, h, kGrey, true);
    lv_obj_set_clickable(o, true);
    redraw_when_pressed(o);
    lv_obj_add_event_cb(o, clicked, LV_EVENT_CLICKED, data);
    return o;
}

// The button that people look for is blue with gel. Needs its label
inline void set_blue(lv_obj_t *button, bool blue) {
    if (!gel || lv_obj_has_state(button, LV_STATE_USER_1) == blue) return;
    lv_obj_set_state_user_1(button, blue);
    lv_obj_set_style_text_color(lv_obj_get_child(button, 0), blue ? kWhite : kBlack, 0);
    lv_obj_invalidate(button);
}

inline void show(lv_obj_t *o, bool visible) {
    if (visible == lv_obj_is_hidden(o)) lv_obj_set_hidden(o, !visible);
}

// Not to be seen, just to be touched
inline lv_obj_t *invisible_button(lv_obj_t *parent, int x, int y, int w, int h, lv_event_cb_t clicked, void *data) {
    lv_obj_t *o = box(parent, x, y, w, h, kBlue, false);
    lv_obj_set_style_bg_opa(o, LV_OPA_TRANSP, 0);
    lv_obj_set_clickable(o, true);
    lv_obj_add_event_cb(o, clicked, LV_EVENT_CLICKED, data);
    return o;
}

// With gel, a round button is behind an icon in a bar. In the middle of this width, or of everything
inline void draw_round(lv_event_t *e) {
    const lv_area_t a = area_of(e);
    const int width = (int)(intptr_t)lv_event_get_user_data(e);
    const int x = a.x1 + (width ? width : lv_area_get_width(&a)) / 2 - 17, y = (a.y1 + a.y2) / 2 - 17;
    draw_gel_button(lv_event_get_layer(e), {x, y, x + 33, y + 34}, LV_RADIUS_CIRCLE, false,
                    lv_obj_has_state(lv_event_get_target_obj(e), LV_STATE_PRESSED));
}
inline void make_round(lv_obj_t *invisible, int width = 0) {
    if (!gel) return;
    lv_obj_add_event_cb(invisible, draw_round, LV_EVENT_DRAW_MAIN_END, (void *)(intptr_t)width);
    redraw_when_pressed(invisible);
}
constexpr int kRoundWidth = 48;      // for the one on the left
inline lv_obj_t *back_arrow(lv_obj_t *o) {
    make_round(o, kRoundWidth);
    lv_obj_t *arrow = label(o, gel ? &kFont16 : &kFont20, LV_ALIGN_LEFT_MID, gel ? 18 : 12, 0);
    lv_label_set_text(arrow, LV_SYMBOL_LEFT);
    return arrow;
}

inline lv_obj_t *text_button(lv_obj_t *parent, int x, int y, int w, int h, const char *text, lv_event_cb_t clicked, void *data) {
    lv_obj_t *o = button(parent, x, y, w, h, clicked, data);
    lv_label_set_text(label(o, &kFont16, LV_ALIGN_CENTER, 0, 0), text);
    return o;
}

// The blue bar on top of a page, with the way back
inline lv_obj_t *page_bar(lv_obj_t *page, const char *title, lv_event_cb_t back, void *data) {
    lv_obj_t *bar = box(page, 0, 0, page_width(), kBarHeight, kBlue, true);
    lv_obj_t *o = invisible_button(bar, 0, 0, 180, kBarHeight, back, data);
    if (gel) {
        back_arrow(o);
        lv_label_set_text(label(o, &kFont20, LV_ALIGN_LEFT_MID, kRoundWidth + 2, 0), title);
    } else {
        lv_label_set_text_fmt(label(o, &kFont20, LV_ALIGN_LEFT_MID, 16, 0), LV_SYMBOL_LEFT "  %s", title);
    }
    return bar;
}

inline void style_scroll_bar(lv_obj_t *o) {
    lv_obj_set_scrollable(o, true);
    lv_obj_set_clickable(o, true);
    lv_obj_set_scroll_dir(o, LV_DIR_VER);
    lv_obj_set_style_width(o, 5, LV_PART_SCROLLBAR);
    lv_obj_set_style_bg_color(o, kBlue, LV_PART_SCROLLBAR);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, LV_PART_SCROLLBAR);
    if (!gel) return;
    lv_obj_set_style_width(o, 7, LV_PART_SCROLLBAR);
    lv_obj_set_style_radius(o, LV_RADIUS_CIRCLE, LV_PART_SCROLLBAR);
    lv_obj_set_style_pad_all(o, 2, LV_PART_SCROLLBAR);
    lv_obj_set_style_bg_color(o, LV_COLOR_MAKE(0x4f, 0x7b, 0xcb), LV_PART_SCROLLBAR);
}

inline void prepare_page(lv_obj_t *page) {
    lv_obj_set_style_bg_color(page, gel ? kPage : kGrey, 0);
    lv_obj_set_style_bg_opa(page, LV_OPA_COVER, 0);
    lv_obj_set_scrollable(page, false);
    if (gel) lv_obj_add_event_cb(page, [](lv_event_t *e) {
        lv_layer_t *l = lv_event_get_layer(e);
        // Only where something is drawn now
        const lv_area_t a = l->_clip_area;
        for (int y = (a.y1 + 3) & ~3; y <= a.y2; y += 4) fill(l, a.x1, y, lv_area_get_width(&a), 1, kStripe);
    }, LV_EVENT_DRAW_MAIN_END, nullptr);
}

// The part of a page with a list. With gel, its rows are on white paper with lines between them
inline lv_color_t list_color() { return gel ? kWhite : kGrey; }
inline void add_line(lv_obj_t *row) {
    if (gel) box(row, 0, lv_obj_get_style_height(row, LV_PART_MAIN) - 1, page_width(), 1, kSeparator, false);
}

}  // namespace igotek
