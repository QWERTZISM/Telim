// Telim MTProto stage-2 integration test: in-process fake MTProto
// server on loopback TCP. Full auth-key exchange + encrypted
// ping/rpc round-trip through the real TcpTransport (obfuscated2)
// and MtprotoSessionLayer, plus tamper, replay and
// bad_server_salt rotation cases. Offline only: 127.0.0.1, locally
// generated RSA key (never a real Telegram key), no credentials,
// no DC connection.

#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

#include <atomic>
#include <cstdio>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

#include <openssl/bn.h>
#include <openssl/evp.h>
#include <openssl/rsa.h>

#include "mtproto/auth.h"
#include "mtproto/crypto.h"
#include "mtproto/framing.h"
#include "mtproto/session.h"
#include "mtproto/tcp_transport.h"
#include "mtproto/tl.h"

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

struct Lcg {
    uint64_t s;
    explicit Lcg(uint64_t seed) : s(seed) {}
    void fill(uint8_t *out, size_t len) {
        for (size_t i = 0; i < len; ++i) {
            s = s * 6364136223846793005ULL + 1442695040888963407ULL;
            out[i] = static_cast<uint8_t>(s >> 56);
        }
    }
    RandomFill fn() {
        return [this](uint8_t *out, size_t len) { fill(out, len); };
    }
};

constexpr int64_t kNow = 1700000000;

// ------------------------------------------------------------ fake server
// Documented server side of auth-key creation (same construction as
// tests/test_mtproto.cpp, kept self-contained here).
struct FakeServer {
    Bytes modulus, exponent, privateExp;
    int64_t fingerprint = 0x1122334455667788LL;
    uint64_t p = 2147483647ULL, q = 4294967291ULL;
    Int128 serverNonce{};
    Int256 newNonce{};
    Bytes dhPrime, exponentA, gA, authKey;
    int64_t initialSalt = 0;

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

    bool rsaPadDecrypt(const Bytes &cipher, Bytes &plainOut) {
        const Bytes block =
            bnPadTo(bnModExp(cipher, privateExp, modulus), 224);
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
        innerOut.assign(plain.begin() + 20, plain.end());
        return true;
    }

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
        ok = ok && r.ok() && srvNonce == serverNonce &&
             fp == fingerprint && beToUint64(pBytes, pGot) &&
             beToUint64(qBytes, qGot) && pGot == p && qGot == q;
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
        innerData.i32(2);
        innerData.bytes(dhPrime);
        innerData.bytes(bnPadTo(gA, 256));
        innerData.i32(static_cast<int32_t>(kNow));
        TlWriter w;
        w.constructorId(0xd0e8075cu);
        w.int128(nonce);
        w.int128(serverNonce);
        w.bytes(tmpEncrypt(innerData.data(), rng));
        return w.take();
    }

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
        (void)inner.i64();
        const Bytes gB = inner.bytes();
        ok = ok && inner.ok() && iNonce == nonce &&
             iSrvNonce == serverNonce;
        authKey = bnPadTo(bnModExp(gB, exponentA, dhPrime), 256);
        initialSalt = 0;
        for (int i = 0; i < 8; ++i)
            initialSalt |= static_cast<int64_t>(
                               static_cast<uint8_t>(newNonce[i] ^
                                                    serverNonce[i]))
                           << (8 * i);
        // new_nonce_hash1 = last 16 bytes of
        // SHA1(new_nonce || byte(1) || auth_key_aux_hash) — same
        // construction auth.cpp verifies (see test_mtproto.cpp).
        const Sha1Digest aux = sha1(authKey);
        Bytes hashInput(newNonce.begin(), newNonce.end());
        hashInput.push_back(1);
        hashInput.insert(hashInput.end(), aux.begin(), aux.begin() + 8);
        const Sha1Digest hash = sha1(hashInput);
        Int128 hash128{};
        std::memcpy(hash128.data(), hash.data() + 4, 16);
        TlWriter w;
        w.constructorId(0x3bcbf734u);
        w.int128(nonce);
        w.int128(serverNonce);
        w.int128(hash128);
        return w.take();
    }
};

// ------------------------------------------------------------ socket peer
bool readExact(int fd, uint8_t *out, size_t len) {
    size_t got = 0;
    while (got < len) {
        const ssize_t n = ::recv(fd, out + got, len - got, 0);
        if (n <= 0) return false;
        got += static_cast<size_t>(n);
    }
    return true;
}

bool writeAllFd(int fd, const uint8_t *data, size_t len) {
    size_t sent = 0;
    while (sent < len) {
        const ssize_t n = ::send(fd, data + sent, len - sent, MSG_NOSIGNAL);
        if (n <= 0) return false;
        sent += static_cast<size_t>(n);
    }
    return true;
}

struct ServerPeer {
    int fd = -1;
    Obfuscated2Stream stream;
    Bytes plainBuf;
    int64_t nextServerMsgId = (kNow << 32) | 1;
    int32_t serverSeq = 0;
    int64_t salt = 0;
    int64_t sessionId = 0;
    Bytes authKey;
    Bytes lastSentEnvelope;  // for replay case

    int64_t freshServerMsgId() {
        const int64_t id = nextServerMsgId;
        nextServerMsgId += 4;
        return id;
    }

    bool readEnvelope(Bytes &out) {
        for (;;) {
            if (plainBuf.size() >= 4) {
                size_t len = 0;
                std::string err;
                if (!parseFrameLength(plainBuf.data(), len, err))
                    return false;
                if (plainBuf.size() >= 4 + len) {
                    out.assign(plainBuf.begin() + 4,
                               plainBuf.begin() + 4 + len);
                    plainBuf.erase(plainBuf.begin(),
                                   plainBuf.begin() + 4 + len);
                    return true;
                }
            }
            uint8_t chunk[8192];
            const ssize_t n = ::recv(fd, chunk, sizeof chunk, 0);
            if (n <= 0) return false;
            Bytes plain;
            if (!stream.decrypt(chunk, static_cast<size_t>(n), plain))
                return false;
            plainBuf.insert(plainBuf.end(), plain.begin(), plain.end());
        }
    }

    bool sendEnvelope(const Bytes &envelope) {
        lastSentEnvelope = envelope;
        Bytes wire = intermediateFrame(envelope);
        Bytes enc;
        if (!stream.encrypt(wire.data(), wire.size(), enc)) return false;
        return writeAllFd(fd, enc.data(), enc.size());
    }

    // Encrypted server->client message through stage-1 framing.
    bool sendEncrypted(const Bytes &body, bool contentRelated, Lcg &rng) {
        EncryptedMessage msg;
        msg.salt = salt;
        msg.sessionId = sessionId;
        msg.msgId = freshServerMsgId();
        msg.seqNo = contentRelated ? (2 * serverSeq + 1) : (2 * serverSeq);
        if (contentRelated) serverSeq++;
        msg.body = body;
        Bytes wire;
        std::string err;
        if (!encodeEncrypted(authKey, false, msg, rng.fn(), wire, err))
            return false;
        return sendEnvelope(wire);
    }
};

std::atomic<bool> gServerOk{false};
std::atomic<int> gServerStep{0};

void serverMain(int listenFd, FakeServer *server) {
    const int fd = ::accept(listenFd, nullptr, nullptr);
    if (fd < 0) return;
    timeval tv{10, 0};
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    Lcg rng(0x5EED);
    ServerPeer peer;
    peer.fd = fd;
    bool ok = true;

    std::array<uint8_t, 64> init{};
    ok = ok && readExact(fd, init.data(), init.size());
    int16_t wireDc = 0;
    std::string err;
    ok = ok && Obfuscated2Stream::parseServerInit(init, peer.stream,
                                                  wireDc, err);
    gServerStep = 1;

    // Auth exchange over unencrypted envelopes.
    auto authRound = [&](auto handler) {
        Bytes env;
        if (!peer.readEnvelope(env)) return false;
        int64_t msgId = 0;
        Bytes body;
        if (!decodeUnencrypted(env, msgId, body, err)) return false;
        bool hok = false;
        const Bytes reply = handler(body, hok);
        if (!hok) return false;
        return peer.sendEnvelope(
            encodeUnencrypted(peer.freshServerMsgId(), reply));
    };
    ok = ok && authRound([&](const Bytes &b, bool &h) {
             return server->handleReqPq(b, h);
         });
    ok = ok && authRound([&](const Bytes &b, bool &h) {
             return server->handleReqDh(b, rng, h);
         });
    ok = ok && authRound([&](const Bytes &b, bool &h) {
             return server->handleSetClientDh(b, h);
         });
    peer.authKey = server->authKey;
    peer.salt = server->initialSalt;
    gServerStep = 2;

    // Encrypted ping -> pong.
    Bytes env;
    EncryptedMessage in;
    ok = ok && peer.readEnvelope(env);
    ok = ok && decodeEncrypted(peer.authKey, true, env, in, err);
    peer.sessionId = in.sessionId;
    {
        TlReader r(in.body);
        ok = ok && r.expectConstructor(kPingId);
        const int64_t pingId = r.i64();
        TlWriter w;
        w.constructorId(kPongId);
        w.i64(in.msgId);
        w.i64(pingId);
        ok = ok && peer.sendEncrypted(w.take(), true, rng);
    }
    gServerStep = 3;

    // Encrypted rpc (unknown ctor body) -> container(rpc_result,
    // msgs_ack).
    ok = ok && peer.readEnvelope(env);
    ok = ok && decodeEncrypted(peer.authKey, true, env, in, err);
    {
        TlWriter result;
        result.constructorId(kRpcResultId);
        result.i64(in.msgId);
        TlWriter innerObj;
        innerObj.constructorId(0x12345678u);
        innerObj.i32(42);
        result.raw(innerObj.data());
        TlWriter ack;
        ack.constructorId(kMsgsAckId);
        ack.vectorHeader(1);
        ack.i64(in.msgId);
        const Bytes resultBytes = result.take();
        const Bytes ackBytes = ack.take();
        TlWriter container;
        container.constructorId(kMsgContainerId);
        container.i32(2);
        auto putInner = [&](const Bytes &body, bool content) {
            container.i64(peer.freshServerMsgId());
            container.i32(content ? (2 * peer.serverSeq + 1)
                                  : (2 * peer.serverSeq));
            if (content) peer.serverSeq++;
            container.i32(static_cast<int32_t>(body.size()));
            container.raw(body);
        };
        putInner(resultBytes, true);
        putInner(ackBytes, false);
        ok = ok && peer.sendEncrypted(container.take(), false, rng);
    }
    gServerStep = 4;

    // Next rpc -> bad_server_salt with a rotated salt; the client
    // resends, server acks the resend.
    ok = ok && peer.readEnvelope(env);
    ok = ok && decodeEncrypted(peer.authKey, true, env, in, err);
    const int64_t rotatedSalt = peer.salt ^ 0x5a5a5a5a5a5a5a5aLL;
    {
        TlWriter w;
        w.constructorId(kBadServerSaltId);
        w.i64(in.msgId);
        w.i32(in.seqNo);
        w.i32(48);
        w.i64(rotatedSalt);
        ok = ok && peer.sendEncrypted(w.take(), false, rng);
    }
    peer.salt = rotatedSalt;
    ok = ok && peer.readEnvelope(env);
    EncryptedMessage resent;
    ok = ok && decodeEncrypted(peer.authKey, true, env, resent, err);
    ok = ok && resent.salt == rotatedSalt;
    {
        TlWriter ack;
        ack.constructorId(kMsgsAckId);
        ack.vectorHeader(1);
        ack.i64(resent.msgId);
        ok = ok && peer.sendEncrypted(ack.take(), false, rng);
    }
    gServerStep = 5;

    // Tamper case: valid envelope with one flipped byte.
    {
        TlWriter w;
        w.constructorId(kPongId);
        w.i64(0);
        w.i64(777);
        EncryptedMessage msg;
        msg.salt = peer.salt;
        msg.sessionId = peer.sessionId;
        msg.msgId = peer.freshServerMsgId();
        msg.seqNo = 2 * peer.serverSeq + 1;
        peer.serverSeq++;
        msg.body = w.take();
        Bytes wire;
        ok = ok && encodeEncrypted(peer.authKey, false, msg, rng.fn(),
                                   wire, err);
        wire[wire.size() / 2] ^= 0xFF;
        ok = ok && peer.sendEnvelope(wire);
    }
    // Replay case: resend the ack envelope verbatim.
    ok = ok && peer.sendEnvelope(peer.lastSentEnvelope);
    gServerStep = 6;

    gServerOk = ok;
    ::close(fd);
}

bool hasEvent(const std::vector<SessionEvent> &events,
              SessionEventType type) {
    for (const auto &e : events)
        if (e.type == type) return true;
    return false;
}

const SessionEvent *findEvent(const std::vector<SessionEvent> &events,
                              SessionEventType type) {
    for (const auto &e : events)
        if (e.type == type) return &e;
    return nullptr;
}

}  // namespace

int main() {
    FakeServer server;
    CHECK(server.makeRsaKey());
    Lcg rng(0xC0FFEE);
    rng.fill(server.serverNonce.data(), server.serverNonce.size());

    const int listenFd = ::socket(AF_INET, SOCK_STREAM, 0);
    CHECK(listenFd >= 0);
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    addr.sin_port = 0;
    CHECK(::bind(listenFd, reinterpret_cast<sockaddr *>(&addr),
                 sizeof addr) == 0);
    CHECK(::listen(listenFd, 1) == 0);
    socklen_t addrLen = sizeof addr;
    CHECK(::getsockname(listenFd, reinterpret_cast<sockaddr *>(&addr),
                        &addrLen) == 0);
    const uint16_t port = ntohs(addr.sin_port);

    std::thread serverThread(serverMain, listenFd, &server);

    DcEndpoint endpoint;
    endpoint.dcId = 2;
    endpoint.host = "127.0.0.1";
    endpoint.port = port;
    TcpTransport transport(endpoint, TcpFraming::Obfuscated2, rng.fn());
    std::string error;
    CHECK(transport.connect(5000, error));
    CHECK(transport.isLive());

    auto sendUnencrypted = [&](const Bytes &body) {
        return transport.send(
            encodeUnencrypted(makeMsgId(kNow, 0), body), error);
    };
    auto recvUnencrypted = [&](Bytes &bodyOut) {
        Bytes env;
        if (!transport.recvWithTimeout(env, 5000, error)) return false;
        int64_t msgId = 0;
        return decodeUnencrypted(env, msgId, bodyOut, error);
    };

    // Full auth exchange over the real socket.
    AuthKeyExchange client;
    Int128 nonce{};
    rng.fill(nonce.data(), nonce.size());
    CHECK(sendUnencrypted(client.buildReqPqMulti(nonce)));
    Bytes reply;
    CHECK(recvUnencrypted(reply));
    CHECK(client.parseResPq(reply, error));
    Int256 newNonce{};
    rng.fill(newNonce.data(), newNonce.size());
    Bytes reqDh;
    CHECK(client.buildReqDhParams(newNonce, server.fingerprint,
                                  server.modulus, server.exponent,
                                  rng.fn(), reqDh, error));
    CHECK(sendUnencrypted(reqDh));
    CHECK(recvUnencrypted(reply));
    CHECK(client.parseServerDhParams(reply, error));
    Bytes bRandom(64);
    rng.fill(bRandom.data(), bRandom.size());
    Bytes setClient;
    CHECK(client.buildSetClientDhParams(bRandom, 0, rng.fn(), setClient,
                                        error));
    CHECK(sendUnencrypted(setClient));
    CHECK(recvUnencrypted(reply));
    CHECK(client.parseDhGenAnswer(reply, error) == DhGenResult::Ok);
    CHECK(client.authKey().size() == 256);
    CHECK(client.authKey() == server.authKey);
    CHECK(client.initialServerSalt() == server.initialSalt);

    // Session layer over the same transport.
    SessionClock clock;
    clock.unixSeconds = [] { return kNow; };
    clock.fraction = [] { return 0u; };
    MtprotoSessionLayer session(client.authKey(),
                                client.initialServerSalt(), 0, clock,
                                rng.fn());
    auto sendBody = [&](const Bytes &body, bool content) {
        Bytes wire;
        return session.encodeOutgoing(body, content, wire, error) &&
               transport.send(wire, error);
    };
    auto recvEvents = [&]() {
        Bytes env;
        if (!transport.recvWithTimeout(env, 5000, error))
            return std::vector<SessionEvent>{};
        return session.decodeIncoming(env);
    };

    // Ping -> pong.
    CHECK(sendBody(MtprotoSessionLayer::buildPing(424242), true));
    auto events = recvEvents();
    const SessionEvent *pong = findEvent(events, SessionEventType::Pong);
    CHECK(pong != nullptr);
    CHECK(pong && pong->pingId == 424242);

    // RPC -> container(rpc_result + msgs_ack), pending cleared.
    TlWriter rpc;
    rpc.constructorId(0x12345678u);
    rpc.i32(7);
    const Bytes rpcBody = rpc.take();
    CHECK(sendBody(rpcBody, true));
    CHECK(session.pending().size() == 2);  // ping + rpc
    events = recvEvents();
    CHECK(hasEvent(events, SessionEventType::MsgContainer));
    const SessionEvent *result =
        findEvent(events, SessionEventType::RpcResult);
    CHECK(result != nullptr);
    CHECK(hasEvent(events, SessionEventType::MsgsAck));
    CHECK(session.pending().size() == 1);  // rpc cleared by result

    // Salt rotation: next rpc gets bad_server_salt, session adopts
    // the new salt and marks the rpc resend-needed; resend is acked.
    const int64_t saltBefore = session.currentSalt();
    CHECK(sendBody(rpcBody, true));
    events = recvEvents();
    const SessionEvent *badSalt =
        findEvent(events, SessionEventType::BadServerSalt);
    CHECK(badSalt != nullptr);
    CHECK(session.currentSalt() != saltBefore);
    CHECK(!session.resendNeeded().empty());
    const int64_t resendId = session.resendNeeded().back();
    CHECK(session.isPending(resendId));
    CHECK(sendBody(session.pending().at(resendId).body, true));
    events = recvEvents();
    CHECK(hasEvent(events, SessionEventType::MsgsAck));

    // Tampered envelope -> Error event, body not dispatched.
    events = recvEvents();
    CHECK(hasEvent(events, SessionEventType::Error));
    CHECK(!hasEvent(events, SessionEventType::Pong));

    // Replayed envelope -> Error event (replay rejection).
    events = recvEvents();
    CHECK(hasEvent(events, SessionEventType::Error));

    transport.close();
    serverThread.join();
    ::close(listenFd);
    CHECK(gServerOk.load());
    CHECK(gServerStep.load() == 6);

    std::printf("%s: %d checks, %d failures\n",
                failures == 0 ? "PASS" : "FAIL", checks, failures);
    return failures == 0 ? 0 : 1;
}
