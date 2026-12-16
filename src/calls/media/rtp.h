// Telim — call media foundation: RTP / RTCP wire formats.
//
// Fresh code from the public RFCs (RFC 3550 RTP, RFC 4585 RTP/AVPF
// feedback). This is generic RTP, NOT Telegram's tgcalls wire
// protocol: tgcalls layers its own end-to-end crypto and reflector
// protocol on top, and nothing here claims compatibility with it.
// Live Telegram calls remain TODO(P3) — see udp_transport.h.

#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace telim::calls::media {

using Bytes = std::vector<uint8_t>;

// ------------------------------------------------------------------ RTP
struct RtpPacket {
    bool marker = false;
    uint8_t payloadType = 0;  // 7 bits
    uint16_t sequence = 0;
    uint32_t timestamp = 0;
    uint32_t ssrc = 0;
    std::vector<uint32_t> csrc;  // <= 15
    bool hasExtension = false;
    uint16_t extensionProfile = 0;
    Bytes extensionData;  // multiple of 4 bytes when built
    Bytes payload;
};

// Serialise. `paddingBytes` > 0 appends that many padding octets
// (last octet holds the count, RFC 3550 §5.1). Returns empty on
// invalid input (payload type > 127, > 15 CSRCs, extension data not
// a multiple of 4, padding > 255).
Bytes buildRtp(const RtpPacket &packet, size_t paddingBytes = 0);

// Parse + validate: version 2, CSRC/extension bounds, padding count.
// On success `out.payload` excludes header, extension and padding.
// `headerBytes` (optional) receives the header+extension length,
// which SRTP needs (the header stays in clear).
bool parseRtp(const Bytes &data, RtpPacket &out, std::string &error,
              size_t *headerBytes = nullptr);

// Signed distance a-b in sequence space (wrap-aware, RFC 3550 A.1).
inline int seqDiff(uint16_t a, uint16_t b) {
    return static_cast<int16_t>(static_cast<uint16_t>(a - b));
}

// Tracks extended sequence numbers (ROC || SEQ, 48-bit packet index)
// for one SSRC and estimates loss. Simplified RFC 3550 A.1/A.3:
// probation is the caller's job; the first packet anchors the base.
class SeqTracker {
public:
    void reset();
    // Feed a received sequence number. Returns the 48-bit extended
    // index, or -1 for a duplicate / too-old packet.
    int64_t update(uint16_t seq);
    bool started() const { return started_; }
    uint32_t roc() const { return roc_; }
    uint64_t received() const { return received_; }
    uint64_t duplicates() const { return duplicates_; }
    // Expected minus received since the base packet (>= 0).
    int64_t lost() const;
    uint32_t extendedHighest() const;  // for RTCP report blocks

private:
    bool started_ = false;
    uint16_t baseSeq_ = 0;
    uint16_t maxSeq_ = 0;
    uint32_t roc_ = 0;
    uint64_t received_ = 0;
    uint64_t duplicates_ = 0;
    // Replay/duplicate window over the last 64 extended indices.
    uint64_t window_ = 0;
    int64_t highestIndex_ = -1;
};

// ----------------------------------------------------------------- RTCP
enum class RtcpType : uint8_t {
    SenderReport = 200,
    ReceiverReport = 201,
    SourceDescription = 202,
    Bye = 203,
    ApplicationDefined = 204,
    TransportFeedback = 205,  // RTPFB, RFC 4585 (NACK fmt=1)
    PayloadFeedback = 206,    // PSFB, RFC 4585 (PLI fmt=1)
};

struct RtcpReportBlock {
    uint32_t ssrc = 0;
    uint8_t fractionLost = 0;     // 8-bit fixed point
    int32_t cumulativeLost = 0;   // signed 24-bit on the wire
    uint32_t extendedHighestSeq = 0;
    uint32_t jitter = 0;          // timestamp units
    uint32_t lastSr = 0;          // middle 32 bits of NTP
    uint32_t delaySinceLastSr = 0;  // 1/65536 s units
};

struct RtcpNackEntry {
    uint16_t pid = 0;  // lost packet sequence
    uint16_t blp = 0;  // bitmask of following 16 sequences
};

struct RtcpPacket {
    RtcpType type = RtcpType::ReceiverReport;
    uint8_t countOrFmt = 0;  // RC for SR/RR/BYE, FMT for feedback
    uint32_t senderSsrc = 0;
    // SR only:
    uint32_t ntpSeconds = 0;
    uint32_t ntpFraction = 0;
    uint32_t rtpTimestamp = 0;
    uint32_t packetCount = 0;
    uint32_t octetCount = 0;
    // SR/RR:
    std::vector<RtcpReportBlock> blocks;
    // BYE:
    std::vector<uint32_t> byeSsrcs;
    std::string byeReason;
    // Feedback (205/206):
    uint32_t mediaSsrc = 0;
    Bytes feedbackInfo;  // raw FCI
    std::vector<RtcpNackEntry> nackEntries;  // parsed when NACK
};

Bytes buildRtcpSenderReport(const RtcpPacket &packet);
Bytes buildRtcpReceiverReport(const RtcpPacket &packet);
Bytes buildRtcpBye(const RtcpPacket &packet);
Bytes buildRtcpPli(uint32_t senderSsrc, uint32_t mediaSsrc);
Bytes buildRtcpNack(uint32_t senderSsrc, uint32_t mediaSsrc,
                    const std::vector<RtcpNackEntry> &entries);

// Parse one compound RTCP datagram (RFC 3550 §6.1: each sub-packet
// length is in 32-bit words minus one; the datagram must be consumed
// exactly). Unknown types are returned with raw FCI in feedbackInfo
// only for 205/206; other unknown types fail the parse honestly.
bool parseRtcpCompound(const Bytes &data, std::vector<RtcpPacket> &out,
                       std::string &error);

// RFC 5761 mux demux helper: true when the datagram's second byte
// marks RTCP (packet types 192..223 in the PT position).
bool looksLikeRtcp(const Bytes &data);

}  // namespace telim::calls::media
