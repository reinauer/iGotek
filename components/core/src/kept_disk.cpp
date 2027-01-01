#include "igotek/kept_disk.h"

#include <algorithm>
#include <cstring>
#include <vector>

#include "igotek/amiga_disk.h"
#include "miniz.h"

namespace igotek {
namespace {

constexpr char kMagic[8] = "igotdsk";
// When to save, in ms: after the last write, but not later than this after the first
constexpr int64_t kQuiet = 1500, kLatest = 10000;
// Between two steps while the Gotek uses the disk, which has to wait for each
constexpr int64_t kPause = 60, kInUse = 500;
constexpr int64_t kRetryAfter = 10000;

uint32_t checksum(const void *data, size_t length) {
    return mz_crc32(MZ_CRC32_INIT, (const unsigned char *)data, length);
}

}  // namespace

class KeptDisk::Store : public ImageStore {
public:
    Store(KeptDisk &disk, uint32_t size) : disk_(disk), size_(size), number_(disk.number_) {}
    uint32_t size() const override { return size_; }
    bool read(uint32_t at, uint8_t *data, size_t length) override {
        if (at > size_ || length > size_ - at || number_ != disk_.number_) return false;
        disk_.used_ = true;
        std::memcpy(data, disk_.memory_ + at, length);
        return true;
    }
    bool write(uint32_t at, const uint8_t *data, size_t length) override {
        if (at > size_ || length > size_ - at || number_ != disk_.number_) return false;
        if (!length) return true;
        disk_.used_ = true;
        const std::lock_guard lock(disk_.mutex_);
        std::memcpy(disk_.memory_ + at, data, length);
        for (uint32_t b = at / Flash::kBlock; b <= (at + length - 1) / Flash::kBlock; b++) disk_.dirty_.set(b);
        disk_.written_ = true;
        disk_.view_.saved = false;
        disk_.view_.changed = true;
        return true;
    }

private:
    KeptDisk &disk_;
    const uint32_t size_, number_;
};

KeptDisk::KeptDisk(Flash &flash, uint8_t *memory) : flash_(flash), memory_(memory) {
    std::memset(map_, kNowhere, sizeof(map_));
    std::memset(record_.map, kNowhere, sizeof(record_.map));
    if (!memory) view_.problem = KeptDiskView::Problem::kNoMemory;
}

KeptDiskView KeptDisk::view() const {
    const std::lock_guard lock(mutex_);
    return view_;
}

bool KeptDisk::load() {
    if (!memory_) return false;
    receiving_ = new_ = blank_ = saving_ = false;
    first_write_ = -1;
    size_ = 0;
    name_.clear();
    round_.reset();
    Record newest = {};
    bool found = false;
    for (uint32_t at = 0; at < kRecordBlocks * Flash::kBlock; at += sizeof(Record)) {
        Record r;
        if (!flash_.read(at, (uint8_t *)&r, sizeof(r)) || std::memcmp(r.magic, kMagic, sizeof(kMagic)) ||
            r.checksum != checksum(&r, offsetof(Record, checksum)) || (found && r.number <= newest.number)) continue;
        newest = r;
        found = true;
        slot_ = at / sizeof(Record);
    }
    // The record behind it may be half written, so go on in another block
    slot_known_ = false;
    std::memset(map_, kNowhere, sizeof(map_));
    if (!found) std::memset(newest.map, kNowhere, sizeof(newest.map));
    record_ = newest;
    bool ok = found && newest.size && newest.size <= kMaxSize && !newest.name[sizeof(newest.name) - 1];
    if (ok) {
        const uint32_t blocks = (newest.size + Flash::kBlock - 1) / Flash::kBlock;
        std::bitset<256> taken;
        for (uint32_t b = 0; ok && b < blocks; b++) {
            const uint8_t from = newest.map[b];
            ok = from < kDataBlocks && !taken[from] &&
                 flash_.read((kRecordBlocks + from) * Flash::kBlock, memory_ + b * Flash::kBlock, Flash::kBlock);
            taken.set(from);
        }
    }
    if (ok) {
        std::memcpy(map_, newest.map, sizeof(map_));
        size_ = newest.size;
        name_ = newest.name;
    }
    const std::lock_guard lock(mutex_);
    dirty_.reset();
    written_ = false;
    view_ = {};
    if (ok) {
        view_.name = name_;
        view_.size = size_;
        view_.changed = newest.flags & kChanged;
        if (newest.flags & kMore) view_.problem = KeptDiskView::Problem::kIncomplete;
    } else if (found) {
        view_.lost = std::string(newest.name, strnlen(newest.name, sizeof(newest.name)));
        view_.problem = KeptDiskView::Problem::kLost;
    }
    return ok;
}

void KeptDisk::make_blank() {
    if (!memory_) return;
    const KeptDiskView before = view();
    if (!begin("Empty disk.adf", kAmigaDiskSize)) return;
    format_amiga_disk(memory_, "Empty");
    received_ = size_;
    finish();
    blank_ = true;
    const std::lock_guard lock(mutex_);
    view_.saved = true;
    if (before.problem == KeptDiskView::Problem::kLost) view_.problem = before.problem, view_.lost = before.lost;
}

bool KeptDisk::begin(const std::string &name, uint32_t size) {
    if (!memory_ || !size || size > kMaxSize || name.empty() || name.size() >= sizeof(record_.name)) return false;
    // Its memory is needed, though it may still be on the stick
    number_++;
    receiving_ = true;
    saving_ = blank_ = false;
    round_.reset();
    name_ = name;
    size_ = size;
    received_ = 0;
    const std::lock_guard lock(mutex_);
    dirty_.reset();
    view_ = {};
    return true;
}

bool KeptDisk::receive(const uint8_t *data, size_t length) {
    if (!receiving_ || length > size_ - received_) return false;
    std::memcpy(memory_ + received_, data, length);
    received_ += length;
    return true;
}

bool KeptDisk::finish() {
    if (!receiving_ || received_ != size_) return false;
    std::memset(memory_ + size_, 0, used_blocks() * Flash::kBlock - size_);
    receiving_ = false;
    new_ = true;
    first_write_ = -1;
    retry_at_ = 0;
    std::memset(map_, kNowhere, sizeof(map_));
    const std::lock_guard lock(mutex_);
    dirty_.reset();
    written_ = false;
    view_ = {.name = name_, .size = size_, .saved = false};
    return true;
}

std::shared_ptr<ImageStore> KeptDisk::store() {
    return memory_ && size_ && !receiving_ ? std::make_shared<Store>(*this, size_) : nullptr;
}

bool KeptDisk::complete() const {
    return std::find(map_, map_ + used_blocks(), kNowhere) == map_ + used_blocks();
}

// Neither used by the newest record nor by the next one
int KeptDisk::free_block() const {
    std::bitset<256> taken;
    for (uint32_t b = 0; b < kBlocks; b++) taken.set(record_.size ? record_.map[b] : kNowhere).set(map_[b]);
    for (uint32_t i = 0; i < kDataBlocks; i++)
        if (const uint32_t p = (record_.next + i) % kDataBlocks; !taken[p]) return (int)p;
    return -1;
}

bool KeptDisk::save_block(uint32_t block) {
    const int to = free_block();
    if (to < 0) return false;
    const uint32_t at = (kRecordBlocks + to) * Flash::kBlock;
    std::vector<uint8_t> data(Flash::kBlock), check(Flash::kBlock);
    record_.next = (uint8_t)((to + 1) % kDataBlocks);
    if (!flash_.erase(at)) return false;
    {
        const std::lock_guard lock(mutex_);
        std::memcpy(data.data(), memory_ + block * Flash::kBlock, data.size());
        dirty_.reset(block);
    }
    if (!flash_.write(at, data.data(), data.size()) || !flash_.read(at, check.data(), check.size()) || data != check) return false;
    map_[block] = (uint8_t)to;
    round_.reset(block);
    return true;
}

bool KeptDisk::write_record(uint32_t size, uint8_t flags) {
    constexpr uint32_t kPerBlock = Flash::kBlock / sizeof(Record), kSlots = kRecordBlocks * kPerBlock;
    // The newest record is never in the block that is erased
    const uint32_t slot = slot_known_ ? (slot_ + 1) % kSlots : (slot_ / kPerBlock + 1) * kPerBlock % kSlots;
    Record r = {}, check;
    std::memcpy(r.magic, kMagic, sizeof(kMagic));
    r.number = record_.number + 1;
    r.size = size;
    r.flags = flags;
    r.next = record_.next;
    if (size) std::memcpy(r.map, map_, sizeof(map_));
    else std::memset(r.map, kNowhere, sizeof(r.map));
    std::memcpy(r.name, name_.data(), name_.size());
    r.checksum = checksum(&r, offsetof(Record, checksum));
    const uint32_t at = slot * sizeof(Record);
    slot_known_ = false;               // if this fails, go on in another block
    if (slot % kPerBlock == 0 && !flash_.erase(at)) return false;
    if (!flash_.write(at, (const uint8_t *)&r, sizeof(r)) || !flash_.read(at, (uint8_t *)&check, sizeof(check)) ||
        std::memcmp(&r, &check, sizeof(r))) return false;
    record_ = r;
    slot_ = slot;
    slot_known_ = true;
    return true;
}

// One block or one record
bool KeptDisk::step() {
    // The old disk is going to be overwritten, so it does not count any more
    if (new_ && (record_.size || !(record_.flags & kReplacing) || record_.name != name_)) return write_record(0, kReplacing);
    const auto next = [&] {
        for (uint32_t b = 0; b < used_blocks(); b++)
            if (round_[b]) return (int)b;
        return -1;
    }();
    if (next >= 0 && free_block() >= 0) return save_block(next);
    bool more = next >= 0, changed;
    {
        const std::lock_guard lock(mutex_);
        more |= dirty_.any();
        changed = view_.changed;
    }
    if (!complete() || !write_record(size_, (more ? kMore : 0) | (changed ? kChanged : 0))) return false;
    new_ = false;
    if (next < 0) saving_ = false;
    return true;
}

void KeptDisk::start_round() {
    saving_ = true;
    blank_ = false;
    first_write_ = -1;
    if (new_) for (uint32_t b = 0; b < used_blocks(); b++) round_.set(b);
    const std::lock_guard lock(mutex_);
    round_ |= dirty_;
    dirty_.reset();
}

bool KeptDisk::save_some() {
    if (view().saved) return true;
    if (!memory_ || !size_ || receiving_) return false;
    if (!saving_) start_round();
    const bool ok = step(), done = !saving_;
    const std::lock_guard lock(mutex_);
    if (!ok) view_.problem = KeptDiskView::Problem::kNotSaved;
    if (ok && done && !dirty_.any()) {
        view_.saved = true;
        view_.problem = KeptDiskView::Problem::kNone;
        first_write_ = -1;
    }
    return ok;
}

bool KeptDisk::save() {
    // More would mean that the Amiga does not stop writing
    for (uint32_t i = 0; i < 4 * kBlocks && !view().saved; i++)
        if (!save_some()) return false;
    return view().saved;
}

bool KeptDisk::poll(int64_t now) {
    if (used_.exchange(false)) last_use_ = now;
    bool dirty;
    {
        const std::lock_guard lock(mutex_);
        dirty = dirty_.any();
        if (written_) {
            written_ = false;
            last_write_ = now;
            if (first_write_ < 0) first_write_ = now;
        }
    }
    if (now < retry_at_) return false;
    if (!saving_ && !(new_ && !blank_) &&
        !(dirty && (now - last_write_ >= kQuiet || now - first_write_ >= kLatest))) return false;
    const bool in_use = now - last_use_ < kInUse;
    if (in_use && now - last_step_ < kPause) return false;
    last_step_ = now;
    if (!save_some()) {
        retry_at_ = now + kRetryAfter;
        return false;
    }
    return saving_ && !in_use;
}

}  // namespace igotek
