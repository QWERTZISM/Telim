// Telim — UDP RTP transport (foundation). Fresh code; loopback
// proven, never connected to a live Telegram call.

#include "calls/media/udp_transport.h"

#include <arpa/inet.h>
#include <fcntl.h>
#include <netdb.h>
#include <sys/socket.h>
#include <unistd.h>

#include <cerrno>
#include <cstring>

namespace telim::calls::media {

bool liveCallMediaAvailable() { return false; }

std::string mediaFoundationStatus() {
    return "call media foundation landed (RTP/RTCP, jitter buffer, "
           "SRTP, UDP transport; loopback-proven) but live Telegram "
           "calls are not connected: tgcalls E2E key exchange + "
           "reflector protocol, Opus codec and mic/speaker capture "
           "remain (TODO(P3))";
}

UdpCallTransport::UdpCallTransport(UdpTransportConfig config)
    : config_(config),
      nextSequence_(config.initialSequence),
      nextTimestamp_(config.initialTimestamp),
      jitter_(50, 60, config.frameMs, 0) {}

UdpCallTransport::~UdpCallTransport() { stop(); }

bool UdpCallTransport::bindLocal(uint16_t port) {
    if (localPort_ != 0 || bound_) {
        lastError_ = "UDP transport already bound";
        return false;
    }
    if (fd_ < 0) {
        fd_ = ::socket(AF_INET, SOCK_DGRAM, 0);
        if (fd_ < 0) {
            lastError_ =
                std::string("UDP socket failed: ") + std::strerror(errno);
            return false;
        }
    }
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    addr.sin_port = htons(port);
    if (::bind(fd_, reinterpret_cast<sockaddr *>(&addr), sizeof addr) != 0) {
        lastError_ = std::string("UDP bind failed: ") + std::strerror(errno);
        ::close(fd_);
        fd_ = -1;
        return false;
    }
    int flags = ::fcntl(fd_, F_GETFL, 0);
    ::fcntl(fd_, F_SETFL, flags | O_NONBLOCK);
    socklen_t len = sizeof addr;
    ::getsockname(fd_, reinterpret_cast<sockaddr *>(&addr), &len);
    localPort_ = ntohs(addr.sin_port);
    bound_ = true;
    return true;
}

bool UdpCallTransport::setRemote(const std::string &host, uint16_t port) {
    addrinfo hints{};
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_DGRAM;
    addrinfo *result = nullptr;
    std::string portStr = std::to_string(port);
    if (::getaddrinfo(host.c_str(), portStr.c_str(), &hints, &result) != 0 ||
        !result) {
        lastError_ = "UDP remote resolve failed for " + host;
        return false;
    }
    std::memcpy(remoteAddr_, result->ai_addr, result->ai_addrlen);
    remoteAddrLen_ = static_cast<uint32_t>(result->ai_addrlen);
    ::freeaddrinfo(result);
    if (fd_ < 0) {
        fd_ = ::socket(AF_INET, SOCK_DGRAM, 0);
        if (fd_ < 0) {
            lastError_ =
                std::string("UDP socket failed: ") + std::strerror(errno);
            return false;
        }
        int flags = ::fcntl(fd_, F_GETFL, 0);
        ::fcntl(fd_, F_SETFL, flags | O_NONBLOCK);
    }
    // Connected UDP: send()/recv() with a fixed peer. (Also the
    // only form this sandbox permits — unconnected sendto() gets
    // EPERM even on loopback, verified 16 Dec 2026.)
    if (::connect(fd_, reinterpret_cast<sockaddr *>(remoteAddr_),
                  remoteAddrLen_) != 0) {
        lastError_ =
            std::string("UDP connect failed: ") + std::strerror(errno);
        return false;
    }
    hasRemote_ = true;
    return true;
}

bool UdpCallTransport::enableSrtp(const Bytes &sendMasterKey,
                                  const Bytes &sendMasterSalt,
                                  const Bytes &recvMasterKey,
                                  const Bytes &recvMasterSalt) {
    if (!srtpSend_.init(sendMasterKey, sendMasterSalt) ||
        !srtpRecv_.init(recvMasterKey, recvMasterSalt)) {
        lastError_ = srtpSend_.lastError() + srtpRecv_.lastError();
        return false;
    }
    srtpEnabled_ = true;
    return true;
}

void UdpCallTransport::start() {
    if (!bound_ || !hasRemote_) {
        state_ = TransportState::Failed;
        lastError_ =
            "UDP transport needs bindLocal() + setRemote() before start";
        return;
    }
    state_ = TransportState::Connected;
    stats_.signalBars = 0;  // unknown until RTCP reports arrive
}

void UdpCallTransport::stop() {
    if (fd_ >= 0) {
        ::close(fd_);
        fd_ = -1;
    }
    if (state_ == TransportState::Connected ||
        state_ == TransportState::Starting) {
        state_ = TransportState::Disconnected;
    }
    signalingInbox_.clear();
}

bool UdpCallTransport::sendDatagram(const Bytes &data) {
    if (fd_ < 0 || !hasRemote_) {
        lastError_ = "UDP transport not bound / no remote endpoint";
        return false;
    }
    ssize_t sent = ::send(fd_, data.data(), data.size(), 0);
    if (sent != static_cast<ssize_t>(data.size())) {
        lastError_ = std::string("UDP send failed: ") + std::strerror(errno);
        return false;
    }
    return true;
}

bool UdpCallTransport::sendEncodedFrame(const Bytes &encoded, bool marker) {
    if (state_ != TransportState::Connected) {
        lastError_ = "UDP transport not connected";
        return false;
    }
    RtpPacket packet;
    packet.marker = marker;
    packet.payloadType = config_.payloadType;
    packet.sequence = nextSequence_;
    packet.timestamp = nextTimestamp_;
    packet.ssrc = config_.ssrc;
    packet.payload = encoded;
    Bytes wire = buildRtp(packet);
    if (wire.empty()) {
        lastError_ = "RTP build failed";
        return false;
    }
    if (srtpEnabled_) {
        Bytes protectedPacket;
        if (!srtpSend_.protectRtp(wire, sendRoc_, protectedPacket)) {
            lastError_ = srtpSend_.lastError();
            return false;
        }
        wire = std::move(protectedPacket);
    }
    if (!sendDatagram(wire)) return false;
    if (++nextSequence_ == 0) ++sendRoc_;
    nextTimestamp_ += static_cast<uint32_t>(config_.clockRate *
                                            config_.frameMs / 1000);
    ++stats_.audioFramesSent;
    return true;
}

bool UdpCallTransport::sendRtcp(const Bytes &compound) {
    if (state_ != TransportState::Connected) {
        lastError_ = "UDP transport not connected";
        return false;
    }
    Bytes wire = compound;
    if (srtpEnabled_) {
        Bytes protectedPacket;
        if (!srtpSend_.protectRtcp(wire, true, protectedPacket)) {
            lastError_ = srtpSend_.lastError();
            return false;
        }
        wire = std::move(protectedPacket);
    }
    return sendDatagram(wire);
}

int UdpCallTransport::poll(int64_t nowMs) {
    if (fd_ < 0) return 0;
    int processed = 0;
    uint8_t buf[65536];
    for (;;) {
        ssize_t n = ::recv(fd_, buf, sizeof buf, 0);
        if (n < 0) break;  // EAGAIN: drained
        Bytes datagram(buf, buf + n);
        ++processed;
        if (looksLikeRtcp(datagram)) {
            Bytes clear = datagram;
            if (srtpEnabled_ &&
                !srtpRecv_.unprotectRtcp(datagram, clear)) {
                ++malformed_;
                continue;
            }
            std::string error;
            std::vector<RtcpPacket> packets;
            if (parseRtcpCompound(clear, packets, error)) {
                lastRtcp_ = std::move(packets);
                ++rtcpReceived_;
                // Signal bars from the first report block's
                // fraction-lost (honest estimate, 0..4).
                for (const auto &p : lastRtcp_) {
                    if (!p.blocks.empty()) {
                        int lost = p.blocks[0].fractionLost;
                        stats_.signalBars =
                            lost < 8 ? 4 : lost < 32 ? 3 : lost < 96 ? 2
                                            : lost < 192 ? 1 : 0;
                        break;
                    }
                }
            } else {
                ++malformed_;
            }
            continue;
        }
        Bytes clear = datagram;
        if (srtpEnabled_) {
            // ROC from the sequence tracker state (0 before the
            // first packet; wraps are tracked after auth passes —
            // UNVERIFIED edge: a first packet after a sender wrap
            // would need the ROC from signalling).
            if (!srtpRecv_.unprotectRtp(datagram, recvSeq_.roc(), clear)) {
                ++malformed_;
                continue;
            }
        }
        RtpPacket packet;
        std::string error;
        if (!parseRtp(clear, packet, error)) {
            ++malformed_;
            continue;
        }
        recvSeq_.update(packet.sequence);
        jitter_.push(packet, nowMs);
    }
    return processed;
}

JitterPlayout UdpCallTransport::receiveEncodedFrame(int64_t nowMs) {
    JitterPlayout out = jitter_.playout(nowMs);
    if (out.kind == JitterPlayout::Kind::Packet)
        ++stats_.audioFramesReceived;
    return out;
}

// ------------------------------------------------------ CallTransport
bool UdpCallTransport::produceSignaling(std::vector<uint8_t> &out) {
    if (state_ != TransportState::Connected) return false;
    out = signalingInbox_;
    signalingInbox_.clear();
    stats_.signalingBytesSent += out.size();
    return true;
}

bool UdpCallTransport::consumeSignaling(const std::vector<uint8_t> &data) {
    if (state_ != TransportState::Connected &&
        state_ != TransportState::Starting)
        return false;
    signalingInbox_.insert(signalingInbox_.end(), data.begin(), data.end());
    stats_.signalingBytesReceived += data.size();
    return true;
}

bool UdpCallTransport::sendAudioFrame(const std::vector<int16_t> &pcm) {
    Bytes encoded;
    if (!codec_.encode(pcm, encoded)) {
        lastError_ = codec_.lastError();
        return false;
    }
    return sendEncodedFrame(encoded);
}

bool UdpCallTransport::receiveAudioFrame(std::vector<int16_t> &pcm) {
    // No clock in the seam; playout timing belongs to the engine
    // loop via receiveEncodedFrame(nowMs). Decode is unavailable
    // while NullCodec is the only codec — fail honestly.
    (void)pcm;
    lastError_ = codec_.lastError();
    return false;
}

}  // namespace telim::calls::media
