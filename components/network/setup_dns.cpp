#include "setup_dns.h"

#include <atomic>
#include <cstdint>
#include <cstring>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lwip/sockets.h"

namespace igotek {
namespace {

std::atomic<bool> wanted, running;

// Turns a question into the answer 192.168.4.1. Returns its length, 0: no answer
int answer(uint8_t *m, int length, int space) {
    if (length < 17 || (m[2] & 0xf8) || m[4] || m[5] != 1) return 0;   // one plain question
    int at = 12;
    while (at < length && m[at]) {
        if (m[at] > 63) return 0;
        at += m[at] + 1;
    }
    const int end = at + 5;
    if (end > length || end + 16 > space) return 0;
    const bool is_a = !m[at + 1] && m[at + 2] == 1;
    m[2] = 0x84 | (m[2] & 1), m[3] = 0;
    m[6] = 0, m[7] = is_a;
    std::memset(m + 8, 0, 4);
    if (!is_a) return end;
    static constexpr uint8_t kRecord[16] = {0xc0, 12, 0, 1, 0, 1, 0, 0, 0, 30, 0, 4, 192, 168, 4, 1};
    std::memcpy(m + end, kRecord, sizeof(kRecord));
    return end + (int)sizeof(kRecord);
}

void dns_task(void *) {
    const int s = socket(AF_INET, SOCK_DGRAM, 0);
    sockaddr_in address = {};
    address.sin_family = AF_INET;
    address.sin_port = htons(53);
    const timeval timeout = {.tv_sec = 1, .tv_usec = 0};
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout));
    if (s >= 0 && !bind(s, (sockaddr *)&address, sizeof(address))) {
        while (wanted) {
            uint8_t message[512];
            sockaddr_storage from;
            socklen_t from_length = sizeof(from);
            const int n = recvfrom(s, message, sizeof(message), 0, (sockaddr *)&from, &from_length);
            if (const int out = n > 0 ? answer(message, n, sizeof(message)) : 0)
                sendto(s, message, out, 0, (sockaddr *)&from, from_length);
        }
    }
    if (s >= 0) close(s);
    running = false;
    vTaskDelete(nullptr);
}

}  // namespace

void start_setup_dns() {
    wanted = true;
    if (!running.exchange(true) && xTaskCreate(dns_task, "setup_dns", 3584, nullptr, 3, nullptr) != pdPASS) running = false;
}

void stop_setup_dns() { wanted = false; }

}  // namespace igotek
