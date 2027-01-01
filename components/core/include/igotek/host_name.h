// The address that goes with the name of a device
#pragma once

#include <string>

namespace igotek {

// "Amiga 4000 (left)" -> "amiga-4000-left". Empty if nothing in the name can be used
std::string host_name(const std::string &name);

}  // namespace igotek
