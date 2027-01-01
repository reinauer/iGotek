#include "igotek/virtual_volume.h"

#include <algorithm>
#include <array>
#include <cstring>
#include <set>

namespace igotek {
namespace {

constexpr uint8_t kAttrReadOnly = 0x01, kAttrVolumeLabel = 0x08;
constexpr uint8_t kAttrArchive = 0x20, kAttrLongName = 0x0f;
constexpr uint16_t kEndOfChain = 0xffff;
constexpr uint16_t kDate = ((2026 - 1980) << 9) | (1 << 5) | 1;

void put16(uint8_t *p, uint16_t v) { p[0] = v; p[1] = v >> 8; }
void put32(uint8_t *p, uint32_t v) { put16(p, v); put16(p + 2, v >> 16); }
uint16_t get16(const uint8_t *p) { return p[0] | (p[1] << 8); }
uint32_t get32(const uint8_t *p) { return get16(p) | ((uint32_t)get16(p + 2) << 16); }

bool to_utf16(std::string_view s, std::u16string &out) {
    out.clear();
    for (size_t i = 0; i < s.size();) {
        const uint8_t c = s[i++];
        const int extra = c < 0x80 ? 0 : (c >> 5) == 6 ? 1 : (c >> 4) == 14 ? 2
                        : (c >> 3) == 30 ? 3 : -1;
        if (extra < 0 || i + extra > s.size()) return false;
        uint32_t cp = extra ? c & (0x3f >> extra) : c;
        for (int n = 0; n < extra; n++, i++) {
            if (((uint8_t)s[i] & 0xc0) != 0x80) return false;
            cp = (cp << 6) | ((uint8_t)s[i] & 0x3f);
        }
        static constexpr uint32_t kMin[] = {0, 0x80, 0x800, 0x10000};
        if (cp < kMin[extra] || cp > 0x10ffff || (cp >= 0xd800 && cp < 0xe000))
            return false;
        if (cp >= 0x10000) {
            cp -= 0x10000;
            out += (char16_t)(0xd800 | (cp >> 10));
            out += (char16_t)(0xdc00 | (cp & 0x3ff));
        } else {
            out += (char16_t)cp;
        }
    }
    return true;
}

bool valid_long_name(std::string_view name, const std::u16string &wide) {
    if (wide.empty() || wide.size() > 255) return false;
    if (name.front() == ' ' || name.back() == ' ' || name.back() == '.') return false;
    return std::none_of(name.begin(), name.end(), [](char c) {
        return (uint8_t)c < 0x20 || c == 0x7f || std::strchr("\"*/:<>?\\|", c);
    });
}

char upper(char c) { return c >= 'a' && c <= 'z' ? c - 32 : c; }

bool short_char(char c) {
    return (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
           (c && std::strchr("!#$%&'()-@^_`{}~", c));
}

using ShortName = std::array<char, 11>;

// True if the name is stored as it is, without a long name.
bool exact_short_name(std::string_view name, ShortName &out) {
    out.fill(' ');
    const size_t dot = name.find('.');
    const std::string_view base = name.substr(0, dot);
    const std::string_view ext =
        dot == std::string_view::npos ? std::string_view() : name.substr(dot + 1);
    if (base.empty() || base.size() > 8 || ext.size() > 3) return false;
    if (dot != std::string_view::npos && ext.empty()) return false;
    if (!std::all_of(base.begin(), base.end(), short_char) ||
        !std::all_of(ext.begin(), ext.end(), short_char)) return false;
    std::copy(base.begin(), base.end(), out.begin());
    std::copy(ext.begin(), ext.end(), out.begin() + 8);
    return true;
}

// "Monkey Island (Disk 1).adf" -> "MONKEY~1ADF"
ShortName numbered_short_name(std::string_view name, unsigned number) {
    ShortName out;
    out.fill(' ');
    const size_t dot = name.rfind('.');
    const std::string tail = "~" + std::to_string(number);
    size_t n = 0;
    for (char c : name.substr(0, dot))
        if (n < 8 - tail.size() && short_char(upper(c))) out[n++] = upper(c);
    std::copy(tail.begin(), tail.end(), out.begin() + n);
    if (dot != std::string_view::npos) {
        n = 8;
        for (char c : name.substr(dot + 1))
            if (n < 11 && short_char(upper(c))) out[n++] = upper(c);
    }
    return out;
}

uint8_t short_name_checksum(const ShortName &name) {
    uint8_t sum = 0;
    for (char c : name) sum = (uint8_t)((sum << 7) | (sum >> 1)) + (uint8_t)c;
    return sum;
}

std::string fold(std::string_view name) {
    std::string s(name);
    std::transform(s.begin(), s.end(), s.begin(), upper);
    return s;
}

uint32_t clusters_for(uint64_t size, uint32_t cluster_size) {
    return (uint32_t)((size + cluster_size - 1) / cluster_size);
}

}  // namespace

std::unique_ptr<VirtualVolume> VirtualVolume::create(
    const std::vector<ImageFile> &images,
    const std::vector<SmallFile> &small_files, uint32_t serial) {
    uint64_t used = 0;
    std::set<std::string> names;
    for (const auto &f : images) {
        if (!f.store || !names.insert(fold(f.name)).second) return nullptr;
        used += clusters_for(f.store->size(), kClusterSize);
    }
    size_t ram = 0;
    for (const auto &f : small_files) {
        ShortName sn;
        if (!exact_short_name(f.name, sn) || !names.insert(fold(f.name)).second)
            return nullptr;
        ram += clusters_for(f.content.size(), kClusterSize);
    }
    used += ram;
    if (ram > kMaxRamClusters || used + kSpareClusters > kMaxClusters) return nullptr;

    std::unique_ptr<VirtualVolume> v(new VirtualVolume);
    uint32_t clusters = kMinClusters;
    while (clusters < used + kSpareClusters) clusters *= 2;
    v->format(std::min(clusters, kMaxClusters), serial);

    for (const auto &f : small_files) {
        uint16_t first;
        if (!v->add(f.name, f.content.size(), false, first)) return nullptr;
        for (size_t at = 0; at < f.content.size(); at += kClusterSize, first++) {
            auto &c = v->ram_clusters_[first];
            c.assign(kClusterSize, 0);
            std::memcpy(c.data(), f.content.data() + at,
                        std::min<size_t>(kClusterSize, f.content.size() - at));
        }
    }
    for (const auto &f : images) {
        uint16_t first;
        const uint32_t size = f.store->size();
        if (!v->add(f.name, size, f.read_only, first)) return nullptr;
        if (size)
            v->extents_.push_back({first, clusters_for(size, kClusterSize), f.store,
                                   f.read_only});
    }
    return v;
}

void VirtualVolume::format(uint32_t clusters, uint32_t serial) {
    clusters_ = clusters;
    const uint32_t fat_sectors = ((clusters + 2) * 2 + kSectorSize - 1) / kSectorSize;
    data_start_ = kReservedSectors + fat_sectors + kRootSectors;
    total_sectors_ = data_start_ + clusters * kSectorsPerCluster;
    meta_.assign(data_start_ * kSectorSize, 0);
    fat_ = meta_.data() + kReservedSectors * kSectorSize;
    root_ = fat_ + fat_sectors * kSectorSize;

    uint8_t *b = meta_.data();
    std::memcpy(b, "\xeb\x3c\x90" "IGOTEK  ", 11);
    put16(b + 11, kSectorSize);
    b[13] = kSectorsPerCluster;
    put16(b + 14, kReservedSectors);
    b[16] = 1;                             // one FAT
    put16(b + 17, kRootEntries);
    if (total_sectors_ < 0x10000) put16(b + 19, total_sectors_);
    else put32(b + 32, total_sectors_);
    b[21] = 0xf8;                          // fixed disk
    put16(b + 22, fat_sectors);
    put16(b + 24, 63);
    put16(b + 26, 255);
    b[36] = 0x80;
    b[38] = 0x29;
    put32(b + 39, serial);
    std::memcpy(b + 43, "IGOTEK     FAT16   ", 19);
    b[510] = 0x55;
    b[511] = 0xaa;

    put16(fat_, 0xfff8);
    put16(fat_ + 2, kEndOfChain);

    std::memcpy(root_, "IGOTEK     ", 11);
    root_[11] = kAttrVolumeLabel;
    put16(root_ + 24, kDate);
    next_entry_ = 1;
}

bool VirtualVolume::add(std::string_view name, uint32_t size, bool read_only,
                        uint16_t &first_cluster) {
    std::u16string wide;
    if (!to_utf16(name, wide) || !valid_long_name(name, wide)) return false;

    ShortName sn;
    uint32_t long_entries = 0;
    if (!exact_short_name(name, sn)) {
        long_entries = (wide.size() + 12) / 13;
        // The entry's own position is unique, and so is the short name
        sn = numbered_short_name(name, next_entry_);
    }
    if (next_entry_ + long_entries + 1 > kRootEntries) return false;

    for (uint32_t i = long_entries; i > 0; i--) {
        static constexpr uint8_t kPlaces[13] = {1, 3, 5, 7, 9, 14, 16, 18, 20, 22, 24, 28, 30};
        uint8_t *e = root_ + next_entry_++ * 32;
        e[0] = i | (i == long_entries ? 0x40 : 0);
        e[11] = kAttrLongName;
        e[13] = short_name_checksum(sn);
        for (uint32_t c = 0; c < 13; c++) {
            const size_t at = (i - 1) * 13 + c;
            put16(e + kPlaces[c], at < wide.size() ? wide[at] : at == wide.size() ? 0 : 0xffff);
        }
    }

    const uint32_t clusters = clusters_for(size, kClusterSize);
    first_cluster = clusters ? next_cluster_ : 0;
    for (uint32_t i = 0; i < clusters; i++, next_cluster_++)
        put16(fat_ + next_cluster_ * 2, i + 1 < clusters ? next_cluster_ + 1 : kEndOfChain);

    uint8_t *e = root_ + next_entry_++ * 32;
    std::memcpy(e, sn.data(), 11);
    e[11] = kAttrArchive | (read_only ? kAttrReadOnly : 0);
    put16(e + 16, kDate);
    put16(e + 18, kDate);
    put16(e + 24, kDate);
    put16(e + 26, first_cluster);
    put32(e + 28, size);
    return true;
}

const VirtualVolume::Extent *VirtualVolume::extent_of(uint32_t cluster) const {
    for (const auto &x : extents_)
        if (cluster >= x.first_cluster && cluster - x.first_cluster < x.clusters) return &x;
    return nullptr;
}

uint16_t VirtualVolume::fat_entry(uint32_t cluster) const { return get16(fat_ + cluster * 2); }

bool VirtualVolume::ready(uint32_t sector, size_t sectors) const {
    for (const Extent &x : extents_) {
        const uint32_t start = data_start_ + (x.first_cluster - 2) * kSectorsPerCluster;
        if (sector < start + x.clusters * kSectorsPerCluster && sector + sectors > start && !x.store->ready()) return false;
    }
    return true;
}

bool VirtualVolume::read(uint32_t sector, uint8_t *data, size_t sectors) {
    if (sector > total_sectors_ || sectors > total_sectors_ - sector) return false;
    while (sectors) {
        if (sector < data_start_) {
            std::memcpy(data, meta_.data() + sector * kSectorSize, kSectorSize);
        } else {
            const uint32_t at = sector - data_start_;
            const uint32_t cluster = at / kSectorsPerCluster + 2;
            if (const Extent *x = extent_of(cluster)) {
                // Read as much as possible at once: SD cards need it
                const uint32_t begin = at - (x->first_cluster - 2) * kSectorsPerCluster;
                const uint32_t offset = begin * kSectorSize, size = x->store->size();
                const size_t run = std::min<size_t>(sectors, x->clusters * kSectorsPerCluster - begin);
                const size_t want = run * kSectorSize;
                const size_t have = offset < size ? std::min<size_t>(want, size - offset) : 0;
                if (have && !x->store->read(offset, data, have)) return false;
                std::memset(data + have, 0, want - have);
                sector += run; sectors -= run; data += want;
                continue;
            }
            const auto it = ram_clusters_.find(cluster);
            if (it == ram_clusters_.end()) std::memset(data, 0, kSectorSize);
            else std::memcpy(data, it->second.data() + at % kSectorsPerCluster * kSectorSize, kSectorSize);
        }
        sector++; sectors--; data += kSectorSize;
    }
    return true;
}

bool VirtualVolume::write(uint32_t sector, const uint8_t *data, size_t sectors) {
    if (sector > total_sectors_ || sectors > total_sectors_ - sector) return false;
    while (sectors) {
        if (sector < kReservedSectors) {
            return false;                  // nobody needs to change the boot sector
        } else if (sector < data_start_) {
            std::memcpy(meta_.data() + sector * kSectorSize, data, kSectorSize);
        } else {
            const uint32_t at = sector - data_start_;
            const uint32_t cluster = at / kSectorsPerCluster + 2;
            if (const Extent *x = extent_of(cluster)) {
                if (x->read_only) return false;
                const uint32_t begin = at - (x->first_cluster - 2) * kSectorsPerCluster;
                const uint32_t offset = begin * kSectorSize, size = x->store->size();
                const size_t run = std::min<size_t>(sectors, x->clusters * kSectorsPerCluster - begin);
                const size_t want = run * kSectorSize;
                const size_t have = offset < size ? std::min<size_t>(want, size - offset) : 0;
                image_writes_++;
                if (have && !x->store->write(offset, data, have)) return false;
                sector += run; sectors -= run; data += want;
                continue;
            }
            auto it = ram_clusters_.find(cluster);
            if (it == ram_clusters_.end()) {
                if (ram_clusters_.size() >= kMaxRamClusters) return false;
                it = ram_clusters_.emplace(cluster, std::vector<uint8_t>(kClusterSize)).first;
            }
            std::memcpy(it->second.data() + at % kSectorsPerCluster * kSectorSize, data, kSectorSize);
        }
        sector++; sectors--; data += kSectorSize;
    }
    return true;
}

const uint8_t *VirtualVolume::small_file_entry(std::string_view name) const {
    ShortName sn;
    if (!exact_short_name(name, sn)) return nullptr;
    for (uint32_t i = 0; i < kRootEntries; i++) {
        const uint8_t *e = root_ + i * 32;
        if (e[0] == 0) break;
        if (!(e[11] & kAttrVolumeLabel) && !std::memcmp(e, sn.data(), 11)) return e;
    }
    return nullptr;
}

std::optional<std::string> VirtualVolume::small_file(std::string_view name) const {
    const uint8_t *e = small_file_entry(name);
    if (!e) return std::nullopt;
    uint32_t left = get32(e + 28), cluster = get16(e + 26);
    std::string out;
    if (left > kMaxRamClusters * kClusterSize) return std::nullopt;
    while (left) {
        if (cluster < 2 || cluster >= clusters_ + 2 || extent_of(cluster)) return std::nullopt;
        const uint32_t n = std::min(left, kClusterSize);
        const auto it = ram_clusters_.find(cluster);
        if (it == ram_clusters_.end()) out.append(n, '\0');
        else out.append((const char *)it->second.data(), n);
        left -= n;
        cluster = fat_entry(cluster);
    }
    return out;
}

bool VirtualVolume::overwrite_small_file(std::string_view name, std::string_view start) {
    const uint8_t *e = small_file_entry(name);
    if (!e || start.size() > std::min(get32(e + 28), kClusterSize)) return false;
    const auto it = ram_clusters_.find(get16(e + 26));
    if (it == ram_clusters_.end()) return false;
    std::memcpy(it->second.data(), start.data(), start.size());
    return true;
}

}  // namespace igotek
