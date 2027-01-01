#include "igotek/library.h"

#include <algorithm>
#include <cctype>

namespace igotek {
namespace {

// Everything on the stick must fit, and the Gotek has to look through it
constexpr size_t kMaxSet = 30;
// Of an original, copied in one go. The Gotek may have to wait for that long
constexpr size_t kCopySize = 16384;

char lower(char c) { return (char)std::tolower((unsigned char)c); }
bool digit(char c) { return c >= '0' && c <= '9'; }

bool same(std::string_view a, std::string_view b) {
    return std::equal(a.begin(), a.end(), b.begin(), b.end(), [](char x, char y) { return lower(x) == lower(y); });
}

// Numbers count as a whole, and case does not matter
int compare(std::string_view a, std::string_view b) {
    size_t i = 0, j = 0;
    while (i < a.size() && j < b.size()) {
        if (digit(a[i]) && digit(b[j])) {
            while (i < a.size() && a[i] == '0') i++;
            while (j < b.size() && b[j] == '0') j++;
            size_t m = i, n = j;
            while (m < a.size() && digit(a[m])) m++;
            while (n < b.size() && digit(b[n])) n++;
            if (m - i != n - j) return m - i < n - j ? -1 : 1;
            if (const int c = a.substr(i, m - i).compare(b.substr(j, n - j))) return c;
            i = m, j = n;
            continue;
        }
        const int c = (unsigned char)lower(a[i++]) - (unsigned char)lower(b[j++]);
        if (c) return c;
    }
    return (int)(a.size() - i) - (int)(b.size() - j);
}

bool before(const std::string &a, const std::string &b) {
    const int c = compare(a, b);
    return c ? c < 0 : a < b;
}

bool usable(const CardEntry &e) {
    if (e.name.empty() || e.name[0] == '.') return false;
    if (e.folder) return !same(e.name, "System Volume Information");
    return e.size && (is_disk_name(e.name) || is_zip_name(e.name));
}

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
    return x.numbered() && y.numbered() && same(x.title, y.title) && x.version == y.version;
}

// How well "[cr ABC][t +2]" fits another one: what they have in common counts most
int likeness(const std::string &a, const std::string &b) {
    const auto tags = [](const std::string &s) {
        std::vector<std::string> out;
        for (size_t at = 0, end; at < s.size(); at = end) {
            end = std::min(s.find_first_of("[(", at + 1), s.size());
            out.push_back(s.substr(at, end - at));
        }
        return out;
    };
    const auto x = tags(a), y = tags(b);
    int score = 0;
    for (const auto &t : y) score += std::find(x.begin(), x.end(), t) != x.end() ? 100 : -1;
    return score;
}

// Upper case is lower case, also for accented letters of Western Europe. The
// rest of UTF-8 stays as it is
std::string fold(std::string_view s) {
    std::string out;
    for (size_t i = 0; i < s.size(); i++) {
        const auto c = (unsigned char)s[i];
        if (c == 0xc3 && i + 1 < s.size()) {
            const auto d = (unsigned char)s[++i];
            out += (char)c;
            out += (char)(d >= 0x80 && d <= 0x9e && d != 0x97 ? d + 0x20 : d);
        } else {
            out += lower((char)c);
        }
    }
    return out;
}

}  // namespace

std::string without_extension(const std::string &name) {
    const auto dot = name.rfind('.');
    return dot == std::string::npos || !dot ? name : name.substr(0, dot);
}

DiskName parse_disk_name(const std::string &name) {
    const std::string s = without_extension(name);
    // "Disk 2", "Disk2" or "Disk 2 of 4", also in brackets, but not "Diskette"
    for (size_t at = s.size(); at-- > 0;) {
        if (at + 5 > s.size() || !same(std::string_view(s).substr(at, 4), "disk")) continue;
        if (at && std::isalnum((unsigned char)s[at - 1])) continue;
        size_t i = at + 4;
        while (i < s.size() && (s[i] == ' ' || s[i] == '_')) i++;
        const size_t number = i;
        while (i < s.size() && digit(s[i])) i++;
        // "Disk2of4"
        const bool of = i + 2 < s.size() && same(std::string_view(s).substr(i, 2), "of") && digit(s[i + 2]);
        if (i == number || i - number > 3 || (!of && i < s.size() && std::isalpha((unsigned char)s[i]))) continue;
        size_t end = at;
        while (end && std::string_view(" _-([,").find(s[end - 1]) != std::string_view::npos) end--;
        if (!end) continue;            // nothing but "Disk 1"
        const int n = std::stoi(s.substr(number, i - number));
        size_t total = 0;              // where it is
        if (of) {
            total = i += 2;
            while (i < s.size() && digit(s[i])) i++;
        } else if (i + 4 < s.size() && same(std::string_view(s).substr(i, 4), " of ")) {
            size_t j = i + 4;
            while (j < s.size() && digit(s[j])) j++;
            if (j > i + 4) total = i + 4, i = j;
        }
        const int all = total && i - total <= 3 ? std::stoi(s.substr(total, i - total)) : 0;
        while (i < s.size() && std::string_view(" _-)],").find(s[i]) != std::string_view::npos) i++;
        return {s.substr(0, end), n, s.substr(i), all};
    }
    // "(01)" or "(Save)" at the end
    const size_t open = s.rfind(" (");
    if (open != std::string::npos && open && s.back() == ')') {
        const std::string_view inside = std::string_view(s).substr(open + 2, s.size() - open - 3);
        if (same(inside, "save")) return {s.substr(0, open), DiskName::kSave};
        if ((inside.size() == 1 || inside.size() == 2) && std::all_of(inside.begin(), inside.end(), digit))
            return {s.substr(0, open), std::stoi(std::string(inside))};
    }
    return {s};
}

void tidy(std::vector<CardEntry> &entries) {
    std::erase_if(entries, [](const CardEntry &e) { return !usable(e); });
    std::sort(entries.begin(), entries.end(), [](const CardEntry &a, const CardEntry &b) {
        return a.folder != b.folder ? a.folder : before(a.name, b.name);
    });
}

std::vector<CardEntry> find_set(const std::vector<CardEntry> &entries, const std::string &name) {
    const DiskName wanted = parse_disk_name(name);
    std::vector<CardEntry> set;
    std::vector<int> numbers;
    for (const auto &e : entries) {
        if (e.folder) continue;
        if (!wanted.numbered()) {
            if (e.name == name) return {e};
            continue;
        }
        const DiskName d = parse_disk_name(e.name);
        if (!d.numbered() || !same(d.title, wanted.title)) continue;
        if (d.total && wanted.total && d.total != wanted.total) continue;
        // There may be several versions of each disk. Take the one that was
        // asked for, and what fits it
        const auto twin = std::find(numbers.begin(), numbers.end(), d.number);
        if (twin == numbers.end()) {
            numbers.push_back(d.number);
            set.push_back(e);
        } else if (auto &chosen = set[twin - numbers.begin()];
                   e.name == name || (chosen.name != name && likeness(wanted.version, d.version) >
                                      likeness(wanted.version, parse_disk_name(chosen.name).version))) {
            chosen = e;
        }
    }
    std::sort(set.begin(), set.end(), [](const CardEntry &a, const CardEntry &b) {
        return parse_disk_name(a.name).number < parse_disk_name(b.name).number;
    });
    if (set.size() > kMaxSet)
        std::erase_if(set, [&](const CardEntry &e) { return e.name != name; });
    return set;
}

Library::Library(Card &card, DiskService &disks) : card_(card), disks_(disks) {
    view_.folder = std::make_shared<LibraryView::Folder>();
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
    if (old == Card::State::kReady) {
        // Its files are gone. Take the disk out, or the Amiga reads nonsense
        if (!loaded_.empty()) take_out();
        update([](LibraryView &v) {
            v.folder = std::make_shared<LibraryView::Folder>();
            v.any_favorites = v.any_recent = false;
        });
        favorites_.clear();
        recent_.clear();
    }
    forget_index();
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

bool Library::list(const std::string &path, std::vector<CardEntry> &out) {
    const bool ok = card_.list(path.empty() ? "/" : path, out);
    tidy(out);
    if (path.empty()) std::erase_if(out, [](const CardEntry &e) { return "/" + e.name == kFolder; });
    return ok;
}

void Library::open_folder(const std::string &path) {
    auto folder = std::make_shared<LibraryView::Folder>();
    folder->path = path;
    folder->failed = !list(path, folder->entries);
    update([&](LibraryView &v) { v.folder = folder; v.error.clear(); });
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

    std::vector<CardEntry> entries;
    if (const auto shown = view().folder; shown->list == LibraryView::List::kFolder && shown->path == folder && !shown->failed) {
        entries = shown->entries;
    } else {
        if (!card_.list(folder.empty() ? "/" : folder, entries)) return fail();
        tidy(entries);
    }
    std::vector<VirtualVolume::ImageFile> set;
    std::vector<Loaded> loaded;
    size_t current = 0;
    bool found = false;
    for (const auto &e : find_set(entries, name)) {
        const std::string file = folder + "/" + e.name;
        if (is_zip_name(e.name)) {
            const auto zip = open_zip(file);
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
        const auto store = card_.open(file);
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
    return copy_original() || unpack_more() || index_more();
}

std::shared_ptr<Library::Unpacked> Library::open_zip(const std::string &path) {
    for (const auto &u : unpacked_)
        if (u->path == path && (u->image->waiting() || u->image->has_file())) return u;
    const auto zip = card_.open(path);
    const auto disk = zip ? find_zipped_disk(*zip) : std::nullopt;
    if (!disk) return nullptr;
    auto u = std::make_shared<Unpacked>();
    u->path = path;
    u->file = kUnpacked + without_extension(path) + disk->name.substr(disk->name.rfind('.'));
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
        auto zip = card_.open(u.path);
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
        return igotek::before(entry_of(a).name, entry_of(b).name);
    });
    write_list(kFavorites, favorites_);
    show_disk(true);
    show_list(LibraryView::List::kFavorites);
}

std::vector<CardEntry> Library::list(LibraryView::List list) const {
    std::vector<CardEntry> out;
    for (const auto &path : list == LibraryView::List::kFavorites ? favorites_ : recent_) out.push_back(entry_of(path));
    return out;
}

void Library::open_list(LibraryView::List list) {
    auto folder = std::make_shared<LibraryView::Folder>();
    folder->list = list;
    folder->entries = this->list(list);
    update([&](LibraryView &v) { v.folder = folder; v.error.clear(); });
}

// Only if it is the one in sight
void Library::show_list(LibraryView::List list) {
    if (view().folder->list == list) open_list(list);
}

void Library::forget_index() {
    index_.clear();
    index_.shrink_to_fit();
    to_index_.clear();
    index_done_ = false;
}

bool Library::index_more() {
    if (to_index_.empty()) return false;
    const std::string folder = to_index_.back();
    to_index_.pop_back();
    std::vector<CardEntry> entries;
    list(folder, entries);
    // The last ones first, as the next one is taken from the end
    for (auto e = entries.rbegin(); e != entries.rend(); ++e)
        if (e->folder) to_index_.push_back(folder + "/" + e->name);
    for (const auto &e : entries) index_ += folder + "/" + e.name + (e.folder ? "/\n" : "\n");
    index_done_ = to_index_.empty();
    if (!index_done_ && ++indexed_ % 16) return true;
    const auto shown = view().folder;
    if (shown->list == LibraryView::List::kFound && shown->searching) open_search(shown->path);
    return true;
}

bool Library::search(const std::string &text, std::vector<CardEntry> &out) {
    if (!index_done_ && to_index_.empty() && view().card == Card::State::kReady) to_index_.push_back("");
    std::vector<std::string> words;
    const std::string wanted = fold(text);
    for (size_t at = 0; at < wanted.size();) {
        const size_t end = std::min(wanted.find(' ', at), wanted.size());
        if (end > at) words.push_back(wanted.substr(at, end - at));
        at = end + 1;
    }
    if (words.empty()) return true;
    std::string last;
    for (size_t at = 0, end; at < index_.size(); at = end + 1) {
        end = index_.find('\n', at);
        const bool folder = index_[end - 1] == '/';
        const std::string plain = index_.substr(at, end - at - folder);
        const std::string whole = fold(plain);
        const size_t name = whole.rfind('/') + 1;
        // All words somewhere, but not all of them only in the names of its folders
        if (!std::all_of(words.begin(), words.end(), [&](const auto &w) { return whole.find(w) != whole.npos; }) ||
            !std::any_of(words.begin(), words.end(), [&](const auto &w) { return whole.find(w, name) != whole.npos; })) continue;
        if (!folder && !last.empty() && same_set(last, plain)) continue;
        if (!folder) last = plain;
        out.push_back(entry_of(plain));
        out.back().folder = folder;
        if (out.size() >= kMaxFound) break;
    }
    std::sort(out.begin(), out.end(), [](const CardEntry &a, const CardEntry &b) {
        return a.folder != b.folder ? a.folder : before(a.name, b.name);
    });
    return index_done_ || out.size() >= kMaxFound;
}

void Library::open_search(const std::string &words) {
    auto folder = std::make_shared<LibraryView::Folder>();
    folder->list = LibraryView::List::kFound;
    folder->path = words;
    folder->searching = !search(words, folder->entries);
    update([&](LibraryView &v) { v.folder = folder; v.error.clear(); });
}

}  // namespace igotek
