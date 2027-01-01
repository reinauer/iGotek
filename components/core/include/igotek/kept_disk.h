// The one disk of a board without a card slot. It is used from RAM and kept in
// flash, so that it is still there when the power has been away.
//
// The flash has a few blocks more than a disk needs. A changed block goes into a
// free one, and a new record then says which blocks make up the disk. Without
// power at any moment, either the old or the new record counts. This also spreads
// the wear.
#pragma once

#include <atomic>
#include <bitset>
#include <mutex>

#include "igotek/virtual_volume.h"

namespace igotek {

// Erasing makes all bits of a block 1, writing only makes bits 0
class Flash {
public:
    static constexpr uint32_t kBlock = 4096;
    virtual ~Flash() = default;
    virtual uint32_t size() const = 0;
    virtual bool erase(uint32_t at) = 0;       // one block
    virtual bool write(uint32_t at, const uint8_t *data, size_t length) = 0;
    virtual bool read(uint32_t at, uint8_t *data, size_t length) = 0;
};

struct KeptDiskView {
    enum class Problem {
        kNone,
        kNoMemory,                     // this board cannot have a disk
        kLost,                         // the power went before a new disk was saved
        kIncomplete,                   // the power went before all changes were saved
        kNotSaved,                     // the flash does not work, it is tried again
    } problem = Problem::kNone;
    std::string name = {}, lost = {};  // of the disk, and of the one that is lost
    uint32_t size = 0;                 // 0: there is none
    bool saved = true;                 // the power may go
    bool changed = false;              // the Amiga has written to it
    bool operator==(const KeptDiskView &) const = default;
};

// To be used by one task, except for view(), receive() and the store
class KeptDisk {
public:
    static constexpr uint32_t kBlocks = 232;   // even 84 cylinders fit
    static constexpr uint32_t kMaxSize = kBlocks * Flash::kBlock;

    // memory: kMaxSize bytes, or null if there are not that many
    KeptDisk(Flash &flash, uint8_t *memory);

    // Gets the disk from flash. False: there is none
    bool load();
    // An empty Amiga disk. It is not kept before the Amiga writes to it
    void make_blank();

    // A new disk, while none is in the drive. If it does not arrive completely,
    // load() brings back the old one, which should be saved before
    bool begin(const std::string &name, uint32_t size);
    bool receive(const uint8_t *data, size_t length);
    bool finish();

    // The disk for the drive, null if there is none. Works until begin()
    std::shared_ptr<ImageStore> store();
    KeptDiskView view() const;

    // Saves what has changed, once the Amiga has stopped writing. Call it often: it
    // does one small step, as everything else has to wait for the flash. now: in ms.
    // True if there is more to do right now
    bool poll(int64_t now);
    // Does not wait: one step, or all of it. False if the flash does not work
    bool save_some();
    bool save();

private:
    static constexpr uint32_t kRecordBlocks = 4, kDataBlocks = 236;
    static constexpr uint8_t kNowhere = 0xff;
    enum Flags : uint8_t { kMore = 1, kReplacing = 2, kChanged = 4 };
    struct Record {
        char magic[8];
        uint32_t number;               // the highest one counts
        uint32_t size;                 // of the disk, 0 if there is none
        uint8_t flags;
        uint8_t next;                  // where to look for a free block
        uint8_t unused[2];
        uint8_t map[kBlocks];          // where each block of the disk is
        char name[256];
        uint32_t checksum;
    };
    static_assert(sizeof(Record) == 512);
    using Blocks = std::bitset<kBlocks>;
    class Store;

    uint32_t used_blocks() const { return (size_ + Flash::kBlock - 1) / Flash::kBlock; }
    void start_round();
    bool step();
    bool save_block(uint32_t block);
    bool write_record(uint32_t size, uint8_t flags);
    int free_block() const;
    bool complete() const;

    Flash &flash_;
    uint8_t *const memory_;
    std::atomic<bool> used_ = false;   // the Gotek has asked for something
    std::atomic<uint32_t> number_ = 0; // of the disk: the store of an old one does not work any more

    mutable std::mutex mutex_;         // protects these, and the memory
    KeptDiskView view_;
    Blocks dirty_;                     // changed since they were last copied
    bool written_ = false;

    std::string name_;
    uint32_t size_ = 0, received_ = 0;
    bool receiving_ = false;
    bool new_ = false;                 // not in flash yet
    bool blank_ = false;               // nor should it be
    bool saving_ = false;
    Blocks round_;                     // to be saved now
    Record record_ = {};               // the newest one in flash
    uint8_t map_[kBlocks];             // for the next one
    uint32_t slot_ = 0;                // where that goes
    bool slot_known_ = false;
    int64_t first_write_ = -1, last_write_ = 0, last_use_ = -1000, last_step_ = -1000, retry_at_ = 0;
};

}  // namespace igotek
