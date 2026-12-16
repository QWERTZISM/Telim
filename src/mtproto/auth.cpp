// Telim — MTProto auth-key exchange steps. See auth.h.

#include "mtproto/auth.h"

#include <algorithm>
#include <numeric>

namespace telim::mtproto {

namespace {

constexpr uint32_t kReqPqMultiId = 0xbe7e8ef1u;
constexpr uint32_t kResPqId = 0x05162463u;
constexpr uint32_t kPqInnerDataId = 0x83c95aecu;
constexpr uint32_t kReqDhParamsId = 0xd712e4beu;
constexpr uint32_t kServerDhParamsFailId = 0x79cb045du;
constexpr uint32_t kServerDhParamsOkId = 0xd0e8075cu;
constexpr uint32_t kServerDhInnerDataId = 0xb5890dbau;
constexpr uint32_t kClientDhInnerDataId = 0x6643b654u;
constexpr uint32_t kSetClientDhParamsId = 0xf5045f1fu;
constexpr uint32_t kDhGenOkId = 0x3bcbf734u;
constexpr uint32_t kDhGenRetryId = 0x46dc1fb9u;
constexpr uint32_t kDhGenFailId = 0xa69dae02u;

// ------------------------------------------------------------ Pollard rho
using u128 = unsigned __int128;

uint64_t mulMod(uint64_t a, uint64_t b, uint64_t mod) {
    return static_cast<uint64_t>((u128)a * b % mod);
}

uint64_t powMod(uint64_t base, uint64_t exp, uint64_t mod) {
    uint64_t result = 1;
    while (exp) {
        if (exp & 1) result = mulMod(result, base, mod);
        base = mulMod(base, base, mod);
        exp >>= 1;
    }
    return result;
}

bool isPrime64(uint64_t n) {
    if (n < 2) return false;
    for (uint64_t small : {2, 3, 5, 7, 11, 13, 17, 19, 23, 29, 31, 37}) {
        if (n % small == 0) return n == small;
    }
    uint64_t d = n - 1;
    int r = 0;
    while ((d & 1) == 0) {
        d >>= 1;
        ++r;
    }
    // Deterministic Miller-Rabin bases for 64-bit integers.
    for (uint64_t a : {2ULL, 325ULL, 9375ULL, 28178ULL, 450775ULL,
                       9780504ULL, 1795265022ULL}) {
        if (a % n == 0) continue;
        uint64_t x = powMod(a, d, n);
        if (x == 1 || x == n - 1) continue;
        bool composite = true;
        for (int i = 0; i < r - 1; ++i) {
            x = mulMod(x, x, n);
            if (x == n - 1) {
                composite = false;
                break;
            }
        }
        if (composite) return false;
    }
    return true;
}

uint64_t pollardRho(uint64_t n) {
    if (n % 2 == 0) return 2;
    if (n % 3 == 0) return 3;
    // Deterministic seed walk (no rand()): try polynomials x^2 + c
    // for c = 1, 2, ... until one splits n.
    for (uint64_t c = 1; c < 1024; ++c) {
        uint64_t x = 2, y = 2, d = 1;
        auto f = [&](uint64_t v) {
            return (mulMod(v, v, n) + c) % n;
        };
        uint64_t steps = 0;
        while (d == 1 && steps < (1u << 22)) {
            x = f(x);
            y = f(f(y));
            d = std::gcd(x > y ? x - y : y - x, n);
            ++steps;
        }
        if (d > 1 && d < n) return d;
    }
    return n;
}

// ------------------------------------------------------------ tmp AES
// Documented tmp_aes_key / tmp_aes_iv derivation from new_nonce
// and server_nonce (core.telegram.org/mtproto/auth_key).
void tmpAesKeyIv(const Int256 &newNonce, const Int128 &serverNonce,
                 uint8_t key[32], uint8_t iv[32]) {
    Bytes a(newNonce.begin(), newNonce.end());
    a.insert(a.end(), serverNonce.begin(), serverNonce.end());
    Bytes b(serverNonce.begin(), serverNonce.end());
    b.insert(b.end(), newNonce.begin(), newNonce.end());
    Bytes c(newNonce.begin(), newNonce.end());
    c.insert(c.end(), newNonce.begin(), newNonce.end());
    const Sha1Digest shaA = sha1(a);  // SHA1(new + server)
    const Sha1Digest shaB = sha1(b);  // SHA1(server + new)
    const Sha1Digest shaC = sha1(c);  // SHA1(new + new)
    std::memcpy(key, shaA.data(), 20);
    std::memcpy(key + 20, shaB.data(), 12);
    std::memcpy(iv, shaB.data() + 12, 8);
    std::memcpy(iv + 8, shaC.data(), 20);
    std::memcpy(iv + 28, newNonce.data(), 4);
}

// Encrypt SHA1(inner) || inner || random padding (to 16) with the
// tmp AES key/iv — the documented encrypted_answer format.
bool tmpAesEncrypt(const Int256 &newNonce, const Int128 &serverNonce,
                   const Bytes &inner, const RandomFill &random, Bytes &out) {
    const Sha1Digest digest = sha1(inner);
    Bytes plain(digest.begin(), digest.end());
    plain.insert(plain.end(), inner.begin(), inner.end());
    const size_t pad = (16 - (plain.size() % 16)) % 16;
    const size_t oldSize = plain.size();
    plain.resize(oldSize + pad);
    if (pad) random(plain.data() + oldSize, pad);
    uint8_t key[32], iv[32];
    tmpAesKeyIv(newNonce, serverNonce, key, iv);
    return aesIgeEncrypt(key, iv, plain, out);
}

// Returns SHA1(inner) || inner || padding; caller parses the TL
// inner data and verifies the SHA-1 prefix over its exact length.
bool tmpAesDecrypt(const Int256 &newNonce, const Int128 &serverNonce,
                   const Bytes &cipher, Bytes &plainOut, std::string &error) {
    if (cipher.empty() || cipher.size() % 16 != 0) {
        error = "encrypted_answer is not a multiple of 16 bytes";
        return false;
    }
    uint8_t key[32], iv[32];
    tmpAesKeyIv(newNonce, serverNonce, key, iv);
    Bytes plain;
    if (!aesIgeDecrypt(key, iv, cipher, plain)) {
        error = "tmp AES-IGE decrypt failed";
        return false;
    }
    if (plain.size() < 20) {
        error = "decrypted answer too short";
        return false;
    }
    plainOut = plain;
    return true;
}

}  // namespace

bool factorSemiprime(uint64_t pq, uint64_t &pOut, uint64_t &qOut) {
    if (pq < 4) return false;
    if (isPrime64(pq)) return false;
    const uint64_t d = pollardRho(pq);
    if (d <= 1 || d >= pq || pq % d != 0) return false;
    const uint64_t other = pq / d;
    pOut = std::min(d, other);
    qOut = std::max(d, other);
    return true;
}

Bytes uint64ToBE(uint64_t v) {
    Bytes out;
    bool started = false;
    for (int i = 7; i >= 0; --i) {
        const uint8_t byte = static_cast<uint8_t>(v >> (i * 8));
        if (byte != 0 || started) {
            out.push_back(byte);
            started = true;
        }
    }
    if (out.empty()) out.push_back(0);
    return out;
}

bool beToUint64(const Bytes &be, uint64_t &out) {
    size_t i = 0;
    while (i < be.size() && be[i] == 0) ++i;
    if (be.size() - i > 8) return false;
    uint64_t v = 0;
    for (; i < be.size(); ++i) v = (v << 8) | be[i];
    out = v;
    return true;
}

Int128 newNonceHash(const Int256 &newNonce, const Bytes &authKey, int kind) {
    const Sha1Digest auxFull = sha1(authKey);
    Bytes msg(newNonce.begin(), newNonce.end());
    msg.push_back(static_cast<uint8_t>(kind));
    msg.insert(msg.end(), auxFull.begin(), auxFull.begin() + 8);
    const Sha1Digest digest = sha1(msg);
    Int128 out{};
    std::memcpy(out.data(), digest.data() + 4, 16);
    return out;
}

int64_t AuthKeyExchange::authKeyId() const {
    if (authKey_.empty()) return 0;
    const Sha1Digest digest = sha1(authKey_);
    uint64_t v = 0;
    for (int i = 0; i < 8; ++i)
        v |= static_cast<uint64_t>(digest[12 + i]) << (i * 8);
    return static_cast<int64_t>(v);
}

Bytes AuthKeyExchange::buildReqPqMulti(const Int128 &nonce) {
    nonce_ = nonce;
    TlWriter w;
    w.constructorId(kReqPqMultiId);
    w.int128(nonce);
    return w.take();
}

bool AuthKeyExchange::parseResPq(const Bytes &tl, std::string &error) {
    TlReader r(tl);
    if (!r.expectConstructor(kResPqId)) {
        error = "resPQ: bad constructor";
        return false;
    }
    resPq_.nonce = r.int128();
    resPq_.serverNonce = r.int128();
    resPq_.pq = r.bytes();
    const int32_t count = r.vectorHeader();
    if (count < 0) {
        error = "resPQ: bad fingerprint vector";
        return false;
    }
    resPq_.fingerprints.clear();
    for (int32_t i = 0; i < count; ++i)
        resPq_.fingerprints.push_back(r.i64());
    if (!r.ok() || !r.atEnd()) {
        error = "resPQ: malformed TL";
        return false;
    }
    if (resPq_.nonce != nonce_) {
        error = "resPQ: nonce mismatch";
        return false;
    }
    uint64_t pq = 0;
    if (!beToUint64(resPq_.pq, pq)) {
        error = "resPQ: pq does not fit in 64 bits";
        return false;
    }
    if (!factorSemiprime(pq, p_, q_)) {
        error = "resPQ: pq factorization failed";
        return false;
    }
    return true;
}

bool AuthKeyExchange::buildReqDhParams(const Int256 &newNonce,
                                       int64_t fingerprint,
                                       const Bytes &modulusBE,
                                       const Bytes &exponentBE,
                                       const RandomFill &random, Bytes &outTl,
                                       std::string &error) {
    if (p_ == 0) {
        error = "req_DH_params before resPQ";
        return false;
    }
    bool offered = false;
    for (int64_t f : resPq_.fingerprints)
        if (f == fingerprint) offered = true;
    if (!offered) {
        error = "req_DH_params: fingerprint not offered by server";
        return false;
    }
    newNonce_ = newNonce;
    haveNewNonce_ = true;
    TlWriter inner;
    inner.constructorId(kPqInnerDataId);
    inner.bytes(resPq_.pq);
    inner.bytes(uint64ToBE(p_));
    inner.bytes(uint64ToBE(q_));
    inner.int128(nonce_);
    inner.int128(resPq_.serverNonce);
    inner.int256(newNonce_);
    Bytes encrypted;
    if (!rsaPadEncrypt(modulusBE, exponentBE, inner.data(), random,
                       encrypted, error))
        return false;
    TlWriter w;
    w.constructorId(kReqDhParamsId);
    w.int128(nonce_);
    w.int128(resPq_.serverNonce);
    w.bytes(uint64ToBE(p_));
    w.bytes(uint64ToBE(q_));
    w.i64(fingerprint);
    w.bytes(encrypted);
    outTl = w.take();
    return true;
}

bool AuthKeyExchange::parseServerDhParams(const Bytes &tl,
                                          std::string &error) {
    if (!haveNewNonce_) {
        error = "server_DH_params before req_DH_params";
        return false;
    }
    TlReader r(tl);
    const uint32_t ctor = r.constructorId();
    if (!r.ok()) {
        error = "server_DH_params: truncated";
        return false;
    }
    if (ctor == kServerDhParamsFailId) {
        const Int128 nonce = r.int128();
        const Int128 serverNonce = r.int128();
        (void)r.int128();  // new_nonce_hash
        if (!r.ok() || nonce != nonce_ ||
            serverNonce != resPq_.serverNonce) {
            error = "server_DH_params_fail: malformed or nonce mismatch";
            return false;
        }
        error = "server_DH_params_fail from server";
        return false;
    }
    if (ctor != kServerDhParamsOkId) {
        error = "server_DH_params: unknown constructor";
        return false;
    }
    const Int128 nonce = r.int128();
    const Int128 serverNonce = r.int128();
    const Bytes encryptedAnswer = r.bytes();
    if (!r.ok() || !r.atEnd()) {
        error = "server_DH_params_ok: malformed TL";
        return false;
    }
    if (nonce != nonce_ || serverNonce != resPq_.serverNonce) {
        error = "server_DH_params_ok: nonce mismatch";
        return false;
    }
    Bytes plainWithPrefix;
    if (!tmpAesDecrypt(newNonce_, serverNonce, encryptedAnswer,
                       plainWithPrefix, error))
        return false;
    // plainWithPrefix = SHA1(inner) || inner || random padding.
    TlReader inner(plainWithPrefix.data() + 20,
                   plainWithPrefix.size() - 20);
    if (!inner.expectConstructor(kServerDhInnerDataId)) {
        error = "server_DH_inner_data: bad constructor (decrypt failed?)";
        return false;
    }
    serverDh_.nonce = inner.int128();
    serverDh_.serverNonce = inner.int128();
    serverDh_.g = inner.i32();
    serverDh_.dhPrime = inner.bytes();
    serverDh_.gA = inner.bytes();
    serverDh_.serverTime = inner.i32();
    if (!inner.ok()) {
        error = "server_DH_inner_data: malformed TL";
        return false;
    }
    const Sha1Digest expect = sha1(plainWithPrefix.data() + 20, inner.pos());
    if (std::memcmp(expect.data(), plainWithPrefix.data(), 20) != 0) {
        error = "server_DH_inner_data: SHA-1 prefix mismatch";
        return false;
    }
    if (serverDh_.nonce != nonce_ ||
        serverDh_.serverNonce != resPq_.serverNonce) {
        error = "server_DH_inner_data: nonce mismatch";
        return false;
    }
    if (!dhGeneratorValid(serverDh_.g)) {
        error = "server_DH_inner_data: g out of range";
        return false;
    }
    if (!dhPrimeValid(serverDh_.dhPrime, /*requireSafePrime=*/true)) {
        error = "server_DH_inner_data: dh_prime not a 2048-bit safe prime";
        return false;
    }
    if (!dhPublicValueValid(serverDh_.gA, serverDh_.dhPrime)) {
        error = "server_DH_inner_data: g_a out of range";
        return false;
    }
    haveServerDh_ = true;
    return true;
}

bool AuthKeyExchange::buildSetClientDhParams(const Bytes &bRandom,
                                             int64_t retryId,
                                             const RandomFill &random,
                                             Bytes &outTl,
                                             std::string &error) {
    if (!haveServerDh_) {
        error = "set_client_DH_params before server_DH_params";
        return false;
    }
    if (bRandom.size() < 32) {
        error = "DH exponent b needs at least 32 random bytes";
        return false;
    }
    Bytes gBE = uint64ToBE(static_cast<uint64_t>(serverDh_.g));
    const Bytes gB = bnModExp(gBE, bRandom, serverDh_.dhPrime);
    const Bytes authKeyRaw = bnModExp(serverDh_.gA, bRandom,
                                      serverDh_.dhPrime);
    if (gB.empty() || authKeyRaw.empty()) {
        error = "DH mod-exp failed";
        return false;
    }
    authKey_ = bnPadTo(authKeyRaw, 256);
    uint64_t salt = 0;
    for (int i = 0; i < 8; ++i) {
        const uint8_t byte = static_cast<uint8_t>(
            newNonce_[i] ^ resPq_.serverNonce[i]);
        salt |= static_cast<uint64_t>(byte) << (i * 8);
    }
    initialSalt_ = static_cast<int64_t>(salt);
    TlWriter inner;
    inner.constructorId(kClientDhInnerDataId);
    inner.int128(nonce_);
    inner.int128(resPq_.serverNonce);
    inner.i64(retryId);
    inner.bytes(bnPadTo(gB, 256));
    Bytes encrypted;
    if (!tmpAesEncrypt(newNonce_, resPq_.serverNonce, inner.data(), random,
                       encrypted)) {
        error = "client_DH_inner_data tmp AES encrypt failed";
        return false;
    }
    TlWriter w;
    w.constructorId(kSetClientDhParamsId);
    w.int128(nonce_);
    w.int128(resPq_.serverNonce);
    w.bytes(encrypted);
    outTl = w.take();
    return true;
}

DhGenResult AuthKeyExchange::parseDhGenAnswer(const Bytes &tl,
                                              std::string &error) {
    TlReader r(tl);
    const uint32_t ctor = r.constructorId();
    const Int128 nonce = r.int128();
    const Int128 serverNonce = r.int128();
    const Int128 hash = r.int128();
    if (!r.ok() || !r.atEnd()) {
        error = "dh_gen answer: malformed TL";
        return DhGenResult::Error;
    }
    if (nonce != nonce_ || serverNonce != resPq_.serverNonce) {
        error = "dh_gen answer: nonce mismatch";
        return DhGenResult::Error;
    }
    int kind = 0;
    DhGenResult result = DhGenResult::Error;
    if (ctor == kDhGenOkId) {
        kind = 1;
        result = DhGenResult::Ok;
    } else if (ctor == kDhGenRetryId) {
        kind = 2;
        result = DhGenResult::Retry;
    } else if (ctor == kDhGenFailId) {
        kind = 3;
        result = DhGenResult::Fail;
    } else {
        error = "dh_gen answer: unknown constructor";
        return DhGenResult::Error;
    }
    if (authKey_.empty() ||
        newNonceHash(newNonce_, authKey_, kind) != hash) {
        error = "dh_gen answer: new_nonce_hash mismatch";
        return DhGenResult::Error;
    }
    return result;
}

}  // namespace telim::mtproto
