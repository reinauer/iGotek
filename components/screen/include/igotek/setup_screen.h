// Pages that show something and wait: the logo at the start, and how to set up
// Wi-Fi. Needs only LVGL.
#pragma once

#include <functional>

#include "igotek/view.h"
#include "lvgl.h"

namespace igotek {

void draw_splash(lv_obj_t *page);

class SetupScreen {
public:
    SetupScreen(lv_obj_t *page, std::function<void()> on_skip);
    void update(const NetworkState &network);

private:
    std::function<void()> on_skip_;
    NetworkState shown_;
    lv_obj_t *code_, *name_, *password_, *status_, *skip_text_;
};

}  // namespace igotek
