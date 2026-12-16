// Telim — call media foundation: UDP RTP transport.
//
// Implements the existing CallTransport seam (ui/calls.h) over a
// real nonblocking UDP socket: outgoing encoded frames become RTP
// packets, incoming RTP passes the jitter buffer, RTCP is demuxed
// (RFC 5761) and tracked, SRTP protection is optional once master
// keys are supplied. Proven between two loopback endpoints in
// tests/test_callmedia.cpp.
//
// What this is NOT: a live Telegram call. Telegram calls need the
// tgcalls end-to-end key exchange, reflector/endpoint protocol and
// Opus + capture/playback — none of which exist here yet.
// LiveTransport therefore still reports Failed honestly; this
// class is the media core a future live engine will drive, and
// mediaFoundationStatus() says exactly that.

#pragma once

#include <cstdint>
#include <string>

#include "calls/media/codec.h"
#include "calls/media/foundation.h"
#include "calls/media/jitter.h"
#include "calls/media/srtp.h"
#include "ui/calls.h"

namespace telim::calls::media {

struct UdpTransportConfig {
    uint32_t ssrc = 0x54454c49;  // "TELI"; caller should randomise
    uint8_t payloadType = 111;   // dynamic PT (Opus convention)
    int clockRate = 48000;
    int frameMs = 20;
    uint16_t initialSequence = 0;
    uint32_t initialTimestamp = 0;
};

class UdpCallTransport : public CallTransport {
public:
    explicit UdpCallTransport(UdpTransportConfig config = {});
    ~UdpCallTransport() override;
    UdpCallTransport(const UdpCallTransport &) = delete;
    UdpCallTransport &operator=(const UdpCallTransport &) = delete;

    // Bind local UDP port (0 = ephemeral). False + lastError on
    // failure. Must be called before start().
    bool bindLocal(uint16_t port);
    uint16_t localPort() const { return localPort_; }
    // Set the peer endpoint (numeric IPv4/IPv6 or hostname).
    bool setRemote(const std::string &host, uint16_t port);
    bool hasRemote() const { return hasRemote_; }

    // Optional SRTP with caller-supplied master keys (separate
    // send/receive contexts; same keys both ways in tests only —
    // a real key exchange derives distinct directions).
    bool enableSrtp(const Bytes &sendMasterKey, const Bytes &sendMasterSalt,
                    const Bytes &recvMasterKey, const Bytes &recvMasterSalt);
    bool srtpEnabled() const { return srtpEnabled_; }

    void start();  // Idle -> Connected when bound + remote set
    // Drain the socket (nonblocking): RTP into the jitter buffer,
    // RTCP into lastRtcp(). Returns datagrams processed.
    // `nowMs` is the caller's monotonic clock for jitter timing.
    int poll(int64_t nowMs);

    // Encoded-frame path (codec output in, jitter-buffered codec
    // input out). This is what tests drive; sendAudioFrame wraps
    // it with the codec and fails honestly while NullCodec is the
    // only codec.
    bool sendEncodedFrame(const Bytes &encoded, bool marker = false);
    // Pop the next due frame; kind Loss means run PLC.
    JitterPlayout receiveEncodedFrame(int64_t nowMs);
    bool sendRtcp(const Bytes &compound);

    const std::vector<RtcpPacket> &lastRtcp() const { return lastRtcp_; }
    const JitterBuffer &jitter() const { return jitter_; }
    uint64_t rtcpReceived() const { return rtcpReceived_; }
    uint64_t malformedReceived() const { return malformed_; }

    // CallTransport seam.
    const char *name() const override { return "udp-rtp-foundation"; }
    TransportState state() const override { return state_; }
    std::string lastError() const override { return lastError_; }
    bool produceSignaling(std::vector<uint8_t> &out) override;
    bool consumeSignaling(const std::vector<uint8_t> &data) override;
    bool sendAudioFrame(const std::vector<int16_t> &pcm) override;
    bool receiveAudioFrame(std::vector<int16_t> &pcm) override;
    TransportStats stats() const override { return stats_; }
    void stop() override;

private:
    bool sendDatagram(const Bytes &data);

    UdpTransportConfig config_;
    int fd_ = -1;
    uint16_t localPort_ = 0;
    bool bound_ = false;
    bool hasRemote_ = false;
    // sockaddr_storage kept opaque in the header.
    alignas(8) uint8_t remoteAddr_[128] = {0};
    uint32_t remoteAddrLen_ = 0;

    TransportState state_ = TransportState::Idle;
    std::string lastError_;
    TransportStats stats_;
    std::vector<uint8_t> signalingInbox_;

    uint16_t nextSequence_;
    uint32_t nextTimestamp_;
    uint32_t sendRoc_ = 0;
    SeqTracker recvSeq_;
    JitterBuffer jitter_;
    NullCodec codec_;

    bool srtpEnabled_ = false;
    SrtpContext srtpSend_;
    SrtpContext srtpRecv_;

    std::vector<RtcpPacket> lastRtcp_;
    uint64_t rtcpReceived_ = 0;
    uint64_t malformed_ = 0;
};

}  // namespace telim::calls::media
