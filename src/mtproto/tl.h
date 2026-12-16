// Telim — MTProto TL serialisation core (staged foundation).
//
// Fresh implementation from the public MTProto/TL documentation
// (core.telegram.org/mtproto, /schema) and the constructor lines in
// mtproto.tl / api.tl as cited at each use site. No tdesktop code
// copied (GPLv3, behaviour reference only).
//
// TL wire rules implemented here:
//   * int/long/double: little-endian, 4/8/8 bytes.
//   * int128/int256: fixed 16/32 raw bytes (little-endian limbs).
//   * string/bytes: 1 length byte when len < 254, else 0xFE +
//     3-byte little-endian length; payload zero-padded to a
//     multiple of 4 bytes total.
//   * bool (boxed Bool): boolFalse#bc799737 / boolTrue#997275b5.
//   * vector (boxed Vector<T>): constructor 0x1cb5c415 + int count
//     + elements; bare vector is just the count + elements.
//   * constructor id: uint32 little-endian.
//
// This is a foundation tranche: nothing here opens a socket or talks
// to a live server. Anything that could not be verified against a
// live server is marked UNVERIFIED at the use site.

#pragma once

#include <array>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace telim::mtproto {

using Bytes = std::vector<uint8_t>;
using Int128 = std::array<uint8_t, 16>;
using Int256 = std::array<uint8_t, 32>;

constexpr uint32_t kBoolFalseId = 0xbc799737u;
constexpr uint32_t kBoolTrueId = 0x997275b5u;
constexpr uint32_t kVectorId = 0x1cb5c415u;

class TlWriter {
public:
    void u32(uint32_t v);
    void i32(int32_t v) { u32(static_cast<uint32_t>(v)); }
    void u64(uint64_t v);
    void i64(int64_t v) { u64(static_cast<uint64_t>(v)); }
    void f64(double v);
    void raw(const uint8_t *data, size_t len);
    void raw(const Bytes &b) { raw(b.data(), b.size()); }
    void int128(const Int128 &v) { raw(v.data(), v.size()); }
    void int256(const Int256 &v) { raw(v.data(), v.size()); }
    // TL string/bytes (same encoding).
    void bytes(const uint8_t *data, size_t len);
    void bytes(const Bytes &b) { bytes(b.data(), b.size()); }
    void string(const std::string &s) {
        bytes(reinterpret_cast<const uint8_t *>(s.data()), s.size());
    }
    void boolean(bool v) { u32(v ? kBoolTrueId : kBoolFalseId); }
    void constructorId(uint32_t id) { u32(id); }
    // Boxed vector header; elements follow via the typed writers.
    void vectorHeader(int32_t count);
    // Bare vector header (count only).
    void bareVectorHeader(int32_t count) { i32(count); }

    const Bytes &data() const { return buf_; }
    Bytes take() { return std::move(buf_); }
    size_t size() const { return buf_.size(); }

private:
    Bytes buf_;
};

// Bounds-checked reader. Every read past the end (or a malformed
// length) sets ok() false and returns zeroes; callers must check
// ok() before trusting values. Reads never throw and never read
// out of bounds.
class TlReader {
public:
    TlReader(const uint8_t *data, size_t len) : data_(data), len_(len) {}
    explicit TlReader(const Bytes &b) : data_(b.data()), len_(b.size()) {}

    bool ok() const { return ok_; }
    size_t remaining() const { return ok_ ? len_ - pos_ : 0; }
    size_t pos() const { return pos_; }
    bool atEnd() const { return ok_ && pos_ == len_; }

    uint32_t u32();
    int32_t i32() { return static_cast<int32_t>(u32()); }
    uint64_t u64();
    int64_t i64() { return static_cast<int64_t>(u64()); }
    double f64();
    bool raw(uint8_t *out, size_t len);
    Int128 int128();
    Int256 int256();
    Bytes bytes();
    std::string string();
    bool boolean();  // boxed Bool; other ids set ok() false
    uint32_t constructorId() { return u32(); }
    // Reads a constructor id and checks it; false (and ok() false)
    // on mismatch.
    bool expectConstructor(uint32_t id);
    // Boxed vector header: returns element count, -1 on error.
    int32_t vectorHeader();
    int32_t bareVectorHeader();

private:
    bool need(size_t n);
    const uint8_t *data_;
    size_t len_;
    size_t pos_ = 0;
    bool ok_ = true;
};

}  // namespace telim::mtproto
