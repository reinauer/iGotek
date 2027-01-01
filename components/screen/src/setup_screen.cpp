#include "igotek/setup_screen.h"

#include "widgets.h"

extern "C" const lv_image_dsc_t kSplashImage;

namespace igotek {

void draw_splash(lv_obj_t *page) {
    lv_obj_set_scrollable(page, false);
    lv_obj_set_style_bg_opa(page, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(page, LV_COLOR_MAKE(0x12, 0x12, 0x0f), 0);
    lv_obj_t *image = lv_image_create(page);
    lv_image_set_src(image, &kSplashImage);
    lv_obj_set_style_image_recolor(image, LV_COLOR_MAKE(0xe9, 0xe5, 0xdb), 0);
    lv_obj_set_style_image_recolor_opa(image, LV_OPA_COVER, 0);
    if (page_width() < 400) lv_image_set_scale(image, 256 * 3 / 4);
    lv_obj_center(image);
}

SetupScreen::SetupScreen(lv_obj_t *page, std::function<void()> on_skip) : on_skip_(std::move(on_skip)) {
    prepare_page(page);
    // The code beside the text, or above it
    const bool lying = page_width() > page_height();
    const int x = lying ? 264 : 24, y = lying ? 66 : 282;
    lv_obj_set_style_radius(box(page, lying ? 24 : 52, lying ? 52 : 54, 216, 216, kWhite, false), gel ? 12 : 0, 0);
    code_ = lv_qrcode_create(page);
    lv_qrcode_set_size(code_, 188);
    lv_qrcode_set_dark_color(code_, kBlack);
    lv_qrcode_set_light_color(code_, kWhite);
    lv_obj_set_pos(code_, lying ? 38 : 66, lying ? 66 : 68);

    lv_label_set_text(label(page, &kFont20, LV_ALIGN_TOP_LEFT, x, lying ? 24 : 18), "Scan to set up Wi-Fi");
    lv_label_set_text(label(page, &kFont14, LV_ALIGN_TOP_LEFT, x, y), "Network");
    name_ = label(page, &kFont20, LV_ALIGN_TOP_LEFT, x, y + 18);
    lv_label_set_text(label(page, &kFont14, LV_ALIGN_TOP_LEFT, x, y + 50), "Password");
    password_ = label(page, &kFont20, LV_ALIGN_TOP_LEFT, x, y + 68);
    status_ = label(page, &kFont14, LV_ALIGN_TOP_LEFT, x, y + (lying ? 106 : 98));
    lv_obj_set_size(status_, lying ? 200 : 272, lying ? 68 : 36);

    lv_obj_t *skip = button(page, x, lying ? 252 : 424, lying ? 200 : 272, 48, [](lv_event_t *e) {
        ((SetupScreen *)lv_event_get_user_data(e))->on_skip_();
    }, this);
    skip_text_ = label(skip, &kFont16, LV_ALIGN_CENTER, 0, 0);
    lv_label_set_text(skip_text_, "Use without Wi-Fi");
}

void SetupScreen::update(const NetworkState &n) {
    if (n == shown_) return;
    if (n.setup_name != shown_.setup_name || n.setup_password != shown_.setup_password) {
        // Phones offer to join when their camera sees this
        const std::string code = "WIFI:T:WPA;S:" + n.setup_name + ";P:" + n.setup_password + ";;";
        lv_qrcode_update(code_, code.data(), code.size());
        set_text(name_, n.setup_name.c_str());
        set_text(password_, n.setup_password.c_str());
    }
    set_text(status_, !n.error.empty() ? n.error.c_str() : !n.network.empty() ? ("Joining " + n.network + "...").c_str()
                      : "The page opens by itself, or go to 192.168.4.1");
    set_text(skip_text_, n.can_go_back ? "Cancel" : "Use without Wi-Fi");
    shown_ = n;
}

}  // namespace igotek
