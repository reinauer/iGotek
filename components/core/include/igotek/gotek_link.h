// What a Gotek with our FlashFloppy tells us about itself. It writes this to
// a file on the stick, see docs/usb-link.md in the FlashFloppy fork.
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace igotek {

constexpr char kLinkFile[] = "USBLINK.SYS";
// Content of that file as we offer it
std::string new_link_file();
// The beginning of that file, which asks the Gotek for something, once for each new
// number: "eject" the disk, or "reload" everything from the stick after that
std::string gotek_request(uint32_t number, std::string_view what);

// Settings by their names in FF.CFG, with values as FF.CFG has them
using GotekSettings = std::vector<std::pair<std::string, std::string>>;

struct GotekStatus {
    bool connected = true;     // false: from before the last change of disk
    uint32_t sequence = 0;     // goes up with every report
    uint8_t track = 0, side = 0;
    bool selected = false;     // the Amiga is using the drive
    bool writing = false;
    bool direct_access = false;
    bool ejected = false;
    // The last request that it has seen. Empty: this version does not look for any
    std::optional<uint32_t> request;
    // It reads the stick again now, and does not write to the old one any more.
    // Empty: this version cannot do that
    std::optional<bool> reload;
    uint8_t error = 0;         // the Gotek has stopped and shows an error
    std::string version;       // of FlashFloppy
    std::string mcu;           // stm32f105 (or AT32F415), at32f435
    uint32_t uptime = 0;       // seconds since it started
    std::string reset;         // why it started: power, software, other

    GotekSettings settings;    // all that it has, also ones that we do not know
    uint32_t settings_from = 0;  // the report that they came with
};

// Reads what the Gotek has written to the link file, if it has. `before` is
// what this returned last time.
std::optional<GotekStatus> parse_link_file(std::string_view content,
                                           const std::optional<GotekStatus> &before = std::nullopt);

// All settings as an FF.CFG
std::string to_ff_cfg(const GotekSettings &settings);

}  // namespace igotek
