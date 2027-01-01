// The SD card slot of the Guition JC3248W535C
#pragma once

#include "igotek/library.h"

namespace igotek {

// There is one slot, so there can be only one of these
class SdCard : public Card {
public:
    State check() override;
    std::unique_ptr<FolderReader> read_folder(const std::string &path) override;
    std::shared_ptr<ImageStore> open(const std::string &path) override;
    bool exists(const std::string &path) override;
    std::unique_ptr<NewFile> create(const std::string &path) override;
    bool remove(const std::string &path) override;
};

}  // namespace igotek
