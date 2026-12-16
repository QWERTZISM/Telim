// Telim — MTProto message framing. See framing.h.

#include "mtproto/framing.h"

namespace telim::mtproto {

namespace {

void deriveKeyIv(const Bytes &authKey, const uint8_t msgKey[16], bool fromClient,
                 uint8_t aesKey[32], uint8_t aesIv[32]) {
    const size_t x = fromClient ? 0 : 8;
    Bytes a(msgKey, msgKey + 16);
    a.insert(a.end(), authKey.begin() + static_cast<std::ptrdiff_t>(x),
             authKey.begin() + static_cast<std::ptrdiff_t>(x + 36));
    Bytes b(authKey.begin() + static_cast<std::ptrdiff_t>(40 + x),
            authKey.begin() + static_cast<std::ptrdiff_t>(40 + x + 36));
    b.insert(b.end(), msgKey, msgKey + 16);
    const Sha256Digest shaA = sha256(a);
    const Sha256Digest shaB = sha256(b);
    std::memcpy(aesKey, shaA.data(), 8);
    std::memcpy(aesKey + 8, shaB.data() + 8, 16);
    std::memcpy(aesKey + 24, shaA.data() + 24, 8);
    std::memcpy(aesIv, shaB.data(), 8);
    std::memcpy(aesIv + 8, shaA.data() + 8, 16);
    std::memcpy(aesIv + 24, shaB.data() + 24, 8);
}

std::array<uint8_t, 16> computeMsgKey(const Bytes &authKey, bool fromClient,
                                      const Bytes &plaintext) {
    const size_t x = fromClient ? 0 : 8;
    Bytes msg(authKey.begin() + static_cast<std::ptrdiff_t>(88 + x),
              authKey.begin() + static_cast<std::ptrdiff_t>(88 + x + 32));
    msg.insert(msg.end(), plaintext.begin(), plaintext.end());
    const Sha256Digest digest = sha256(msg);
    std::array<uint8_t, 16> out{};
    std::memcpy(out.data(), digest.data() + 8, 16);
    return out;
}

}  // namespace

int32_t MtprotoSession::nextSeqNo(bool contentRelated) {
    if (!contentRelated) return seqCounter * 2;
    return seqCounter++ * 2 + 1;
}

int64_t makeMsgId(int64_t unixSeconds, uint32_t fraction) {
    const uint64_t v = (static_cast<uint64_t>(unixSeconds) << 32) |
                       (fraction & ~3u);
    return static_cast<int64_t>(v);
}

int64_t authKeyIdOf(const Bytes &authKey) {
    const Sha1Digest digest = sha1(authKey);
    uint64_t v = 0;
    for (int i = 0; i < 8; ++i)
        v |= static_cast<uint64_t>(digest[12 + i]) << (i * 8);
    return static_cast<int64_t>(v);
}

bool encodeEncrypted(const Bytes &authKey, bool fromClient,
                     const EncryptedMessage &msg, const RandomFill &random,
                     Bytes &out, std::string &error) {
    if (authKey.size() != 256) {
        error = "auth key must be 256 bytes";
        return false;
    }
    TlWriter plain;
    plain.i64(msg.salt);
    plain.i64(msg.sessionId);
    plain.i64(msg.msgId);
    plain.i32(msg.seqNo);
    plain.i32(static_cast<int32_t>(msg.body.size()));
    plain.raw(msg.body);
    Bytes plaintext = plain.take();
    // Padding: at least 12 bytes, total multiple of 16.
    size_t pad = (16 - (plaintext.size() % 16)) % 16;
    if (pad < 12) pad += 16;
    const size_t oldSize = plaintext.size();
    plaintext.resize(oldSize + pad);
    random(plaintext.data() + oldSize, pad);
    const auto msgKey = computeMsgKey(authKey, fromClient, plaintext);
    uint8_t aesKey[32], aesIv[32];
    deriveKeyIv(authKey, msgKey.data(), fromClient, aesKey, aesIv);
    Bytes cipher;
    if (!aesIgeEncrypt(aesKey, aesIv, plaintext, cipher)) {
        error = "AES-IGE encrypt failed";
        return false;
    }
    TlWriter wire;
    wire.i64(authKeyIdOf(authKey));
    wire.raw(msgKey.data(), msgKey.size());
    wire.raw(cipher);
    out = wire.take();
    return true;
}

bool decodeEncrypted(const Bytes &authKey, bool fromClient, const Bytes &wire,
                     EncryptedMessage &out, std::string &error) {
    if (authKey.size() != 256) {
        error = "auth key must be 256 bytes";
        return false;
    }
    if (wire.size() < 8 + 16 + 16 || (wire.size() - 24) % 16 != 0) {
        error = "encrypted message has invalid length";
        return false;
    }
    TlReader head(wire);
    const int64_t keyId = head.i64();
    if (keyId != authKeyIdOf(authKey)) {
        error = "auth_key_id mismatch";
        return false;
    }
    const uint8_t *msgKey = wire.data() + 8;
    uint8_t aesKey[32], aesIv[32];
    deriveKeyIv(authKey, msgKey, fromClient, aesKey, aesIv);
    Bytes cipher(wire.begin() + 24, wire.end());
    Bytes plaintext;
    if (!aesIgeDecrypt(aesKey, aesIv, cipher, plaintext)) {
        error = "AES-IGE decrypt failed";
        return false;
    }
    const auto expect = computeMsgKey(authKey, fromClient, plaintext);
    if (std::memcmp(expect.data(), msgKey, 16) != 0) {
        error = "msg_key mismatch (tampered or wrong key/direction)";
        return false;
    }
    TlReader r(plaintext);
    out.salt = r.i64();
    out.sessionId = r.i64();
    out.msgId = r.i64();
    out.seqNo = r.i32();
    const int32_t length = r.i32();
    if (!r.ok() || length < 0 ||
        static_cast<size_t>(length) > r.remaining()) {
        error = "encrypted message body length invalid";
        return false;
    }
    // Padding must be 12..1024 bytes per the documentation.
    const size_t padding = r.remaining() - static_cast<size_t>(length);
    if (padding < 12 || padding > 1024) {
        error = "encrypted message padding out of range";
        return false;
    }
    out.body.assign(plaintext.begin() + static_cast<std::ptrdiff_t>(r.pos()),
                    plaintext.begin() +
                        static_cast<std::ptrdiff_t>(r.pos() + length));
    return true;
}

Bytes encodeUnencrypted(int64_t msgId, const Bytes &body) {
    TlWriter w;
    w.i64(0);  // auth_key_id = 0
    w.i64(msgId);
    w.i32(static_cast<int32_t>(body.size()));
    w.raw(body);
    return w.take();
}

bool decodeUnencrypted(const Bytes &wire, int64_t &msgIdOut, Bytes &bodyOut,
                       std::string &error) {
    TlReader r(wire);
    const int64_t keyId = r.i64();
    msgIdOut = r.i64();
    const int32_t length = r.i32();
    if (!r.ok() || keyId != 0 || length < 0 ||
        static_cast<size_t>(length) != r.remaining()) {
        error = "unencrypted envelope malformed";
        return false;
    }
    bodyOut.assign(wire.begin() + 20, wire.end());
    return true;
}

}  // namespace telim::mtproto
