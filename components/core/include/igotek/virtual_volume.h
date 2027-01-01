// A USB stick that does not exist: a FAT16 volume generated from a few files.
//
// Disk images stay where they are (SD card, RAM or flash) and are read and
// written through ImageStore. Everything else (file tables, folder and small
// configuration files) lives in RAM, so the Gotek can write to it freely.
//
// Not thread safe: the disk service serialises access.
#pragma once

#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace igotek {

// Where the bytes of one disk image are kept.
class ImageStore {
public:
    virtual ~ImageStore() = default;
    virtual uint32_t size() const = 0;
    virtual bool read_only() const { return false; }
    // False: it can be read a little later
    virtual bool ready() { return true; }
    virtual bool read(uint32_t offset, uint8_t *data, size_t length) = 0;
    virtual bool write(uint32_t offset, const uint8_t *data, size_t length) = 0;
};

class VirtualVolume {
public:
    static constexpr size_t kSectorSize = 512;

    struct ImageFile {
        std::string name;                  // UTF-8, as the Gotek shows it
        std::shared_ptr<ImageStore> store;
        bool read_only = false;
    };
    struct SmallFile {
        std::string name;                  // must be 8.3, e.g. "FF.CFG"
        std::string content;
    };

    // Lays out a new volume. Fails if a name cannot be used, if two names are
    // the same to FAT, or if it does not all fit.
    static std::unique_ptr<VirtualVolume> create(
        const std::vector<ImageFile> &images,
        const std::vector<SmallFile> &small_files, uint32_t serial);

    uint32_t sector_count() const { return total_sectors_; }
    bool ready(uint32_t sector, size_t sectors) const;
    bool read(uint32_t sector, uint8_t *data, size_t sectors);
    bool write(uint32_t sector, const uint8_t *data, size_t sectors);

    // Goes up whenever a disk image is written to
    uint32_t image_writes() const { return image_writes_; }

    // Current content of a small file, as last written by either side.
    // Empty if there is no such file or its cluster chain is broken.
    std::optional<std::string> small_file(std::string_view name) const;
    // Changes the beginning of a small file, up to one cluster. Its size remains
    bool overwrite_small_file(std::string_view name, std::string_view start);

private:
    static constexpr uint32_t kSectorsPerCluster = 8;
    static constexpr uint32_t kClusterSize = kSectorsPerCluster * kSectorSize;
    static constexpr uint32_t kReservedSectors = 1;
    static constexpr uint32_t kRootEntries = 512;
    static constexpr uint32_t kRootSectors = kRootEntries * 32 / kSectorSize;
    static constexpr uint32_t kMinClusters = 8192;   // FAT16 needs over 4084
    static constexpr uint32_t kMaxClusters = 65524;
    static constexpr uint32_t kSpareClusters = 1024; // free space to report
    static constexpr size_t kMaxRamClusters = 64;    // for files in RAM

    struct Extent {
        uint32_t first_cluster, clusters;
        std::shared_ptr<ImageStore> store;
        bool read_only;
    };

    VirtualVolume() = default;
    bool add(std::string_view name, uint32_t size, bool read_only,
             uint16_t &first_cluster);
    void format(uint32_t clusters, uint32_t serial);
    const Extent *extent_of(uint32_t cluster) const;
    uint16_t fat_entry(uint32_t cluster) const;
    const uint8_t *small_file_entry(std::string_view name) const;
    bool read_data(uint32_t data_sector, uint8_t *data);
    bool write_data(uint32_t data_sector, const uint8_t *data);

    uint32_t clusters_ = 0, total_sectors_ = 0, data_start_ = 0;
    uint32_t next_cluster_ = 2, next_entry_ = 0, image_writes_ = 0;
    std::vector<uint8_t> meta_;            // boot sector, FAT, root folder
    uint8_t *fat_ = nullptr, *root_ = nullptr;
    std::vector<Extent> extents_;          // sorted by first cluster
    std::map<uint32_t, std::vector<uint8_t>> ram_clusters_;
};

}  // namespace igotek
