// Looks for new versions of iGotek and of FlashFloppy on GitHub: once a day,
// and when asked. Installs them only when told to.
//
// There is a file latest.json beside the updates, made by installer/make.py:
//   {"version": "1.0", "gotek": "1.0", "files": {"jc3248": "igotek-jc3248.bin",
//    "super-mini": "igotek-super-mini.bin", "gotek": "flashfloppy-1.0.upd"}}
#pragma once

#include "igotek/gotek_update.h"
#include "igotek/view.h"

namespace igotek {

struct OnlineUpdateCalls {
    std::string board, version;
    std::function<View()> view;
    // Does something in the main task, and waits for it
    std::function<void(const std::function<void()> &)> run;
    // Both are called by way of run()
    std::function<void()> restart, offer_gotek_update;
    GotekUpdateStore &gotek_update;
    // Settings that survive a restart
    std::function<std::string(const char *key)> load;
    std::function<void(const char *key, const std::string &value)> save;
};

void start_online_update(OnlineUpdateCalls calls);
OnlineUpdateState online_update_state();
// These return at once. False if it is busy
bool check_online_update();
bool install_online_update(bool gotek);
// Versions that were not released: the latest state of the main branch
void use_test_versions(bool on);

}  // namespace igotek
