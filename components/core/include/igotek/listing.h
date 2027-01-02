// The names on the card: what they mean, and lists of tens of thousands of them
#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace igotek {

struct CardEntry {
    std::string name;
    uint32_t size = 0;
    bool folder = false;
    std::string from = {};             // the folder it is in, for lists from all over the card
    uint32_t place = 0;                // helps the card to find it in its folder. 0: not known
};

// "Lemmings (Disk 1 of 2)[a].adf" has the title "Lemmings", number 1 and the
// version "[a]". The disks of flashfloppy-autoswap are called "Lemmings (01).adf"
// and "Lemmings (Save).adf".
struct DiskName {
    static constexpr int kNone = -1, kSave = 1000;
    std::string title;
    int number = kNone;
    std::string version = {};
    int total = 0;                     // "of 2", or 0
    bool numbered() const { return number != kNone; }
};
DiskName parse_disk_name(const std::string &name);
std::string without_extension(const std::string &name);

// What the names of all versions and disks of a game start with: "Lemmings" for
// "Lemmings (1991)(Psygnosis)(Disk 1 of 2)[a].adf"
std::string game_title(std::string_view name);
bool is_before_game(std::string_view name, std::string_view title);   // in a sorted list
bool same_name(std::string_view a, std::string_view b);    // case does not matter
bool name_before(std::string_view a, std::string_view b);  // "Disk 2" and "disk 10" are
// What the Gotek can use, or a folder. Not hidden
bool usable(const CardEntry &e);
// Lower case, also for accented letters of Western Europe
std::string fold(std::string_view s);

// Removes what the Gotek cannot use and hidden files, and sorts the rest as
// people do: folders first, "Disk 2" before "Disk 10"
void tidy(std::vector<CardEntry> &entries);
// All disks that belong to the same title as this one, in order
std::vector<CardEntry> find_set(const std::vector<CardEntry> &entries, const std::string &name);

// The content of a folder, in as little memory as possible. A copy shares the names
// and stays as it is when more are added to the original
class Listing {
public:
    static constexpr size_t kMaxBytes = 4 << 20;
    bool add(std::string_view name, uint32_t size, bool folder, uint32_t place = 0);   // false: too many
    // Folders first, and "Disk 2" before "Disk 10"
    void sort();
    size_t size() const { return items_.size(); }
    bool empty() const { return items_.empty(); }
    const char *name(size_t i) const { return at(i) + kName; }
    std::string_view title(size_t i) const { return title_at(at(i)); }   // of the game
    uint32_t file_size(size_t i) const;
    bool folder(size_t i) const { return at(i)[6]; }
    uint32_t place(size_t i) const;
    CardEntry entry(size_t i) const { return {name(i), file_size(i), folder(i), {}, place(i)}; }
    std::vector<CardEntry> entries(size_t from, size_t count) const;
    Listing part(size_t from, size_t count) const;
    size_t bytes() const { return blocks_.size() * kBlock + items_.capacity() * sizeof(items_[0]); }
    // The first and the number of files with this title
    std::pair<size_t, size_t> find_game(const std::string &title) const;
    bool before(size_t i, size_t k) const { return item_before(at(i), at(k)); }

private:
    // An item is its size, the length of its title, whether it is a folder, its place, and the name
    static constexpr size_t kBlock = 32768, kName = 11;
    static std::string_view title_at(const char *item);
    static bool item_before(const char *a, const char *b);
    const char *at(size_t i) const { return &blocks_[items_[i] / kBlock][items_[i] % kBlock]; }
    std::vector<std::shared_ptr<char[]>> blocks_;
    std::vector<uint32_t> items_;
    size_t used_ = kBlock;             // of the last block
};

// The same for the same content, in any order
struct Fingerprint {
    uint32_t count = 0;
    uint64_t sum = 0;
    void add(std::string_view name, uint32_t size, bool folder, uint32_t place = 0);
    bool operator==(const Fingerprint &) const = default;
};

// One line for the user. All of a game have one together
struct FolderRow {
    enum class Tap { kInsert, kFolder, kGame, kAllFiles };
    Tap tap = Tap::kInsert;
    std::string name;                  // to show
    std::string path;                  // the folder, or the disk to insert. Of a game: its folder
    std::string game = {};             // title
    std::string from = {};             // the folder it is in, for lists from all over the card
    uint32_t size = 0;
    int number = DiskName::kNone;      // of a single disk of a set
    int disks = 1;                     // that go in together
    int versions = 1;
    bool here = false;                 // in the drive
};

FolderRow disk_row(const std::string &path);   // of a single one

// What is shown: a folder, a game in it, or a list from all over the card
struct Folder {
    // The user's favorites, and what was in the drive before, are lists like a folder
    enum class List { kFolder, kFavorites, kRecent, kFound };
    List list = List::kFolder;
    std::string path;                  // "" is the card itself. Or what was searched for
    std::string game;                  // if it is only about this one
    bool all_files = false;            // of the game, not one row for each version
    bool failed = false;               // could not be read
    bool reading = false;              // there may be more
    bool cut_off = false;              // there is more, but the card cannot be read there
    Listing files;
    std::vector<uint32_t> starts;      // of the rows, in files
    std::vector<FolderRow> found;      // instead, for lists from all over the card
    bool one_version = false;          // of the game
    std::vector<std::vector<uint32_t>> sets;   // the disks of each version, in files

    static constexpr size_t kLetters = 27;     // "#" and A to Z
    // They are worth it from here on
    static constexpr size_t kManyRows = 50;

    void make_rows();                  // from the files
    Folder only(const std::string &title, bool all) const;
    bool shows_files() const { return all_files || one_version; }
    size_t rows() const;
    // drive: path of the disk in the drive
    FolderRow row(size_t i, const std::string &drive = "") const;
    size_t row_of(const std::string &title) const;     // 0 if it is not there
    // The first row of each letter, or of the next one that has any. One more for the
    // end. Empty if there are few
    std::vector<uint32_t> letters() const;
    bool same_place(const Folder &f) const { return list == f.list && path == f.path && game == f.game && all_files == f.all_files; }

private:
    size_t end_of(size_t row) const { return row + 1 < starts.size() ? starts[row + 1] : files.size(); }
    bool ends_with_all() const;
};

}  // namespace igotek
