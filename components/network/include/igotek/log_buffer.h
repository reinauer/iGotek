// Keeps the latest log messages in memory, as nobody sees the serial port
#pragma once
#include <string>
namespace igotek {
void start_log_buffer();
std::string recent_log();
}  // namespace igotek
