#include "igotek/host_name.h"

namespace igotek {

std::string host_name(const std::string &name) {
    constexpr size_t kLongest = 63;    // for DNS
    std::string out;
    bool gap = false;
    for (char c : name) {
        if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
        if ((c < 'a' || c > 'z') && (c < '0' || c > '9')) {
            gap = !out.empty();
            continue;
        }
        if (out.size() + gap >= kLongest) break;
        if (gap) out += '-';
        gap = false;
        out += c;
    }
    return out;
}

}  // namespace igotek
