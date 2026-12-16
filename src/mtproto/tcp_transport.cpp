// Telim — MTProto stage 2 (worker A): TCP socket transport impl.
// See tcp_transport.h for the framing spec and the UNVERIFIED
// markers (nothing here has talked to a live Telegram server;
// tests run against a 127.0.0.1 fake-server peer only).

#include "mtproto/tcp_transport.h"

#include <cerrno>
#include <chrono>
#include <cstring>
#include <limits>
#include <utility>

#include <fcntl.h>
#include <netdb.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <unistd.h>

#include <openssl/evp.h>

namespace telim::mtproto {
namespace {

uint32_t loadLe32(const uint8_t *p) {
    return static_cast<uint32_t>(p[0]) |
           (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) |
           (static_cast<uint32_t>(p[3]) << 24);
}

void storeLe32(uint8_t *p, uint32_t v) {
    p[0] = static_cast<uint8_t>(v);
    p[1] = static_cast<uint8_t>(v >> 8);
    p[2] = static_cast<uint8_t>(v >> 16);
    p[3] = static_cast<uint8_t>(v >> 24);
}

std::string errnoString(const char *what) {
    return std::string(what) + ": " + std::strerror(errno);
}

// Milliseconds left until `deadline`; -1 when there is no deadline
// (timeoutMs <= 0), 0 when it has passed.
int pollTimeoutMs(bool hasDeadline,
                  std::chrono::steady_clock::time_point deadline) {
    if (!hasDeadline) return -1;
    const auto now = std::chrono::steady_clock::now();
    if (now >= deadline) return 0;
    const auto ms =
        std::chrono::duration_cast<std::chrono::milliseconds>(deadline - now)
            .count();
    // Round up so a sub-millisecond remainder still polls once.
    return static_cast<int>(ms) + 1;
}

std::chrono::steady_clock::time_point deadlineFrom(int timeoutMs) {
    return std::chrono::steady_clock::now() +
           std::chrono::milliseconds(timeoutMs);
}

bool setNonblocking(int fd) {
    const int flags = ::fcntl(fd, F_GETFL, 0);
    if (flags < 0) return false;
    return ::fcntl(fd, F_SETFL, flags | O_NONBLOCK) == 0;
}

// One AES-256-CTR context. CTR is symmetric, but encrypt/decrypt
// contexts are kept separate so each direction's counter advances
// independently.
evp_cipher_ctx_st *makeCtrCtx(bool encrypt, const uint8_t key[32],
                              const uint8_t iv[16]) {
    evp_cipher_ctx_st *ctx = EVP_CIPHER_CTX_new();
    if (ctx == nullptr) return nullptr;
    const int ok =
        encrypt
            ? EVP_EncryptInit_ex(ctx, EVP_aes_256_ctr(), nullptr, key, iv)
            : EVP_DecryptInit_ex(ctx, EVP_aes_256_ctr(), nullptr, key, iv);
    if (ok != 1) {
        EVP_CIPHER_CTX_free(ctx);
        return nullptr;
    }
    EVP_CIPHER_CTX_set_padding(ctx, 0);
    return ctx;
}

bool ctrCrypt(evp_cipher_ctx_st *ctx, bool encrypt, const uint8_t *in,
              size_t len, uint8_t *out) {
    if (ctx == nullptr) return false;
    size_t done = 0;
    while (done < len) {
        const size_t chunk =
            std::min(len - done,
                     static_cast<size_t>(std::numeric_limits<int>::max()));
        int outLen = 0;
        const int ok =
            encrypt
                ? EVP_EncryptUpdate(ctx, out + done, &outLen, in + done,
                                    static_cast<int>(chunk))
                : EVP_DecryptUpdate(ctx, out + done, &outLen, in + done,
                                    static_cast<int>(chunk));
        if (ok != 1 || outLen != static_cast<int>(chunk)) return false;
        done += chunk;
    }
    return true;
}

void freeCtx(evp_cipher_ctx_st *ctx) { EVP_CIPHER_CTX_free(ctx); }

}  // namespace

// ------------------------------------------------------------ framing

Bytes intermediateFrame(const Bytes &envelope) {
    Bytes frame(4 + envelope.size());
    storeLe32(frame.data(), static_cast<uint32_t>(envelope.size()));
    if (!envelope.empty()) {
        std::memcpy(frame.data() + 4, envelope.data(), envelope.size());
    }
    return frame;
}

bool parseFrameLength(const uint8_t prefix[4], size_t &lenOut,
                      std::string &error) {
    const uint32_t raw = loadLe32(prefix);
    if (raw == 0) {
        error = "tcp transport: zero-length frame (protocol error)";
        return false;
    }
    if (raw > kMaxFrameSize) {
        error = "tcp transport: frame length " + std::to_string(raw) +
                " exceeds max frame size " +
                std::to_string(kMaxFrameSize) + " (protocol error)";
        return false;
    }
    lenOut = raw;
    return true;
}

// ------------------------------------------------------- obfuscated2

bool obfuscated2InitForbidden(const uint8_t init[64]) {
    if (init[0] == 0xef) return true;
    const uint32_t first = loadLe32(init);
    switch (first) {
        case 0x44414548u:  // "HEAD"
        case 0x54534f50u:  // "POST"
        case 0x20544547u:  // "GET "
        case 0x4954504fu:  // "OPTI"
        case 0xddddddddu:  // padded-intermediate tag
        case 0xeeeeeeeeu:  // intermediate tag
            return true;
        default:
            break;
    }
    if (loadLe32(init + 4) == 0) return true;
    return false;
}

Obfuscated2Stream::Obfuscated2Stream()
    : encCtx_(nullptr, &freeCtx), decCtx_(nullptr, &freeCtx) {}

Obfuscated2Stream::~Obfuscated2Stream() = default;

Obfuscated2Stream::Obfuscated2Stream(Obfuscated2Stream &&other) noexcept
    : encCtx_(std::move(other.encCtx_)), decCtx_(std::move(other.decCtx_)) {}

Obfuscated2Stream &Obfuscated2Stream::operator=(
    Obfuscated2Stream &&other) noexcept {
    if (this != &other) {
        encCtx_ = std::move(other.encCtx_);
        decCtx_ = std::move(other.decCtx_);
    }
    return *this;
}

bool Obfuscated2Stream::initCiphers(const uint8_t encKey[32],
                                    const uint8_t encIv[16],
                                    const uint8_t decKey[32],
                                    const uint8_t decIv[16]) {
    encCtx_.reset(makeCtrCtx(true, encKey, encIv));
    decCtx_.reset(makeCtrCtx(false, decKey, decIv));
    return ready();
}

bool Obfuscated2Stream::makeClient(const RandomFill &random,
                                   int16_t wireDcId,
                                   std::array<uint8_t, 64> &wireInitOut,
                                   Obfuscated2Stream &streamOut,
                                   std::string &error) {
    std::array<uint8_t, 64> init{};
    bool accepted = false;
    for (int attempt = 0; attempt < 1024 && !accepted; ++attempt) {
        random(init.data(), init.size());
        accepted = !obfuscated2InitForbidden(init.data());
    }
    if (!accepted) {
        error = "obfuscated2: could not draw an allowed init payload "
                "(random source keeps producing forbidden patterns)";
        return false;
    }
    // Stamp protocol tag + dc id over the random tail (bytes
    // 62..64 stay random). The forbidden-pattern rules only cover
    // the first 8 bytes, so this cannot invalidate the draw.
    std::memcpy(init.data() + 56, kIntermediateTag.data(), 4);
    const uint16_t dcBits = static_cast<uint16_t>(wireDcId);
    init[60] = static_cast<uint8_t>(dcBits);
    init[61] = static_cast<uint8_t>(dcBits >> 8);

    // Encrypt key/IV from the init; decrypt key/IV from the
    // reversed init (spec: dec_key = reverse(init)[8..40],
    // dec_iv = reverse(init)[40..56]).
    std::array<uint8_t, 64> reversed{};
    for (size_t i = 0; i < 64; ++i) reversed[i] = init[63 - i];

    Obfuscated2Stream stream;
    if (!stream.initCiphers(init.data() + 8, init.data() + 40,
                            reversed.data() + 8, reversed.data() + 40)) {
        error = "obfuscated2: AES-256-CTR cipher initialisation failed";
        return false;
    }
    // Encrypt the whole init (advancing the encrypt counter by 64
    // bytes), then put the plaintext back over the first 56 wire
    // bytes so the server can derive the keys. Only bytes 56..64
    // (tag + dc id + random tail) travel encrypted.
    std::array<uint8_t, 64> wire = init;
    if (!stream.encryptInPlace(wire.data(), wire.size())) {
        error = "obfuscated2: init encryption failed";
        return false;
    }
    std::memcpy(wire.data(), init.data(), 56);
    wireInitOut = wire;
    streamOut = std::move(stream);
    return true;
}

bool Obfuscated2Stream::parseServerInit(
    const std::array<uint8_t, 64> &wireInit, Obfuscated2Stream &streamOut,
    int16_t &wireDcIdOut, std::string &error) {
    if (obfuscated2InitForbidden(wireInit.data())) {
        error = "obfuscated2: init payload matches a forbidden pattern";
        return false;
    }
    // Server directions are the client's swapped: decrypt with
    // init[8..40]/init[40..56], encrypt with the reversed init's.
    std::array<uint8_t, 64> reversed{};
    for (size_t i = 0; i < 64; ++i) reversed[i] = wireInit[63 - i];
    // Note: reversed[] is built from the wire bytes; its [8..56]
    // region maps to wire bytes [8..56], which are plaintext on
    // the wire, so the derived encrypt key/IV are unaffected by
    // the encrypted tail. (Same on the client side, where the
    // reversed plaintext init is used.)
    Obfuscated2Stream stream;
    if (!stream.initCiphers(reversed.data() + 8, reversed.data() + 40,
                            wireInit.data() + 8, wireInit.data() + 40)) {
        error = "obfuscated2: AES-256-CTR cipher initialisation failed";
        return false;
    }
    // Decrypt a copy of the whole init: this advances the decrypt
    // counter by 64 bytes (matching the client's encrypt counter)
    // and exposes the tag + dc id in bytes 56..62.
    std::array<uint8_t, 64> plain = wireInit;
    if (!stream.decryptInPlace(plain.data(), plain.size())) {
        error = "obfuscated2: init decryption failed";
        return false;
    }
    if (std::memcmp(plain.data() + 56, kIntermediateTag.data(), 4) != 0) {
        error = "obfuscated2: protocol tag is not intermediate "
                "(0xeeeeeeee)";
        return false;
    }
    const uint16_t dcBits = static_cast<uint16_t>(plain[60]) |
                            (static_cast<uint16_t>(plain[61]) << 8);
    wireDcIdOut = static_cast<int16_t>(dcBits);
    streamOut = std::move(stream);
    return true;
}

bool Obfuscated2Stream::encrypt(const uint8_t *data, size_t len, Bytes &out) {
    out.assign(len, 0);
    return ctrCrypt(encCtx_.get(), true, data, len, out.data());
}

bool Obfuscated2Stream::decrypt(const uint8_t *data, size_t len, Bytes &out) {
    out.assign(len, 0);
    return ctrCrypt(decCtx_.get(), false, data, len, out.data());
}

bool Obfuscated2Stream::encryptInPlace(uint8_t *data, size_t len) {
    return ctrCrypt(encCtx_.get(), true, data, len, data);
}

bool Obfuscated2Stream::decryptInPlace(uint8_t *data, size_t len) {
    return ctrCrypt(decCtx_.get(), false, data, len, data);
}

// -------------------------------------------------------- TcpTransport

TcpTransport::TcpTransport(DcEndpoint endpoint, TcpFraming framing,
                           RandomFill random)
    : endpoint_(std::move(endpoint)),
      framing_(framing),
      random_(std::move(random)) {}

TcpTransport::~TcpTransport() { close(); }

void TcpTransport::close() {
    if (fd_ >= 0) {
        ::close(fd_);
        fd_ = -1;
    }
    connected_ = false;
    recvBuffer_.clear();
    stream_ = Obfuscated2Stream();
}

bool TcpTransport::connect(int timeoutMs, std::string &error) {
    close();
    lastRecvTimedOut_ = false;
    if (!endpoint_.configured()) {
        error = "tcp transport: unconfigured endpoint (host/port not "
                "set; no production DC address is hardcoded) — "
                "refusing to connect";
        return false;
    }
    if (endpoint_.dcId < 0 || endpoint_.dcId > 32767) {
        error = "tcp transport: dcId out of range for obfuscated2 "
                "init encoding";
        return false;
    }

    addrinfo hints{};
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    addrinfo *addrs = nullptr;
    const std::string portStr = std::to_string(endpoint_.port);
    const int gai = ::getaddrinfo(endpoint_.host.c_str(), portStr.c_str(),
                                  &hints, &addrs);
    if (gai != 0) {
        error = std::string("tcp transport: cannot resolve host: ") +
                gai_strerror(gai);
        return false;
    }

    const bool hasDeadline = timeoutMs > 0;
    const auto deadline = deadlineFrom(timeoutMs);
    std::string lastError = "tcp transport: connect failed";
    int connectedFd = -1;
    for (addrinfo *ai = addrs; ai != nullptr && connectedFd < 0;
         ai = ai->ai_next) {
        const int fd = ::socket(ai->ai_family, ai->ai_socktype | SOCK_CLOEXEC,
                                ai->ai_protocol);
        if (fd < 0) {
            lastError = errnoString("tcp transport: socket");
            continue;
        }
        if (!setNonblocking(fd)) {
            lastError = errnoString("tcp transport: fcntl O_NONBLOCK");
            ::close(fd);
            continue;
        }
        if (::connect(fd, ai->ai_addr, ai->ai_addrlen) == 0) {
            connectedFd = fd;
            break;
        }
        if (errno != EINPROGRESS) {
            lastError = errnoString("tcp transport: connect");
            ::close(fd);
            continue;
        }
        // Wait for writability, then read the real result.
        for (;;) {
            pollfd pfd{};
            pfd.fd = fd;
            pfd.events = POLLOUT;
            const int waitMs = pollTimeoutMs(hasDeadline, deadline);
            if (hasDeadline && waitMs == 0) {
                lastError = "tcp transport: connect timed out";
                break;
            }
            const int pr = ::poll(&pfd, 1, waitMs);
            if (pr < 0 && errno == EINTR) continue;
            if (pr < 0) {
                lastError = errnoString("tcp transport: poll (connect)");
                break;
            }
            if (pr == 0) {
                lastError = "tcp transport: connect timed out";
                break;
            }
            int sockErr = 0;
            socklen_t errLen = sizeof(sockErr);
            if (::getsockopt(fd, SOL_SOCKET, SO_ERROR, &sockErr, &errLen) !=
                0) {
                lastError = errnoString("tcp transport: getsockopt SO_ERROR");
                break;
            }
            if (sockErr != 0) {
                errno = sockErr;
                lastError = errnoString("tcp transport: connect");
                break;
            }
            connectedFd = fd;
            break;
        }
        if (connectedFd < 0) ::close(fd);
        if (hasDeadline && std::chrono::steady_clock::now() >= deadline) {
            break;
        }
    }
    ::freeaddrinfo(addrs);
    if (connectedFd < 0) {
        error = lastError;
        return false;
    }
    fd_ = connectedFd;
    connected_ = true;

    // Framing init. Sent with whatever time is left (or the send
    // timeout when connect had no deadline).
    const int initTimeoutMs =
        hasDeadline ? pollTimeoutMs(true, deadline) : sendTimeoutMs_;
    if (framing_ == TcpFraming::Intermediate) {
        if (!writeAll(kIntermediateTag.data(), kIntermediateTag.size(),
                      initTimeoutMs, error)) {
            close();
            return false;
        }
    } else {
        const int16_t wireDcId = static_cast<int16_t>(
            endpoint_.testDc ? -endpoint_.dcId : endpoint_.dcId);
        std::array<uint8_t, 64> wireInit{};
        if (!Obfuscated2Stream::makeClient(random_, wireDcId, wireInit,
                                           stream_, error)) {
            close();
            return false;
        }
        if (!writeAll(wireInit.data(), wireInit.size(), initTimeoutMs,
                      error)) {
            close();
            return false;
        }
    }
    return true;
}

bool TcpTransport::writeAll(const uint8_t *data, size_t len, int timeoutMs,
                            std::string &error) {
    const bool hasDeadline = timeoutMs > 0;
    const auto deadline = deadlineFrom(timeoutMs);
    size_t sent = 0;
    while (sent < len) {
        const ssize_t n =
            ::send(fd_, data + sent, len - sent, MSG_NOSIGNAL);
        if (n > 0) {
            sent += static_cast<size_t>(n);
            continue;
        }
        if (n < 0 && errno == EINTR) continue;
        if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
            pollfd pfd{};
            pfd.fd = fd_;
            pfd.events = POLLOUT;
            const int waitMs = pollTimeoutMs(hasDeadline, deadline);
            if (hasDeadline && waitMs == 0) {
                error = "tcp transport: send timed out";
                return false;
            }
            const int pr = ::poll(&pfd, 1, waitMs);
            if (pr < 0 && errno == EINTR) continue;
            if (pr < 0) {
                error = errnoString("tcp transport: poll (send)");
                return false;
            }
            if (pr == 0) {
                error = "tcp transport: send timed out";
                return false;
            }
            continue;
        }
        error = errnoString("tcp transport: send");
        return false;
    }
    return true;
}

bool TcpTransport::send(const Bytes &envelope, std::string &error) {
    return sendWithTimeout(envelope, sendTimeoutMs_, error);
}

bool TcpTransport::sendWithTimeout(const Bytes &envelope, int timeoutMs,
                                   std::string &error) {
    if (!isLive()) {
        error = "tcp transport: not connected";
        return false;
    }
    if (envelope.empty()) {
        error = "tcp transport: refusing to send an empty envelope";
        return false;
    }
    if (envelope.size() > kMaxFrameSize) {
        // Refused before encrypting/writing, so the stream stays
        // in sync and the connection stays live.
        error = "tcp transport: envelope size " +
                std::to_string(envelope.size()) +
                " exceeds max frame size " +
                std::to_string(kMaxFrameSize);
        return false;
    }
    Bytes frame = intermediateFrame(envelope);
    if (framing_ == TcpFraming::Obfuscated2 &&
        !stream_.encryptInPlace(frame.data(), frame.size())) {
        error = "tcp transport: obfuscated2 encryption failed";
        close();
        return false;
    }
    if (!writeAll(frame.data(), frame.size(), timeoutMs, error)) {
        // A partial write desynchronises the stream (and the CTR
        // counter); the only honest state is closed.
        close();
        return false;
    }
    return true;
}

int TcpTransport::tryExtractFrame(Bytes &envelope, std::string &error) {
    if (recvBuffer_.size() < 4) return 0;
    size_t len = 0;
    if (!parseFrameLength(recvBuffer_.data(), len, error)) {
        close();
        return -1;
    }
    if (recvBuffer_.size() < 4 + len) return 0;
    envelope.assign(recvBuffer_.begin() + 4,
                    recvBuffer_.begin() + 4 + static_cast<ptrdiff_t>(len));
    recvBuffer_.erase(recvBuffer_.begin(),
                      recvBuffer_.begin() + 4 +
                          static_cast<ptrdiff_t>(len));
    return 1;
}

bool TcpTransport::recv(Bytes &envelope, std::string &error) {
    return recvWithTimeout(envelope, recvTimeoutMs_, error);
}

bool TcpTransport::recvWithTimeout(Bytes &envelope, int timeoutMs,
                                   std::string &error) {
    lastRecvTimedOut_ = false;
    if (!isLive()) {
        error = "tcp transport: not connected";
        return false;
    }
    const bool hasDeadline = timeoutMs > 0;
    const auto deadline = deadlineFrom(timeoutMs);
    for (;;) {
        const int extracted = tryExtractFrame(envelope, error);
        if (extracted > 0) return true;
        if (extracted < 0) return false;

        pollfd pfd{};
        pfd.fd = fd_;
        pfd.events = POLLIN;
        const int waitMs = pollTimeoutMs(hasDeadline, deadline);
        if (hasDeadline && waitMs == 0) {
            lastRecvTimedOut_ = true;
            error = "tcp transport: recv timed out";
            return false;
        }
        const int pr = ::poll(&pfd, 1, waitMs);
        if (pr < 0 && errno == EINTR) continue;
        if (pr < 0) {
            error = errnoString("tcp transport: poll (recv)");
            close();
            return false;
        }
        if (pr == 0) {
            lastRecvTimedOut_ = true;
            error = "tcp transport: recv timed out";
            return false;
        }
        uint8_t chunk[64 * 1024];
        const ssize_t n = ::recv(fd_, chunk, sizeof(chunk), 0);
        if (n > 0) {
            if (framing_ == TcpFraming::Obfuscated2 &&
                !stream_.decryptInPlace(chunk, static_cast<size_t>(n))) {
                error = "tcp transport: obfuscated2 decryption failed";
                close();
                return false;
            }
            recvBuffer_.insert(recvBuffer_.end(), chunk, chunk + n);
            continue;
        }
        if (n == 0) {
            error = recvBuffer_.empty()
                        ? "tcp transport: connection closed by peer"
                        : "tcp transport: connection closed by peer "
                          "mid-frame (truncated envelope)";
            close();
            return false;
        }
        if (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK) {
            continue;
        }
        error = errnoString("tcp transport: recv");
        close();
        return false;
    }
}

}  // namespace telim::mtproto
