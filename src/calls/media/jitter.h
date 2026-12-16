// Telim — call media foundation: audio jitter buffer.
//
// Reorders RTP packets by extended sequence number, drops
// duplicates and late packets, and hands packets to playout on a
// deterministic schedule driven by an injected clock (milliseconds,
// caller-supplied — no wall clock inside, so tests are exact).
// Missing packets surface as explicit Loss results so the decoder
// can run packet-loss concealment instead of stalling.

#pragma once

#include <cstdint>
#include <map>

#include "calls/media/rtp.h"

namespace telim::calls::media {

enum class JitterPushResult {
    Accepted,
    Duplicate,   // already buffered or already played
    Late,        // sequence behind the playout point
    Overflow,    // reorder window full
    WrongSsrc,   // buffer is bound to the first SSRC seen
};

struct JitterPlayout {
    enum class Kind { None, Packet, Loss } kind = Kind::None;
    RtpPacket packet;      // valid when kind == Packet
    uint16_t sequence = 0; // sequence played or lost
};

struct JitterStats {
    uint64_t accepted = 0;
    uint64_t duplicates = 0;
    uint64_t late = 0;
    uint64_t overflow = 0;
    uint64_t reordered = 0;  // arrived behind a higher sequence
    uint64_t played = 0;
    uint64_t lost = 0;       // declared lost at playout
};

class JitterBuffer {
public:
    // capacityPackets: reorder window size.
    // targetDelayMs: playout delay after the first packet arrives.
    // frameMs: nominal packet interval (20 ms for Opus voice).
    // maxWaitMs: extra grace past a missing packet's deadline
    //   before it is declared lost (0 = declare at deadline).
    explicit JitterBuffer(size_t capacityPackets = 50,
                          int64_t targetDelayMs = 60, int64_t frameMs = 20,
                          int64_t maxWaitMs = 0);

    JitterPushResult push(const RtpPacket &packet, int64_t arrivalMs);

    // Next playout step at `nowMs`. Returns None when the next
    // packet is not due yet (or nothing has arrived).
    JitterPlayout playout(int64_t nowMs);

    void reset();
    size_t size() const { return buffer_.size(); }
    bool started() const { return started_; }
    const JitterStats &stats() const { return stats_; }
    // Sequences currently missing inside the buffered span (for
    // building RTCP NACKs); empty when nothing is missing.
    std::vector<uint16_t> missingSequences() const;

private:
    int64_t deadlineFor(int64_t extendedSeq) const;

    size_t capacity_;
    int64_t targetDelayMs_;
    int64_t frameMs_;
    int64_t maxWaitMs_;

    bool started_ = false;
    uint32_t ssrc_ = 0;
    int64_t firstExtended_ = 0;   // extended seq of first packet
    int64_t nextExtended_ = 0;    // next sequence due for playout
    int64_t highestExtended_ = 0;
    int64_t firstArrivalMs_ = 0;
    std::map<int64_t, RtpPacket> buffer_;
    JitterStats stats_;
};

}  // namespace telim::calls::media
