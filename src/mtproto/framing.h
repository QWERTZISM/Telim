// Telim — MTProto message framing (MTProto 2.0 encrypted envelope
// + unencrypted envelope used during auth-key creation).
//
// Fresh implementation from the public MTProto documentation
// (core.telegram.org/mtproto/description, "Encrypted message"):
//   encrypted: auth_key_id:int64 msg_key:int128
//              AES-256-IGE(salt:int64 session_id:int64 msg_id:int64
//                          seq_no:int32 length:int32 body padding)
//   msg_key = SHA256(auth_key[88+x .. +32] || plaintext)[8..24],
//             x = 0 client->server, 8 server->client
//   aes_key = SHA256(msg_key || auth_key[x .. +36])[0..8]
//             || SHA256(auth_key[40+x .. +36] || msg_key)[8..24]
//             || SHA256(msg_key || auth_key[x .. +36])[24..32]
//   aes_iv  = SHA256(auth_key[40+x .. +36] || msg_key)[0..8]
//             || SHA256(msg_key || auth_key[x .. +36])[8..24]
//             || SHA256(auth_key[40+x .. +36] || msg_key)[24..32]
//   padding: 12..1024 random bytes, total multiple of 16.
//   auth_key_id: last 8 bytes of SHA1(auth_key), little-endian.
//   unencrypted: auth_key_id = 0, msg_id:int64, length:int32, body.
//
// UNVERIFIED against a live server; encode/decode round-trip and
// tamper rejection are unit-tested with fixed keys.

#pragma once

#include <cstdint>
#include <string>

#include "mtproto/crypto.h"
#include "mtproto/tl.h"

namespace telim::mtproto {

// Session state carried by the encrypted envelope. Salt rotates
// via future_salts / bad_server_salt (not implemented in this
// tranche); seq_no counts content-related messages (odd) vs
// non-content (even) per the documentation.
struct MtprotoSession {
    int64_t serverSalt = 0;
    int64_t sessionId = 0;
    int32_t seqCounter = 0;  // content messages sent so far
    // Next seq_no: content-related messages get 2*n+1.
    int32_t nextSeqNo(bool contentRelated);
};

// Client msg_id: unix time in the high 32 bits, fractional part in
// the low 32 with the two lowest bits zero (client-originated).
int64_t makeMsgId(int64_t unixSeconds, uint32_t fraction);

int64_t authKeyIdOf(const Bytes &authKey);

struct EncryptedMessage {
    int64_t salt = 0;
    int64_t sessionId = 0;
    int64_t msgId = 0;
    int32_t seqNo = 0;
    Bytes body;  // TL payload
};

// Encode one encrypted message. `fromClient` selects x=0 (true)
// or x=8 (false, for decoding server traffic / fake-server tests).
bool encodeEncrypted(const Bytes &authKey, bool fromClient,
                     const EncryptedMessage &msg, const RandomFill &random,
                     Bytes &out, std::string &error);
// Decode and verify: auth_key_id must match, msg_key must match
// the decrypted plaintext (tamper/wrong-key detection).
bool decodeEncrypted(const Bytes &authKey, bool fromClient, const Bytes &wire,
                     EncryptedMessage &out, std::string &error);

// Unencrypted envelope (auth-key creation traffic).
Bytes encodeUnencrypted(int64_t msgId, const Bytes &body);
bool decodeUnencrypted(const Bytes &wire, int64_t &msgIdOut, Bytes &bodyOut,
                       std::string &error);

}  // namespace telim::mtproto
