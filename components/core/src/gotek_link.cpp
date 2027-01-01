#include "igotek/gotek_link.h"

#include <cstdlib>

namespace igotek {
namespace {

constexpr size_t kFileSize = 4096, kStatusAt = 512, kSettingsAt = 1024;

// "name = value" lines, up to a NUL
GotekSettings read_items(std::string_view text) {
    GotekSettings items;
    text = text.substr(0, text.find('\0'));
    while (!text.empty()) {
        const size_t end = text.find('\n');
        const std::string_view line = text.substr(0, end);
        text = end == text.npos ? std::string_view() : text.substr(end + 1);
        const size_t equals = line.find(" = ");
        if (equals != line.npos && equals)
            items.emplace_back(line.substr(0, equals), line.substr(equals + 3));
    }
    return items;
}

}  // namespace

std::string new_link_file() {
    std::string s(kFileSize, '\0');
    return s.replace(0, 8, "USBLINK2");
}

std::string gotek_request(uint32_t number, std::string_view what) {
    std::string s = "USBLINK2\nrequest = " + std::to_string(number) + " " + std::string(what) + "\n";
    s.resize(kStatusAt);
    return s;
}

std::optional<GotekStatus> parse_link_file(std::string_view content, const std::optional<GotekStatus> &before) {
    if (content.size() < kFileSize) return std::nullopt;
    const GotekSettings items = read_items(content.substr(kStatusAt, kSettingsAt - kStatusAt));
    const auto text = [&](std::string_view name) -> std::string {
        for (const auto &[n, value] : items) if (n == name) return value;
        return "";
    };
    const auto number = [&](std::string_view name) { return (uint32_t)std::strtoul(text(name).c_str(), nullptr, 10); };
    const auto yes = [&](std::string_view name) { return text(name) == "yes"; };

    GotekStatus s;
    s.sequence = number("report");
    if (!s.sequence) return std::nullopt;
    s.track = (uint8_t)number("track");
    s.side = (uint8_t)number("side");
    s.selected = yes("selected");
    s.writing = yes("writing");
    s.direct_access = yes("direct-access");
    s.ejected = yes("ejected");
    if (!text("request").empty()) s.request = number("request");
    if (!text("reload").empty()) s.reload = yes("reload");
    s.error = (uint8_t)number("error");
    s.version = text("version");
    s.chip = text("chip");
    // Older ones only tell which firmware they need
    if (s.chip.empty() && !text("mcu").empty()) s.chip = text("mcu") == "at32f435" ? "AT32F435" : "STM32F105 or AT32F415";
    s.uptime = number("uptime");
    s.reset = text("reset");
    s.settings_from = number("settings");
    // They are complete once a report refers to them. After that the Gotek may
    // be writing them again, so do not look twice.
    if (before && before->connected && before->sequence <= s.sequence && before->settings_from == s.settings_from)
        s.settings = before->settings;
    else
        s.settings = read_items(content.substr(kSettingsAt));
    return s;
}

std::string to_ff_cfg(const GotekSettings &settings) {
    std::string s;
    for (const auto &[name, value] : settings) s += name + " = " + value + "\r\n";
    return s;
}

}  // namespace igotek
