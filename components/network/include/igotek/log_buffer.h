// Keeps the latest log messages in memory, as nobody sees the serial port. The last ones
// survive a restart or a crash, but not a power cut
#pragma once
#include <string>
namespace igotek {
void start_log_buffer();
// First those from before the last restart, if there are any
std::string recent_log();
}  // namespace igotek
