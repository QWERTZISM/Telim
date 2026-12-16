// Telim — MTProto crypto primitives over OpenSSL EVP/BN.
//
// Fresh implementation from the public MTProto documentation
// (core.telegram.org/mtproto/auth_key, /mtproto/description).
// OpenSSL is already linked for the wallet signer; there are no
// libsodium headers on this system, so everything goes through
// EVP (AES-256 block cipher, SHA-1/256) and BN (RSA raw
// exponent, DH). This OpenSSL build has no EVP IGE cipher, so
// AES-256-IGE chaining is implemented in crypto.cpp over EVP
// ECB block operations, from the mode's public definition.
//
// Verification status: SHA-1/256 are checked against published
// test vectors in tests/test_mtproto.cpp. AES-IGE and RSA_PAD are
// checked by self round-trip only — UNVERIFIED against a live
// Telegram server (no live connection is made in this tranche).

#pragma once

#include <array>
#include <cstdint>
#include <functional>
#include <string>

#include "mtproto/tl.h"

namespace telim::mtproto {

using Sha1Digest = std::array<uint8_t, 20>;
using Sha256Digest = std::array<uint8_t, 32>;

Sha1Digest sha1(const uint8_t *data, size_t len);
Sha1Digest sha1(const Bytes &b);
Sha256Digest sha256(const uint8_t *data, size_t len);
Sha256Digest sha256(const Bytes &b);

// AES-256-IGE. Input length must be a multiple of 16; returns
// false otherwise (never pads silently — padding is the caller's
// protocol decision). Key 32 bytes, IV 32 bytes (IGE uses two
// 16-byte chaining blocks).
bool aesIgeEncrypt(const uint8_t key[32], const uint8_t iv[32],
                   const Bytes &in, Bytes &out);
bool aesIgeDecrypt(const uint8_t key[32], const uint8_t iv[32],
                   const Bytes &in, Bytes &out);

// Randomness source: fill `out` with `len` random bytes. Injected
// so tests are deterministic; production code uses
// opensslRandomFill(). Nothing in this tranche calls it against a
// live server.
using RandomFill = std::function<void(uint8_t *out, size_t len)>;
void opensslRandomFill(uint8_t *out, size_t len);

// RSA_PAD as documented for req_DH_params: the payload is padded
// with random bytes to 192 bytes, reversed, AES-256-IGE encrypted
// under a random temp key (zero IV), the temp key XORed with
// SHA-256 of the ciphertext and prepended, and the 224-byte result
// raw-RSA-encrypted with the server public key (modulus/exponent
// as big-endian byte strings). Retries with fresh randomness if
// the padded block is >= the modulus, per the documentation.
// UNVERIFIED against a live server; self round-trip tested with a
// locally generated key.
bool rsaPadEncrypt(const Bytes &modulusBE, const Bytes &exponentBE,
                   const Bytes &data, const RandomFill &random,
                   Bytes &out, std::string &error);

// Big-number helpers (big-endian byte strings in/out).
// result = base^exp mod mod. Empty on error.
Bytes bnModExp(const Bytes &baseBE, const Bytes &expBE, const Bytes &modBE);
// Left-pad (or truncate from the left) to exactly `size` bytes.
Bytes bnPadTo(const Bytes &be, size_t size);

// DH parameter validation helpers (public documentation rules):
//   * g must be one of 2,3,4,5,6,7.
//   * dh_prime must be a 2048-bit prime; when requireSafePrime is
//     set, (p-1)/2 must also be prime.
//   * g_a / g_b must satisfy 1 < x < p-1, and the stricter
//     documented range 2^(2048-64) <= x <= p - 2^(2048-64).
bool dhGeneratorValid(int32_t g);
bool dhPrimeValid(const Bytes &primeBE, bool requireSafePrime);
bool dhPublicValueValid(const Bytes &valueBE, const Bytes &primeBE);

}  // namespace telim::mtproto
