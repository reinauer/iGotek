#include "igotek/log_buffer.h"

#include <algorithm>
#include <cstdarg>
#include <mutex>

#include "esp_log.h"

namespace igotek {
namespace {
constexpr size_t kSize = 24 * 1024;
std::mutex mutex;
std::string text;                      // a ring once it is full
size_t next;

int keep(const char *format, va_list arguments) {
    // Not on the stack: some tasks that log have little of it
    static char line[256];
    std::unique_lock lock(mutex);
    va_list again;
    va_copy(again, arguments);
    const int n = vsnprintf(line, sizeof(line), format, again);
    va_end(again);
    if (n > 0) {
        for (int i = 0; i < std::min<int>(n, sizeof(line) - 1); i++) {
            if (text.size() < kSize) text += line[i];
            else text[next++ % kSize] = line[i];
        }
    }
    lock.unlock();
    return vprintf(format, arguments);
}
}  // namespace

void start_log_buffer() {
    text.reserve(kSize);
    esp_log_set_vprintf(keep);
}

std::string recent_log() {
    std::lock_guard lock(mutex);
    if (text.size() < kSize) return text;
    const size_t at = next % kSize;
    return text.substr(at) + text.substr(0, at);
}
}  // namespace igotek
