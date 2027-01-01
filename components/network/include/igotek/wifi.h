// Joins the user's Wi-Fi. Until one is known, iGotek opens its own.
#pragma once

#include <functional>
#include <string>
#include <vector>

#include "igotek/view.h"

namespace igotek {

struct WifiNetwork {
    std::string name;
    int signal = 0;                    // dBm
    bool open = false;
};

struct WifiMemory {
    std::function<std::string(const char *key)> load;
    std::function<void(const char *key, const std::string &value)> save;
};

// NVS must be ready. setup_password: empty means one is made up, which only
// makes sense if there is a screen to show it.
void start_wifi(WifiMemory memory, const std::string &setup_password);
NetworkState wifi_state();
// While one of these exists, we do not look for a better access point, which takes a few seconds
struct WifiInUse {
    WifiInUse();
    ~WifiInUse();
    WifiInUse(const WifiInUse &) = delete;
};
// Changes the name of this device and with it its address, at once. Without a name it has
// the usual one again. Returns what is wrong with the name, or null
const char *rename_device(const std::string &name);
// Takes a few seconds
std::vector<WifiNetwork> scan_wifi();
// Remembers the network once it has worked
void join_wifi(const std::string &name, const std::string &password);
// Opens our own network. The user's is kept until another one works
void set_up_wifi();
// Back to the known network. Without one, Wi-Fi is off from now on
void leave_wifi_setup();

}  // namespace igotek
