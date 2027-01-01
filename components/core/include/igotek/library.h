// The disks on the SD card: which folder is shown, and which of its disks goes
// into the drive.
#pragma once

#include "igotek/disk_service.h"
#include "igotek/protected_image.h"
#include "igotek/zip.h"

namespace igotek {

struct CardEntry {
    std::string name;
    uint32_t size = 0;
    bool folder = false;
    std::string from = {};             // the folder it is in, for lists from all over the card
};

// A new file. Unless it is finished, it is gone when this object is.
class NewFile {
public:
    virtual ~NewFile() = default;
    virtual bool write(const uint8_t *data, size_t length) = 0;
    virtual bool finish() = 0;
};

// The SD card. Used by one task only, except for the files it has opened.
class Card {
public:
    enum class State { kMissing, kUnreadable, kReady };
    virtual ~Card() = default;
    // Notices when a card comes or goes
    virtual State check() = 0;
    // Paths start with "/". All entries, in any order
    virtual bool list(const std::string &path, std::vector<CardEntry> &out) = 0;
    virtual std::shared_ptr<ImageStore> open(const std::string &path) = 0;
    virtual bool exists(const std::string &path) = 0;
    // Makes the folders on the way to it, too. Replaces an old file, once the
    // new one is finished
    virtual std::unique_ptr<NewFile> create(const std::string &path) = 0;
    virtual bool remove(const std::string &path) = 0;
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

// Removes what the Gotek cannot use and hidden files, and sorts the rest as
// people do: folders first, "Disk 2" before "Disk 10"
void tidy(std::vector<CardEntry> &entries);
// All disks that belong to the same title as this one, in order
std::vector<CardEntry> find_set(const std::vector<CardEntry> &entries, const std::string &name);

struct LibraryView {
    // The user's favorites, and what was in the drive before, are lists like a folder
    enum class List { kFolder, kFavorites, kRecent, kFound };
    struct Folder {
        List list = List::kFolder;
        std::string path;              // "" is the card itself. Or what was searched for
        std::vector<CardEntry> entries;
        bool failed = false;           // could not be read
        bool searching = false;        // there may be more
        // Path of an entry
        std::string path_of(const CardEntry &e) const { return (list == List::kFolder ? path : e.from) + "/" + e.name; }
    };
    Card::State card = Card::State::kMissing;
    std::shared_ptr<const Folder> folder;   // never null
    bool disk_from_card = false;
    std::string drive_folder;          // where on the card it is from
    std::string drive_path;            // its file there. May be a ZIP file
    std::string inserting;             // name of the disk that is on its way
    // As soon as the Amiga has finished writing:
    std::string waiting;               // name of the disk that goes in
    bool ejecting = false;
    std::string error;                 // name of the disk that could not be used
    bool backup_failed = false;        // of a disk in the drive
    // About the disk in the drive
    bool changed = false;              // the original can be restored
    bool favorite = false;
    bool any_favorites = false, any_recent = false;
};

// Everything but view() is to be called from one task, which may take its time.
class Library {
public:
    // Before a disk is changed for the first time, a copy goes here
    static constexpr char kFolder[] = "/iGotek", kOriginals[] = "/iGotek/Originals";
    // Disks out of ZIP files. They go when another disk comes, unless the Amiga has
    // written to them. The ZIP files are never changed
    static constexpr char kUnpacked[] = "/iGotek/Unpacked";
    static constexpr char kFavorites[] = "/iGotek/Favorites.txt", kRecent[] = "/iGotek/Recent.txt";
    static constexpr size_t kMaxRecent = 20, kMaxFavorites = 500, kMaxFound = 200;

    Library(Card &card, DiskService &disks);
    // The disk to insert when a card is found, and whom to tell when that changes.
    // Empty: none. An ejected one only comes to the stick: the Gotek is connected
    // then, but the Amiga does not see a disk
    using SaveLastDisk = std::function<void(const std::string &path, bool ejected)>;
    void remember(std::string last_disk, bool ejected, SaveLastDisk save);
    // For when there is no other: this one comes to the stick as ejected. Some Amigas
    // take a drive for absent when the Gotek has no stick
    using MakeDisk = std::function<std::shared_ptr<ImageStore>()>;
    void set_spare_disk(std::string name, MakeDisk make);
    // Every second or so
    void check_card();
    // As often as possible. True if there is more to do right now
    bool poll();
    void open_folder(const std::string &path);
    // The same content, without showing it on the screen
    bool list(const std::string &path, std::vector<CardEntry> &out);
    // Favorites or recent disks: the first disk of each set
    std::vector<CardEntry> list(LibraryView::List list) const;
    void open_list(LibraryView::List list);
    // Disks and folders with all these words in their names, wherever on the card.
    // It takes a while before all are found: poll() goes on with it. False: not yet
    bool search(const std::string &words, std::vector<CardEntry> &out);
    void open_search(const std::string &words);
    // A file has come to the card
    void forget_index();
    void set_favorite(const std::string &path, bool on);
    // Of the disk in the drive: undoes all that the Amiga has written to it
    bool restore_original();
    // Waits until the Amiga has finished writing. The second time it does not
    void insert(const std::string &path);
    // Next (1) or previous (-1) disk of the set in the drive. Waits, too
    void step(int by);
    // Waits until the Amiga has finished writing, unless now. The second time it does not
    void eject(bool now = false);
    // Also closes its file. An ejected disk may still be on the stick
    void take_out();
    // Takes the disk out, but it will be back after the restart
    void prepare_restart();
    // A disk that is not on the card
    bool insert_other(const std::string &name, std::shared_ptr<ImageStore> store, bool ejected = false);
    LibraryView view() const;

private:
    struct Unpacked {
        std::string path, file;        // the ZIP file, and the disk out of it
        ZippedDisk disk;
        std::shared_ptr<UnpackedImage> image;
        bool checked = false;          // whether it is still like in the ZIP file:
        bool changed = false;
        uint32_t check_at = 0, crc = 0;
    };
    struct Loaded {
        std::string path;
        std::shared_ptr<ProtectedImage> image;
        bool changed;                  // there is a copy of the original
        std::shared_ptr<Unpacked> zip = nullptr;
    };
    std::shared_ptr<Unpacked> open_zip(const std::string &path);
    void unpack(Unpacked &u);          // a piece
    bool finish_unpacking(Unpacked &u);
    void check(Unpacked &u);           // a piece
    bool unpack_more();                // a piece; false if there is nothing to do
    // Closes those that are not in the drive. Without keep, removes those that the
    // ZIP file still has
    void clean_unpacked(bool keep = false);
    void set_last_disk(const std::string &path, bool ejected);
    void put_in(const std::string &path, bool ejected);
    bool copy_original();              // a piece; false if there is nothing to do
    void finish_copies() { while (copy_original()) {} }
    void update(const std::function<void(LibraryView &)> &change);
    // What the view says about the disk in the drive. now: even if it is the same as before
    void show_disk(bool now);
    void show_empty();
    void insert_spare_disk();
    void insert_from_set(int number);
    // What to do when the Amiga has finished writing: insert this
    void wait_for(const std::string &path, int number, const std::string &name);
    std::vector<std::string> read_list(const char *file);
    void write_list(const char *file, const std::vector<std::string> &paths);
    void add_recent(const std::string &path);
    void show_list(LibraryView::List list);
    bool index_more();                 // one folder; false if there is nothing to do

    Card &card_;
    DiskService &disks_;
    std::vector<VirtualVolume::ImageFile> set_;
    std::vector<Loaded> loaded_;       // the disks of the set
    std::unique_ptr<NewFile> copy_;    // the original that is being copied
    std::vector<std::shared_ptr<Unpacked>> unpacked_;
    const Unpacked *unpacking_ = nullptr;
    std::unique_ptr<Unzipper> unzipper_;
    std::unique_ptr<NewFile> unzipped_;
    std::string waiting_path_;         // of the disk that goes in after writing, or
    int waiting_number_ = -1;          // its number in the set
    std::string spare_name_;
    MakeDisk make_spare_;
    std::string last_disk_;
    bool last_ejected_ = false;
    std::vector<std::string> favorites_, recent_;
    std::string shown_;                // path of the disk that show_disk() was about
    bool shown_changed_ = false;
    // Everything on the card: a path per line, folders with "/" at the end. In one
    // piece, as many small ones take the memory that others need. Made at the first search
    std::string index_;
    std::vector<std::string> to_index_;
    size_t indexed_ = 0;               // folders
    bool index_done_ = false;
    SaveLastDisk save_last_disk_;
    mutable std::mutex mutex_;         // protects view_
    LibraryView view_;
};

}  // namespace igotek
