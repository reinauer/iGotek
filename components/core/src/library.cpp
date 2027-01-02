#include "igotek/library.h"

#include <algorithm>
#include <cstring>

namespace igotek {
namespace {

// Of an original, copied in one go. The Gotek may have to wait for that long
constexpr size_t kCopySize = 16384;

std::string_view folder_of(std::string_view path) { return path.substr(0, path.rfind('/')); }

CardEntry entry_of(const std::string &path) {
    const std::string folder(folder_of(path));
    return {path.substr(folder.size() + 1), 0, false, folder};
}

// Disks of the same set count as one
bool same_set(const std::string &a, const std::string &b) {
    if (a == b) return true;
    if (folder_of(a) != folder_of(b)) return false;
    const DiskName x = parse_disk_name(entry_of(a).name), y = parse_disk_name(entry_of(b).name);
    return x.numbered() && y.numbered() && same_name(x.title, y.title) && x.version == y.version;
}

}  // namespace

Library::Library(Card &card, DiskService &disks) : card_(card), disks_(disks) {
    view_.folder = std::make_shared<Folder>();
}

LibraryView Library::view() const {
    std::lock_guard lock(mutex_);
    return view_;
}

void Library::update(const std::function<void(LibraryView &)> &change) {
    std::lock_guard lock(mutex_);
    change(view_);
}

void Library::check_card() {
    const Card::State now = card_.check(), old = view().card;
    if (now == old) return;
    state_ = now;
    if (old == Card::State::kReady) {
        // Its files are gone. Take the disk out, or the Amiga reads nonsense
        if (!loaded_.empty()) take_out();
        update([](LibraryView &v) {
            v.folder = std::make_shared<Folder>();
            v.any_favorites = v.any_recent = false;
        });
        favorites_.clear();
        recent_.clear();
    }
    forget_all();
    if (now == Card::State::kReady) {
        favorites_ = read_list(kFavorites);
        recent_ = read_list(kRecent);
        update([&](LibraryView &v) { v.any_favorites = !favorites_.empty(); v.any_recent = !recent_.empty(); });
        open_folder("");
    }
    update([&](LibraryView &v) { v.card = now; });
    if (now == Card::State::kReady && !last_disk_.empty() && disks_.state().current < 0) {
        put_in(std::string(last_disk_), last_ejected_);
        update([](LibraryView &v) { v.error.clear(); });  // may be another card
    }
    insert_spare_disk();
}

void Library::open_folder(const std::string &path, const std::string &game, bool all_files) {
    const auto shown = folder(path, game, all_files);
    update([&](LibraryView &v) { v.folder = shown; v.error.clear(); });
}

std::shared_ptr<const Folder> Library::folder(const std::string &path, const std::string &game, bool all_files) {
    const auto whole = read(path);
    return game.empty() ? whole : std::make_shared<Folder>(whole->only(game, all_files));
}

void Library::wait_for(const std::string &path, int number, const std::string &name) {
    waiting_path_ = path;
    waiting_number_ = number;
    update([&](LibraryView &v) { v.waiting = name; v.ejecting = false; v.error.clear(); });
}

void Library::insert(const std::string &path) {
    const std::string folder(folder_of(path)), name = path.substr(folder.size() + 1);
    if (disks_.just_written() && waiting_path_ != path) return wait_for(path, -1, name);
    put_in(path, false);
}

void Library::put_in(const std::string &path, bool ejected) {
    const std::string folder(folder_of(path)), name = path.substr(folder.size() + 1);
    wait_for("", -1, "");
    const auto fail = [&] { update([&](LibraryView &v) { v.inserting.clear(); v.error = name; }); };
    update([&](LibraryView &v) { v.inserting = name; });
    finish_copies();

    const std::vector<CardEntry> entries = find_entries(folder, name);
    std::vector<VirtualVolume::ImageFile> set;
    std::vector<Loaded> loaded;
    size_t current = 0;
    bool found = false;
    for (const auto &e : find_set(entries, name)) {
        const std::string file = folder + "/" + e.name;
        if (is_zip_name(e.name)) {
            const auto zip = open_zip(file, e.place);
            // The others of the set follow later
            const bool ok = zip && (e.name != name || finish_unpacking(*zip));
            if (e.name == name) {
                if (!ok) return clean_unpacked(), fail();
                current = set.size();
                found = true;
            }
            if (!ok) continue;
            auto image = std::make_shared<ProtectedImage>(zip->image, false);
            loaded.push_back({file, image, zip->changed, zip});
            set.push_back({entry_of(zip->file).name, std::move(image), false});
            continue;
        }
        const auto store = card_.open(file, e.place);
        if (e.name == name) {
            if (!store) return fail();
            current = set.size();
            found = true;
        }
        if (!store) continue;
        const bool read_only = store->read_only(), changed = card_.exists(kOriginals + file);
        auto image = std::make_shared<ProtectedImage>(store, !read_only && !changed);
        loaded.push_back({file, image, changed});
        set.push_back({e.name, std::move(image), read_only});
    }
    if (!found) return fail();
    if (!disks_.insert(set, current, ejected)) {
        // Perhaps another disk of the set is the trouble
        set = {set[current]};
        loaded = {loaded[current]};
        if (!disks_.insert(set, 0, ejected)) return clean_unpacked(), fail();
    }
    // It may just have written the last changes to the old one, which may be the same
    if (copy_original()) {
        finish_copies();
        for (Loaded &l : loaded)
            if (!l.changed && card_.exists(kOriginals + l.path)) l.changed = true, l.image->stop_copying();
    }
    set_ = std::move(set);
    loaded_ = std::move(loaded);
    clean_unpacked();
    set_last_disk(path, ejected);
    if (ejected) {
        update([](LibraryView &v) { v.inserting.clear(); });
        return show_empty();
    }
    update([&](LibraryView &v) { v.inserting.clear(); v.disk_from_card = true; v.drive_folder = folder; v.backup_failed = false; });
    add_recent(path);
    show_disk(true);
}

void Library::step(int by) {
    const DriveState s = disks_.state();
    const int count = (int)s.disks.size();
    if (s.current < 0 || count < 2 || (int)set_.size() != count) return;
    const int from = waiting_number_ >= 0 ? waiting_number_ : s.current;
    const int next = ((from + by) % count + count) % count;
    if (!disks_.just_written()) return insert_from_set(next);
    if (next == s.current) wait_for("", -1, "");
    else wait_for("", next, s.disks[next]);
}

void Library::insert_from_set(int number) {
    wait_for("", -1, "");
    const DriveState s = disks_.state();
    if (s.disks.size() != set_.size() || number >= (int)set_.size()) return;
    update([&](LibraryView &v) { v.inserting = s.disks[number]; });
    const auto zip = loaded_[number].zip;
    const bool ok = (!zip || finish_unpacking(*zip)) && disks_.insert(set_, number);
    update([&](LibraryView &v) { v.inserting.clear(); if (!ok) v.error = s.disks[number]; });
    show_disk(true);
}

void Library::take_out() {
    // First the copy: it needs the disk
    finish_copies();
    disks_.unplug();
    set_.clear();
    loaded_.clear();
    clean_unpacked();
    show_empty();
}

void Library::show_empty() {
    wait_for("", -1, "");
    update([](LibraryView &v) {
        v.disk_from_card = v.backup_failed = v.changed = v.favorite = false;
        v.drive_folder.clear();
        v.drive_path.clear();
    });
}

void Library::eject(bool now) {
    if (!now && disks_.just_written() && !view().ejecting) {
        wait_for("", -1, "");
        update([](LibraryView &v) { v.ejecting = true; });
        return;
    }
    finish_copies();
    if (disks_.eject()) {
        // Its files stay open, for poll() if the Gotek puts it back. It may just
        // have written the last changes
        finish_copies();
        show_empty();
    } else {
        take_out();
    }
    set_last_disk(last_disk_, true);
}

void Library::prepare_restart() {
    finish_copies();
    disks_.unplug();
    set_.clear();
    loaded_.clear();
    clean_unpacked(true);              // the disk is back sooner
    show_empty();
}

bool Library::insert_other(const std::string &name, std::shared_ptr<ImageStore> store, bool ejected) {
    finish_copies();
    if (!disks_.insert({{name, std::move(store)}}, 0, ejected)) return false;
    if (!ejected) set_last_disk(last_disk_, false);
    set_.clear();
    loaded_.clear();
    clean_unpacked();
    show_empty();
    return true;
}

void Library::set_spare_disk(std::string name, MakeDisk make) {
    spare_name_ = std::move(name);
    make_spare_ = std::move(make);
    insert_spare_disk();
}

void Library::insert_spare_disk() {
    if (!make_spare_ || disks_.sector_count()) return;
    if (auto disk = make_spare_()) insert_other(spare_name_, std::move(disk), true);
}

void Library::remember(std::string last_disk, bool ejected, SaveLastDisk save) {
    last_disk_ = std::move(last_disk);
    last_ejected_ = ejected;
    save_last_disk_ = std::move(save);
}

void Library::set_last_disk(const std::string &path, bool ejected) {
    if (path == last_disk_ && ejected == last_ejected_) return;
    const std::string now = path;      // it may be last_disk_
    last_disk_ = now;
    last_ejected_ = ejected;
    if (save_last_disk_) save_last_disk_(now, ejected);
}

bool Library::poll() {
    if (!disks_.just_written()) {
        if (view().ejecting) eject();
        else if (!waiting_path_.empty()) insert(std::string(waiting_path_));
        else if (waiting_number_ >= 0) insert_from_set(waiting_number_);
    }
    // The Gotek can change to another disk of the set by itself
    const DriveState s = disks_.state();
    // Somebody may also eject with its buttons. Before it reports we do not know
    const auto g = disks_.gotek();
    const bool ejected = g && g->connected ? g->ejected : last_ejected_;
    if (s.current >= 0 && loaded_.empty()) set_last_disk(last_disk_, ejected);
    if (s.current >= 0 && s.disks.size() == loaded_.size()) {
        const std::string &path = loaded_[s.current].path;
        set_last_disk(path, ejected);
        // or put back what we have ejected
        if (!view().disk_from_card)
            update([&](LibraryView &v) { v.disk_from_card = true; v.drive_folder = folder_of(path); });
    }
    for (Loaded &l : loaded_)
        if (l.zip) l.changed = l.zip->changed |= l.zip->image->written();
    show_disk(false);
    return copy_original() || unpack_more() || read_more() || save_more();
}

std::shared_ptr<Library::Unpacked> Library::open_zip(const std::string &path, uint32_t place) {
    for (const auto &u : unpacked_)
        if (u->path == path && (u->image->waiting() || u->image->has_file())) return u;
    const auto zip = card_.open(path, place);
    const auto disk = zip ? find_zipped_disk(*zip) : std::nullopt;
    if (!disk) return nullptr;
    auto u = std::make_shared<Unpacked>();
    u->path = path;
    u->file = kUnpacked + without_extension(path) + disk->name.substr(disk->name.rfind('.'));
    u->place = place;
    u->disk = *disk;
    u->image = std::make_shared<UnpackedImage>(disk->size);
    // Still there from the last time. It is complete, as it got its name last
    if (card_.exists(u->file))
        if (auto file = card_.open(u->file); file && file->size() == disk->size) u->image->set_file(std::move(file));
    unpacked_.push_back(u);
    return u;
}

void Library::unpack(Unpacked &u) {
    if (unpacking_ != &u) {
        unzipped_.reset();             // first, as it may be the same file
        auto zip = card_.open(u.path, u.place);
        unzipper_ = zip ? std::make_unique<Unzipper>(std::move(zip), u.disk) : nullptr;
        unzipped_ = card_.create(u.file);
        unpacking_ = &u;
    }
    const auto piece = unzipper_ ? unzipper_->next() : Unzipper::Piece{};
    if (piece.size && unzipped_ && unzipped_->write(piece.data, piece.size)) return;
    const bool ok = !piece.size && unzipped_ && unzipper_ && unzipper_->complete() && unzipped_->finish();
    unzipped_.reset();
    unzipper_.reset();
    unpacking_ = nullptr;
    u.checked = ok;
    u.image->set_file(ok ? card_.open(u.file) : nullptr);
}

bool Library::finish_unpacking(Unpacked &u) {
    while (u.image->waiting()) unpack(u);
    return u.image->has_file();
}

void Library::check(Unpacked &u) {
    std::vector<uint8_t> piece(std::min<size_t>(kCopySize, u.disk.size - u.check_at));
    u.changed |= u.image->written() || !u.image->read(u.check_at, piece.data(), piece.size());
    u.crc = add_crc(u.crc, piece.data(), piece.size());
    u.check_at += piece.size();
    if (!u.changed && u.check_at < u.disk.size) return;
    u.changed |= u.crc != u.disk.crc;
    u.checked = true;
}

bool Library::unpack_more() {
    Unpacked *next = nullptr;
    for (const auto &u : unpacked_)
        if (u->image->waiting() && (!next || (u->image->wanted() && !next->image->wanted()))) next = u.get();
    if (next) return unpack(*next), true;
    for (const auto &u : unpacked_)
        if (!u->checked && u->image->has_file()) return check(*u), true;
    return false;
}

void Library::clean_unpacked(bool keep) {
    std::erase_if(unpacked_, [&](const auto &u) {
        if (std::any_of(loaded_.begin(), loaded_.end(), [&](const Loaded &l) { return l.zip == u; })) return false;
        if (unpacking_ == u.get()) unzipped_.reset(), unzipper_.reset(), unpacking_ = nullptr;
        const bool unpacked = u->image->has_file();
        while (unpacked && !keep && !u->checked) check(*u);
        const bool remove = unpacked && !keep && !u->changed && !u->image->written();
        u->image->set_file(nullptr);   // closes it
        if (remove) card_.remove(u->file);
        return true;
    });
}

bool Library::copy_original() {
    for (Loaded &l : loaded_) {
        if (!l.image->copy_needed()) continue;
        std::vector<uint8_t> piece(kCopySize);
        if (!copy_) copy_ = card_.create(kOriginals + l.path);
        const int n = copy_ ? l.image->copy_next(piece.data(), piece.size()) : -1;
        if (n > 0 && copy_->write(piece.data(), n)) return true;
        const bool ok = n == 0 && copy_->finish();
        copy_.reset();
        l.image->stop_copying();
        l.changed = ok;
        if (!ok) update([](LibraryView &v) { v.backup_failed = true; });
        return true;
    }
    return false;
}

void Library::show_disk(bool now) {
    const DriveState s = disks_.state();
    const Loaded *l = s.current >= 0 && s.disks.size() == loaded_.size() ? &loaded_[s.current] : nullptr;
    const std::string path = l ? l->path : "";
    if (!now && path == shown_ && (!l || l->changed == shown_changed_)) return;
    shown_ = path;
    shown_changed_ = l && l->changed;
    const bool favorite = l && std::any_of(favorites_.begin(), favorites_.end(), [&](const auto &f) { return same_set(f, path); });
    update([&](LibraryView &v) { v.changed = l && l->changed; v.favorite = favorite; v.drive_path = path; });
}

bool Library::restore_original() {
    const DriveState s = disks_.state();
    if (s.current < 0 || s.disks.size() != loaded_.size()) return false;
    finish_copies();
    Loaded disk = loaded_[s.current];
    const std::string original = kOriginals + disk.path;
    if (!disk.changed) return false;
    update([&](LibraryView &v) { v.inserting = s.disks[s.current]; v.error.clear(); });
    disks_.unplug();
    if (disk.zip) {
        // The ZIP file has the original
        set_.clear();
        loaded_.clear();
        disk.zip->image->set_file(nullptr);
        bool removed = card_.remove(disk.zip->file);
        clean_unpacked();
        insert(disk.path);
        return removed;
    }
    auto from = card_.open(original);
    bool ok = from && from->size() == disk.image->size() && !disk.image->read_only();
    // If this is interrupted, the copy is still there
    std::vector<uint8_t> piece(kCopySize), check(kCopySize);
    for (const bool checking : {false, true}) {
        for (uint32_t at = 0; ok && at < from->size(); at += piece.size()) {
            const size_t n = std::min<size_t>(piece.size(), from->size() - at);
            ok = from->read(at, piece.data(), n) &&
                 (checking ? disk.image->read(at, check.data(), n) && std::equal(piece.begin(), piece.begin() + n, check.begin())
                           : disk.image->write(at, piece.data(), n));
        }
    }
    // Closed, before the copy goes and the disk is opened again
    set_.clear();
    loaded_.clear();
    disk.image.reset();
    from.reset();
    if (ok) card_.remove(original);
    insert(disk.path);
    if (!ok) update([&](LibraryView &v) { v.error = entry_of(disk.path).name; });
    return ok;
}

std::vector<std::string> Library::read_list(const char *file) {
    std::vector<std::string> paths;
    const auto store = card_.exists(file) ? card_.open(file) : nullptr;
    if (!store || store->size() > 200000) return paths;
    std::string text(store->size(), 0);
    if (!store->read(0, (uint8_t *)text.data(), text.size())) return paths;
    for (size_t at = 0; at < text.size();) {
        const size_t end = std::min(text.find('\n', at), text.size());
        std::string line = text.substr(at, end - at);
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.size() > 1 && line[0] == '/') paths.push_back(line);
        at = end + 1;
    }
    return paths;
}

void Library::write_list(const char *file, const std::vector<std::string> &paths) {
    std::string text;
    for (const auto &p : paths) text += p + "\r\n";
    const auto out = card_.create(file);
    if (out && out->write((const uint8_t *)text.data(), text.size())) out->finish();
    update([&](LibraryView &v) { v.any_favorites = !favorites_.empty(); v.any_recent = !recent_.empty(); });
}

void Library::add_recent(const std::string &path) {
    if (!recent_.empty() && recent_[0] == path) return;
    std::erase_if(recent_, [&](const auto &r) { return same_set(r, path); });
    recent_.insert(recent_.begin(), path);
    if (recent_.size() > kMaxRecent) recent_.resize(kMaxRecent);
    write_list(kRecent, recent_);
    show_list(LibraryView::List::kRecent);
}

void Library::set_favorite(const std::string &path, bool on) {
    const size_t before = favorites_.size();
    std::erase_if(favorites_, [&](const auto &f) { return same_set(f, path); });
    if (!on && favorites_.size() == before) return;
    if (on && favorites_.size() < kMaxFavorites) favorites_.push_back(path);
    std::sort(favorites_.begin(), favorites_.end(), [](const auto &a, const auto &b) {
        return name_before(entry_of(a).name, entry_of(b).name);
    });
    write_list(kFavorites, favorites_);
    show_disk(true);
    show_list(LibraryView::List::kFavorites);
}

std::vector<FolderRow> Library::list(LibraryView::List list) const {
    std::vector<FolderRow> out;
    for (const auto &path : list == LibraryView::List::kFavorites ? favorites_ : recent_) out.push_back(disk_row(path));
    return out;
}

void Library::open_list(LibraryView::List list) {
    auto folder = std::make_shared<Folder>();
    folder->list = list;
    folder->found = this->list(list);
    update([&](LibraryView &v) { v.folder = folder; v.error.clear(); });
}

// Only if it is the one in sight
void Library::show_list(LibraryView::List list) {
    if (view().folder->list == list) open_list(list);
}

// --- Reading folders ---

namespace {

// Entries to read in one go: a few milliseconds
constexpr size_t kReadAtOnce = 32, kPiece = 16384;
// The list of a large folder: this, a fingerprint of its content, the number of bytes of
// the names, the path. Then the names like in Listing, and where each of them is
constexpr char kListMark[9] = "iGotekL2";
constexpr uint32_t kListHeader = 32, kBeforeName = 9;   // size, folder, place

void put(std::string &s, const void *data, size_t n) { s.append((const char *)data, n); }

}  // namespace

Library::Known *Library::known(const std::string &path) {
    for (Known &k : known_)
        if (k.path == path) return &k;
    return nullptr;
}

std::shared_ptr<const Folder> Library::read(const std::string &path) {
    if (state_ != Card::State::kReady) {
        auto f = std::make_shared<Folder>();
        f->path = path;
        f->failed = true;
        return f;
    }
    Known *k = known(path);
    if (!k || !k->complete) {
        // Most folders are read completely now
        start(path);
        for (size_t n = 0; n < kLarge / kReadAtOnce; n++) {
            const bool saved = jobs_.back()->what == Job::What::kLoad;
            work(*jobs_.back());
            k = known(path);
            if (k && (k->complete || saved)) break;
        }
        if (!k) {
            publish(*jobs_.back(), false);
            k = known(path);
        }
    }
    k->used = ++uses_;
    const auto folder = k->folder;
    if (folder->failed) std::erase_if(known_, [&](const Known &x) { return x.path == path; });
    return folder;
}

void Library::start(const std::string &path) {
    const auto old = std::find_if(jobs_.begin(), jobs_.end(), [&](const auto &j) { return j->path == path; });
    if (old != jobs_.end()) {
        std::rotate(old, old + 1, jobs_.end());
        return;
    }
    // Half a list takes memory. The screen and the web page need one each
    const auto reading = [](const auto &j) { return j->what != Job::What::kCheck; };
    if (std::count_if(jobs_.begin(), jobs_.end(), reading) > 1) {
        const auto first = std::find_if(jobs_.begin(), jobs_.end(), reading);
        std::erase_if(known_, [&](const Known &k) { return k.path == (*first)->path; });
        jobs_.erase(first);
    }
    auto job = std::make_unique<Job>();
    job->path = path;
    uint32_t names = 0, offsets = 0;
    job->list = open_list_file(path, job->saved, names, offsets);
    job->what = job->list ? Job::What::kLoad : Job::What::kRead;
    job->at = offsets - names, job->end = offsets;
    jobs_.push_back(std::move(job));
}

void Library::publish(const Job &job, bool complete, bool failed) {
    auto folder = std::make_shared<Folder>();
    folder->path = job.path;
    folder->files = job.files;
    folder->failed = failed && job.files.empty();
    folder->cut_off = failed && !job.files.empty();
    folder->reading = !complete;
    if (job.what != Job::What::kLoad) folder->files.sort();
    folder->make_rows();
    Known *k = known(job.path);
    if (!k) k = &known_.emplace_back(Known{job.path, nullptr, false, ++uses_});
    k->folder = folder;
    k->complete = complete;
    update([&](LibraryView &v) {
        if (v.folder->list != Folder::List::kFolder || v.folder->path != job.path || v.folder == folder) return;
        if (v.folder->game.empty()) v.folder = folder;
        else if (complete) v.folder = std::make_shared<Folder>(folder->only(v.folder->game, v.folder->all_files));
    });
    if (complete) forget_old();
}

// Those that were not looked at for the longest time, if there is not enough memory for all
void Library::forget_old() {
    for (;;) {
        size_t bytes = 0;
        for (const Known &k : known_) bytes += k.folder->files.bytes();
        const auto oldest = std::min_element(known_.begin(), known_.end(), [](const Known &a, const Known &b) { return a.used < b.used; });
        if (bytes <= Listing::kMaxBytes || known_.size() < 2) return;
        std::erase_if(jobs_, [&](const auto &j) { return j->path == oldest->path && j->what != Job::What::kCheck; });
        known_.erase(oldest);
    }
}

void Library::work(Job &job) {
    using What = Job::What;
    const auto finish = [&] { std::erase_if(jobs_, [&](const auto &j) { return j.get() == &job; }); };
    if (job.what == What::kLoad) {
        std::string piece = std::move(job.rest);
        const size_t old = piece.size(), n = std::min<size_t>(kPiece, job.end - job.at);
        piece.resize(old + n);
        bool ok = job.list->read(job.at, (uint8_t *)&piece[old], n);
        job.at += n;
        size_t at = 0;
        while (ok && at + kBeforeName < piece.size()) {
            const size_t end = piece.find('\0', at + kBeforeName);
            if (end == piece.npos) break;
            uint32_t size, place;
            std::memcpy(&size, &piece[at], 4);
            std::memcpy(&place, &piece[at + 5], 4);
            const std::string_view name(&piece[at + kBeforeName], end - at - kBeforeName);
            ok = job.files.add(name, size, piece[at + 4], place);
            job.print.add(name, size, piece[at + 4], place);
            at = end + 1;
        }
        job.rest = piece.substr(at);
        const bool done = job.at == job.end;
        if (!ok || (done && (!job.rest.empty() || job.print != job.saved))) {
            // Read the folder itself
            job.what = What::kRead;
            job.files = {};
            job.print = {};
            job.list.reset();
            card_.remove(list_file(job.path));
            return;
        }
        if (!done) {
            // It is in order, so the first ones are right
            if (job.files.size() < job.show_at && known(job.path)) return;
            publish(job, false);
            job.show_at = job.files.size() * 4;
            return;
        }
        publish(job, true);
        job.list.reset();
        job.files = {};
        if (std::find(checked_.begin(), checked_.end(), job.path) != checked_.end()) return finish();
        // Somebody may have changed the folder since then
        job.what = What::kCheck;
        job.print = {};
        std::rotate(jobs_.begin(), jobs_.end() - 1, jobs_.end());
        return;
    }
    if (!job.reader) {
        job.reader = card_.read_folder(job.path.empty() ? "/" : job.path);
        if (!job.reader) {
            publish(job, true, true);
            return finish();
        }
    }
    CardEntry e;
    for (size_t i = 0; i < kReadAtOnce; i++) {
        bool more = job.reader->next(e);
        if (more) {
            if (!usable(e) || (job.path.empty() && "/" + e.name == kFolder)) continue;
            if (job.what == What::kCheck) {
                job.print.add(e.name, e.size, e.folder, e.place);
                continue;
            }
            more = job.files.add(e.name, e.size, e.folder, e.place);
            if (more) job.print.add(e.name, e.size, e.folder, e.place);
            if (more) continue;
        }
        const bool failed = job.reader->failed();
        job.reader.reset();
        if (job.what == What::kCheck) {
            if (!failed) checked_.push_back(job.path);
            if (failed || job.print == job.saved) return finish();
            job.what = What::kRead;
            job.print = {};
            job.in_silence = true;
            return;
        }
        publish(job, true, failed);
        if (!failed && job.files.size() >= kLarge) {
            checked_.push_back(job.path);
            saving_ = std::make_unique<Saving>(Saving{.folder = known(job.path)->folder, .print = job.print, .file = nullptr});
        } else if (job.in_silence) {
            card_.remove(list_file(job.path));
        }
        return finish();
    }
    if (job.files.size() < job.show_at || job.in_silence) return;
    job.files.sort();                  // once, and then only the new ones
    publish(job, false);
    job.show_at = job.files.size() * 4;
}

bool Library::read_more() {
    // What is looked at comes first, then the search, and then the rest
    if (!jobs_.empty() && jobs_.back()->what != Job::What::kCheck) return work(*jobs_.back()), true;
    for (auto &s : searches_) {
        if (s.todo.empty()) continue;
        if (!search_more(s)) return start(s.todo.back()), true;
        const auto shown = view().folder;
        if (shown->list == LibraryView::List::kFound && shown->reading && shown->path == s.words) open_search(s.words);
        return true;
    }
    // It had to go for another one
    if (const auto shown = view().folder; shown->list == LibraryView::List::kFolder && shown->reading) {
        const Known *k = known(shown->path);
        if (!k || !k->complete) return start(shown->path), true;
    }
    if (jobs_.empty()) return false;
    return work(*jobs_.back()), true;
}

std::string Library::list_file(const std::string &path) const {
    Fingerprint p;
    p.add(path, 0, true);
    char name[32];
    std::snprintf(name, sizeof(name), "/%08x.lst", (unsigned)(p.sum ^ p.sum >> 32));
    return kLists + std::string(name);
}

std::shared_ptr<ImageStore> Library::open_list_file(const std::string &path, Fingerprint &print, uint32_t &names, uint32_t &offsets) {
    const std::string file = list_file(path);
    auto list = card_.exists(file) ? card_.open(file) : nullptr;
    std::string header(kListHeader + path.size(), 0);
    if (!list || list->size() < header.size() || !list->read(0, (uint8_t *)header.data(), header.size())) return nullptr;
    uint32_t length;
    std::memcpy(&print.count, &header[8], 4);
    std::memcpy(&names, &header[12], 4);
    std::memcpy(&print.sum, &header[16], 8);
    std::memcpy(&length, &header[24], 4);
    offsets = header.size() + names;
    // Another path may have the same file
    if (std::memcmp(header.data(), kListMark, 8) || length != path.size() || header.substr(kListHeader) != path) return nullptr;
    if (names > Listing::kMaxBytes || print.count > names || list->size() != offsets + print.count * 4) return nullptr;
    return list;
}

bool Library::save_more() {
    if (!saving_) return false;
    Saving &s = *saving_;
    const Listing &files = s.folder->files;
    const auto stop = [&] { saving_.reset(); return true; };
    std::string piece;
    if (s.phase == 0) {
        for (size_t i = 0; i < files.size(); i++) s.names += kBeforeName + 1 + std::strlen(files.name(i));
        const uint32_t length = s.folder->path.size();
        put(piece, kListMark, 8), put(piece, &s.print.count, 4), put(piece, &s.names, 4), put(piece, &s.print.sum, 8), put(piece, &length, 4);
        piece.resize(kListHeader);
        piece += s.folder->path;
        s.file = card_.create(list_file(s.folder->path));
        s.names = 0;
        s.phase = 1;
    } else if (s.phase == 1) {
        for (; s.at < files.size() && piece.size() < kPiece; s.at++) {
            const uint32_t size = files.file_size(s.at), place = files.place(s.at);
            const char folder = files.folder(s.at);
            put(piece, &size, 4), put(piece, &folder, 1), put(piece, &place, 4), put(piece, files.name(s.at), std::strlen(files.name(s.at)) + 1);
        }
        if (s.at == files.size()) s.phase = 2, s.at = 0;
    } else {
        for (; s.at < files.size() && piece.size() < kPiece; s.at++) {
            put(piece, &s.names, 4);
            s.names += kBeforeName + 1 + std::strlen(files.name(s.at));
        }
    }
    if (!s.file || !s.file->write((const uint8_t *)piece.data(), piece.size())) return stop();
    if (s.phase == 2 && s.at == files.size()) return s.file->finish(), stop();
    return true;
}

// Everything that can be in the same set. Large folders are not read for it, as the
// Amiga may be waiting for its disk after power-on
std::vector<CardEntry> Library::find_entries(const std::string &folder, const std::string &name) {
    const auto game = [&](const Folder &f) {
        if (f.files.size() < kLarge) return f.files.entries(0, f.files.size());
        const auto [from, count] = f.files.find_game(game_title(name));
        return f.files.entries(from, count);
    };
    if (const Known *k = known(folder); k && k->complete) return game(*k->folder);
    std::vector<CardEntry> out;
    // Otherwise only this one is needed
    const bool numbered = parse_disk_name(name).numbered();
    const auto there = [&] { return std::any_of(out.begin(), out.end(), [&](const auto &e) { return e.name == name; }); };
    if (const Known *k = known(folder); k && !numbered) {
        out = game(*k->folder);
        if (there()) return out;
        out.clear();
    }
    Fingerprint print;
    uint32_t names = 0, offsets = 0;
    if (const auto list = open_list_file(folder, print, names, offsets)) {
        const auto get = [&](uint32_t i, CardEntry &e) {
            uint32_t at = 0;
            char text[kBeforeName + 256 * 3] = {};
            if (!list->read(offsets + i * 4, (uint8_t *)&at, 4) || at + kBeforeName + 1 > names) return false;
            const uint32_t n = std::min<uint32_t>(sizeof(text) - 1, names - at);
            if (!list->read(offsets - names + at, (uint8_t *)text, n)) return false;
            std::memcpy(&e.size, text, 4);
            e.folder = text[4];
            std::memcpy(&e.place, text + 5, 4);
            e.name = text + kBeforeName;
            return true;
        };
        const std::string title = game_title(name);
        uint32_t low = 0, high = print.count;
        CardEntry e;
        while (low < high) {
            const uint32_t middle = (low + high) / 2;
            if (!get(middle, e)) break;
            if (e.folder || is_before_game(e.name, title)) low = middle + 1;
            else high = middle;
        }
        for (; low < print.count && get(low, e) && same_name(game_title(e.name), title); low++) out.push_back(e);
        // Newer than the list
        if (!there() && card_.exists(folder + "/" + name)) out.push_back({name, 1, false});
        return out;
    }
    if (!numbered && card_.exists(folder + "/" + name)) return {{name, 1, false}};
    while (read(folder)->reading) {}
    const Known *k = known(folder);
    return k ? game(*k->folder) : out;
}

void Library::forget_all() {
    known_.clear();
    jobs_.clear();
    searches_.clear();
    checked_.clear();
    saving_.reset();
}

void Library::add_file(const std::string &path, uint32_t size) {
    const std::string folder(folder_of(path)), name = path.substr(folder.size() + 1);
    searches_.clear();
    std::erase_if(jobs_, [&](const auto &j) { return j->path == folder; });
    const Known *k = known(folder);
    if (!k || !k->complete) {
        std::erase_if(known_, [&](const Known &x) { return x.path == folder; });
        std::erase(checked_, folder);  // it finds the new one
        if (const auto shown = view().folder; shown->list == LibraryView::List::kFolder && shown->path == folder)
            open_folder(folder, shown->game, shown->all_files);
        return;
    }
    const auto [from, same_game] = k->folder->files.find_game(game_title(name));
    for (size_t i = from; i < from + same_game; i++)
        if (same_name(k->folder->files.name(i), name)) return;
    Job job;
    job.path = folder;
    job.files = k->folder->files;
    job.files.add(name, size, false);
    publish(job, true);
    if (job.files.size() < kLarge) return;
    for (size_t i = 0; i < job.files.size(); i++) job.print.add(job.files.name(i), job.files.file_size(i), job.files.folder(i), job.files.place(i));
    saving_ = std::make_unique<Saving>(Saving{.folder = known(folder)->folder, .print = job.print, .file = nullptr});
}

// --- Search ---

bool Library::search_more(Search &s) {
    const std::string path = s.todo.back();
    Known *k = known(path);
    if (!k || !k->complete) return false;
    k->used = ++uses_;
    s.todo.pop_back();
    const Folder &f = *k->folder;
    std::vector<std::string> words;
    const std::string wanted = fold(s.words), around = fold(path);
    for (size_t at = 0; at < wanted.size();) {
        const size_t end = std::min(wanted.find(' ', at), wanted.size());
        if (end > at) words.push_back(wanted.substr(at, end - at));
        at = end + 1;
    }
    size_t folders = 0, row = 0;
    for (size_t i = 0; i < f.files.size(); i++) {
        const bool folder = f.files.folder(i);
        if (folder) s.todo.insert(s.todo.end() - folders++, path + "/" + f.files.name(i));
        if (s.found.size() >= kMaxFound) continue;
        // All words somewhere, but not all of them only in the names of its folders
        const std::string name = fold(f.files.name(i));
        bool all = true, here = false;
        for (const auto &w : words) {
            const bool in_name = name.find(w) != name.npos;
            here |= in_name;
            all &= in_name || around.find(w) != around.npos;
        }
        if (!all || !here) continue;
        // Only once for each game
        while (row + 1 < f.starts.size() && f.starts[row + 1] <= i) row++;
        s.found.push_back(f.row(row));
        s.found.back().from = path;
        if (row + 1 < f.starts.size()) i = f.starts[row + 1] - 1;
        else i = f.files.size();
    }
    if (s.found.size() >= kMaxFound) s.todo.clear();
    return true;
}

bool Library::search(const std::string &words, std::vector<FolderRow> &out) {
    out.clear();
    if (words.find_first_not_of(' ') == words.npos || state_ != Card::State::kReady) return true;
    auto s = std::find_if(searches_.begin(), searches_.end(), [&](const Search &x) { return x.words == words; });
    if (s == searches_.end()) {
        if (searches_.size() >= 2)
            searches_.erase(std::min_element(searches_.begin(), searches_.end(), [](const Search &a, const Search &b) { return a.used < b.used; }));
        searches_.push_back({words, {""}, {}, 0});
        s = searches_.end() - 1;
    }
    s->used = ++uses_;
    while (!s->todo.empty() && search_more(*s)) {}
    out = s->found;
    std::stable_sort(out.begin(), out.end(), [](const FolderRow &a, const FolderRow &b) {
        const bool x = a.tap == FolderRow::Tap::kFolder, y = b.tap == FolderRow::Tap::kFolder;
        return x != y ? x : name_before(a.name, b.name);
    });
    return s->todo.empty();
}

void Library::open_search(const std::string &words) {
    auto folder = std::make_shared<Folder>();
    folder->list = LibraryView::List::kFound;
    folder->path = words;
    folder->reading = !search(words, folder->found);
    update([&](LibraryView &v) { v.folder = folder; v.error.clear(); });
}

}  // namespace igotek
