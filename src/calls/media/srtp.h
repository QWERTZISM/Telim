// Telim — call media foundation: SRTP (RFC 3711).
//
// AES-CM encryption + HMAC-SHA1 authentication, session keys
// derived from a master key/salt with the RFC 3711 §4.3 KDF
// (labels 0x00..0x05). Key derivation is verified against the
// RFC 3711 Appendix B.3 test vectors in tests/test_callmedia.cpp.
//
// This is generic SRTP. Telegram's tgcalls E2E layer is a
// different protocol; nothing here claims tgcalls compatibility,
// and no key exchange is performed (master keys are supplied by
// the caller — in live calls that is the missing TODO(P3) piece).
//
// UNVERIFIED against any live peer: no interop test has run.
// Replay protection uses a 64-packet sliding window per context.

#pragma once

#include <cstdint>
#include <string>

#include "calls/media/rtp.h"  // Bytes

namespace telim::calls::media {

struct SrtpSessionKeys {
    Bytes encryptionKey;   // 16 bytes (AES-128)
    Bytes authKey;         // 20 bytes (HMAC-SHA1)
    Bytes salt;            // 14 bytes
    Bytes rtcpEncryptionKey;
    Bytes rtcpAuthKey;
    Bytes rtcpSalt;
};

// RFC 3711 §4.3.1 KDF for one label. masterKey 16 bytes,
// masterSalt 14 bytes. Returns empty on bad input.
Bytes srtpDeriveKey(const Bytes &masterKey, const Bytes &masterSalt,
                    uint8_t label, size_t length);

// All six session keys (labels 0x00..0x05), or empty fields on
// bad input.
SrtpSessionKeys srtpDeriveSessionKeys(const Bytes &masterKey,
                                      const Bytes &masterSalt);

class SrtpContext {
public:
    // authTagBytes: 10 = HMAC-SHA1-80 (default profile), 4 also
    // seen in the wild. MKI is not supported (length 0).
    bool init(const Bytes &masterKey, const Bytes &masterSalt,
              size_t authTagBytes = 10);
    bool ready() const { return ready_; }
    const SrtpSessionKeys &keys() const { return keys_; }
    std::string lastError() const { return lastError_; }

    // Protect one clear RTP packet. `roc` is the sender rollover
    // counter for this SSRC. Output = header || encrypted payload
    // || auth tag.
    bool protectRtp(const Bytes &clearPacket, uint32_t roc, Bytes &out);
    // Verify + decrypt. Rejects bad tags and replays (64-packet
    // window over the 48-bit index ROC||SEQ).
    bool unprotectRtp(const Bytes &protectedPacket, uint32_t roc,
                      Bytes &out);

    // SRTCP (RFC 3711 §3.4): 8-byte header in clear, payload
    // encrypted when E=1, then E||index (4 bytes), then auth tag
    // over everything before it. Sender index auto-increments.
    bool protectRtcp(const Bytes &clearPacket, bool encrypt, Bytes &out);
    bool unprotectRtcp(const Bytes &protectedPacket, Bytes &out);
    uint32_t rtcpIndex() const { return rtcpSendIndex_; }

private:
    bool ready_ = false;
    SrtpSessionKeys keys_;
    size_t authTagBytes_ = 10;
    std::string lastError_;
    uint32_t rtcpSendIndex_ = 0;
    // Receive replay window (RTP).
    bool recvStarted_ = false;
    int64_t recvHighestIndex_ = -1;
    uint64_t recvWindow_ = 0;
    // Receive replay window (SRTCP index).
    bool rtcpRecvStarted_ = false;
    int64_t rtcpRecvHighest_ = -1;
    uint64_t rtcpRecvWindow_ = 0;
};

}  // namespace telim::calls::media
