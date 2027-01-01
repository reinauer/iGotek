#pragma once

#include "igotek/disk_service.h"

namespace igotek {

// The chip's USB port, acting as the stick in the Gotek.
class UsbStick : public UsbLink {
public:
    // Call once, before the first insert. The stick stays unplugged until then.
    void start(DiskService &disks);
    void connect() override;
    void disconnect() override;
    void pause() override;
    // Is somebody using the stick?
    bool in_use() const;
    // To be called by the task that inserts disks. Tries again if the Gotek does
    // not answer though there is a disk
    void every_second();
    void start_again();
    // Restarts so that a computer can install new software, as if BOOT was held.
    // Lasts until the power goes or the installer is done.
    [[noreturn]] void restart_for_install();
};

}  // namespace igotek
