// Telim — MTProto stage 2 (worker A): TCP socket transport with
// intermediate and obfuscated2 transport framing.
//
// Fresh implementation from the public MTProto transport
// documentation (core.telegram.org/mtproto/mtproto-transports).
// No tdesktop/TDLib code copied (behaviour reference only).
//
// Framing implemented here (the MTProto envelope itself —
// encrypted or unencrypted, see framing.h — is opaque bytes to
// this layer):
//   * Intermediate: client sends the 4-byte tag 0xeeeeeeee once,
//     then every envelope as int32 little-endian length + payload.
//     (The quick-ack high-bit variant is NOT implemented; a length
//     with the high bit set is rejected as oversize/invalid.)
//   * Obfuscated2 (intermediate variant): client sends a 64-byte
//     init payload, then the same length-prefixed stream, all
//     AES-256-CTR encrypted. Init layout per the public spec:
//       bytes  0.. 8   random (subject to the forbidden-pattern
//                      rules in obfuscated2InitForbidden() below)
//       bytes  8..40   encrypt key (client -> server)
//       bytes 40..56   encrypt IV  (client -> server)
//       bytes 56..60   protocol tag 0xeeeeeeee (intermediate)
//       bytes 60..62   dc id, int16 little-endian (negative for
//                      test DCs — see DcEndpoint::testDc)
//       bytes 62..64   random
//     The decrypt key/IV (server -> client) come from the reversed
//     init: dec_key = reverse(init)[8..40],
//     dec_iv = reverse(init)[40..56]. The init is encrypted with
//     the encrypt cipher as a whole, then the first 56 bytes on
//     the wire are replaced by the plaintext init (so the server
//     can derive the keys); bytes 56..64 go out encrypted, and
//     the encrypt CTR counter has advanced by 64 bytes before the
//     first framed envelope. The server->client stream starts at
//     counter offset 0 (no init is sent in that direction).
//
// UNVERIFIED against a live Telegram server — all of it: the
// obfuscated2 init layout and dc-id sign convention, the
// forbidden-pattern list, intermediate tag/length framing, and
// CTR counter handling are implemented from the public spec and
// tested only against a loopback fake-server peer in
// tests/test_mtproto2_a.cpp. No production DC endpoints are
// hardcoded anywhere in this file: an endpoint must be configured
// explicitly (DcEndpoint), and connect() refuses an unconfigured
// one. Nothing here has ever connected to a Telegram DC, and the
// UI stubs stay gated elsewhere until a later stage wires a
// session on top of this transport.

#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>

#include "mtproto/crypto.h"
#include "mtproto/tl.h"
#include "mtproto/transport.h"

// Forward declaration so the header does not pull in OpenSSL.
struct evp_cipher_ctx_st;

namespace telim::mtproto {

// One Telegram DC endpoint, supplied by configuration — never
// hardcoded. Default-constructed = unconfigured (empty host,
// port 0); TcpTransport::connect() refuses it honestly instead of
// guessing a production address. `testDc` only affects the
// obfuscated2 init dc-id sign (negative on the wire, UNVERIFIED)
// and is carried here so a future session layer can keep test and
// production endpoints apart.
struct DcEndpoint {
    int dcId = 0;
    std::string host;
    uint16_t port = 0;
    bool testDc = false;

    bool configured() const { return !host.empty() && port != 0; }
};

enum class TcpFraming {
    Intermediate,
    Obfuscated2,
};

// Hard cap on one framed envelope, both directions. A peer
// announcing more is a protocol error (stream desynchronised):
// recv() fails and the connection is closed.
constexpr size_t kMaxFrameSize = 16u * 1024u * 1024u;  // 16 MiB

// Intermediate init tag, sent once by the client (also the
// obfuscated2 protocol tag at init bytes 56..60).
constexpr std::array<uint8_t, 4> kIntermediateTag = {0xee, 0xee, 0xee, 0xee};

// Pure framing helper (exported for tests / fake-server peers):
// int32 little-endian length prefix + envelope. Does NOT include
// the one-time intermediate init tag. Caller must have checked
// envelope.size() <= kMaxFrameSize.
Bytes intermediateFrame(const Bytes &envelope);

// Validate a 4-byte little-endian frame length prefix. On success
// `lenOut` is the payload length (1..kMaxFrameSize); zero,
// negative (incl. the unimplemented quick-ack high bit) and
// oversize lengths fail with a descriptive `error`.
bool parseFrameLength(const uint8_t prefix[4], size_t &lenOut,
                      std::string &error);

// Obfuscated2 forbidden-init rules (public spec): the random init
// must be regenerated when
//   * the first byte is 0xef, or
//   * the first four bytes, as a little-endian uint32, equal
//     0x44414548 ("HEAD"), 0x54534f50 ("POST"), 0x20544547
//     ("GET "), 0x4954504f ("OPTI"), 0xdddddddd or 0xeeeeeeee
//     (so the stream cannot be mistaken for HTTP or for a plain
//     abridged/intermediate/padded transport), or
//   * the second four bytes, as a little-endian uint32, are zero.
// Only the first 8 bytes are examined. UNVERIFIED vs live server.
bool obfuscated2InitForbidden(const uint8_t init[64]);

// One obfuscated2 AES-256-CTR stream pair (encrypt + decrypt
// directions with independent counters). Move-only; a
// default-constructed stream is uninitialised and its
// encrypt/decrypt fail until makeClient()/parseServerInit()
// fills it. Chunk boundaries do not matter: encrypting in pieces
// produces the same byte stream as encrypting at once.
class Obfuscated2Stream {
public:
    Obfuscated2Stream();
    ~Obfuscated2Stream();
    Obfuscated2Stream(const Obfuscated2Stream &) = delete;
    Obfuscated2Stream &operator=(const Obfuscated2Stream &) = delete;
    Obfuscated2Stream(Obfuscated2Stream &&other) noexcept;
    Obfuscated2Stream &operator=(Obfuscated2Stream &&other) noexcept;

    bool ready() const { return encCtx_ != nullptr && decCtx_ != nullptr; }

    // Client side: draw a 64-byte init from `random` (regenerating
    // while obfuscated2InitForbidden(), at most 1024 attempts),
    // stamp the intermediate tag and `wireDcId` (already signed:
    // negative for test DCs) into bytes 56..62, and produce the
    // 64 wire bytes to send (first 56 plaintext, last 8 encrypted)
    // plus a stream whose encrypt counter has advanced past the
    // init and whose decrypt counter is fresh.
    static bool makeClient(const RandomFill &random, int16_t wireDcId,
                           std::array<uint8_t, 64> &wireInitOut,
                           Obfuscated2Stream &streamOut,
                           std::string &error);

    // Server side (for tests / fake-server peers; Telim is a
    // client): parse a received 64-byte wire init, derive the
    // swapped keys, decrypt the init to verify the intermediate
    // tag and recover the wire dc id. The resulting stream's
    // decrypt counter has advanced past the init; its encrypt
    // counter is fresh. Rejects forbidden-pattern inits and a
    // wrong protocol tag.
    static bool parseServerInit(const std::array<uint8_t, 64> &wireInit,
                                Obfuscated2Stream &streamOut,
                                int16_t &wireDcIdOut, std::string &error);

    bool encrypt(const uint8_t *data, size_t len, Bytes &out);
    bool decrypt(const uint8_t *data, size_t len, Bytes &out);
    bool encryptInPlace(uint8_t *data, size_t len);
    bool decryptInPlace(uint8_t *data, size_t len);

private:
    bool initCiphers(const uint8_t encKey[32], const uint8_t encIv[16],
                     const uint8_t decKey[32], const uint8_t decIv[16]);
    std::unique_ptr<evp_cipher_ctx_st, void (*)(evp_cipher_ctx_st *)> encCtx_;
    std::unique_ptr<evp_cipher_ctx_st, void (*)(evp_cipher_ctx_st *)> decCtx_;
};

// TCP client transport. Nonblocking socket internally; connect,
// send and recv take millisecond timeouts and drive the socket
// with poll() against a deadline. recv() reassembles partial
// frames across calls: a timeout leaves any partial frame
// buffered and the connection live, so the next recv() resumes
// where the previous one stopped. A protocol error (oversize /
// zero length), EOF mid-frame, or a failed/partial send closes
// the connection (the byte stream can no longer be trusted) and
// isLive() goes false.
//
// isLive() reflects socket state only: true once connected to the
// configured endpoint and the framing init has been sent. It does
// not by itself mean a session/auth exists — UI availability
// stays gated at a higher layer.
class TcpTransport : public IMtprotoTransport {
public:
    explicit TcpTransport(DcEndpoint endpoint,
                          TcpFraming framing = TcpFraming::Obfuscated2,
                          RandomFill random = opensslRandomFill);
    ~TcpTransport() override;
    TcpTransport(const TcpTransport &) = delete;
    TcpTransport &operator=(const TcpTransport &) = delete;

    // Resolve + connect (trying each resolved address within the
    // overall timeout), then send the framing init (intermediate
    // tag or obfuscated2 64-byte init). Refuses an unconfigured
    // endpoint without touching the network. timeoutMs <= 0 means
    // no deadline (block in poll indefinitely) — callers should
    // normally pass a real timeout.
    bool connect(int timeoutMs, std::string &error);
    void close();

    // IMtprotoTransport: whole envelopes, using the configured
    // send/recv timeouts below.
    bool send(const Bytes &envelope, std::string &error) override;
    bool recv(Bytes &envelope, std::string &error) override;
    bool isLive() const override { return fd_ >= 0 && connected_; }

    bool sendWithTimeout(const Bytes &envelope, int timeoutMs,
                         std::string &error);
    // On timeout: returns false, error mentions the timeout,
    // lastRecvTimedOut() is true, connection stays live and any
    // partial frame stays buffered.
    bool recvWithTimeout(Bytes &envelope, int timeoutMs,
                         std::string &error);
    bool lastRecvTimedOut() const { return lastRecvTimedOut_; }

    void setSendTimeoutMs(int ms) { sendTimeoutMs_ = ms; }
    void setRecvTimeoutMs(int ms) { recvTimeoutMs_ = ms; }
    int sendTimeoutMs() const { return sendTimeoutMs_; }
    int recvTimeoutMs() const { return recvTimeoutMs_; }

    const DcEndpoint &endpoint() const { return endpoint_; }
    TcpFraming framing() const { return framing_; }

private:
    bool writeAll(const uint8_t *data, size_t len, int timeoutMs,
                  std::string &error);
    // Extract one complete frame from recvBuffer_ if present.
    // Returns 1 = frame extracted, 0 = need more bytes,
    // -1 = protocol error (error set, connection closed).
    int tryExtractFrame(Bytes &envelope, std::string &error);

    DcEndpoint endpoint_;
    TcpFraming framing_;
    RandomFill random_;
    int fd_ = -1;
    bool connected_ = false;
    Obfuscated2Stream stream_;  // obfuscated2 mode only
    Bytes recvBuffer_;          // plaintext, partial-frame reassembly
    int sendTimeoutMs_ = 10000;
    int recvTimeoutMs_ = 10000;
    bool lastRecvTimedOut_ = false;
};

}  // namespace telim::mtproto
