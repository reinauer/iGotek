#include "igotek/amiga_disk.h"

#include <cstring>

namespace igotek {
namespace {

constexpr size_t kBlock = 512, kBlocks = kAmigaDiskSize / kBlock;
constexpr size_t kRoot = kBlocks / 2, kBitmap = kRoot + 1;

void put(uint8_t *block, size_t at, uint32_t v) {
    for (int i = 0; i < 4; i++) block[at + i] = v >> (24 - 8 * i);
}

// Stores the value that makes all long words add up to zero
void add_checksum(uint8_t *block, size_t at) {
    uint32_t sum = 0;
    put(block, at, 0);
    for (size_t i = 0; i < kBlock; i += 4)
        sum += (uint32_t)block[i] << 24 | block[i + 1] << 16 | block[i + 2] << 8 | block[i + 3];
    put(block, at, 0 - sum);
}

}  // namespace

void format_amiga_disk(uint8_t *disk, std::string_view name) {
    std::memset(disk, 0, kAmigaDiskSize);
    std::memcpy(disk, "DOS\0", 4);

    uint8_t *root = disk + kRoot * kBlock;
    put(root, 0, 2);                       // T_HEADER
    put(root, 12, 72);                     // size of hash table
    put(root, 312, 0xffffffff);            // bitmap is valid
    put(root, 316, kBitmap);
    size_t length = 0;
    for (char c : name)
        if (length < 30 && (uint8_t)c >= 0x20 && c != '/' && c != ':') root[433 + length++] = c;
    root[432] = length;
    put(root, 508, 1);                     // ST_ROOT
    add_checksum(root, 20);

    uint8_t *bitmap = disk + kBitmap * kBlock;  // one bit per block, set: free
    for (size_t b = 2; b < kBlocks; b++) {
        if (b == kRoot || b == kBitmap) continue;
        const size_t bit = b - 2;
        bitmap[4 + bit / 32 * 4 + (3 - bit % 32 / 8)] |= 1 << (bit % 8);
    }
    add_checksum(bitmap, 0);
}

}  // namespace igotek
