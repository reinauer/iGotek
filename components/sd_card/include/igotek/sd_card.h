// The SD card slot of the Guition JC3248W535C
#pragma once

#include "igotek/fat_files.h"

namespace igotek {

// There is one slot, so there can be only one of these
class SdCard : public FatFiles {
public:
    State check() override;
};

}  // namespace igotek
