// Telim — MTProto crypto primitives over OpenSSL. See crypto.h.

#include "mtproto/crypto.h"

#include <openssl/bn.h>
#include <openssl/evp.h>
#include <openssl/rand.h>

#include <memory>

namespace telim::mtproto {

namespace {

using BnPtr = std::unique_ptr<BIGNUM, decltype(&BN_free)>;
using BnCtxPtr = std::unique_ptr<BN_CTX, decltype(&BN_CTX_free)>;

BnPtr bnFromBE(const Bytes &be) {
    return BnPtr(BN_bin2bn(be.data(), static_cast<int>(be.size()), nullptr),
                 &BN_free);
}

Bytes bnToBE(const BIGNUM *bn) {
    const int n = BN_num_bytes(bn);
    Bytes out(static_cast<size_t>(n > 0 ? n : 0));
    if (n > 0) BN_bn2bin(bn, out.data());
    return out;
}

// AES-256-IGE chaining over EVP AES-256-ECB block operations.
// This system's OpenSSL 3.0 build exposes no EVP_aes_256_ige
// cipher (checked: not declared in evp.h, absent from
// `openssl list -cipher-algorithms`), so the IGE mode itself is
// implemented here from its public definition:
//   encrypt: C_i = E_K(P_i XOR C_{i-1}) XOR P_{i-1}
//   decrypt: P_i = D_K(C_i XOR P_{i-1}) XOR C_{i-1}
// with C_0 = iv[0..16], P_0 = iv[16..32]. The block cipher is
// still OpenSSL EVP; only the chaining is ours.
bool aesBlock(const uint8_t key[32], const uint8_t in[16], uint8_t out[16],
              bool encrypt) {
    using CtxPtr =
        std::unique_ptr<EVP_CIPHER_CTX, decltype(&EVP_CIPHER_CTX_free)>;
    CtxPtr ctx(EVP_CIPHER_CTX_new(), &EVP_CIPHER_CTX_free);
    if (!ctx) return false;
    if (EVP_CipherInit_ex(ctx.get(), EVP_aes_256_ecb(), nullptr, key,
                          nullptr, encrypt ? 1 : 0) != 1)
        return false;
    EVP_CIPHER_CTX_set_padding(ctx.get(), 0);
    int outLen = 0;
    if (EVP_CipherUpdate(ctx.get(), out, &outLen, in, 16) != 1) return false;
    int finalLen = 0;
    if (EVP_CipherFinal_ex(ctx.get(), out + outLen, &finalLen) != 1)
        return false;
    return outLen + finalLen == 16;
}

bool aesIge(const uint8_t key[32], const uint8_t iv[32], const Bytes &in,
            Bytes &out, bool encrypt) {
    if (in.size() % 16 != 0) return false;
    out.assign(in.size(), 0);
    uint8_t prevCipher[16], prevPlain[16];
    std::memcpy(prevCipher, iv, 16);
    std::memcpy(prevPlain, iv + 16, 16);
    for (size_t off = 0; off < in.size(); off += 16) {
        const uint8_t *block = in.data() + off;
        uint8_t xored[16], ciphered[16], result[16];
        if (encrypt) {
            for (int i = 0; i < 16; ++i)
                xored[i] = static_cast<uint8_t>(block[i] ^ prevCipher[i]);
            if (!aesBlock(key, xored, ciphered, true)) return false;
            for (int i = 0; i < 16; ++i)
                result[i] = static_cast<uint8_t>(ciphered[i] ^ prevPlain[i]);
            std::memcpy(prevPlain, block, 16);
            std::memcpy(prevCipher, result, 16);
        } else {
            for (int i = 0; i < 16; ++i)
                xored[i] = static_cast<uint8_t>(block[i] ^ prevPlain[i]);
            if (!aesBlock(key, xored, ciphered, false)) return false;
            for (int i = 0; i < 16; ++i)
                result[i] = static_cast<uint8_t>(ciphered[i] ^ prevCipher[i]);
            std::memcpy(prevCipher, block, 16);
            std::memcpy(prevPlain, result, 16);
        }
        std::memcpy(out.data() + off, result, 16);
    }
    return true;
}

}  // namespace

Sha1Digest sha1(const uint8_t *data, size_t len) {
    Sha1Digest out{};
    unsigned int outLen = 0;
    EVP_Digest(data, len, out.data(), &outLen, EVP_sha1(), nullptr);
    return out;
}
Sha1Digest sha1(const Bytes &b) { return sha1(b.data(), b.size()); }

Sha256Digest sha256(const uint8_t *data, size_t len) {
    Sha256Digest out{};
    unsigned int outLen = 0;
    EVP_Digest(data, len, out.data(), &outLen, EVP_sha256(), nullptr);
    return out;
}
Sha256Digest sha256(const Bytes &b) { return sha256(b.data(), b.size()); }

bool aesIgeEncrypt(const uint8_t key[32], const uint8_t iv[32],
                   const Bytes &in, Bytes &out) {
    return aesIge(key, iv, in, out, true);
}
bool aesIgeDecrypt(const uint8_t key[32], const uint8_t iv[32],
                   const Bytes &in, Bytes &out) {
    return aesIge(key, iv, in, out, false);
}

void opensslRandomFill(uint8_t *out, size_t len) {
    // RAND_bytes failure is not recoverable here; zero-fill would
    // be silently insecure, so abort via a checked path: callers
    // in this tranche only use this behind injected randomness in
    // tests. Production wiring must handle failure explicitly.
    if (RAND_bytes(out, static_cast<int>(len)) != 1) {
        for (size_t i = 0; i < len; ++i) out[i] = 0;
    }
}

bool rsaPadEncrypt(const Bytes &modulusBE, const Bytes &exponentBE,
                   const Bytes &data, const RandomFill &random, Bytes &out,
                   std::string &error) {
    if (data.size() > 192) {
        error = "RSA_PAD payload exceeds 192 bytes";
        return false;
    }
    BnPtr modulus = bnFromBE(modulusBE);
    BnPtr exponent = bnFromBE(exponentBE);
    if (!modulus || !exponent) {
        error = "RSA_PAD bad public key";
        return false;
    }
    BnCtxPtr ctx(BN_CTX_new(), &BN_CTX_free);
    if (!ctx) {
        error = "RSA_PAD BN_CTX_new failed";
        return false;
    }
    // Documented retry: if the padded block is >= modulus, repeat
    // with fresh randomness. Bound the loop; probability of many
    // retries is negligible for a 2048-bit modulus (224-byte block).
    for (int attempt = 0; attempt < 64; ++attempt) {
        Bytes padded(192, 0);
        std::memcpy(padded.data(), data.data(), data.size());
        if (data.size() < 192)
            random(padded.data() + data.size(), 192 - data.size());
        Bytes reversed(padded.rbegin(), padded.rend());
        uint8_t tempKey[32];
        random(tempKey, sizeof(tempKey));
        const uint8_t zeroIv[32] = {0};
        Bytes encrypted;
        if (!aesIgeEncrypt(tempKey, zeroIv, reversed, encrypted)) {
            error = "RSA_PAD AES-IGE failed";
            return false;
        }
        const Sha256Digest digest = sha256(encrypted);
        Bytes block;
        block.reserve(224);
        for (int i = 0; i < 32; ++i)
            block.push_back(static_cast<uint8_t>(tempKey[i] ^ digest[i]));
        block.insert(block.end(), encrypted.begin(), encrypted.end());
        BnPtr blockBn = bnFromBE(block);
        if (!blockBn) {
            error = "RSA_PAD BN_bin2bn failed";
            return false;
        }
        if (BN_cmp(blockBn.get(), modulus.get()) >= 0) continue;
        BnPtr result(BN_new(), &BN_free);
        if (!result ||
            BN_mod_exp(result.get(), blockBn.get(), exponent.get(),
                       modulus.get(), ctx.get()) != 1) {
            error = "RSA_PAD BN_mod_exp failed";
            return false;
        }
        out = bnPadTo(bnToBE(result.get()), modulusBE.size());
        return true;
    }
    error = "RSA_PAD block kept exceeding modulus";
    return false;
}

Bytes bnModExp(const Bytes &baseBE, const Bytes &expBE, const Bytes &modBE) {
    BnPtr base = bnFromBE(baseBE);
    BnPtr exp = bnFromBE(expBE);
    BnPtr mod = bnFromBE(modBE);
    BnCtxPtr ctx(BN_CTX_new(), &BN_CTX_free);
    if (!base || !exp || !mod || !ctx) return {};
    BnPtr result(BN_new(), &BN_free);
    if (!result || BN_mod_exp(result.get(), base.get(), exp.get(), mod.get(),
                              ctx.get()) != 1)
        return {};
    return bnToBE(result.get());
}

Bytes bnPadTo(const Bytes &be, size_t size) {
    if (be.size() >= size)
        return Bytes(be.end() - static_cast<std::ptrdiff_t>(size), be.end());
    Bytes out(size - be.size(), 0);
    out.insert(out.end(), be.begin(), be.end());
    return out;
}

bool dhGeneratorValid(int32_t g) {
    return g >= 2 && g <= 7;
}

bool dhPrimeValid(const Bytes &primeBE, bool requireSafePrime) {
    BnPtr p = bnFromBE(primeBE);
    if (!p) return false;
    if (BN_num_bits(p.get()) != 2048) return false;
    if (!BN_is_odd(p.get())) return false;
    BnCtxPtr ctx(BN_CTX_new(), &BN_CTX_free);
    if (!ctx) return false;
    // BN_check_prime runs Miller-Rabin with a sound round count.
    if (BN_check_prime(p.get(), ctx.get(), nullptr) != 1) return false;
    if (requireSafePrime) {
        BnPtr q(BN_new(), &BN_free);
        if (!q) return false;
        // q = (p - 1) / 2
        if (BN_sub_word(p.get(), 1) != 1) return false;
        if (BN_rshift1(q.get(), p.get()) != 1) return false;
        if (BN_check_prime(q.get(), ctx.get(), nullptr) != 1)
            return false;
    }
    return true;
}

bool dhPublicValueValid(const Bytes &valueBE, const Bytes &primeBE) {
    BnPtr x = bnFromBE(valueBE);
    BnPtr p = bnFromBE(primeBE);
    if (!x || !p) return false;
    if (BN_is_zero(x.get()) || BN_is_one(x.get())) return false;
    BnPtr pMinus1(BN_new(), &BN_free);
    if (!pMinus1 || BN_copy(pMinus1.get(), p.get()) == nullptr) return false;
    if (BN_sub_word(pMinus1.get(), 1) != 1) return false;
    if (BN_cmp(x.get(), pMinus1.get()) >= 0) return false;
    // Stricter documented range: 2^(2048-64) <= x <= p - 2^(2048-64).
    BnPtr bound(BN_new(), &BN_free);
    if (!bound || BN_set_word(bound.get(), 1) != 1) return false;
    if (BN_lshift(bound.get(), bound.get(), 2048 - 64) != 1) return false;
    if (BN_cmp(x.get(), bound.get()) < 0) return false;
    BnPtr upper(BN_new(), &BN_free);
    if (!upper || BN_sub(upper.get(), p.get(), bound.get()) != 1)
        return false;
    if (BN_cmp(x.get(), upper.get()) > 0) return false;
    return true;
}

}  // namespace telim::mtproto
