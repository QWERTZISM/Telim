// Telim MTProto stage 2 (worker A) tests: TCP socket transport
// (intermediate + obfuscated2) against a fake-server peer on
// 127.0.0.1 only. No live Telegram connection, no credentials, no
// production DC addresses. Standalone main with its own checks
// counter; coordinator wires CMake.
// Compile: g++ -std=c++17 -Wall -Wextra -I src
//          tests/test_mtproto2_a.cpp src/mtproto/tcp_transport.cpp
//          src/mtproto/tl.cpp src/mtproto/crypto.cpp -lcrypto
//          -o /tmp/test_mt2a

#include <array>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include <arpa/inet.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

#include "mtproto/tcp_transport.h"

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

// Deterministic randomness for tests (LCG, same shape as
// test_mtproto.cpp).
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

Bytes pattern(size_t len, uint8_t seed) {
    Bytes b(len);
    for (size_t i = 0; i < len; ++i) {
        b[i] = static_cast<uint8_t>(seed + i * 31 + (i >> 8));
    }
    return b;
}

// Fake-server peer: a plain POSIX listener on 127.0.0.1 with an
// ephemeral port. Single-threaded interleaving is enough: the
// listen backlog completes the client's connect() before accept(),
// and socket buffers hold each side's writes until the other reads.
struct FakeServer {
    int listenFd = -1;
    int connFd = -1;
    uint16_t port = 0;

    bool listen() {
        listenFd = ::socket(AF_INET, SOCK_STREAM, 0);
        if (listenFd < 0) return false;
        sockaddr_in addr{};
        addr.sin_family = AF_INET;
        addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        addr.sin_port = 0;
        if (::bind(listenFd, reinterpret_cast<sockaddr *>(&addr),
                   sizeof(addr)) != 0 ||
            ::listen(listenFd, 4) != 0) {
            return false;
        }
        socklen_t len = sizeof(addr);
        if (::getsockname(listenFd, reinterpret_cast<sockaddr *>(&addr),
                          &len) != 0) {
            return false;
        }
        port = ntohs(addr.sin_port);
        return port != 0;
    }

    bool acceptConn() {
        pollfd pfd{};
        pfd.fd = listenFd;
        pfd.events = POLLIN;
        if (::poll(&pfd, 1, 5000) <= 0) return false;
        connFd = ::accept(listenFd, nullptr, nullptr);
        return connFd >= 0;
    }

    bool readExact(uint8_t *out, size_t len) {
        size_t done = 0;
        while (done < len) {
            pollfd pfd{};
            pfd.fd = connFd;
            pfd.events = POLLIN;
            if (::poll(&pfd, 1, 5000) <= 0) return false;
            const ssize_t n = ::recv(connFd, out + done, len - done, 0);
            if (n <= 0) return false;
            done += static_cast<size_t>(n);
        }
        return true;
    }

    bool writeAll(const uint8_t *data, size_t len) {
        size_t done = 0;
        while (done < len) {
            const ssize_t n =
                ::send(connFd, data + done, len - done, MSG_NOSIGNAL);
            if (n <= 0) return false;
            done += static_cast<size_t>(n);
        }
        return true;
    }
    bool writeAll(const Bytes &b) { return writeAll(b.data(), b.size()); }

    // Read one intermediate-framed envelope (plaintext).
    bool readFrame(Bytes &envelope) {
        uint8_t prefix[4];
        if (!readExact(prefix, 4)) return false;
        size_t len = 0;
        std::string error;
        if (!parseFrameLength(prefix, len, error)) return false;
        envelope.assign(len, 0);
        return readExact(envelope.data(), len);
    }

    ~FakeServer() {
        if (connFd >= 0) ::close(connFd);
        if (listenFd >= 0) ::close(listenFd);
    }
};

DcEndpoint loopbackEndpoint(uint16_t port, int dcId = 2, bool testDc = false) {
    DcEndpoint ep;
    ep.dcId = dcId;
    ep.host = "127.0.0.1";
    ep.port = port;
    ep.testDc = testDc;
    return ep;
}

// ---------------------------------------------------------- pure units

void testPureFraming() {
    const Bytes env = pattern(10, 7);
    const Bytes frame = intermediateFrame(env);
    CHECK(frame.size() == 14);
    CHECK(frame[0] == 10 && frame[1] == 0 && frame[2] == 0 && frame[3] == 0);
    CHECK(std::memcmp(frame.data() + 4, env.data(), env.size()) == 0);

    size_t len = 0;
    std::string error;
    const uint8_t okPrefix[4] = {0x00, 0x01, 0x00, 0x00};  // 256
    CHECK(parseFrameLength(okPrefix, len, error));
    CHECK(len == 256);
    const uint8_t zeroPrefix[4] = {0, 0, 0, 0};
    CHECK(!parseFrameLength(zeroPrefix, len, error));
    const uint32_t oversize = static_cast<uint32_t>(kMaxFrameSize) + 1;
    const uint8_t bigPrefix[4] = {
        static_cast<uint8_t>(oversize), static_cast<uint8_t>(oversize >> 8),
        static_cast<uint8_t>(oversize >> 16),
        static_cast<uint8_t>(oversize >> 24)};
    CHECK(!parseFrameLength(bigPrefix, len, error));
    CHECK(error.find("exceeds max frame size") != std::string::npos);
    const uint8_t negativePrefix[4] = {0xff, 0xff, 0xff, 0xff};
    CHECK(!parseFrameLength(negativePrefix, len, error));
}

void testForbiddenPatterns() {
    std::array<uint8_t, 64> init{};
    Lcg lcg(42);
    // Draw until allowed, as a baseline.
    do {
        lcg.fill(init.data(), init.size());
    } while (obfuscated2InitForbidden(init.data()));
    CHECK(!obfuscated2InitForbidden(init.data()));

    std::array<uint8_t, 64> bad = init;
    bad[0] = 0xef;
    CHECK(obfuscated2InitForbidden(bad.data()));

    // Each forbidden first-word value, stored little-endian.
    const uint32_t forbiddenWords[] = {0x44414548u, 0x54534f50u, 0x20544547u,
                                       0x4954504fu, 0xddddddddu, 0xeeeeeeeeu};
    for (uint32_t word : forbiddenWords) {
        bad = init;
        bad[0] = static_cast<uint8_t>(word);
        bad[1] = static_cast<uint8_t>(word >> 8);
        bad[2] = static_cast<uint8_t>(word >> 16);
        bad[3] = static_cast<uint8_t>(word >> 24);
        CHECK(obfuscated2InitForbidden(bad.data()));
    }
    // Sanity: "HEAD" on the wire is the 0x44414548 case.
    bad = init;
    std::memcpy(bad.data(), "HEAD", 4);
    CHECK(obfuscated2InitForbidden(bad.data()));

    bad = init;
    bad[4] = bad[5] = bad[6] = bad[7] = 0;
    CHECK(obfuscated2InitForbidden(bad.data()));
}

void testObfuscatedRegeneration() {
    // Scripted random: first draw forbidden (0xef first byte),
    // second draw allowed. makeClient must skip the first.
    int draws = 0;
    Lcg lcg(1234);
    RandomFill scripted = [&](uint8_t *out, size_t len) {
        draws++;
        lcg.fill(out, len);
        if (draws == 1) out[0] = 0xef;
    };
    std::array<uint8_t, 64> wireInit{};
    Obfuscated2Stream client;
    std::string error;
    CHECK(Obfuscated2Stream::makeClient(scripted, 2, wireInit, client, error));
    CHECK(draws >= 2);
    CHECK(wireInit[0] != 0xef);
    CHECK(!obfuscated2InitForbidden(wireInit.data()));
    CHECK(client.ready());

    // Server parse recovers dc id and verifies the tag.
    Obfuscated2Stream server;
    int16_t wireDcId = 0;
    CHECK(Obfuscated2Stream::parseServerInit(wireInit, server, wireDcId,
                                             error));
    CHECK(wireDcId == 2);
    CHECK(server.ready());

    // Chunked client->server stream equals one-shot, and the
    // server decrypts it back (CTR counter continuity).
    const Bytes plain = pattern(1000, 3);
    Bytes cipher;
    CHECK(client.encrypt(plain.data(), 1, cipher));
    Bytes rest;
    CHECK(client.encrypt(plain.data() + 1, plain.size() - 1, rest));
    cipher.insert(cipher.end(), rest.begin(), rest.end());
    CHECK(cipher != plain);
    Bytes back;
    CHECK(server.decrypt(cipher.data(), 7, back));
    Bytes backRest;
    CHECK(server.decrypt(cipher.data() + 7, cipher.size() - 7, backRest));
    back.insert(back.end(), backRest.begin(), backRest.end());
    CHECK(back == plain);

    // Server->client direction (fresh counter both sides).
    const Bytes reply = pattern(333, 9);
    Bytes replyCipher;
    CHECK(server.encrypt(reply.data(), reply.size(), replyCipher));
    Bytes replyBack;
    CHECK(client.decrypt(replyCipher.data(), replyCipher.size(), replyBack));
    CHECK(replyBack == reply);

    // Negative (test DC) wire dc id round-trips.
    Lcg lcg2(777);
    CHECK(Obfuscated2Stream::makeClient(lcg2.fn(), -4, wireInit, client,
                                        error));
    CHECK(Obfuscated2Stream::parseServerInit(wireInit, server, wireDcId,
                                             error));
    CHECK(wireDcId == -4);

    // A forbidden wire init is rejected server-side.
    wireInit[0] = 0xef;
    CHECK(!Obfuscated2Stream::parseServerInit(wireInit, server, wireDcId,
                                              error));

    // A random source that never produces an allowed init fails
    // cleanly instead of looping forever.
    RandomFill alwaysBad = [](uint8_t *out, size_t len) {
        std::memset(out, 0xef, len);
    };
    CHECK(!Obfuscated2Stream::makeClient(alwaysBad, 2, wireInit, client,
                                         error));
}

// ------------------------------------------------------- socket tests

void testUnconfiguredRefused() {
    std::string error;
    TcpTransport noEndpoint(DcEndpoint{});
    CHECK(!noEndpoint.connect(1000, error));
    CHECK(error.find("unconfigured") != std::string::npos);
    CHECK(!noEndpoint.isLive());

    DcEndpoint hostOnly;
    hostOnly.host = "127.0.0.1";  // port still 0
    TcpTransport noPort(hostOnly, TcpFraming::Intermediate);
    CHECK(!noPort.connect(1000, error));
    CHECK(!noPort.isLive());

    // send/recv before connect fail cleanly.
    Bytes env = pattern(4, 1);
    CHECK(!noEndpoint.send(env, error));
    Bytes out;
    CHECK(!noEndpoint.recv(out, error));
}

void testIntermediateRoundTrip() {
    FakeServer server;
    CHECK(server.listen());
    Lcg lcg(99);
    TcpTransport client(loopbackEndpoint(server.port),
                        TcpFraming::Intermediate, lcg.fn());
    std::string error;
    CHECK(client.connect(5000, error));
    CHECK(client.isLive());
    CHECK(server.acceptConn());

    // Init tag arrives first, exactly 0xeeeeeeee.
    uint8_t tag[4] = {0, 0, 0, 0};
    CHECK(server.readExact(tag, 4));
    CHECK(std::memcmp(tag, kIntermediateTag.data(), 4) == 0);

    // Client -> server, two envelopes back to back (coalesced on
    // the wire as far as the server's reads are concerned).
    const Bytes env1 = pattern(64, 5);
    const Bytes env2 = pattern(5000, 6);
    CHECK(client.send(env1, error));
    CHECK(client.send(env2, error));
    Bytes got;
    CHECK(server.readFrame(got));
    CHECK(got == env1);
    CHECK(server.readFrame(got));
    CHECK(got == env2);

    // Server -> client, fragmented: a large envelope written
    // byte-by-byte for the first stretch, then in small chunks,
    // so the client's reassembly buffer does real work across
    // multiple recv() calls.
    const Bytes big = pattern(200 * 1024, 11);
    const Bytes bigFrame = intermediateFrame(big);
    bool wrote = true;
    for (size_t i = 0; i < 128 && wrote; ++i) {
        wrote = server.writeAll(bigFrame.data() + i, 1);
    }
    for (size_t off = 128; off < bigFrame.size() && wrote;) {
        const size_t chunk = std::min<size_t>(997, bigFrame.size() - off);
        wrote = server.writeAll(bigFrame.data() + off, chunk);
        off += chunk;
    }
    CHECK(wrote);
    Bytes received;
    CHECK(client.recvWithTimeout(received, 5000, error));
    CHECK(received == big);

    // Two envelopes coalesced in a single server write: the second
    // must come out of the client's reassembly buffer.
    const Bytes envA = pattern(40, 21);
    const Bytes envB = pattern(41, 22);
    Bytes both = intermediateFrame(envA);
    const Bytes frameB = intermediateFrame(envB);
    both.insert(both.end(), frameB.begin(), frameB.end());
    CHECK(server.writeAll(both));
    CHECK(client.recvWithTimeout(received, 5000, error));
    CHECK(received == envA);
    CHECK(client.recvWithTimeout(received, 5000, error));
    CHECK(received == envB);
    CHECK(client.isLive());
    client.close();
    CHECK(!client.isLive());
}

void testObfuscatedRoundTrip() {
    FakeServer server;
    CHECK(server.listen());
    Lcg lcg(2024);
    // testDc=true, dcId=4 -> wire dc id must be -4.
    TcpTransport client(loopbackEndpoint(server.port, 4, true),
                        TcpFraming::Obfuscated2, lcg.fn());
    std::string error;
    CHECK(client.connect(5000, error));
    CHECK(client.isLive());
    CHECK(server.acceptConn());

    // Server parses the 64-byte init and derives swapped keys.
    std::array<uint8_t, 64> wireInit{};
    CHECK(server.readExact(wireInit.data(), wireInit.size()));
    CHECK(!obfuscated2InitForbidden(wireInit.data()));
    Obfuscated2Stream serverStream;
    int16_t wireDcId = 0;
    CHECK(Obfuscated2Stream::parseServerInit(wireInit, serverStream,
                                             wireDcId, error));
    CHECK(wireDcId == -4);

    // Client sends an envelope; server decrypts the length prefix
    // first, then the payload, in stream order.
    const Bytes env = pattern(1234, 33);
    CHECK(client.send(env, error));
    uint8_t encPrefix[4];
    CHECK(server.readExact(encPrefix, 4));
    CHECK(serverStream.decryptInPlace(encPrefix, 4));
    size_t len = 0;
    CHECK(parseFrameLength(encPrefix, len, error));
    CHECK(len == env.size());
    Bytes payload(len);
    CHECK(server.readExact(payload.data(), payload.size()));
    CHECK(serverStream.decryptInPlace(payload.data(), payload.size()));
    CHECK(payload == env);

    // Server echoes two envelopes, encrypted, coalesced in one
    // write; client decrypts + reassembles both.
    Bytes echo = intermediateFrame(env);
    const Bytes env2 = pattern(17, 44);
    const Bytes frame2 = intermediateFrame(env2);
    echo.insert(echo.end(), frame2.begin(), frame2.end());
    CHECK(serverStream.encryptInPlace(echo.data(), echo.size()));
    // Fragment the echo write too.
    bool wrote = true;
    for (size_t off = 0; off < echo.size() && wrote;) {
        const size_t chunk = std::min<size_t>(13, echo.size() - off);
        wrote = server.writeAll(echo.data() + off, chunk);
        off += chunk;
    }
    CHECK(wrote);
    Bytes received;
    CHECK(client.recvWithTimeout(received, 5000, error));
    CHECK(received == env);
    CHECK(client.recvWithTimeout(received, 5000, error));
    CHECK(received == env2);
    CHECK(client.isLive());
    client.close();
}

void testOversizeFrame() {
    FakeServer server;
    CHECK(server.listen());
    Lcg lcg(55);
    TcpTransport client(loopbackEndpoint(server.port),
                        TcpFraming::Intermediate, lcg.fn());
    std::string error;
    CHECK(client.connect(5000, error));
    CHECK(server.acceptConn());
    uint8_t tag[4];
    CHECK(server.readExact(tag, 4));

    // Sending an oversize envelope is refused locally and does not
    // kill the connection (nothing was written/encrypted).
    const Bytes huge(kMaxFrameSize + 1, 0xab);
    CHECK(!client.send(huge, error));
    CHECK(error.find("exceeds max frame size") != std::string::npos);
    CHECK(client.isLive());
    const Bytes small = pattern(8, 1);
    CHECK(client.send(small, error));
    Bytes got;
    CHECK(server.readFrame(got));
    CHECK(got == small);

    // A peer announcing an oversize frame is a protocol error:
    // recv fails and the connection is closed.
    const uint32_t oversize = static_cast<uint32_t>(kMaxFrameSize) + 1;
    const uint8_t prefix[4] = {static_cast<uint8_t>(oversize),
                               static_cast<uint8_t>(oversize >> 8),
                               static_cast<uint8_t>(oversize >> 16),
                               static_cast<uint8_t>(oversize >> 24)};
    CHECK(server.writeAll(prefix, 4));
    Bytes received;
    CHECK(!client.recvWithTimeout(received, 5000, error));
    CHECK(error.find("exceeds max frame size") != std::string::npos);
    CHECK(!client.isLive());
}

void testRecvTimeout() {
    FakeServer server;
    CHECK(server.listen());
    Lcg lcg(66);
    TcpTransport client(loopbackEndpoint(server.port),
                        TcpFraming::Intermediate, lcg.fn());
    std::string error;
    CHECK(client.connect(5000, error));
    CHECK(server.acceptConn());
    uint8_t tag[4];
    CHECK(server.readExact(tag, 4));

    // Nothing to read: clean timeout, connection stays live.
    Bytes received;
    CHECK(!client.recvWithTimeout(received, 150, error));
    CHECK(client.lastRecvTimedOut());
    CHECK(error.find("timed out") != std::string::npos);
    CHECK(client.isLive());

    // Partial frame, then timeout mid-frame: the partial bytes
    // must stay buffered and the next recv completes the frame.
    const Bytes env = pattern(100, 77);
    const Bytes frame = intermediateFrame(env);
    CHECK(server.writeAll(frame.data(), 10));
    CHECK(!client.recvWithTimeout(received, 150, error));
    CHECK(client.lastRecvTimedOut());
    CHECK(client.isLive());
    CHECK(server.writeAll(frame.data() + 10, frame.size() - 10));
    CHECK(client.recvWithTimeout(received, 5000, error));
    CHECK(received == env);
    CHECK(!client.lastRecvTimedOut());
    client.close();
}

void testConnectRefusedAndEof() {
    // Grab a port, then close the listener so connect is refused.
    uint16_t deadPort = 0;
    {
        FakeServer server;
        CHECK(server.listen());
        deadPort = server.port;
    }
    Lcg lcg(88);
    TcpTransport client(loopbackEndpoint(deadPort),
                        TcpFraming::Intermediate, lcg.fn());
    std::string error;
    CHECK(!client.connect(3000, error));
    CHECK(!error.empty());
    CHECK(!client.isLive());

    // Peer closes cleanly: recv reports it and goes not-live.
    FakeServer server;
    CHECK(server.listen());
    TcpTransport client2(loopbackEndpoint(server.port),
                         TcpFraming::Intermediate, lcg.fn());
    CHECK(client2.connect(5000, error));
    CHECK(server.acceptConn());
    uint8_t tag[4];
    CHECK(server.readExact(tag, 4));
    ::close(server.connFd);
    server.connFd = -1;
    Bytes received;
    CHECK(!client2.recvWithTimeout(received, 5000, error));
    CHECK(error.find("closed by peer") != std::string::npos);
    CHECK(!client2.isLive());
}

}  // namespace

int main() {
    testPureFraming();
    testForbiddenPatterns();
    testObfuscatedRegeneration();
    testUnconfiguredRefused();
    testIntermediateRoundTrip();
    testObfuscatedRoundTrip();
    testOversizeFrame();
    testRecvTimeout();
    testConnectRefusedAndEof();
    std::printf("%s: %d checks, %d failures\n",
                failures == 0 ? "PASS" : "FAIL", checks, failures);
    return failures == 0 ? 0 : 1;
}
