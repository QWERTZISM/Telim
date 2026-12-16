// Telim MTProto core foundation tests: TL round-trips, SHA
// published vectors, AES-IGE published first-block vector +
// round-trip, RSA_PAD self round-trip, Pollard-rho on known
// semiprimes, full auth-key exchange against an in-test fake
// server implementing the documented server side, MTProto 2.0
// framing round-trip + tamper rejection, News TL serialisation,
// honest stub/foundation states. Offline only: no network, no
// credentials, no live Telegram connection.
// Compile: g++ -std=c++17 -Wall -Wextra -I src tests/test_mtproto.cpp
//          src/mtproto/*.cpp src/news/news_model.cpp
//          src/news/news_requests.cpp -lcrypto -o /tmp/test_mtproto

#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include <openssl/bn.h>
#include <openssl/evp.h>
#include <openssl/rsa.h>  // EVP_PKEY_CTX_set_rsa_keygen_bits

#include "mtproto/auth.h"
#include "mtproto/crypto.h"
#include "mtproto/framing.h"
#include "mtproto/news_tl.h"
#include "mtproto/tl.h"
#include "mtproto/transport.h"
#include "news/news_requests.h"

using namespace telim::mtproto;

static int failures = 0;
static int checks = 0;
#define CHECK(cond)                                                    \
    do {                                                               \
        checks++;                                                      \
        if (!(cond)) {                                                 \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            failures++;                                                \
        }                                                              \
    } while (0)

namespace {

// Deterministic randomness for tests (LCG).
struct Lcg {
    uint64_t state;
    explicit Lcg(uint64_t seed) : state(seed) {}
    void fill(uint8_t *out, size_t len) {
        for (size_t i = 0; i < len; ++i) {
            state = state * 6364136223846793005ULL + 1442695040888963407ULL;
            out[i] = static_cast<uint8_t>(state >> 56);
        }
    }
    RandomFill fn() {
        return [this](uint8_t *out, size_t len) { fill(out, len); };
    }
};

std::string hexOf(const uint8_t *data, size_t len) {
    std::string out;
    char buf[3];
    for (size_t i = 0; i < len; ++i) {
        std::snprintf(buf, sizeof(buf), "%02x", data[i]);
        out += buf;
    }
    return out;
}

// ------------------------------------------------------------ TL core
void testTl() {
    TlWriter w;
    w.i32(-123456);
    w.i64(0x1122334455667788LL);
    w.f64(3.25);
    w.boolean(true);
    w.boolean(false);
    Int128 i128{};
    Int256 i256{};
    for (int i = 0; i < 16; ++i) i128[i] = static_cast<uint8_t>(i);
    for (int i = 0; i < 32; ++i) i256[i] = static_cast<uint8_t>(255 - i);
    w.int128(i128);
    w.int256(i256);
    w.string("hello");
    w.string("");
    w.vectorHeader(3);
    w.i64(10);
    w.i64(-20);
    w.i64(30);
    w.bareVectorHeader(2);
    w.i32(7);
    w.i32(8);

    TlReader r(w.data());
    CHECK(r.i32() == -123456);
    CHECK(r.i64() == 0x1122334455667788LL);
    CHECK(r.f64() == 3.25);
    CHECK(r.boolean() == true);
    CHECK(r.boolean() == false);
    CHECK(r.int128() == i128);
    CHECK(r.int256() == i256);
    CHECK(r.string() == "hello");
    CHECK(r.string().empty());
    CHECK(r.vectorHeader() == 3);
    CHECK(r.i64() == 10);
    CHECK(r.i64() == -20);
    CHECK(r.i64() == 30);
    CHECK(r.bareVectorHeader() == 2);
    CHECK(r.i32() == 7);
    CHECK(r.i32() == 8);
    CHECK(r.ok() && r.atEnd());

    // String length boundaries: 253 (1-byte header), 254/255/300
    // (0xFE + 3-byte header), all padded to a multiple of 4.
    for (size_t len : {0u, 1u, 3u, 4u, 253u, 254u, 255u, 300u, 1024u}) {
        TlWriter sw;
        sw.bytes(Bytes(len, 0xAB));
        CHECK(sw.size() % 4 == 0);
        if (len < 254) CHECK(sw.data()[0] == len);
        if (len >= 254) CHECK(sw.data()[0] == 0xfe);
        TlReader sr(sw.data());
        const Bytes back = sr.bytes();
        CHECK(sr.ok() && sr.atEnd());
        CHECK(back == Bytes(len, 0xAB));
    }

    // Malformed input fails cleanly, never reads out of bounds.
    TlReader trunc(Bytes{0x01, 0x02});
    CHECK(trunc.i32() == 0);
    CHECK(!trunc.ok());
    TlReader badMarker(Bytes{0xff, 0, 0, 0});
    (void)badMarker.bytes();
    CHECK(!badMarker.ok());
    TlReader badBool(Bytes{0x01, 0, 0, 0});
    (void)badBool.boolean();
    CHECK(!badBool.ok());
    TlReader badVec(Bytes{0x01, 0, 0, 0, 0, 0, 0, 0});
    CHECK(badVec.vectorHeader() == -1);
    TlWriter nw;
    nw.vectorHeader(-3);
    TlReader nr(nw.data());
    CHECK(nr.vectorHeader() == -1);
}

// ------------------------------------------------------------ crypto
void testCrypto() {
    // Published SHA test vectors ("abc", FIPS 180).
    const Sha1Digest s1 = sha1(reinterpret_cast<const uint8_t *>("abc"), 3);
    CHECK(hexOf(s1.data(), s1.size()) ==
          "a9993e364706816aba3e25717850c26c9cd0d89d");
    const Sha256Digest s256 =
        sha256(reinterpret_cast<const uint8_t *>("abc"), 3);
    CHECK(hexOf(s256.data(), s256.size()) ==
          "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");

    // AES-256 published vector (FIPS-197): with a zero IGE IV the
    // first IGE block equals the ECB block, so this anchors the
    // EVP IGE wiring to a published value. Full IGE chaining is
    // self round-trip only — UNVERIFIED vs a live server.
    uint8_t key[32], iv[32] = {0};
    for (int i = 0; i < 32; ++i) key[i] = static_cast<uint8_t>(i);
    Bytes pt(32);
    for (int i = 0; i < 16; ++i) pt[i] = static_cast<uint8_t>(i * 0x11);
    for (int i = 16; i < 32; ++i) pt[i] = static_cast<uint8_t>(i);
    Bytes ct, back;
    CHECK(aesIgeEncrypt(key, iv, pt, ct));
    CHECK(ct.size() == 32);
    CHECK(hexOf(ct.data(), 16) == "8ea2b7ca516745bfeafc49904b496089");
    CHECK(aesIgeDecrypt(key, iv, ct, back));
    CHECK(back == pt);
    // Non-multiple-of-16 refused, never silently padded.
    CHECK(!aesIgeEncrypt(key, iv, Bytes(10, 0), ct));
    // Different IV -> different ciphertext (chaining is live).
    uint8_t iv2[32] = {0};
    iv2[0] = 1;
    Bytes ct2;
    CHECK(aesIgeEncrypt(key, iv2, pt, ct2));
    CHECK(ct2 != ct);

    // DH validation helpers.
    CHECK(dhGeneratorValid(2));
    CHECK(dhGeneratorValid(7));
    CHECK(!dhGeneratorValid(1));
    CHECK(!dhGeneratorValid(8));
    BIGNUM *primeBn = BN_get_rfc3526_prime_2048(nullptr);
    CHECK(primeBn != nullptr);
    Bytes prime(static_cast<size_t>(BN_num_bytes(primeBn)));
    BN_bn2bin(primeBn, prime.data());
    CHECK(dhPrimeValid(prime, true));
    Bytes evenPrime = prime;
    evenPrime.back() &= 0xfe;
    CHECK(!dhPrimeValid(evenPrime, true));
    CHECK(!dhPrimeValid(Bytes{0x17}, false));  // 23: prime but not 2048-bit
    CHECK(!dhPublicValueValid(Bytes{1}, prime));
    Bytes pMinus1 = prime;
    pMinus1.back() -= 1;
    CHECK(!dhPublicValueValid(pMinus1, prime));
    // g_a = 2^a mod p for a fixed a is in range.
    Bytes a(64, 0x5A);
    const Bytes gA = bnModExp(Bytes{2}, a, prime);
    CHECK(!gA.empty());
    CHECK(dhPublicValueValid(gA, prime));
    BN_free(primeBn);
}

// ------------------------------------------------------------ factoring
void testFactor() {
    uint64_t p = 0, q = 0;
    CHECK(factorSemiprime(1000003ULL * 1000033ULL, p, q));
    CHECK(p == 1000003ULL && q == 1000033ULL);
    // 2147483647 (2^31-1, prime) * 4294967291 (largest 32-bit prime).
    const uint64_t big = 2147483647ULL * 4294967291ULL;
    CHECK(factorSemiprime(big, p, q));
    CHECK(p == 2147483647ULL && q == 4294967291ULL);
    CHECK(p * q == big);
    CHECK(!factorSemiprime(1000003ULL, p, q));  // prime: no split
    CHECK(!factorSemiprime(1, p, q));
    // BE helpers.
    CHECK(uint64ToBE(0) == Bytes{0});
    CHECK(uint64ToBE(0x0102030405ULL) == (Bytes{1, 2, 3, 4, 5}));
    uint64_t v = 0;
    CHECK(beToUint64(Bytes{0, 0, 1, 0}, v) && v == 256);
    CHECK(!beToUint64(Bytes(9, 1), v));
}

// ------------------------------------------------------------ fake server
struct FakeServer {
    // RSA keypair (generated locally; never a real Telegram key).
    Bytes modulus, exponent, privateExp;
    int64_t fingerprint = 0x1122334455667788LL;
    uint64_t p = 2147483647ULL, q = 4294967291ULL;
    Int128 serverNonce{};
    Int256 newNonce{};
    Bytes dhPrime, exponentA, gA, authKey;
    int32_t g = 2;

    bool makeRsaKey() {
        EVP_PKEY_CTX *ctx = EVP_PKEY_CTX_new_id(EVP_PKEY_RSA, nullptr);
        EVP_PKEY *key = nullptr;
        bool ok = ctx && EVP_PKEY_keygen_init(ctx) > 0 &&
                  EVP_PKEY_CTX_set_rsa_keygen_bits(ctx, 2048) > 0 &&
                  EVP_PKEY_keygen(ctx, &key) > 0;
        if (ok) {
            auto param = [key](const char *name) {
                BIGNUM *bn = nullptr;
                Bytes out;
                if (EVP_PKEY_get_bn_param(key, name, &bn) > 0 && bn) {
                    out.assign(static_cast<size_t>(BN_num_bytes(bn)), 0);
                    BN_bn2bin(bn, out.data());
                }
                BN_free(bn);
                return out;
            };
            modulus = param("n");
            exponent = param("e");
            privateExp = param("d");
            ok = !modulus.empty() && !exponent.empty() &&
                 !privateExp.empty();
        }
        EVP_PKEY_free(key);
        EVP_PKEY_CTX_free(ctx);
        return ok && modulus.size() == 256;
    }

    // resPQ reply to a req_pq_multi.
    Bytes handleReqPq(const Bytes &tl, bool &ok) {
        TlReader r(tl);
        ok = r.expectConstructor(0xbe7e8ef1u);
        const Int128 nonce = r.int128();
        ok = ok && r.ok() && r.atEnd();
        TlWriter w;
        w.constructorId(0x05162463u);
        w.int128(nonce);
        w.int128(serverNonce);
        w.bytes(uint64ToBE(p * q));
        w.vectorHeader(1);
        w.i64(fingerprint);
        return w.take();
    }

    // Undo RSA_PAD: raw private exponent, split temp_key_xor ||
    // encrypted, recover temp key, AES-IGE decrypt, reverse.
    bool rsaPadDecrypt(const Bytes &cipher, Bytes &plainOut) {
        const Bytes block = bnPadTo(
            bnModExp(cipher, privateExp, modulus), 224);
        Bytes encrypted(block.begin() + 32, block.end());
        const Sha256Digest digest = sha256(encrypted);
        uint8_t tempKey[32];
        for (int i = 0; i < 32; ++i)
            tempKey[i] = static_cast<uint8_t>(block[i] ^ digest[i]);
        const uint8_t zeroIv[32] = {0};
        Bytes reversed;
        if (!aesIgeDecrypt(tempKey, zeroIv, encrypted, reversed))
            return false;
        plainOut.assign(reversed.rbegin(), reversed.rend());
        return true;
    }

    // Documented tmp AES derivation (server side, written
    // independently of auth.cpp's copy).
    void tmpKeyIv(uint8_t key[32], uint8_t iv[32]) const {
        Bytes a(newNonce.begin(), newNonce.end());
        a.insert(a.end(), serverNonce.begin(), serverNonce.end());
        Bytes b(serverNonce.begin(), serverNonce.end());
        b.insert(b.end(), newNonce.begin(), newNonce.end());
        Bytes c(newNonce.begin(), newNonce.end());
        c.insert(c.end(), newNonce.begin(), newNonce.end());
        const Sha1Digest shaA = sha1(a), shaB = sha1(b), shaC = sha1(c);
        std::memcpy(key, shaA.data(), 20);
        std::memcpy(key + 20, shaB.data(), 12);
        std::memcpy(iv, shaB.data() + 12, 8);
        std::memcpy(iv + 8, shaC.data(), 20);
        std::memcpy(iv + 28, newNonce.data(), 4);
    }

    Bytes tmpEncrypt(const Bytes &inner, Lcg &rng) {
        const Sha1Digest digest = sha1(inner);
        Bytes plain(digest.begin(), digest.end());
        plain.insert(plain.end(), inner.begin(), inner.end());
        const size_t pad = (16 - (plain.size() % 16)) % 16;
        const size_t old = plain.size();
        plain.resize(old + pad);
        if (pad) rng.fill(plain.data() + old, pad);
        uint8_t key[32], iv[32];
        tmpKeyIv(key, iv);
        Bytes out;
        aesIgeEncrypt(key, iv, plain, out);
        return out;
    }

    bool tmpDecrypt(const Bytes &cipher, Bytes &innerOut) {
        uint8_t key[32], iv[32];
        tmpKeyIv(key, iv);
        Bytes plain;
        if (!aesIgeDecrypt(key, iv, cipher, plain)) return false;
        if (plain.size() < 20) return false;
        TlReader probe(plain.data() + 20, plain.size() - 20);
        (void)probe.constructorId();
        // Inner length: re-derive by parsing is caller-specific;
        // return everything after the SHA-1 prefix and let the
        // caller TL-parse (padding bytes are ignored by readers
        // that stop at their last field).
        innerOut.assign(plain.begin() + 20, plain.end());
        return true;
    }

    // server_DH_params_ok reply to req_DH_params.
    Bytes handleReqDh(const Bytes &tl, Lcg &rng, bool &ok) {
        TlReader r(tl);
        ok = r.expectConstructor(0xd712e4beu);
        const Int128 nonce = r.int128();
        const Int128 srvNonce = r.int128();
        const Bytes pBytes = r.bytes();
        const Bytes qBytes = r.bytes();
        const int64_t fp = r.i64();
        const Bytes encrypted = r.bytes();
        uint64_t pGot = 0, qGot = 0;
        ok = ok && r.ok() && srvNonce == serverNonce && fp == fingerprint &&
             beToUint64(pBytes, pGot) && beToUint64(qBytes, qGot) &&
             pGot == p && qGot == q;
        Bytes padded;
        ok = ok && rsaPadDecrypt(encrypted, padded);
        TlReader inner(padded);
        ok = ok && inner.expectConstructor(0x83c95aecu);
        const Bytes pqBytes = inner.bytes();
        const Bytes ip = inner.bytes();
        const Bytes iq = inner.bytes();
        const Int128 iNonce = inner.int128();
        const Int128 iSrvNonce = inner.int128();
        newNonce = inner.int256();
        uint64_t pqGot = 0;
        ok = ok && inner.ok() && beToUint64(pqBytes, pqGot) &&
             pqGot == p * q && ip == pBytes && iq == qBytes &&
             iNonce == nonce && iSrvNonce == serverNonce;

        BIGNUM *primeBn = BN_get_rfc3526_prime_2048(nullptr);
        dhPrime.assign(static_cast<size_t>(BN_num_bytes(primeBn)), 0);
        BN_bn2bin(primeBn, dhPrime.data());
        BN_free(primeBn);
        exponentA.assign(64, 0xA5);
        gA = bnModExp(Bytes{2}, exponentA, dhPrime);

        TlWriter innerData;
        innerData.constructorId(0xb5890dbau);
        innerData.int128(nonce);
        innerData.int128(serverNonce);
        innerData.i32(g);
        innerData.bytes(dhPrime);
        innerData.bytes(bnPadTo(gA, 256));
        innerData.i32(1700000000);
        TlWriter w;
        w.constructorId(0xd0e8075cu);
        w.int128(nonce);
        w.int128(serverNonce);
        w.bytes(tmpEncrypt(innerData.data(), rng));
        return w.take();
    }

    // dh_gen_ok reply to set_client_DH_params; derives the server
    // copy of the auth key for comparison.
    Bytes handleSetClientDh(const Bytes &tl, bool &ok) {
        TlReader r(tl);
        ok = r.expectConstructor(0xf5045f1fu);
        const Int128 nonce = r.int128();
        const Int128 srvNonce = r.int128();
        const Bytes encrypted = r.bytes();
        ok = ok && r.ok() && srvNonce == serverNonce;
        Bytes innerBytes;
        ok = ok && tmpDecrypt(encrypted, innerBytes);
        TlReader inner(innerBytes);
        ok = ok && inner.expectConstructor(0x6643b654u);
        const Int128 iNonce = inner.int128();
        const Int128 iSrvNonce = inner.int128();
        (void)inner.i64();  // retry_id
        const Bytes gB = inner.bytes();
        ok = ok && inner.ok() && iNonce == nonce &&
             iSrvNonce == serverNonce;
        authKey = bnPadTo(bnModExp(gB, exponentA, dhPrime), 256);
        TlWriter w;
        w.constructorId(0x3bcbf734u);  // dh_gen_ok
        w.int128(nonce);
        w.int128(serverNonce);
        w.int128(newNonceHash(newNonce, authKey, 1));
        return w.take();
    }
};

void testAuthExchange() {
    FakeServer server;
    CHECK(server.makeRsaKey());
    Lcg rng(0xC0FFEE);
    rng.fill(server.serverNonce.data(), server.serverNonce.size());

    AuthKeyExchange client;
    Int128 nonce{};
    rng.fill(nonce.data(), nonce.size());
    const Bytes reqPq = client.buildReqPqMulti(nonce);

    bool ok = false;
    const Bytes resPq = server.handleReqPq(reqPq, ok);
    CHECK(ok);
    std::string error;
    CHECK(client.parseResPq(resPq, error));
    CHECK(client.p() == server.p);
    CHECK(client.q() == server.q);

    Int256 newNonce{};
    rng.fill(newNonce.data(), newNonce.size());
    Bytes reqDh;
    CHECK(client.buildReqDhParams(newNonce, server.fingerprint,
                                  server.modulus, server.exponent, rng.fn(),
                                  reqDh, error));
    // Fingerprint the server never offered is refused.
    Bytes refused;
    CHECK(!client.buildReqDhParams(newNonce, 0x9999, server.modulus,
                                   server.exponent, rng.fn(), refused,
                                   error));

    const Bytes serverDh = server.handleReqDh(reqDh, rng, ok);
    CHECK(ok);
    CHECK(server.newNonce == newNonce);
    CHECK(client.parseServerDhParams(serverDh, error));
    CHECK(client.serverDh().g == 2);
    CHECK(client.serverDh().serverTime == 1700000000);

    Bytes bRandom(64);
    rng.fill(bRandom.data(), bRandom.size());
    Bytes setClient;
    CHECK(client.buildSetClientDhParams(bRandom, 0, rng.fn(), setClient,
                                        error));
    CHECK(client.authKey().size() == 256);
    CHECK(client.authKeyId() == authKeyIdOf(client.authKey()));
    CHECK(client.initialServerSalt() != 0);

    const Bytes dhGen = server.handleSetClientDh(setClient, ok);
    CHECK(ok);
    // Both sides derived the same auth key.
    CHECK(server.authKey == client.authKey());
    CHECK(client.parseDhGenAnswer(dhGen, error) == DhGenResult::Ok);

    // Tampered dh_gen hash is rejected.
    Bytes badGen = dhGen;
    badGen.back() ^= 0xFF;
    CHECK(client.parseDhGenAnswer(badGen, error) == DhGenResult::Error);

    // Nonce mismatch in resPQ is rejected.
    AuthKeyExchange client2;
    (void)client2.buildReqPqMulti(nonce);
    Bytes badResPq = resPq;
    badResPq[4] ^= 0xFF;  // inside nonce
    CHECK(!client2.parseResPq(badResPq, error));

    // server_DH_params_fail surfaces as an honest error.
    AuthKeyExchange client3;
    (void)client3.buildReqPqMulti(nonce);
    CHECK(client3.parseResPq(resPq, error));
    Bytes reqDh3;
    CHECK(client3.buildReqDhParams(newNonce, server.fingerprint,
                                   server.modulus, server.exponent,
                                   rng.fn(), reqDh3, error));
    TlWriter fail;
    fail.constructorId(0x79cb045du);
    fail.int128(nonce);
    fail.int128(server.serverNonce);
    fail.int128(Int128{});
    CHECK(!client3.parseServerDhParams(fail.data(), error));
    CHECK(error.find("server_DH_params_fail") != std::string::npos);

    // RSA_PAD refuses oversized payloads.
    Bytes out;
    CHECK(!rsaPadEncrypt(server.modulus, server.exponent, Bytes(193, 1),
                         rng.fn(), out, error));
}

// ------------------------------------------------------------ framing
void testFraming() {
    Lcg rng(42);
    Bytes authKey(256);
    rng.fill(authKey.data(), authKey.size());
    CHECK(authKeyIdOf(authKey) != 0);

    MtprotoSession session;
    session.serverSalt = 0x0102030405060708LL;
    session.sessionId = -987654321;
    CHECK(session.nextSeqNo(false) == 0);
    CHECK(session.nextSeqNo(true) == 1);
    CHECK(session.nextSeqNo(true) == 3);
    CHECK(session.nextSeqNo(false) == 4);
    CHECK(makeMsgId(1700000000, 0xFFFFFFFFu) % 4 == 0);
    CHECK(makeMsgId(1700000000, 0) >> 32 == 1700000000);

    EncryptedMessage msg;
    msg.salt = session.serverSalt;
    msg.sessionId = session.sessionId;
    msg.msgId = makeMsgId(1700000000, 123456);
    msg.seqNo = 1;
    TlWriter body;
    body.constructorId(0xbe7e8ef1u);
    body.int128(Int128{1, 2, 3});
    msg.body = body.data();

    for (bool fromClient : {true, false}) {
        Bytes wire;
        std::string error;
        CHECK(encodeEncrypted(authKey, fromClient, msg, rng.fn(), wire,
                              error));
        CHECK(wire.size() > 24);
        CHECK((wire.size() - 24) % 16 == 0);
        EncryptedMessage back;
        CHECK(decodeEncrypted(authKey, fromClient, wire, back, error));
        CHECK(back.salt == msg.salt);
        CHECK(back.sessionId == msg.sessionId);
        CHECK(back.msgId == msg.msgId);
        CHECK(back.seqNo == msg.seqNo);
        CHECK(back.body == msg.body);
        // Wrong direction (x offset) must fail msg_key check.
        EncryptedMessage wrong;
        CHECK(!decodeEncrypted(authKey, !fromClient, wire, wrong, error));
        // Tampered ciphertext must fail.
        Bytes tampered = wire;
        tampered.back() ^= 0x01;
        CHECK(!decodeEncrypted(authKey, fromClient, tampered, wrong, error));
        // Wrong key must fail auth_key_id check.
        Bytes otherKey = authKey;
        otherKey[0] ^= 0xFF;
        CHECK(!decodeEncrypted(otherKey, fromClient, wire, wrong, error));
    }

    // Unencrypted envelope round-trip + malformed rejection.
    const Bytes wire = encodeUnencrypted(msg.msgId, msg.body);
    int64_t msgId = 0;
    Bytes bodyBack;
    std::string error;
    CHECK(decodeUnencrypted(wire, msgId, bodyBack, error));
    CHECK(msgId == msg.msgId);
    CHECK(bodyBack == msg.body);
    Bytes truncated = wire;
    truncated.pop_back();
    CHECK(!decodeUnencrypted(truncated, msgId, bodyBack, error));
}

// ------------------------------------------------------------ news + stubs
void testNewsTl() {
    using namespace telim::news;
    Bytes out;
    std::string error;

    // feed.getSettings#c840bdc7: constructor only.
    CHECK(serializeNewsRequest(buildGetSettings(), out, error));
    CHECK(out.size() == 4);
    TlReader r(out);
    CHECK(r.constructorId() == 0xc840bdc7u);

    // feed.setSelectedTab#fc22dbd8 open_added:Bool (boxed).
    CHECK(serializeNewsRequest(buildSetSelectedTab(true), out, error));
    TlReader r2(out);
    CHECK(r2.constructorId() == 0xfc22dbd8u);
    CHECK(r2.boolean() == true);
    CHECK(r2.atEnd());

    // feed.getForYou#33b8e5eb: flags, refresh:?true (zero bytes),
    // query string, limit.
    CHECK(serializeNewsRequest(buildGetForYou(10, "hi", true), out, error));
    TlReader r3(out);
    CHECK(r3.constructorId() == 0x33b8e5ebu);
    CHECK(r3.i32() == 3);  // flags bits 0+1
    CHECK(r3.string() == "hi");
    CHECK(r3.i32() == 10);
    CHECK(r3.ok() && r3.atEnd());

    // feed.setInterestCategories: boxed Vector<int>.
    CHECK(serializeNewsRequest(buildSetInterestCategories({1, 2, 3}), out,
                               error));
    TlReader r4(out);
    CHECK(r4.constructorId() == 0x9f2958dcu);
    CHECK(r4.vectorHeader() == 3);
    CHECK(r4.i32() == 1 && r4.i32() == 2 && r4.i32() == 3);
    CHECK(r4.atEnd());

    // feed.getInterestCategories hash:long.
    CHECK(serializeNewsRequest(buildGetInterestCategories(-5), out, error));
    TlReader r5(out);
    CHECK(r5.constructorId() == 0xba7a1dbau);
    CHECK(r5.i64() == -5);

    // Nested-object builders are refused with a named reason.
    CHECK(!newsRequestSerializable("feed.getFeed"));
    CHECK(!serializeNewsRequest(buildLikePost(123, 456), out, error));
    CHECK(error.find("access-hash") != std::string::npos);

    // Stub still refuses, now reporting the foundation state.
    StubNewsTransport stub;
    telim::Json result;
    std::string stubError;
    CHECK(!stub.send(buildGetSettings(), result, stubError));
    CHECK(stubError.find("not available") != std::string::npos);
    CHECK(stubError.find("foundation") != std::string::npos);
    CHECK(stubError.find("not live") != std::string::npos);

    // Foundation status is honest: no live transport.
    CHECK(!liveTransportAvailable());
    CHECK(foundationStatus().find("not live") != std::string::npos);

    // Loopback fake: records sends, replays scripted replies.
    LoopbackTransport loop;
    CHECK(!loop.isLive());
    std::string loopError;
    CHECK(loop.send(Bytes{1, 2, 3}, loopError));
    CHECK(loop.sent().size() == 1);
    Bytes reply;
    CHECK(!loop.recv(reply, loopError));  // nothing scripted
    loop.scriptReply(Bytes{9, 9});
    CHECK(loop.recv(reply, loopError));
    CHECK(reply == (Bytes{9, 9}));
}

}  // namespace

int main() {
    testTl();
    testCrypto();
    testFactor();
    testAuthExchange();
    testFraming();
    testNewsTl();
    std::printf("test_mtproto: %d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
