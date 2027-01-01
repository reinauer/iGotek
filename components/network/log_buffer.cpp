#include "igotek/log_buffer.h"

#include <algorithm>
#include <cstdarg>
#include <mutex>

#include "esp_attr.h"
#include "esp_debug_helpers.h"
#include "esp_log.h"
#include "esp_private/panic_internal.h"
#include "esp_cpu_utils.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "xtensa_context.h"

namespace igotek {
namespace {
constexpr size_t kSize = 24 * 1024;
std::mutex mutex;
std::string text, before;              // text is a ring once it is full
size_t next;

// In memory that nothing clears at a restart. Everything in it may be nonsense after power-on
struct Survivor {
    static constexpr uint32_t kMagic = 0x69476f74;
    static constexpr size_t kRoom = 6 * 1024;
    uint32_t magic, next, length;
    char text[kRoom];

    void add(char c) {
        text[next % kRoom] = c;
        next = (next + 1) % kRoom;
        if (length < kRoom) length++;
    }
    void add(const char *s) { while (*s) add(*s++); }
};
RTC_NOINIT_ATTR Survivor survivor;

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
            survivor.add(line[i]);
        }
    }
    lock.unlock();
    return vprintf(format, arguments);
}
}  // namespace

void start_log_buffer() {
    const esp_reset_reason_t why = esp_reset_reason();
    if (why != ESP_RST_POWERON && survivor.magic == Survivor::kMagic && survivor.next < Survivor::kRoom && survivor.length <= Survivor::kRoom) {
        before.reserve(survivor.length);
        for (size_t i = Survivor::kRoom + survivor.next - survivor.length; before.size() < survivor.length; i++) before += survivor.text[i % Survivor::kRoom];
        // Its first line is probably not complete
        if (survivor.length == Survivor::kRoom) before.erase(0, before.find('\n') + 1);
    }
    survivor.magic = Survivor::kMagic;
    survivor.next = survivor.length = 0;
    text.reserve(kSize);
    esp_log_set_vprintf(keep);
}

std::string recent_log() {
    std::lock_guard lock(mutex);
    std::string out = before.empty() ? "" : before + "\n---------- iGotek has restarted ----------\n\n";
    const size_t at = text.size() < kSize ? 0 : next % kSize;
    return out.append(text, at).append(text, 0, at);
}

// After a crash, before the system prints what it knows to the serial port and restarts.
// Nothing works any more, so this takes no memory and waits for nobody
extern "C" void __real_esp_panic_handler(panic_info_t *info);
extern "C" void __wrap_esp_panic_handler(panic_info_t *info) {
    static bool done;
    if (!done && survivor.magic == Survivor::kMagic && survivor.next < Survivor::kRoom) {
        done = true;
        const auto number = [](uint32_t n) {
            survivor.add(" 0x");
            for (int i = 28; i >= 0; i -= 4) survivor.add("0123456789abcdef"[n >> i & 15]);
        };
        survivor.add("\nCrash: ");
        if (g_panic_abort && g_panic_abort_details) survivor.add(g_panic_abort_details);
        else if (info->reason) survivor.add(info->reason);
        survivor.add(info->core ? ", core 1. Task: " : ", core 0. Task: ");
        survivor.add(pcTaskGetName(xTaskGetCurrentTaskHandleForCore(info->core)));
        // For xtensa-esp32s3-elf-addr2line -e igotek.elf
        survivor.add("\nBacktrace:");
        if (const auto *f = (const XtExcFrame *)info->frame) {
            esp_backtrace_frame_t frame = {(uint32_t)f->pc, (uint32_t)f->a1, (uint32_t)f->a0, f};
            number(esp_cpu_process_stack_pc(frame.pc));
            for (int i = 0; i < 24 && frame.next_pc && esp_backtrace_get_next_frame(&frame); i++) number(esp_cpu_process_stack_pc(frame.pc));
        }
        survivor.add('\n');
    }
    __real_esp_panic_handler(info);
}
}  // namespace igotek
