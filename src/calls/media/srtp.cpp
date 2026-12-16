// Telim — SRTP (RFC 3711) via OpenSSL EVP/HMAC. Fresh code.

#include "calls/media/srtp.h"

#include <cstring>

#include <openssl/evp.h>
#include <openssl/core_names.h>
#include <openssl/params.h>

namespace telim::calls::media {

namespace {

// AES-128 counter mode with the SRTP counter rule: only the low
// 16 bits of the IV increment (RFC 3711 §4.1.1). Implemented over
// ECB block ops so the counter semantics are exact (OpenSSL CTR
// increments the full 128 bits, which differs at wrap).
bool aesCmCrypt(const Bytes &key, const uint8_t iv[16], const uint8_t *in,
                size_t len, uint8_t *out) {
    if (key.size() != 16) return false;
    EVP_CIPHER_CTX *ctx = EVP_CIPHER_CTX_new();
    if (!ctx) return false;
    bool ok = EVP_EncryptInit_ex(ctx, EVP_aes_128_ecb(), nullptr,
                                 key.data(), nullptr) == 1;
    EVP_CIPHER_CTX_set_padding(ctx, 0);
    uint8_t counter[16];
    std::memcpy(counter, iv, 16);
    size_t done = 0;
    while (ok && done < len) {
        uint8_t block[16];
        int blockLen = 0;
        ok = EVP_EncryptUpdate(ctx, block, &blockLen, counter, 16) == 1 &&
             blockLen == 16;
        if (!ok) break;
        size_t take = len - done < 16 ? len - done : 16;
        for (size_t i = 0; i < take; ++i) out[done + i] = in[done + i] ^ block[i];
        done += take;
        uint16_t low = static_cast<uint16_t>((counter[14] << 8) | counter[15]);
        ++low;
        counter[14] = static_cast<uint8_t>(low >> 8);
        counter[15] = static_cast<uint8_t>(low);
    }
    EVP_CIPHER_CTX_free(ctx);
    return ok;
}

Bytes hmacSha1(const Bytes &key, const uint8_t *data, size_t len,
               const uint8_t *extra, size_t extraLen) {
    // EVP_MAC HMAC (the HMAC_CTX API is deprecated in OpenSSL 3).
    EVP_MAC *macAlg = EVP_MAC_fetch(nullptr, "HMAC", nullptr);
    if (!macAlg) return {};
    EVP_MAC_CTX *ctx = EVP_MAC_CTX_new(macAlg);
    EVP_MAC_free(macAlg);
    if (!ctx) return {};
    char digest[] = "SHA1";
    OSSL_PARAM params[2];
    params[0] = OSSL_PARAM_construct_utf8_string(OSSL_MAC_PARAM_DIGEST,
                                                 digest, 0);
    params[1] = OSSL_PARAM_construct_end();
    Bytes mac(EVP_MAX_MD_SIZE);
    size_t macLen = 0;
    bool ok = EVP_MAC_init(ctx, key.data(), key.size(), params) == 1 &&
              EVP_MAC_update(ctx, data, len) == 1 &&
              (extraLen == 0 || EVP_MAC_update(ctx, extra, extraLen) == 1) &&
              EVP_MAC_final(ctx, mac.data(), &macLen, mac.size()) == 1;
    EVP_MAC_CTX_free(ctx);
    if (!ok) return {};
    mac.resize(macLen);
    return mac;
}

bool tagMatches(const Bytes &expected, const uint8_t *actual, size_t len) {
    if (expected.size() < len) return false;
    uint8_t diff = 0;
    for (size_t i = 0; i < len; ++i) diff |= expected[i] ^ actual[i];
    return diff == 0;
}

// Sliding replay window check+record. Returns false on replay/old.
bool replayCheck(bool &started, int64_t &highest, uint64_t &window,
                 int64_t index) {
    if (!started) {
        started = true;
        highest = index;
        window = 1;
        return true;
    }
    if (index > highest) {
        int64_t shift = index - highest;
        window = shift >= 64 ? 1 : ((window << shift) | 1);
        highest = index;
        return true;
    }
    int64_t back = highest - index;
    if (back >= 64) return false;
    uint64_t bit = 1ull << back;
    if (window & bit) return false;
    window |= bit;
    return true;
}

uint32_t get32(const uint8_t *p) {
    return (static_cast<uint32_t>(p[0]) << 24) |
           (static_cast<uint32_t>(p[1]) << 16) |
           (static_cast<uint32_t>(p[2]) << 8) | p[3];
}

}  // namespace

Bytes srtpDeriveKey(const Bytes &masterKey, const Bytes &masterSalt,
                    uint8_t label, size_t length) {
    if (masterKey.size() != 16 || masterSalt.size() != 14 || length == 0)
        return {};
    // RFC 3711 §4.3.1/§4.3.3: x = master_salt with the label XORed
    // at byte 7 (key_id right-aligned, r=0: no re-keying), IV =
    // x || 0x0000, PRF = AES-CM keystream under the master key.
    uint8_t iv[16] = {0};
    std::memcpy(iv, masterSalt.data(), 14);
    iv[7] ^= label;
    Bytes zeros(length, 0), out(length, 0);
    if (!aesCmCrypt(masterKey, iv, zeros.data(), length, out.data()))
        return {};
    return out;
}

SrtpSessionKeys srtpDeriveSessionKeys(const Bytes &masterKey,
                                      const Bytes &masterSalt) {
    SrtpSessionKeys keys;
    keys.encryptionKey = srtpDeriveKey(masterKey, masterSalt, 0x00, 16);
    keys.authKey = srtpDeriveKey(masterKey, masterSalt, 0x01, 20);
    keys.salt = srtpDeriveKey(masterKey, masterSalt, 0x02, 14);
    keys.rtcpEncryptionKey = srtpDeriveKey(masterKey, masterSalt, 0x03, 16);
    keys.rtcpAuthKey = srtpDeriveKey(masterKey, masterSalt, 0x04, 20);
    keys.rtcpSalt = srtpDeriveKey(masterKey, masterSalt, 0x05, 14);
    return keys;
}

bool SrtpContext::init(const Bytes &masterKey, const Bytes &masterSalt,
                       size_t authTagBytes) {
    if (masterKey.size() != 16 || masterSalt.size() != 14) {
        lastError_ = "SRTP master key must be 16 bytes, salt 14 bytes";
        return false;
    }
    if (authTagBytes == 0 || authTagBytes > 20) {
        lastError_ = "SRTP auth tag length out of range";
        return false;
    }
    keys_ = srtpDeriveSessionKeys(masterKey, masterSalt);
    if (keys_.encryptionKey.empty() || keys_.authKey.empty() ||
        keys_.salt.empty()) {
        lastError_ = "SRTP key derivation failed";
        return false;
    }
    authTagBytes_ = authTagBytes;
    ready_ = true;
    rtcpSendIndex_ = 0;
    recvStarted_ = false;
    rtcpRecvStarted_ = false;
    lastError_.clear();
    return true;
}

namespace {
// IV = (salt * 2^16) XOR (SSRC * 2^64) XOR (index * 2^16),
// RFC 3711 §4.1.1. index is the 48-bit ROC||SEQ.
void rtpIv(const Bytes &salt, uint32_t ssrc, uint32_t roc, uint16_t seq,
           uint8_t iv[16]) {
    std::memset(iv, 0, 16);
    std::memcpy(iv, salt.data(), 14);
    iv[4] ^= static_cast<uint8_t>(ssrc >> 24);
    iv[5] ^= static_cast<uint8_t>(ssrc >> 16);
    iv[6] ^= static_cast<uint8_t>(ssrc >> 8);
    iv[7] ^= static_cast<uint8_t>(ssrc);
    iv[8] ^= static_cast<uint8_t>(roc >> 24);
    iv[9] ^= static_cast<uint8_t>(roc >> 16);
    iv[10] ^= static_cast<uint8_t>(roc >> 8);
    iv[11] ^= static_cast<uint8_t>(roc);
    iv[12] ^= static_cast<uint8_t>(seq >> 8);
    iv[13] ^= static_cast<uint8_t>(seq);
}
}  // namespace

bool SrtpContext::protectRtp(const Bytes &clearPacket, uint32_t roc,
                             Bytes &out) {
    if (!ready_) {
        lastError_ = "SRTP context not initialised";
        return false;
    }
    RtpPacket parsed;
    std::string error;
    size_t header = 0;
    if (!parseRtp(clearPacket, parsed, error, &header)) {
        lastError_ = "SRTP protect: " + error;
        return false;
    }
    out = clearPacket;
    uint8_t iv[16];
    rtpIv(keys_.salt, parsed.ssrc, roc, parsed.sequence, iv);
    size_t payloadLen = out.size() - header;
    if (payloadLen &&
        !aesCmCrypt(keys_.encryptionKey, iv, &out[header], payloadLen,
                    &out[header])) {
        lastError_ = "SRTP AES-CM failed";
        return false;
    }
    // Auth tag over header||ciphertext||ROC (RFC 3711 §4.2).
    uint8_t rocBytes[4] = {static_cast<uint8_t>(roc >> 24),
                           static_cast<uint8_t>(roc >> 16),
                           static_cast<uint8_t>(roc >> 8),
                           static_cast<uint8_t>(roc)};
    Bytes mac = hmacSha1(keys_.authKey, out.data(), out.size(), rocBytes, 4);
    if (mac.size() < authTagBytes_) {
        lastError_ = "SRTP HMAC failed";
        return false;
    }
    out.insert(out.end(), mac.begin(), mac.begin() + authTagBytes_);
    return true;
}

bool SrtpContext::unprotectRtp(const Bytes &protectedPacket, uint32_t roc,
                               Bytes &out) {
    if (!ready_) {
        lastError_ = "SRTP context not initialised";
        return false;
    }
    if (protectedPacket.size() < 12 + authTagBytes_) {
        lastError_ = "SRTP packet too short";
        return false;
    }
    size_t bodyLen = protectedPacket.size() - authTagBytes_;
    uint8_t rocBytes[4] = {static_cast<uint8_t>(roc >> 24),
                           static_cast<uint8_t>(roc >> 16),
                           static_cast<uint8_t>(roc >> 8),
                           static_cast<uint8_t>(roc)};
    Bytes mac = hmacSha1(keys_.authKey, protectedPacket.data(), bodyLen,
                         rocBytes, 4);
    if (!tagMatches(mac, &protectedPacket[bodyLen], authTagBytes_)) {
        lastError_ = "SRTP authentication failed";
        return false;
    }
    Bytes body(protectedPacket.begin(), protectedPacket.begin() + bodyLen);
    RtpPacket parsed;
    std::string error;
    size_t header = 0;
    if (!parseRtp(body, parsed, error, &header)) {
        lastError_ = "SRTP unprotect: " + error;
        return false;
    }
    int64_t index = (static_cast<int64_t>(roc) << 16) | parsed.sequence;
    if (!replayCheck(recvStarted_, recvHighestIndex_, recvWindow_, index)) {
        lastError_ = "SRTP replay rejected";
        return false;
    }
    uint8_t iv[16];
    rtpIv(keys_.salt, parsed.ssrc, roc, parsed.sequence, iv);
    size_t payloadLen = body.size() - header;
    if (payloadLen &&
        !aesCmCrypt(keys_.encryptionKey, iv, &body[header], payloadLen,
                    &body[header])) {
        lastError_ = "SRTP AES-CM failed";
        return false;
    }
    out = std::move(body);
    return true;
}

bool SrtpContext::protectRtcp(const Bytes &clearPacket, bool encrypt,
                              Bytes &out) {
    if (!ready_) {
        lastError_ = "SRTP context not initialised";
        return false;
    }
    if (clearPacket.size() < 8) {
        lastError_ = "SRTCP packet shorter than 8-byte header";
        return false;
    }
    out = clearPacket;
    uint32_t index = rtcpSendIndex_ & 0x7fffffffu;
    if (encrypt && out.size() > 8) {
        // SRTCP IV: salt with SSRC at bytes 4..7 and the 31-bit
        // index right-aligned into bytes 10..13 (RFC 3711 §4.1.1
        // applied to SRTCP: index occupies the SEQ position).
        uint8_t iv[16] = {0};
        std::memcpy(iv, keys_.rtcpSalt.data(), 14);
        uint32_t ssrc = get32(&out[4]);
        iv[4] ^= static_cast<uint8_t>(ssrc >> 24);
        iv[5] ^= static_cast<uint8_t>(ssrc >> 16);
        iv[6] ^= static_cast<uint8_t>(ssrc >> 8);
        iv[7] ^= static_cast<uint8_t>(ssrc);
        iv[10] ^= static_cast<uint8_t>(index >> 24);
        iv[11] ^= static_cast<uint8_t>(index >> 16);
        iv[12] ^= static_cast<uint8_t>(index >> 8);
        iv[13] ^= static_cast<uint8_t>(index);
        if (!aesCmCrypt(keys_.rtcpEncryptionKey, iv, &out[8],
                        out.size() - 8, &out[8])) {
            lastError_ = "SRTCP AES-CM failed";
            return false;
        }
    }
    uint32_t eIndex = index | (encrypt ? 0x80000000u : 0);
    out.push_back(static_cast<uint8_t>(eIndex >> 24));
    out.push_back(static_cast<uint8_t>(eIndex >> 16));
    out.push_back(static_cast<uint8_t>(eIndex >> 8));
    out.push_back(static_cast<uint8_t>(eIndex));
    Bytes mac = hmacSha1(keys_.rtcpAuthKey, out.data(), out.size(),
                         nullptr, 0);
    if (mac.size() < authTagBytes_) {
        lastError_ = "SRTCP HMAC failed";
        return false;
    }
    out.insert(out.end(), mac.begin(), mac.begin() + authTagBytes_);
    ++rtcpSendIndex_;
    return true;
}

bool SrtpContext::unprotectRtcp(const Bytes &protectedPacket, Bytes &out) {
    if (!ready_) {
        lastError_ = "SRTP context not initialised";
        return false;
    }
    if (protectedPacket.size() < 8 + 4 + authTagBytes_) {
        lastError_ = "SRTCP packet too short";
        return false;
    }
    size_t bodyLen = protectedPacket.size() - authTagBytes_;
    Bytes mac = hmacSha1(keys_.rtcpAuthKey, protectedPacket.data(), bodyLen,
                         nullptr, 0);
    if (!tagMatches(mac, &protectedPacket[bodyLen], authTagBytes_)) {
        lastError_ = "SRTCP authentication failed";
        return false;
    }
    uint32_t eIndex = get32(&protectedPacket[bodyLen - 4]);
    bool encrypted = (eIndex & 0x80000000u) != 0;
    uint32_t index = eIndex & 0x7fffffffu;
    if (!replayCheck(rtcpRecvStarted_, rtcpRecvHighest_, rtcpRecvWindow_,
                     index)) {
        lastError_ = "SRTCP replay rejected";
        return false;
    }
    out.assign(protectedPacket.begin(),
               protectedPacket.begin() + bodyLen - 4);
    if (encrypted && out.size() > 8) {
        uint8_t iv[16] = {0};
        std::memcpy(iv, keys_.rtcpSalt.data(), 14);
        uint32_t ssrc = get32(&out[4]);
        iv[4] ^= static_cast<uint8_t>(ssrc >> 24);
        iv[5] ^= static_cast<uint8_t>(ssrc >> 16);
        iv[6] ^= static_cast<uint8_t>(ssrc >> 8);
        iv[7] ^= static_cast<uint8_t>(ssrc);
        iv[10] ^= static_cast<uint8_t>(index >> 24);
        iv[11] ^= static_cast<uint8_t>(index >> 16);
        iv[12] ^= static_cast<uint8_t>(index >> 8);
        iv[13] ^= static_cast<uint8_t>(index);
        if (!aesCmCrypt(keys_.rtcpEncryptionKey, iv, &out[8],
                        out.size() - 8, &out[8])) {
            lastError_ = "SRTCP AES-CM failed";
            return false;
        }
    }
    return true;
}

}  // namespace telim::calls::media
