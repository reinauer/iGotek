// The touch screen of the Guition JC3248W535C
#pragma once

#include <functional>

#include "igotek/disk_screen.h"
#include "igotek/main_screen.h"
#include "igotek/settings_screen.h"

namespace igotek {

// Called from the screen's own task; must return quickly
struct ScreenCalls {
    std::function<View()> view;
    // The screen fills in what leads from one page to another
    MainCalls main;
    DiskCalls disk;
    SettingsCalls settings;
    std::function<void(const std::string &words)> search;
    std::function<void()> on_leave_setup;
    // Which way the picture lies, 0 to 3, each 90 degrees further. Told when the user changes it
    int direction = 0;
    std::function<void(int)> save_direction;
};

// Returns false if the screen does not work
bool start_screen(const std::string &version, ScreenCalls calls);

struct ScreenSize { int width, height; };
ScreenSize screen_size();              // changes when the user turns the picture
// What the screen shows now: one row of it as RGB565, up to this width
void read_screen(int row, uint16_t *out, int width);
// Acts like a finger on the screen, from another place. Cannot start the install
// mode, as nobody might be there to end it
void touch_screen(int x, int y, bool down);

// Leaves the picture on, for a restart into a mode that does not know the screen
void keep_screen_on();

}  // namespace igotek
