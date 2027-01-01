// What the touch screen and the web page show
#pragma once

#include "igotek/kept_disk.h"
#include "igotek/library.h"
#include "igotek/picture.h"

namespace igotek {

struct NetworkState {
    enum class Mode { kOff, kSetup, kConnecting, kConnected } mode = Mode::kOff;
    std::string setup_name, setup_password;   // our own network, while in setup
    std::string network;               // the user's network
    std::string address;               // while connected
    std::string name;                  // what the user calls this device, or empty
    std::string host;                  // without ".local"
    std::string error;                 // why the last attempt failed
    bool can_go_back = false;          // in setup, but there is a known network
    bool operator==(const NetworkState &) const = default;
};

// The picture of the box a game came in
struct Cover {
    static constexpr int kWidth = 142, kHeight = 98;   // space on the screen
    uint32_t number = 0;               // every cover has another one
    std::string owner;
    const char *type = "";             // of the file: "image/png"
    std::vector<uint8_t> file;         // as it was found
    Picture small;
};

// What is new on GitHub
struct OnlineUpdateState {
    enum class Busy { kNo, kChecking, kInstalling } busy = Busy::kNo;
    int progress = 0;                  // percent, while installing
    bool checked = false;              // GitHub has answered
    bool test_versions = false;        // the user wants versions that are not released
    std::string version, gotek_version;    // the latest ones, empty if not known
    std::string error;
    bool operator==(const OnlineUpdateState &) const = default;
};

struct View {
    DriveState drive;
    LibraryView library;
    bool usb_connected = false;
    std::optional<GotekStatus> gotek;
    NetworkState network;
    std::shared_ptr<const Cover> cover;   // null if there is none
    OnlineUpdateState update;
    std::optional<KeptDiskView> kept;  // only for boards without a card slot
    bool gel = false;                  // the style, or else AmigaOS
};

}  // namespace igotek
