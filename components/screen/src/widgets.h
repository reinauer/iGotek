// The parts our screens are made of
#pragma once

#include "letters.h"
#include "lvgl.h"

namespace igotek {

// AmigaOS 3.2
inline const lv_color_t kGrey = LV_COLOR_MAKE(0xaa, 0xaa, 0xaa), kBlue = LV_COLOR_MAKE(0x66, 0x88, 0xbb);
inline const lv_color_t kBlack = LV_COLOR_MAKE(0, 0, 0), kWhite = LV_COLOR_MAKE(0xff, 0xff, 0xff);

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

inline lv_area_t area_of(lv_event_t *e) {
    lv_area_t a;
    lv_obj_get_coords(lv_event_get_target_obj(e), &a);
    return a;
}

// The raised edge of AmigaOS, pressed in while a button is down
inline void draw_edge(lv_event_t *e) {
    const bool down = lv_obj_has_state(lv_event_get_target_obj(e), LV_STATE_PRESSED);
    frame(lv_event_get_layer(e), area_of(e), down ? kBlack : kWhite, down ? kWhite : kBlack);
}

inline lv_obj_t *box(lv_obj_t *parent, int x, int y, int w, int h, lv_color_t color, bool raised) {
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_set_pos(o, x, y);
    lv_obj_set_size(o, w, h);
    lv_obj_set_style_bg_color(o, color, 0);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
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

inline lv_obj_t *button(lv_obj_t *parent, int x, int y, int w, int h, lv_event_cb_t clicked, void *data) {
    lv_obj_t *o = box(parent, x, y, w, h, kGrey, true);
    lv_obj_set_clickable(o, true);
    for (const auto event : {LV_EVENT_PRESSED, LV_EVENT_RELEASED, LV_EVENT_PRESS_LOST})
        lv_obj_add_event_cb(o, [](lv_event_t *e) { lv_obj_invalidate(lv_event_get_target_obj(e)); }, event, nullptr);
    lv_obj_add_event_cb(o, clicked, LV_EVENT_CLICKED, data);
    return o;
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

inline lv_obj_t *text_button(lv_obj_t *parent, int x, int y, int w, int h, const char *text, lv_event_cb_t clicked, void *data) {
    lv_obj_t *o = button(parent, x, y, w, h, clicked, data);
    lv_label_set_text(label(o, &kFont16, LV_ALIGN_CENTER, 0, 0), text);
    return o;
}

// The blue bar on top of a page, with the way back
inline lv_obj_t *page_bar(lv_obj_t *page, const char *title, lv_event_cb_t back, void *data) {
    lv_obj_t *bar = box(page, 0, 0, page_width(), kBarHeight, kBlue, true);
    lv_obj_t *o = invisible_button(bar, 0, 0, 180, kBarHeight, back, data);
    lv_label_set_text_fmt(label(o, &kFont20, LV_ALIGN_LEFT_MID, 16, 0), LV_SYMBOL_LEFT "  %s", title);
    return bar;
}

inline void style_scroll_bar(lv_obj_t *o) {
    lv_obj_set_scrollable(o, true);
    lv_obj_set_clickable(o, true);
    lv_obj_set_scroll_dir(o, LV_DIR_VER);
    lv_obj_set_style_width(o, 5, LV_PART_SCROLLBAR);
    lv_obj_set_style_bg_color(o, kBlue, LV_PART_SCROLLBAR);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, LV_PART_SCROLLBAR);
}

inline void prepare_page(lv_obj_t *page) {
    lv_obj_set_style_bg_color(page, kGrey, 0);
    lv_obj_set_style_bg_opa(page, LV_OPA_COVER, 0);
    lv_obj_set_scrollable(page, false);
}

}  // namespace igotek
