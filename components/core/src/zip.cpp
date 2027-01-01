#include "igotek/zip.h"

#include <algorithm>
#include <cstring>

#include "miniz.h"

namespace igotek {
namespace {

constexpr uint32_t kMaxDisk = 64u << 20;        // no floppy is that large
constexpr uint32_t kMaxDirectory = 256 << 10;
constexpr size_t kInput = 4096;

uint32_t get16(const uint8_t *p) { return p[0] | p[1] << 8; }
uint32_t get32(const uint8_t *p) { return get16(p) | get16(p + 2) << 16; }

bool has_extension(std::string_view name, std::string_view extension) {
    if (name.size() < extension.size() + 2 || name[name.size() - extension.size() - 1] != '.') return false;
    return std::equal(extension.begin(), extension.end(), name.end() - extension.size(), [](char a, char b) {
        return a == (b >= 'A' && b <= 'Z' ? b + 32 : b);
    });
}

}  // namespace

bool is_disk_name(std::string_view name) {
    for (const auto x : {"adf", "hfe", "dsk", "img", "ima", "st"})
        if (has_extension(name, x)) return true;
    return false;
}

bool is_zip_name(std::string_view name) { return has_extension(name, "zip"); }

uint32_t add_crc(uint32_t crc, const uint8_t *data, size_t size) { return mz_crc32(crc, data, size); }

std::optional<ZippedDisk> find_zipped_disk(ImageStore &zip) {
    // The directory is at the end, and behind it there may be a comment
    const uint32_t size = zip.size();
    if (size < 22) return std::nullopt;
    uint32_t count = 0, length = 0, start = 0;
    for (const uint32_t look : {1024u, 65536u + 22}) {
        std::vector<uint8_t> end(std::min(size, look));
        if (!zip.read(size - end.size(), end.data(), end.size())) return std::nullopt;
        for (size_t i = end.size() - 22 + 1; i-- > 0;) {
            if (std::memcmp(&end[i], "PK\5\6", 4)) continue;
            count = get16(&end[i + 10]), length = get32(&end[i + 12]), start = get32(&end[i + 16]);
            break;
        }
        if (length || end.size() == size) break;
    }
    if (!length || length > kMaxDirectory || start > size || length > size - start) return std::nullopt;
    std::vector<uint8_t> directory(length);
    if (!zip.read(start, directory.data(), length)) return std::nullopt;
    for (size_t at = 0; count-- && at + 46 <= length;) {
        const uint8_t *p = &directory[at];
        if (std::memcmp(p, "PK\1\2", 4)) return std::nullopt;
        const size_t name = get16(p + 28), all = 46 + name + get16(p + 30) + get16(p + 32);
        if (all > length - at) return std::nullopt;
        at += all;
        ZippedDisk d;
        d.name.assign((const char *)p + 46, name);
        d.name.erase(0, d.name.find_last_of("/\\") + 1);
        d.crc = get32(p + 16), d.packed = get32(p + 20), d.size = get32(p + 24), d.header = get32(p + 42);
        const uint32_t method = get16(p + 10);
        d.stored = method == 0;
        const bool encrypted = p[8] & 1;
        if (encrypted || (method != 0 && method != 8) || !is_disk_name(d.name) || d.name[0] == '.') continue;
        if (!d.size || d.size > kMaxDisk || d.packed > size || (d.stored && d.size != d.packed)) continue;
        return d;
    }
    return std::nullopt;
}

struct Unzipper::State {
    tinfl_decompressor inflate;
    uint8_t window[TINFL_LZ_DICT_SIZE], input[kInput];
    size_t used = 0, have = 0;   // used and have: of the input
    bool done = false;
};

Unzipper::Unzipper(std::shared_ptr<ImageStore> zip, const ZippedDisk &disk) : zip_(std::move(zip)), disk_(disk) {
    uint8_t header[30];
    const uint32_t size = zip_->size();
    if (disk.header > size || size - disk.header < sizeof(header)) return;
    if (!zip_->read(disk.header, header, sizeof(header)) || std::memcmp(header, "PK\3\4", 4)) return;
    const uint64_t at = (uint64_t)disk.header + sizeof(header) + get16(header + 26) + get16(header + 28);
    if (at + disk.packed > size) return;
    at_ = at, left_ = disk.packed;
    state_ = std::make_unique<State>();
    tinfl_init(&state_->inflate);
}

Unzipper::~Unzipper() = default;

bool Unzipper::refill() {
    State &s = *state_;
    // In whole sectors, as the card likes it
    const uint32_t n = std::min<uint32_t>(left_, kInput - at_ % 512);
    if (!n || !zip_->read(at_, s.input, n)) return false;
    at_ += n, left_ -= n;
    s.used = 0, s.have = n;
    return true;
}

Unzipper::Piece Unzipper::next() {
    if (!state_ || state_->done) return {};
    State &s = *state_;
    Piece piece;
    if (disk_.stored) {
        if (refill()) piece = {s.input, s.have};
    } else {
        // Whole windows, unless it is the end
        size_t made = 0;
        while (made < sizeof(s.window) && !s.done) {
            if (s.used == s.have && left_ && !refill()) return s.done = true, Piece{};
            size_t in = s.have - s.used, out = sizeof(s.window) - made;
            const auto status = tinfl_decompress(&s.inflate, s.input + s.used, &in, s.window, s.window + made, &out,
                                                 left_ ? TINFL_FLAG_HAS_MORE_INPUT : 0);
            s.used += in, made += out;
            if (status < TINFL_STATUS_DONE) return s.done = true, Piece{};
            if (status == TINFL_STATUS_DONE) s.done = true;
        }
        piece = {s.window, made};
    }
    if (piece.size > disk_.size - made_) piece.size = 0;
    if (!piece.size) s.done = true;
    made_ += piece.size;
    crc_ = add_crc(crc_, piece.data, piece.size);
    return piece;
}

bool UnpackedImage::ready() {
    if (!waiting()) return true;
    wanted_ = true;
    return false;
}

bool UnpackedImage::read(uint32_t offset, uint8_t *data, size_t length) {
    std::lock_guard lock(mutex_);
    return file_ && file_->read(offset, data, length);
}

bool UnpackedImage::write(uint32_t offset, const uint8_t *data, size_t length) {
    std::lock_guard lock(mutex_);
    if (!file_) return false;
    written_ = true;
    return file_->write(offset, data, length);
}

void UnpackedImage::set_file(std::shared_ptr<ImageStore> file) {
    std::lock_guard lock(mutex_);
    file_ = std::move(file);
    waiting_ = false;
}

bool UnpackedImage::has_file() const {
    std::lock_guard lock(mutex_);
    return file_ != nullptr;
}

bool UnpackedImage::waiting() const {
    std::lock_guard lock(mutex_);
    return waiting_;
}

}  // namespace igotek
