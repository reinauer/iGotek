// The one place that knows which disk is in the drive. Touch screen, web page
// and API ask it for changes and are told about every change, whoever made it.
#pragma once

#include <chrono>
#include <functional>
#include <mutex>

#include "igotek/gotek_link.h"
#include "igotek/virtual_volume.h"

namespace igotek {

// The USB plug, as far as the Gotek can tell.
class UsbLink {
public:
    virtual ~UsbLink() = default;
    virtual void connect() = 0;
    // Returns once the Gotek must have noticed.
    virtual void disconnect() = 0;
    // Gives the Gotek 10 ms to answer
    virtual void pause() = 0;
};

// New firmware for a Gotek that runs our FlashFloppy
struct GotekUpdate {
    std::string version;              // exactly as it will report it, up to 15 characters
    std::shared_ptr<ImageStore> file; // flashfloppy-<version>.upd
};

// The part of an update file for the usual chips, STM32F105 and alike. This is all that
// the bootloader of FlashFloppy 3.30 and older knows, as FF_Gotek*.upd. Null if there is none
std::shared_ptr<ImageStore> old_update_file(const std::shared_ptr<ImageStore> &file);
// True if it has a new bootloader. This removes itself when it is done, so that the
// Gotek would install it again and again without anybody pressing a button
bool updates_bootloader(const std::shared_ptr<ImageStore> &file);

struct DriveState {
    std::vector<std::string> disks;   // all disks of the inserted set
    int current = -1;                 // index into disks, -1: drive is empty
    bool operator==(const DriveState &) const = default;
};

class DiskService {
public:
    using Listener = std::function<void(const DriveState &)>;

    explicit DiskService(UsbLink &link) : link_(link) {}

    // Listeners are called without any lock held, from the task that made or
    // noticed the change. Add them before the first insert.
    void add_listener(Listener listener) { listeners_.push_back(std::move(listener)); }

    // Settings for the Gotek (FF.CFG lines), used at next insert. They must be
    // complete: FlashFloppy after 3.44 resets everything that FF.CFG does not
    // name. As long as this is empty there is no FF.CFG, and the Gotek keeps
    // the settings it has.
    void set_gotek_config(std::string config);

    // Inserts a set of disks, of which one is in the drive. If this fails, the
    // previous disk stays in. The stick stays plugged in if the Gotek can do that.
    // ejected: it is only on the stick, as after eject()
    bool insert(std::vector<VirtualVolume::ImageFile> set, size_t current, bool ejected = false);
    // Our own FlashFloppy can take the disk out while the stick stays plugged in.
    // True if it did: The disk is then still on the stick, and somebody may put
    // it back with the Gotek's buttons. Otherwise this is the same as unplug()
    bool eject();
    // Takes the disk out for good: nobody uses its image after this
    void unplug();
    // The Amiga keeps the end of what it writes in memory for up to two seconds,
    // even when the program that wrote it has finished. Who takes the disk out
    // while this is true destroys files
    bool just_written() const;
    void set_write_pause(std::chrono::milliseconds pause) { write_pause_ = pause; }
    DriveState state() const;

    // The latest report from the Gotek. Empty until it sends one, which only
    // our own FlashFloppy does.
    std::optional<GotekStatus> gotek() const;

    // Changes some of the settings that the Gotek has reported. It reads them
    // when the stick is plugged in, so this takes the disk out and in again, as soon
    // as the Amiga has finished writing.
    // Fails if we do not know the Gotek's settings or one of the names.
    bool change_gotek_settings(const GotekSettings &changes);
    // To store it, and give it to set_gotek_config() after a restart
    std::string gotek_config() const;

    // Offers an update beside the disks, or nothing from the next insert on. The
    // Gotek installs it as soon as it sees it, without anybody pressing a button,
    // if it runs another version. Keep offering until it reports the new one. For a
    // new bootloader somebody has to press them.
    void offer_gotek_update(std::optional<GotekUpdate> update);
    std::optional<GotekUpdate> gotek_update() const;
    // Takes the disk out and in again, as soon as the Amiga has finished writing.
    // Fails if there is none
    bool plug_in_again();

    // Call this regularly: notices reports from the Gotek, and when the Gotek
    // itself changed the disk.
    void poll();

    // For the USB driver
    uint32_t sector_count() const;    // 0: no stick
    // False: the Gotek has to ask again
    bool ready(uint32_t sector, size_t sectors);
    bool read(uint32_t sector, uint8_t *data, size_t sectors);
    bool write(uint32_t sector, const uint8_t *data, size_t sectors);

private:
    // With change_mutex_ held
    bool plug_in(std::vector<VirtualVolume::ImageFile> set, size_t current, bool ejected = false);
    void pull_out();
    bool ask_to_eject();
    // Takes the volume, unless this returns false
    bool ask_to_reload(std::unique_ptr<VirtualVolume> &volume, const DriveState &state, const std::vector<std::string> &ejected);
    bool plug_in_later();
    // With mutex_ held
    void read_report();
    void put_in(std::unique_ptr<VirtualVolume> &volume, const DriveState &state, const std::vector<std::string> &ejected);
    void notify(const DriveState &state);

    UsbLink &link_;
    std::vector<Listener> listeners_;
    std::mutex change_mutex_;         // one insert or eject at a time
    std::vector<VirtualVolume::ImageFile> set_;  // protected by it
    mutable std::mutex mutex_;        // protects everything below
    std::unique_ptr<VirtualVolume> volume_;
    std::string gotek_config_;
    std::optional<GotekUpdate> update_;
    DriveState state_;
    std::optional<GotekStatus> gotek_;
    uint32_t serial_ = 0;
    uint32_t requests_ = 0;
    std::chrono::milliseconds write_pause_{3000};
    std::optional<std::chrono::steady_clock::time_point> image_written_;
    bool written_ = false;
    std::vector<std::string> ejected_;  // on the stick, though the drive is empty
    bool later_ = false;              // out and in again, when the Amiga has finished writing
    bool reloaded_ = false;           // the last change was without unplugging
    // Comes in when the Gotek leaves the old one. Then this has the old one
    struct Next { std::unique_ptr<VirtualVolume> volume; DriveState state; std::vector<std::string> ejected; uint32_t request; bool done; };
    std::optional<Next> next_;
};

}  // namespace igotek
