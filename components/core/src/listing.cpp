#include "igotek/listing.h"

#include <algorithm>
#include <cctype>
#include <cstring>

#include "igotek/library.h"
#include "igotek/zip.h"

namespace igotek {
namespace {

// Everything on the stick must fit, and the Gotek has to look through it
constexpr size_t kMaxSet = 30;

char lower(char c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }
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

bool before(std::string_view a, std::string_view b) {
    const int c = compare(a, b);
    return c ? c < 0 : a < b;
}

// As long as the name has no brackets: where its number starts in "Lemmings-Disk2of4"
size_t disk_number_at(std::string_view s) {
    for (size_t at = s.size(); at-- > 1;) {
        if (at + 5 > s.size() || !same(s.substr(at, 4), "disk") || std::isalnum((unsigned char)s[at - 1])) continue;
        size_t i = at + 4;
        while (i < s.size() && (s[i] == ' ' || s[i] == '_')) i++;
        const size_t number = i;
        while (i < s.size() && digit(s[i])) i++;
        const bool of = i + 2 < s.size() && same(s.substr(i, 2), "of") && digit(s[i + 2]);
        if (i == number || i - number > 3 || (!of && i < s.size() && std::isalpha((unsigned char)s[i]))) continue;
        while (at && std::string_view(" _-([,").find(s[at - 1]) != std::string_view::npos) at--;
        if (at) return at;
        break;
    }
    return s.size();
}

std::string_view title_of(std::string_view name) {
    const size_t end = std::min(name.find(" ("), name.find(" ["));
    // "Lemmings (01).adf" ends there, too
    if (end != name.npos && end) return name.substr(0, end);
    if (is_disk_name(name) || is_zip_name(name)) name = name.substr(0, name.rfind('.'));
    return name.substr(0, disk_number_at(name));
}

int compare_titles(std::string_view a, std::string_view b) {
    if (const int c = compare(a, b)) return c;
    // "Elite 1" and "Elite 01" are not the same
    const auto less = [](std::string_view x, std::string_view y) {
        return std::lexicographical_compare(x.begin(), x.end(), y.begin(), y.end(), [](char m, char n) { return lower(m) < lower(n); });
    };
    return less(a, b) ? -1 : less(b, a) ? 1 : 0;
}

// All disks of a game together, whatever else is in their names
bool file_before(std::string_view a, size_t title_a, std::string_view b, size_t title_b) {
    if (const int c = compare_titles(a.substr(0, title_a), b.substr(0, title_b))) return c < 0;
    const int c = compare(a.substr(title_a), b.substr(title_b));
    return c ? c < 0 : a < b;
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

// Everything that fits this disk, in order. wanted: its place, if it is there
std::vector<uint32_t> set_of(const std::vector<DiskName> &disks, const DiskName &disk, size_t wanted) {
    if (!disk.numbered()) return {(uint32_t)wanted};
    std::vector<uint32_t> set;
    for (size_t i = 0; i < disks.size(); i++) {
        const DiskName &d = disks[i];
        if (!d.numbered() || !same(d.title, disk.title)) continue;
        if (d.total && disk.total && d.total != disk.total) continue;
        // There may be several versions of each disk. Take the one that was
        // asked for, and what fits it
        const auto twin = std::find_if(set.begin(), set.end(), [&](uint32_t k) { return disks[k].number == d.number; });
        if (twin == set.end()) set.push_back(i);
        else if (i == wanted || (*twin != wanted && likeness(disk.version, d.version) > likeness(disk.version, disks[*twin].version))) *twin = i;
    }
    std::sort(set.begin(), set.end(), [&](uint32_t a, uint32_t b) { return disks[a].number < disks[b].number; });
    if (set.size() > kMaxSet) std::erase_if(set, [&](uint32_t i) { return i != wanted; });
    return set;
}

}  // namespace

bool same_name(std::string_view a, std::string_view b) { return same(a, b); }
bool name_before(std::string_view a, std::string_view b) { return before(a, b); }
std::string game_title(std::string_view name) { return std::string(title_of(name)); }
bool is_before_game(std::string_view name, std::string_view title) { return compare_titles(title_of(name), title) < 0; }

bool usable(const CardEntry &e) {
    if (e.name.empty() || e.name[0] == '.') return false;
    if (e.folder) return !same(e.name, "System Volume Information");
    return e.size && (is_disk_name(e.name) || is_zip_name(e.name));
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
        return a.folder != b.folder ? a.folder : a.folder ? before(a.name, b.name) : file_before(a.name, title_of(a.name).size(), b.name, title_of(b.name).size());
    });
}

std::vector<CardEntry> find_set(const std::vector<CardEntry> &entries, const std::string &name) {
    const auto wanted = std::find_if(entries.begin(), entries.end(), [&](const CardEntry &e) { return !e.folder && e.name == name; });
    const DiskName disk = parse_disk_name(name);
    if (!disk.numbered()) return wanted == entries.end() ? std::vector<CardEntry>() : std::vector{*wanted};
    std::vector<DiskName> disks;
    for (const auto &e : entries) disks.push_back(e.folder ? DiskName{} : parse_disk_name(e.name));
    std::vector<CardEntry> set;
    for (const uint32_t i : set_of(disks, disk, wanted - entries.begin())) set.push_back(entries[i]);
    return set;
}

// --- Listing ---

bool Listing::add(std::string_view name, uint32_t size, bool folder, uint32_t place) {
    const size_t length = kName + name.size() + 1;
    if (length > kBlock) return true;
    if (used_ + length > kBlock) {
        if ((blocks_.size() + 1) * kBlock > kMaxBytes) return false;
        blocks_.emplace_back(new char[kBlock]);
        used_ = 0;
    }
    char *p = &blocks_.back()[used_];
    std::memcpy(p, &size, 4);
    const uint16_t title = folder ? name.size() : title_of(name).size();
    std::memcpy(p + 4, &title, 2);
    p[6] = folder;
    std::memcpy(p + 7, &place, 4);
    std::memcpy(p + kName, name.data(), name.size());
    p[kName + name.size()] = 0;
    items_.push_back((blocks_.size() - 1) * kBlock + used_);
    used_ += length;
    return true;
}

uint32_t Listing::file_size(size_t i) const {
    uint32_t size;
    std::memcpy(&size, at(i), 4);
    return size;
}

uint32_t Listing::place(size_t i) const {
    uint32_t place;
    std::memcpy(&place, at(i) + 7, 4);
    return place;
}

std::string_view Listing::title_at(const char *p) {
    uint16_t title;
    std::memcpy(&title, p + 4, 2);
    return {p + kName, title};
}

bool Listing::item_before(const char *a, const char *b) {
    if (a[6] != b[6]) return a[6];
    return a[6] ? igotek::before(a + kName, b + kName) : file_before(a + kName, title_at(a).size(), b + kName, title_at(b).size());
}

// Folders are mostly in order already, except for some parts. This takes advantage
// of that, as each comparison takes its time
void Listing::sort() {
    const auto less = [&](uint32_t x, uint32_t y) {
        return item_before(&blocks_[x / kBlock][x % kBlock], &blocks_[y / kBlock][y % kBlock]);
    };
    std::vector<uint32_t> runs = {0};
    for (size_t i = 1; i < items_.size(); i++)
        if (less(items_[i], items_[i - 1])) runs.push_back(i);
    if (runs.size() < 2) return;
    runs.push_back(items_.size());
    std::vector<uint32_t> out(items_.size());
    while (runs.size() > 2) {
        std::vector<uint32_t> longer;
        size_t r = 0;
        for (; r + 2 < runs.size(); r += 2) {
            longer.push_back(runs[r]);
            std::merge(&items_[runs[r]], items_.data() + runs[r + 1], items_.data() + runs[r + 1], items_.data() + runs[r + 2], &out[runs[r]], less);
        }
        if (r + 1 < runs.size()) {
            longer.push_back(runs[r]);
            std::copy(items_.begin() + runs[r], items_.end(), out.begin() + runs[r]);
        }
        longer.push_back(items_.size());
        runs = std::move(longer);
        items_.swap(out);
    }
}

std::vector<CardEntry> Listing::entries(size_t from, size_t count) const {
    std::vector<CardEntry> out;
    for (size_t i = from; i < from + count; i++) out.push_back(entry(i));
    return out;
}

Listing Listing::part(size_t from, size_t count) const {
    Listing l;
    l.blocks_ = blocks_;
    l.items_.assign(items_.begin() + from, items_.begin() + from + count);
    return l;
}

std::pair<size_t, size_t> Listing::find_game(const std::string &title) const {
    size_t low = 0, high = size();
    while (low < high) {
        const size_t middle = (low + high) / 2;
        if (folder(middle) || compare_titles(this->title(middle), title) < 0) low = middle + 1;
        else high = middle;
    }
    size_t end = low;
    while (end < size() && same(this->title(end), title)) end++;
    return {low, end - low};
}

void Fingerprint::add(std::string_view name, uint32_t size, bool folder, uint32_t place) {
    uint64_t h = 0xcbf29ce484222325 ^ size ^ (uint64_t)folder << 40;
    for (const char c : name) h = (h ^ (unsigned char)c) * 0x100000001b3;
    h = (h ^ place) * 0x100000001b3;
    sum += h ^ h >> 29;
    count++;
}

// --- Folder ---

namespace {

bool is_first(const DiskName &d) { return !d.numbered() || d.number == 1 || d.number == 0; }

std::vector<DiskName> disks_of(const Listing &files, size_t from, size_t count) {
    std::vector<DiskName> out;
    for (size_t i = from; i < from + count; i++) out.push_back(parse_disk_name(files.name(i)));
    return out;
}

// The first disks of all versions, or everything if there are none
std::vector<uint32_t> versions_of(const std::vector<DiskName> &disks) {
    std::vector<uint32_t> out, all;
    bool from_0 = false;
    for (size_t i = 0; i < disks.size(); i++) {
        from_0 |= disks[i].number == 0;
        if (is_first(disks[i])) out.push_back(i);
        all.push_back(i);
    }
    if (from_0) std::erase_if(out, [&](uint32_t i) { return disks[i].numbered() && set_of(disks, disks[i], i)[0] != i; });
    return out.empty() ? all : out;
}

// What tells the versions of a game apart
std::string version_text(const std::string &name, const std::string &title, bool with_number) {
    const DiskName d = parse_disk_name(name);
    std::string s = d.title.size() > title.size() ? d.title.substr(title.size()) : "";
    s += d.version;
    s.erase(0, s.find_first_not_of(" _-"));
    if (!s.empty()) return s;
    return with_number && d.numbered() ? title : without_extension(name);
}

}  // namespace

FolderRow disk_row(const std::string &path) {
    const auto slash = path.rfind('/');
    const DiskName d = parse_disk_name(path.substr(slash + 1));
    return {.name = d.version.empty() ? d.title : d.title + " " + d.version, .path = path, .from = path.substr(0, slash), .number = d.number};
}

void Folder::make_rows() {
    starts.clear();
    for (size_t i = 0; i < files.size(); i++)
        if (!game.empty() || !i || files.folder(i) || files.folder(i - 1) || !same(files.title(i), files.title(i - 1))) starts.push_back(i);
}

Folder Folder::only(const std::string &title, bool all) const {
    Folder f;
    f.path = path;
    f.game = title;
    f.reading = reading;
    f.cut_off = cut_off;
    const auto [from, count] = files.find_game(title);
    f.files = files.part(from, count);
    const auto disks = disks_of(f.files, 0, count);
    const auto versions = versions_of(disks);
    f.all_files = all;
    f.one_version = versions.size() < 2;
    f.make_rows();
    if (f.shows_files()) return f;
    f.starts = versions;
    for (const uint32_t v : versions) f.sets.push_back(set_of(disks, disks[v], v));
    return f;
}

bool Folder::ends_with_all() const { return !game.empty() && !shows_files() && starts.size() < files.size(); }

size_t Folder::rows() const { return list == List::kFolder ? starts.size() + ends_with_all() : found.size(); }

FolderRow Folder::row(size_t i, const std::string &drive) const {
    if (list != List::kFolder) {
        FolderRow r = found[i];
        if (r.tap == FolderRow::Tap::kFolder) return r;
        const auto slash = drive.rfind('/');
        r.here = !drive.empty() && (r.game.empty() ? drive == r.path : drive.substr(0, slash) == r.from &&
                                    same(game_title(std::string_view(drive).substr(slash + 1)), r.game));
        if (r.here && r.disks > 1) r.tap = FolderRow::Tap::kGame, r.path = r.from;
        return r;
    }
    using Tap = FolderRow::Tap;
    if (i >= starts.size()) return {.tap = Tap::kAllFiles, .name = "All files", .path = path, .game = game, .versions = (int)files.size()};
    const CardEntry first = files.entry(starts[i]);
    const std::string file = path + "/" + first.name;
    if (first.folder) return {.tap = Tap::kFolder, .name = first.name, .path = file};
    const bool same_folder = !drive.empty() && drive.size() > path.size() + 1 && drive.compare(0, path.size(), path) == 0 &&
                             drive.rfind('/') == path.size();
    const std::string in_drive = same_folder ? drive.substr(path.size() + 1) : "";
    const DiskName d = parse_disk_name(first.name);
    if (!game.empty()) {
        FolderRow r = {.name = version_text(first.name, game, shows_files()), .path = file, .game = game, .size = first.size};
        if (shows_files()) {
            r.number = d.number;
            r.here = in_drive == first.name;
            return r;
        }
        r.disks = (int)sets[i].size();
        const auto it = std::find_if(sets[i].begin(), sets[i].end(), [&](uint32_t k) { return in_drive == files.name(k); });
        r.here = it != sets[i].end();
        // Another version may use some of these disks, too
        if (r.here && *it != starts[i]) {
            const auto disks = disks_of(files, 0, files.size());
            r.here = set_of(disks, disks[*it], *it)[0] == starts[i];
        }
        return r;
    }
    const std::string title = game_title(first.name);
    FolderRow r = {.name = title, .path = file, .game = title, .size = first.size};
    r.here = same_folder && same(game_title(in_drive), title);
    if (end_of(i) - starts[i] == 1) {
        r.number = d.number == 1 ? DiskName::kNone : d.number;
        return r;
    }
    const auto disks = disks_of(files, starts[i], end_of(i) - starts[i]);
    const auto versions = versions_of(disks);
    r.versions = (int)versions.size();
    r.disks = (int)set_of(disks, disks[versions[0]], versions[0]).size();
    r.path = path + "/" + files.name(starts[i] + versions[0]);
    // The one in the drive can be opened, too, to get at each of its disks
    if (versions.size() > 1 || r.here) r.tap = Tap::kGame, r.path = path;
    return r;
}

size_t Folder::row_of(const std::string &title) const {
    const size_t at = files.find_game(title).first;
    const auto next = std::upper_bound(starts.begin(), starts.end(), at);
    return next == starts.begin() ? 0 : next - starts.begin() - 1;
}

std::vector<uint32_t> Folder::letters() const {
    if (list != List::kFolder || !game.empty() || starts.size() < kManyRows) return {};
    // Of the files, unless nearly everything is a folder
    size_t folders = 0;
    while (folders < starts.size() && files.folder(starts[folders])) folders++;
    const bool of_folders = folders > starts.size() / 2;
    const size_t from = of_folders ? 0 : folders, to = of_folders ? folders : starts.size();
    std::vector<uint32_t> out(kLetters + 1, to);
    out[0] = 0;
    size_t letter = 1;
    for (size_t i = from; i < to && letter < kLetters; i++) {
        const char c = lower(files.name(starts[i])[0]);
        // Accented letters are behind the Z
        const size_t l = (unsigned char)c >= 0x80 || c > 'z' ? kLetters : c < 'a' ? 0 : c - 'a' + 1;
        while (letter <= l && letter < kLetters) out[letter++] = i;
    }
    return out;
}

}  // namespace igotek
