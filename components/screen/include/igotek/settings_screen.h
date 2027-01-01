// The pages for settings, of iGotek and of the Gotek. Need only LVGL.
#pragma once

#include <functional>
#include <map>
#include <string>
#include <vector>

#include "igotek/view.h"
#include "lvgl.h"

namespace igotek {

struct SettingsCalls {
    std::function<void()> set_up_wifi;
    std::function<void()> turn;            // the picture by 90 degrees
    std::function<void(bool)> set_gel;     // or else AmigaOS, see look.h
    enum class Update { kCheck, kIgotek, kGotek };
    std::function<void(Update)> update;
    std::function<void()> install_mode;    // restart so that a computer can install new software
    std::function<void(const GotekSettings &)> change_gotek;
    std::function<void()> back, gotek_page;    // filled in by the screen
};

class SettingsScreen {
public:
    SettingsScreen(lv_obj_t *page, const std::string &version, SettingsCalls calls);
    void update(const View &view);

private:
    struct Row { lv_obj_t *box, *name, *info, *button, *text; };
    Row add_row(lv_obj_t *parent, const char *name, const char *button, lv_event_cb_t clicked);

    const std::string version_;
    SettingsCalls calls_;
    int next_row_ = 0;
    Row wifi_, igotek_, gotek_, gotek_update_;
    bool newer_ = false;               // iGotek
};

// The settings of the Gotek that people change most. The web page has all of them
class GotekScreen {
public:
    GotekScreen(lv_obj_t *page, std::function<void(const GotekSettings &)> change, std::function<void()> back);
    void update(const View &view);

private:
    enum Item { kDisplay, kTurned, kBrightness, kDisplayOff, kSound, kWriteProtect, kItems };
    struct Row { GotekScreen *screen; Item item; lv_obj_t *box, *value; };
    void step(Item item, int by);
    std::string text(Item item) const;
    std::string value(const char *option) const;
    void show_values();

    std::function<void(const GotekSettings &)> change_;
    std::function<void()> back_;
    GotekSettings known_;
    std::map<std::string, std::string> changes_;
    Row rows_[kItems];
    lv_obj_t *list_, *note_, *save_;
};

}  // namespace igotek
