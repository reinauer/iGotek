// The web page and the API under it, /api/v1
#pragma once

#include <functional>
#include <string>

#include "igotek/gotek_update.h"
#include "igotek/view.h"

namespace igotek {

struct WebCalls {
    std::string board, version;
    std::function<View()> view;
    // Does something in the task that owns card and library, and waits for it
    std::function<void(const std::function<void()> &)> run;
    std::function<void()> prepare_restart;     // in that task
    std::function<void(bool)> set_gel;
    // The password, as WebLogin keeps it, or nothing
    std::string login_key;
    std::function<void(const std::string &)> save_login_key;
    Library &library;
    Card &card;
    DiskService &disks;
    GotekUpdateStore &gotek_update;
    KeptDisk *kept;                    // for boards without a card slot
    // The picture on the screen, if there is one
    std::function<void(int &width, int &height)> screen_size = nullptr;
    std::function<void(int row, uint16_t *out, int width)> read_screen = nullptr;
    std::function<void(int x, int y, bool down)> touch_screen = nullptr;
};

void start_web_server(WebCalls calls);
// For those who forgot it
bool web_has_password();
void remove_web_password();

}  // namespace igotek
