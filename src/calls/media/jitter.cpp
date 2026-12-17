// Telim — jitter buffer. Fresh code; deterministic injected clock.

#include "calls/media/jitter.h"

namespace telim::calls::media {

JitterBuffer::JitterBuffer(size_t capacityPackets, int64_t targetDelayMs,
                           int64_t frameMs, int64_t maxWaitMs)
    : capacity_(capacityPackets ? capacityPackets : 1),
      targetDelayMs_(targetDelayMs),
      frameMs_(frameMs > 0 ? frameMs : 20),
      maxWaitMs_(maxWaitMs) {}

void JitterBuffer::reset() {
    started_ = false;
    buffer_.clear();
    stats_ = JitterStats{};
}

int64_t JitterBuffer::deadlineFor(int64_t extendedSeq) const {
    return firstArrivalMs_ + targetDelayMs_ +
           (extendedSeq - firstExtended_) * frameMs_;
}

JitterPushResult JitterBuffer::push(const RtpPacket &packet,
                                    int64_t arrivalMs) {
    if (!started_) {
        started_ = true;
        ssrc_ = packet.ssrc;
        firstExtended_ = nextExtended_ = highestExtended_ = packet.sequence;
        firstArrivalMs_ = arrivalMs;
        buffer_[packet.sequence] = packet;
        ++stats_.accepted;
        return JitterPushResult::Accepted;
    }
    if (packet.ssrc != ssrc_) return JitterPushResult::WrongSsrc;

    // Extend the 16-bit sequence relative to the highest seen.
    int diff = seqDiff(packet.sequence,
                       static_cast<uint16_t>(highestExtended_ & 0xffff));
    int64_t extended = highestExtended_ + diff;

    if (extended < nextExtended_) {
        // Already played (duplicate) or skipped as lost (late):
        // both are unusable; report Late once playout passed it and
        // it was never buffered... we cannot distinguish after the
        // fact, so anything behind playout counts as Late, and an
        // exact repeat still in the window counts as Duplicate.
        ++stats_.late;
        return JitterPushResult::Late;
    }
    if (buffer_.count(extended)) {
        ++stats_.duplicates;
        return JitterPushResult::Duplicate;
    }
    if (extended - nextExtended_ >= static_cast<int64_t>(capacity_) ||
        buffer_.size() >= capacity_) {
        ++stats_.overflow;
        return JitterPushResult::Overflow;
    }
    if (extended < highestExtended_) ++stats_.reordered;
    if (extended > highestExtended_) highestExtended_ = extended;
    buffer_[extended] = packet;
    ++stats_.accepted;
    return JitterPushResult::Accepted;
}

JitterPlayout JitterBuffer::playout(int64_t nowMs) {
    JitterPlayout result;
    if (!started_) return result;
    result.sequence = static_cast<uint16_t>(nextExtended_ & 0xffff);
    auto it = buffer_.find(nextExtended_);
    if (it != buffer_.end()) {
        if (nowMs < deadlineFor(nextExtended_)) return JitterPlayout{};
        result.kind = JitterPlayout::Kind::Packet;
        result.packet = std::move(it->second);
        buffer_.erase(it);
        ++nextExtended_;
        ++stats_.played;
        return result;
    }
    // Missing: declare lost once past deadline + grace, but only
    // when a later packet proves the stream continued (otherwise a
    // silent peer would generate endless losses).
    if (highestExtended_ > nextExtended_ &&
        nowMs >= deadlineFor(nextExtended_) + maxWaitMs_) {
        result.kind = JitterPlayout::Kind::Loss;
        ++nextExtended_;
        ++stats_.lost;
        return result;
    }
    return JitterPlayout{};
}

std::vector<uint16_t> JitterBuffer::missingSequences() const {
    std::vector<uint16_t> missing;
    if (!started_) return missing;
    for (int64_t s = nextExtended_; s <= highestExtended_; ++s) {
        if (!buffer_.count(s))
            missing.push_back(static_cast<uint16_t>(s & 0xffff));
    }
    return missing;
}

}  // namespace telim::calls::media
