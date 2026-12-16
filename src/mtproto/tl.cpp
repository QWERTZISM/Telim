// Telim — MTProto TL serialisation core. See tl.h.

#include "mtproto/tl.h"

namespace telim::mtproto {

// ---------------------------------------------------------------- writer
void TlWriter::u32(uint32_t v) {
    buf_.push_back(static_cast<uint8_t>(v));
    buf_.push_back(static_cast<uint8_t>(v >> 8));
    buf_.push_back(static_cast<uint8_t>(v >> 16));
    buf_.push_back(static_cast<uint8_t>(v >> 24));
}

void TlWriter::u64(uint64_t v) {
    u32(static_cast<uint32_t>(v));
    u32(static_cast<uint32_t>(v >> 32));
}

void TlWriter::f64(double v) {
    uint64_t bits = 0;
    std::memcpy(&bits, &v, sizeof(bits));
    u64(bits);
}

void TlWriter::raw(const uint8_t *data, size_t len) {
    if (len) buf_.insert(buf_.end(), data, data + len);
}

void TlWriter::bytes(const uint8_t *data, size_t len) {
    size_t header = 0;
    if (len < 254) {
        buf_.push_back(static_cast<uint8_t>(len));
        header = 1;
    } else {
        buf_.push_back(0xfe);
        buf_.push_back(static_cast<uint8_t>(len));
        buf_.push_back(static_cast<uint8_t>(len >> 8));
        buf_.push_back(static_cast<uint8_t>(len >> 16));
        header = 4;
    }
    raw(data, len);
    const size_t total = header + len;
    const size_t pad = (4 - (total % 4)) % 4;
    for (size_t i = 0; i < pad; ++i) buf_.push_back(0);
}

void TlWriter::vectorHeader(int32_t count) {
    u32(kVectorId);
    i32(count);
}

// ---------------------------------------------------------------- reader
bool TlReader::need(size_t n) {
    if (!ok_) return false;
    if (len_ - pos_ < n) {
        ok_ = false;
        return false;
    }
    return true;
}

uint32_t TlReader::u32() {
    if (!need(4)) return 0;
    const uint32_t v = static_cast<uint32_t>(data_[pos_]) |
                       (static_cast<uint32_t>(data_[pos_ + 1]) << 8) |
                       (static_cast<uint32_t>(data_[pos_ + 2]) << 16) |
                       (static_cast<uint32_t>(data_[pos_ + 3]) << 24);
    pos_ += 4;
    return v;
}

uint64_t TlReader::u64() {
    const uint64_t lo = u32();
    const uint64_t hi = u32();
    return lo | (hi << 32);
}

double TlReader::f64() {
    const uint64_t bits = u64();
    double v = 0;
    std::memcpy(&v, &bits, sizeof(v));
    return v;
}

bool TlReader::raw(uint8_t *out, size_t len) {
    if (!need(len)) return false;
    if (len) std::memcpy(out, data_ + pos_, len);
    pos_ += len;
    return true;
}

Int128 TlReader::int128() {
    Int128 v{};
    raw(v.data(), v.size());
    return v;
}

Int256 TlReader::int256() {
    Int256 v{};
    raw(v.data(), v.size());
    return v;
}

Bytes TlReader::bytes() {
    if (!need(1)) return {};
    size_t header = 0;
    size_t len = 0;
    const uint8_t first = data_[pos_];
    if (first < 254) {
        len = first;
        header = 1;
    } else if (first == 0xfe) {
        if (!need(4)) return {};
        len = static_cast<size_t>(data_[pos_ + 1]) |
              (static_cast<size_t>(data_[pos_ + 2]) << 8) |
              (static_cast<size_t>(data_[pos_ + 3]) << 16);
        header = 4;
    } else {  // 0xff is not a valid TL string length marker
        ok_ = false;
        return {};
    }
    const size_t total = header + len;
    const size_t padded = total + ((4 - (total % 4)) % 4);
    if (!need(padded)) return {};
    Bytes out(data_ + pos_ + header, data_ + pos_ + header + len);
    pos_ += padded;
    return out;
}

std::string TlReader::string() {
    const Bytes b = bytes();
    return std::string(reinterpret_cast<const char *>(b.data()), b.size());
}

bool TlReader::boolean() {
    const uint32_t id = u32();
    if (!ok_) return false;
    if (id == kBoolTrueId) return true;
    if (id == kBoolFalseId) return false;
    ok_ = false;
    return false;
}

bool TlReader::expectConstructor(uint32_t id) {
    const uint32_t got = u32();
    if (!ok_ || got != id) {
        ok_ = false;
        return false;
    }
    return true;
}

int32_t TlReader::vectorHeader() {
    if (!expectConstructor(kVectorId)) return -1;
    return bareVectorHeader();
}

int32_t TlReader::bareVectorHeader() {
    const int32_t count = i32();
    if (!ok_ || count < 0) {
        ok_ = false;
        return -1;
    }
    return count;
}

}  // namespace telim::mtproto
