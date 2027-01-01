// Files on a volume that FatFs has mounted. Also runs on a PC, see test/host
#pragma once

#include "igotek/library.h"

namespace igotek {

struct FatVolume {
    std::string drive;                 // how FatFs calls it, "0:"
    bool gone = false;
};

class FatFiles : public Card {
public:
    std::unique_ptr<FolderReader> read_folder(const std::string &path) override;
    std::shared_ptr<ImageStore> open(const std::string &path, uint32_t place = 0) override;
    bool exists(const std::string &path) override;
    std::unique_ptr<NewFile> create(const std::string &path) override;
    bool remove(const std::string &path) override;

protected:
    bool ready() const { return volume_ && !volume_->gone; }
    std::shared_ptr<FatVolume> volume_;    // each card has its own
};

}  // namespace igotek
