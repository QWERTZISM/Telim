// Telim — RTP/RTCP wire formats (RFC 3550 / RFC 4585). Fresh code.

#include "calls/media/rtp.h"

#include <cstring>

namespace telim::calls::media {

namespace {

void put16(Bytes &out, uint16_t v) {
    out.push_back(static_cast<uint8_t>(v >> 8));
    out.push_back(static_cast<uint8_t>(v));
}
void put32(Bytes &out, uint32_t v) {
    out.push_back(static_cast<uint8_t>(v >> 24));
    out.push_back(static_cast<uint8_t>(v >> 16));
    out.push_back(static_cast<uint8_t>(v >> 8));
    out.push_back(static_cast<uint8_t>(v));
}
uint16_t get16(const uint8_t *p) {
    return static_cast<uint16_t>((p[0] << 8) | p[1]);
}
uint32_t get32(const uint8_t *p) {
    return (static_cast<uint32_t>(p[0]) << 24) |
           (static_cast<uint32_t>(p[1]) << 16) |
           (static_cast<uint32_t>(p[2]) << 8) | p[3];
}

void putReportBlock(Bytes &out, const RtcpReportBlock &b) {
    put32(out, b.ssrc);
    out.push_back(b.fractionLost);
    uint32_t cum = static_cast<uint32_t>(b.cumulativeLost) & 0xffffffu;
    out.push_back(static_cast<uint8_t>(cum >> 16));
    out.push_back(static_cast<uint8_t>(cum >> 8));
    out.push_back(static_cast<uint8_t>(cum));
    put32(out, b.extendedHighestSeq);
    put32(out, b.jitter);
    put32(out, b.lastSr);
    put32(out, b.delaySinceLastSr);
}

RtcpReportBlock getReportBlock(const uint8_t *p) {
    RtcpReportBlock b;
    b.ssrc = get32(p);
    b.fractionLost = p[4];
    int32_t cum = (p[5] << 16) | (p[6] << 8) | p[7];
    if (cum & 0x800000) cum -= 0x1000000;  // sign-extend 24-bit
    b.cumulativeLost = cum;
    b.extendedHighestSeq = get32(p + 8);
    b.jitter = get32(p + 12);
    b.lastSr = get32(p + 16);
    b.delaySinceLastSr = get32(p + 20);
    return b;
}

// Patch the length field (32-bit words - 1) of a built RTCP packet.
void finishRtcp(Bytes &out) {
    uint16_t words = static_cast<uint16_t>(out.size() / 4 - 1);
    out[2] = static_cast<uint8_t>(words >> 8);
    out[3] = static_cast<uint8_t>(words);
}

}  // namespace

Bytes buildRtp(const RtpPacket &packet, size_t paddingBytes) {
    if (packet.payloadType > 127 || packet.csrc.size() > 15 ||
        paddingBytes > 255 ||
        (packet.hasExtension && packet.extensionData.size() % 4 != 0)) {
        return {};
    }
    Bytes out;
    uint8_t b0 = static_cast<uint8_t>(0x80 |
                                      (paddingBytes ? 0x20 : 0) |
                                      (packet.hasExtension ? 0x10 : 0) |
                                      packet.csrc.size());
    out.push_back(b0);
    out.push_back(static_cast<uint8_t>((packet.marker ? 0x80 : 0) |
                                       packet.payloadType));
    put16(out, packet.sequence);
    put32(out, packet.timestamp);
    put32(out, packet.ssrc);
    for (uint32_t c : packet.csrc) put32(out, c);
    if (packet.hasExtension) {
        put16(out, packet.extensionProfile);
        put16(out, static_cast<uint16_t>(packet.extensionData.size() / 4));
        out.insert(out.end(), packet.extensionData.begin(),
                   packet.extensionData.end());
    }
    out.insert(out.end(), packet.payload.begin(), packet.payload.end());
    for (size_t i = 1; i < paddingBytes; ++i) out.push_back(0);
    if (paddingBytes) out.push_back(static_cast<uint8_t>(paddingBytes));
    return out;
}

bool parseRtp(const Bytes &data, RtpPacket &out, std::string &error,
              size_t *headerBytes) {
    if (data.size() < 12) {
        error = "RTP packet shorter than 12-byte header";
        return false;
    }
    if ((data[0] >> 6) != 2) {
        error = "RTP version is not 2";
        return false;
    }
    bool padding = (data[0] & 0x20) != 0;
    bool extension = (data[0] & 0x10) != 0;
    size_t cc = data[0] & 0x0f;
    size_t header = 12 + cc * 4;
    if (data.size() < header) {
        error = "RTP CSRC list overruns packet";
        return false;
    }
    out = RtpPacket{};
    out.marker = (data[1] & 0x80) != 0;
    out.payloadType = data[1] & 0x7f;
    out.sequence = get16(&data[2]);
    out.timestamp = get32(&data[4]);
    out.ssrc = get32(&data[8]);
    for (size_t i = 0; i < cc; ++i) out.csrc.push_back(get32(&data[12 + i * 4]));
    if (extension) {
        if (data.size() < header + 4) {
            error = "RTP extension header overruns packet";
            return false;
        }
        out.hasExtension = true;
        out.extensionProfile = get16(&data[header]);
        size_t extBytes = static_cast<size_t>(get16(&data[header + 2])) * 4;
        if (data.size() < header + 4 + extBytes) {
            error = "RTP extension data overruns packet";
            return false;
        }
        out.extensionData.assign(data.begin() + header + 4,
                                 data.begin() + header + 4 + extBytes);
        header += 4 + extBytes;
    }
    size_t end = data.size();
    if (padding) {
        if (end <= header) {
            error = "RTP padding bit set but no payload";
            return false;
        }
        size_t pad = data.back();
        if (pad == 0 || pad > end - header) {
            error = "RTP padding count invalid";
            return false;
        }
        end -= pad;
    }
    out.payload.assign(data.begin() + header, data.begin() + end);
    if (headerBytes) *headerBytes = header;
    return true;
}

// ------------------------------------------------------------ SeqTracker
void SeqTracker::reset() { *this = SeqTracker{}; }

int64_t SeqTracker::update(uint16_t seq) {
    if (!started_) {
        started_ = true;
        baseSeq_ = maxSeq_ = seq;
        roc_ = 0;
        received_ = 1;
        highestIndex_ = seq;
        window_ = 1;
        return highestIndex_;
    }
    int diff = seqDiff(seq, maxSeq_);
    int64_t index;
    if (diff > 0) {
        // Forward jump; a wrap past 65535 bumps the ROC.
        if (seq < maxSeq_) ++roc_;
        index = (static_cast<int64_t>(roc_) << 16) | seq;
        int64_t shift = index - highestIndex_;
        window_ = shift >= 64 ? 1 : ((window_ << shift) | 1);
        maxSeq_ = seq;
        highestIndex_ = index;
    } else {
        // Behind the max: same ROC unless it wrapped the other way.
        uint32_t r = roc_;
        if (seq > maxSeq_ && roc_ > 0) --r;
        index = (static_cast<int64_t>(r) << 16) | seq;
        int64_t back = highestIndex_ - index;
        if (back >= 64) {
            ++duplicates_;
            return -1;  // too old to distinguish; treat as duplicate
        }
        uint64_t bit = 1ull << back;
        if (window_ & bit) {
            ++duplicates_;
            return -1;
        }
        window_ |= bit;
    }
    ++received_;
    return index;
}

int64_t SeqTracker::lost() const {
    if (!started_) return 0;
    int64_t expected = highestIndex_ - baseSeq_ + 1;
    int64_t lost = expected - static_cast<int64_t>(received_);
    return lost > 0 ? lost : 0;
}

uint32_t SeqTracker::extendedHighest() const {
    if (!started_) return 0;
    return (roc_ << 16) | maxSeq_;
}

// ------------------------------------------------------------------ RTCP
Bytes buildRtcpSenderReport(const RtcpPacket &packet) {
    if (packet.blocks.size() > 31) return {};
    Bytes out;
    out.push_back(static_cast<uint8_t>(0x80 | packet.blocks.size()));
    out.push_back(static_cast<uint8_t>(RtcpType::SenderReport));
    put16(out, 0);
    put32(out, packet.senderSsrc);
    put32(out, packet.ntpSeconds);
    put32(out, packet.ntpFraction);
    put32(out, packet.rtpTimestamp);
    put32(out, packet.packetCount);
    put32(out, packet.octetCount);
    for (const auto &b : packet.blocks) putReportBlock(out, b);
    finishRtcp(out);
    return out;
}

Bytes buildRtcpReceiverReport(const RtcpPacket &packet) {
    if (packet.blocks.size() > 31) return {};
    Bytes out;
    out.push_back(static_cast<uint8_t>(0x80 | packet.blocks.size()));
    out.push_back(static_cast<uint8_t>(RtcpType::ReceiverReport));
    put16(out, 0);
    put32(out, packet.senderSsrc);
    for (const auto &b : packet.blocks) putReportBlock(out, b);
    finishRtcp(out);
    return out;
}

Bytes buildRtcpBye(const RtcpPacket &packet) {
    if (packet.byeSsrcs.empty() || packet.byeSsrcs.size() > 31) return {};
    Bytes out;
    out.push_back(static_cast<uint8_t>(0x80 | packet.byeSsrcs.size()));
    out.push_back(static_cast<uint8_t>(RtcpType::Bye));
    put16(out, 0);
    for (uint32_t s : packet.byeSsrcs) put32(out, s);
    if (!packet.byeReason.empty()) {
        if (packet.byeReason.size() > 255) return {};
        out.push_back(static_cast<uint8_t>(packet.byeReason.size()));
        out.insert(out.end(), packet.byeReason.begin(),
                   packet.byeReason.end());
        while (out.size() % 4) out.push_back(0);
    }
    finishRtcp(out);
    return out;
}

namespace {
Bytes buildFeedback(RtcpType type, uint8_t fmt, uint32_t senderSsrc,
                    uint32_t mediaSsrc, const Bytes &fci) {
    Bytes out;
    out.push_back(static_cast<uint8_t>(0x80 | (fmt & 0x1f)));
    out.push_back(static_cast<uint8_t>(type));
    put16(out, 0);
    put32(out, senderSsrc);
    put32(out, mediaSsrc);
    out.insert(out.end(), fci.begin(), fci.end());
    while (out.size() % 4) out.push_back(0);
    finishRtcp(out);
    return out;
}
}  // namespace

Bytes buildRtcpPli(uint32_t senderSsrc, uint32_t mediaSsrc) {
    // PSFB fmt=1, no FCI (RFC 4585 §6.3.1).
    return buildFeedback(RtcpType::PayloadFeedback, 1, senderSsrc,
                         mediaSsrc, {});
}

Bytes buildRtcpNack(uint32_t senderSsrc, uint32_t mediaSsrc,
                    const std::vector<RtcpNackEntry> &entries) {
    if (entries.empty()) return {};
    Bytes fci;
    for (const auto &e : entries) {
        put16(fci, e.pid);
        put16(fci, e.blp);
    }
    // RTPFB fmt=1 (RFC 4585 §6.2.1).
    return buildFeedback(RtcpType::TransportFeedback, 1, senderSsrc,
                         mediaSsrc, fci);
}

bool parseRtcpCompound(const Bytes &data, std::vector<RtcpPacket> &out,
                       std::string &error) {
    out.clear();
    size_t off = 0;
    while (off < data.size()) {
        if (data.size() - off < 4) {
            error = "RTCP sub-packet shorter than header";
            return false;
        }
        const uint8_t *p = &data[off];
        if ((p[0] >> 6) != 2) {
            error = "RTCP version is not 2";
            return false;
        }
        bool padding = (p[0] & 0x20) != 0;
        uint8_t count = p[0] & 0x1f;
        size_t bytes = (static_cast<size_t>(get16(p + 2)) + 1) * 4;
        if (bytes < 4 || off + bytes > data.size()) {
            error = "RTCP length overruns datagram";
            return false;
        }
        size_t body = bytes;
        if (padding) {
            size_t pad = p[bytes - 1];
            if (pad == 0 || pad > bytes - 4) {
                error = "RTCP padding count invalid";
                return false;
            }
            body -= pad;
        }
        RtcpPacket pkt;
        pkt.type = static_cast<RtcpType>(p[1]);
        pkt.countOrFmt = count;
        switch (pkt.type) {
            case RtcpType::SenderReport: {
                if (body < 28 + static_cast<size_t>(count) * 24) {
                    error = "RTCP SR truncated";
                    return false;
                }
                pkt.senderSsrc = get32(p + 4);
                pkt.ntpSeconds = get32(p + 8);
                pkt.ntpFraction = get32(p + 12);
                pkt.rtpTimestamp = get32(p + 16);
                pkt.packetCount = get32(p + 20);
                pkt.octetCount = get32(p + 24);
                for (int i = 0; i < count; ++i)
                    pkt.blocks.push_back(getReportBlock(p + 28 + i * 24));
                break;
            }
            case RtcpType::ReceiverReport: {
                if (body < 8 + static_cast<size_t>(count) * 24) {
                    error = "RTCP RR truncated";
                    return false;
                }
                pkt.senderSsrc = get32(p + 4);
                for (int i = 0; i < count; ++i)
                    pkt.blocks.push_back(getReportBlock(p + 8 + i * 24));
                break;
            }
            case RtcpType::Bye: {
                if (body < 4 + static_cast<size_t>(count) * 4) {
                    error = "RTCP BYE truncated";
                    return false;
                }
                for (int i = 0; i < count; ++i)
                    pkt.byeSsrcs.push_back(get32(p + 4 + i * 4));
                if (count) pkt.senderSsrc = pkt.byeSsrcs[0];
                size_t reasonOff = 4 + static_cast<size_t>(count) * 4;
                if (body > reasonOff) {
                    size_t len = p[reasonOff];
                    if (reasonOff + 1 + len > body) {
                        error = "RTCP BYE reason overruns packet";
                        return false;
                    }
                    pkt.byeReason.assign(
                        reinterpret_cast<const char *>(p + reasonOff + 1),
                        len);
                }
                break;
            }
            case RtcpType::TransportFeedback:
            case RtcpType::PayloadFeedback: {
                if (body < 12) {
                    error = "RTCP feedback truncated";
                    return false;
                }
                pkt.senderSsrc = get32(p + 4);
                pkt.mediaSsrc = get32(p + 8);
                pkt.feedbackInfo.assign(p + 12, p + body);
                if (pkt.type == RtcpType::TransportFeedback && count == 1) {
                    if (pkt.feedbackInfo.size() % 4 != 0) {
                        error = "RTCP NACK FCI not a multiple of 4";
                        return false;
                    }
                    for (size_t i = 0; i < pkt.feedbackInfo.size(); i += 4) {
                        pkt.nackEntries.push_back(
                            {get16(&pkt.feedbackInfo[i]),
                             get16(&pkt.feedbackInfo[i + 2])});
                    }
                }
                break;
            }
            default:
                error = "RTCP packet type not supported by foundation";
                return false;
        }
        out.push_back(std::move(pkt));
        off += bytes;
    }
    if (out.empty()) {
        error = "empty RTCP datagram";
        return false;
    }
    return true;
}

bool looksLikeRtcp(const Bytes &data) {
    // RFC 5761 §4: with RTP/RTCP muxing the second octet's packet
    // type range 192..223 distinguishes RTCP from RTP payload types.
    return data.size() >= 2 && (data[0] >> 6) == 2 && data[1] >= 192 &&
           data[1] <= 223;
}

}  // namespace telim::calls::media
