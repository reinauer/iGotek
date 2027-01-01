#include "igotek/disk_service.h"

#include <algorithm>
#include <cstring>

namespace igotek {
namespace {
constexpr char kCurrentDisk[] = "IMAGE_A.CFG";
constexpr char kEjected[] = "\\EJ";     // behind the name in that file
constexpr char kGotekConfig[] = "FF.CFG";
constexpr char kUpdateOffer[] = "AUTOUPDT.CFG";
// What we rely on. Comes last, so that it wins over the user's settings.
constexpr char kRequiredConfig[] =
    "\r\n# Needed by iGotek\r\nnav-mode = native\r\nimage-on-startup = last\r\n";

class PartOfFile : public ImageStore {
public:
    PartOfFile(std::shared_ptr<ImageStore> file, uint32_t start, uint32_t size) : file_(std::move(file)), start_(start), size_(size) {}
    uint32_t size() const override { return size_; }
    bool read_only() const override { return true; }
    bool read(uint32_t offset, uint8_t *data, size_t length) override {
        return offset <= size_ && length <= size_ - offset && file_->read(start_ + offset, data, length);
    }
    bool write(uint32_t, const uint8_t *, size_t) override { return false; }

private:
    const std::shared_ptr<ImageStore> file_;
    const uint32_t start_, size_;
};
}  // namespace

std::shared_ptr<ImageStore> old_update_file(const std::shared_ptr<ImageStore> &file) {
    // "FFUP", where the list is, its length. Each entry: chip, start, size
    auto number = [](const uint8_t *p) { return (uint32_t)(p[0] | p[1] << 8 | p[2] << 16) | (uint32_t)p[3] << 24; };
    uint8_t head[12], entry[12], end[4];
    if (!file || file->size() < sizeof(head) || !file->read(0, head, sizeof(head)) || std::memcmp(head, "FFUP", 4)) return nullptr;
    const uint32_t list = number(head + 4), count = std::min<uint32_t>(number(head + 8), 16);
    for (uint32_t i = 0; i < count; i++) {
        if (list > file->size() || (i + 1) * sizeof(entry) > file->size() - list) return nullptr;
        if (!file->read(list + i * sizeof(entry), entry, sizeof(entry))) return nullptr;
        if (number(entry) != 1) continue;
        const uint32_t start = number(entry + 4), size = number(entry + 8);
        if (size < sizeof(end) || start > file->size() || size > file->size() - start) return nullptr;
        if (!file->read(start + size - sizeof(end), end, sizeof(end)) || std::memcmp(end, "FY", 2)) return nullptr;
        return std::make_shared<PartOfFile>(file, start, size);
    }
    return nullptr;
}

bool updates_bootloader(const std::shared_ptr<ImageStore> &file) {
    // What it shows on the display meanwhile
    constexpr std::string_view kText = "New Bootloader..";
    std::string piece;
    for (uint32_t at = 0; file && at < file->size();) {
        // The text may be in two pieces
        const size_t kept = std::min(piece.size(), kText.size());
        piece.erase(0, piece.size() - kept);
        const size_t n = std::min<uint32_t>(4096, file->size() - at);
        piece.resize(kept + n);
        if (!file->read(at, (uint8_t *)piece.data() + kept, n)) return false;
        if (piece.find(kText) != piece.npos) return true;
        at += n;
    }
    return false;
}

void DiskService::set_gotek_config(std::string config) {
    std::lock_guard lock(mutex_);
    gotek_config_ = std::move(config);
}

std::string DiskService::gotek_config() const {
    std::lock_guard lock(mutex_);
    return gotek_config_;
}

bool DiskService::change_gotek_settings(const GotekSettings &changes) {
    std::lock_guard change(change_mutex_);
    int current;
    {
        std::lock_guard lock(mutex_);
        if (!gotek_ || gotek_->settings.empty()) return false;
        GotekSettings settings = gotek_->settings;
        for (const auto &[name, value] : changes) {
            const auto known = std::find_if(settings.begin(), settings.end(),
                                            [&](const auto &s) { return s.first == name; });
            if (known == settings.end() || value.empty() ||
                value.find_first_of("\r\n") != std::string::npos) return false;
            known->second = value;
        }
        gotek_config_ = to_ff_cfg(settings);
        // Until the Gotek reports again, so that two changes in a row add up
        gotek_->settings = std::move(settings);
        current = state_.current;
    }
    return current < 0 || plug_in_later() || plug_in(set_, current);
}

bool DiskService::insert(std::vector<VirtualVolume::ImageFile> set, size_t current, bool ejected) {
    if (current >= set.size()) return false;
    std::lock_guard change(change_mutex_);
    return plug_in(std::move(set), current, ejected);
}

bool DiskService::plug_in(std::vector<VirtualVolume::ImageFile> set, size_t current, bool ejected) {
    DriveState next;
    std::vector<std::string> names;
    for (const auto &f : set) names.push_back(f.name);
    if (!ejected) next = {std::move(names), (int)current}, names.clear();

    std::vector<VirtualVolume::SmallFile> files = {
        {kCurrentDisk, set[current].name + (ejected ? kEjected : "")}, {kLinkFile, new_link_file()}};
    {
        std::lock_guard lock(mutex_);
        if (!gotek_config_.empty())
            files.push_back({kGotekConfig, gotek_config_ + kRequiredConfig});
    }
    auto on_stick = set;
    {
        std::lock_guard lock(mutex_);
        if (update_) {
            on_stick.push_back({"flashfloppy-" + update_->version + ".upd", update_->file, true});
            // A newer bootloader does not look for this one if there is the other
            if (auto old = old_update_file(update_->file)) on_stick.push_back({"FF_Gotek-" + update_->version + ".upd", old, true});
            if (!updates_bootloader(update_->file)) files.push_back({kUpdateOffer, update_->version});
        }
    }
    auto volume = VirtualVolume::create(on_stick, files, ++serial_);
    if (!volume) return false;

    reloaded_ = ask_to_reload(volume, next, names);
    if (!reloaded_) {
        link_.disconnect();
        {
            std::lock_guard lock(mutex_);
            put_in(volume, next, names);
        }
        link_.connect();
    }
    volume.reset();
    set_ = std::move(set);
    notify(next);
    return true;
}

void DiskService::put_in(std::unique_ptr<VirtualVolume> &volume, const DriveState &state, const std::vector<std::string> &ejected) {
    std::swap(volume_, volume);
    state_ = state;
    ejected_ = ejected;
    image_written_.reset();
    if (gotek_) gotek_->connected = false;
    written_ = later_ = false;
}

// The Gotek can change disks while the stick stays plugged in. Some Amigas take a
// drive for absent when the Gotek has no stick
bool DiskService::ask_to_reload(std::unique_ptr<VirtualVolume> &volume, const DriveState &state, const std::vector<std::string> &ejected) {
    // After the last time it needs a moment
    for (int i = 0; i < 150 && reloaded_; i++) {
        {
            std::lock_guard lock(mutex_);
            read_report();
            if (!gotek_ || gotek_->connected) break;
        }
        link_.pause();
    }
    {
        std::lock_guard lock(mutex_);
        read_report();
        if (!volume_ || !gotek_ || !gotek_->reload || gotek_->error) return false;
    }
    if (!ask_to_eject()) return false;
    {
        std::lock_guard lock(mutex_);
        const uint32_t number = ++requests_;
        if (!volume_->overwrite_small_file(kLinkFile, gotek_request(number, "reload"))) return false;
        next_ = Next{std::move(volume), state, ejected, number, false};
    }
    for (int i = 0; i < 150; i++) {
        link_.pause();
        std::lock_guard lock(mutex_);
        if (next_->done) break;
    }
    std::lock_guard lock(mutex_);
    const bool done = next_->done;
    volume = std::move(next_->volume);
    next_.reset();
    return done;
}

// Not while the Amiga writes: poll() does it then
bool DiskService::plug_in_later() {
    if (!just_written()) return false;
    std::lock_guard lock(mutex_);
    return later_ = true;
}

void DiskService::offer_gotek_update(std::optional<GotekUpdate> update) {
    std::lock_guard lock(mutex_);
    update_ = std::move(update);
}

std::optional<GotekUpdate> DiskService::gotek_update() const {
    std::lock_guard lock(mutex_);
    return update_;
}

bool DiskService::plug_in_again() {
    std::lock_guard change(change_mutex_);
    const int current = state().current;
    return current >= 0 && (plug_in_later() || plug_in(set_, current));
}

bool DiskService::eject() {
    std::lock_guard change(change_mutex_);
    if (!ask_to_eject()) {
        pull_out();
        return false;
    }
    {
        std::lock_guard lock(mutex_);
        if (state_ == DriveState{}) return true;
        ejected_ = std::move(state_.disks);
        state_ = {};
    }
    notify({});
    return true;
}

// Within a few tenths of a second, unless the Amiga is using the drive
bool DiskService::ask_to_eject() {
    uint32_t number;
    {
        std::lock_guard lock(mutex_);
        read_report();
        if (!volume_ || !gotek_ || !gotek_->connected) return false;
        if (gotek_->ejected) return true;
        if (!gotek_->request || state_.current < 0) return false;
        number = ++requests_;
        if (!volume_->overwrite_small_file(kLinkFile, gotek_request(number, "eject"))) return false;
    }
    for (int i = 0; i < 150; i++) {
        link_.pause();
        std::lock_guard lock(mutex_);
        read_report();
        if (gotek_->ejected && gotek_->request == number) return true;
    }
    return false;
}

void DiskService::unplug() {
    std::lock_guard change(change_mutex_);
    pull_out();
}

void DiskService::pull_out() {
    link_.disconnect();
    set_.clear();
    {
        std::lock_guard lock(mutex_);
        volume_.reset();
        ejected_.clear();
        later_ = false;
        if (gotek_) gotek_->connected = false;
        if (state_ == DriveState{}) return;
        state_ = {};
    }
    notify({});
}

DriveState DiskService::state() const {
    std::lock_guard lock(mutex_);
    return state_;
}

std::optional<GotekStatus> DiskService::gotek() const {
    std::lock_guard lock(mutex_);
    return gotek_;
}

void DiskService::read_report() {
    if (!volume_ || !written_) return;
    if (const auto link = volume_->small_file(kLinkFile))
        if (auto status = parse_link_file(*link, gotek_)) gotek_ = std::move(status);
}

void DiskService::poll() {
    // Not while a change is under way: it reports the new state itself
    std::unique_lock change(change_mutex_, std::try_to_lock);
    if (!change) return;
    bool later;
    DriveState now;
    {
        std::lock_guard lock(mutex_);
        later = later_;
        now = state_;
    }
    if (later && !just_written()) {
        if (now.current >= 0) plug_in(set_, now.current);
        std::lock_guard lock(mutex_);
        later_ = false;
        return;
    }
    {
        std::lock_guard lock(mutex_);
        if (!volume_ || !written_) return;
        read_report();
        written_ = false;
        const bool ejected = !ejected_.empty();
        if (ejected && gotek_ && gotek_->ejected) return;
        const auto &disks = ejected ? ejected_ : state_.disks;
        const auto name = volume_->small_file(kCurrentDisk);
        if (!name) return;
        int found = -1;
        for (size_t i = 0; i < disks.size(); i++)
            if (disks[i] == *name) found = (int)i;
        // Unknown names: caught in the middle of a write, or marked ejected
        if (found < 0 || found == state_.current) return;
        if (ejected) state_.disks = std::move(ejected_), ejected_.clear();
        state_.current = found;
        now = state_;
    }
    notify(now);
}

uint32_t DiskService::sector_count() const {
    std::lock_guard lock(mutex_);
    return volume_ ? volume_->sector_count() : 0;
}

bool DiskService::ready(uint32_t sector, size_t sectors) {
    std::lock_guard lock(mutex_);
    return !volume_ || volume_->ready(sector, sectors);
}

bool DiskService::read(uint32_t sector, uint8_t *data, size_t sectors) {
    std::lock_guard lock(mutex_);
    return volume_ && volume_->read(sector, data, sectors);
}

bool DiskService::write(uint32_t sector, const uint8_t *data, size_t sectors) {
    std::lock_guard lock(mutex_);
    if (!volume_) return false;
    written_ = true;
    const uint32_t before = volume_->image_writes();
    const bool ok = volume_->write(sector, data, sectors);
    if (volume_->image_writes() != before) image_written_ = std::chrono::steady_clock::now();
    if (next_ && !next_->done) {
        // The Gotek reads the new one right after this. The old one goes later, as
        // closing its files takes time
        read_report();
        if (gotek_ && gotek_->request == next_->request && gotek_->reload == true) {
            put_in(next_->volume, next_->state, next_->ejected);
            next_->done = true;
        }
    }
    return ok;
}

bool DiskService::just_written() const {
    std::lock_guard lock(mutex_);
    return state_.current >= 0 && image_written_ && std::chrono::steady_clock::now() - *image_written_ < write_pause_;
}

void DiskService::notify(const DriveState &state) {
    for (const auto &listener : listeners_) listener(state);
}

}  // namespace igotek
