// Telim call media foundation tests: RTP/RTCP wire formats, jitter
// buffer, SRTP (RFC 3711 Appendix B.3 vectors), UDP loopback
// exchange through the jitter buffer, honest codec/LiveTransport
// states. Offline only: 127.0.0.1 UDP, no live call, no devices.

#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "calls/media/codec.h"
#include "calls/media/jitter.h"
#include "calls/media/rtp.h"
#include "calls/media/srtp.h"
#include "calls/media/udp_transport.h"
#include "ui/calls.h"

using namespace telim::calls::media;

static int g_checks = 0;
static int g_failures = 0;
#define CHECK(cond)                                                     \
    do {                                                                \
        ++g_checks;                                                     \
        if (!(cond)) {                                                  \
            ++g_failures;                                               \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
        }                                                               \
    } while (0)

static Bytes hex(const char *s) {
    Bytes out;
    for (size_t i = 0; s[i] && s[i + 1]; i += 2) {
        auto nib = [](char c) {
            return c <= '9' ? c - '0' : (c | 32) - 'a' + 10;
        };
        out.push_back(static_cast<uint8_t>(nib(s[i]) * 16 + nib(s[i + 1])));
    }
    return out;
}

static RtpPacket makePacket(uint16_t seq, uint8_t fill = 0xAB,
                            size_t payloadLen = 20) {
    RtpPacket p;
    p.payloadType = 111;
    p.sequence = seq;
    p.timestamp = seq * 960;
    p.ssrc = 0x11223344;
    p.payload.assign(payloadLen, fill);
    return p;
}

// ------------------------------------------------------------------ RTP
static void testRtp() {
    RtpPacket p = makePacket(4242);
    p.marker = true;
    p.csrc = {0x01020304, 0x05060708};
    p.hasExtension = true;
    p.extensionProfile = 0xBEDE;
    p.extensionData = {1, 2, 3, 4, 5, 6, 7, 8};
    Bytes wire = buildRtp(p, 4);  // 4 padding bytes
    CHECK(!wire.empty());
    CHECK(wire.size() == 12 + 8 + 12 + 20 + 4);
    CHECK(wire.back() == 4);
    RtpPacket back;
    std::string error;
    size_t header = 0;
    CHECK(parseRtp(wire, back, error, &header));
    CHECK(header == 32);
    CHECK(back.marker && back.payloadType == 111 && back.sequence == 4242);
    CHECK(back.timestamp == p.timestamp && back.ssrc == p.ssrc);
    CHECK(back.csrc == p.csrc);
    CHECK(back.hasExtension && back.extensionProfile == 0xBEDE);
    CHECK(back.extensionData == p.extensionData);
    CHECK(back.payload == p.payload);

    // Malformed inputs rejected.
    CHECK(!parseRtp(Bytes(11, 0x80), back, error));
    Bytes badVersion = buildRtp(makePacket(1));
    badVersion[0] = 0x40;
    CHECK(!parseRtp(badVersion, back, error));
    Bytes truncatedCsrc = buildRtp(p);
    truncatedCsrc.resize(16);
    CHECK(!parseRtp(truncatedCsrc, back, error));
    Bytes badPad = buildRtp(makePacket(2), 4);
    badPad.back() = 200;
    CHECK(!parseRtp(badPad, back, error));
    Bytes zeroPad = buildRtp(makePacket(2), 4);
    zeroPad.back() = 0;
    CHECK(!parseRtp(zeroPad, back, error));
    RtpPacket badPt = makePacket(3);
    badPt.payloadType = 200;
    CHECK(buildRtp(badPt).empty());

    // Sequence arithmetic + tracker (wrap, duplicate, loss).
    CHECK(seqDiff(0, 65535) == 1);
    CHECK(seqDiff(65535, 0) == -1);
    SeqTracker tracker;
    CHECK(tracker.update(65534) == 65534);
    CHECK(tracker.update(65535) == 65535);
    CHECK(tracker.update(0) == 65536);  // ROC bump
    CHECK(tracker.roc() == 1);
    CHECK(tracker.update(2) == 65538);
    CHECK(tracker.lost() == 1);         // seq 1 missing
    CHECK(tracker.update(1) == 65537);  // late fill
    CHECK(tracker.lost() == 0);
    CHECK(tracker.update(1) == -1);     // duplicate
    CHECK(tracker.duplicates() == 1);
    CHECK(tracker.extendedHighest() == ((1u << 16) | 2));
}

// ----------------------------------------------------------------- RTCP
static void testRtcp() {
    RtcpPacket sr;
    sr.senderSsrc = 0x11223344;
    sr.ntpSeconds = 3900000000u;
    sr.ntpFraction = 0x80000000u;
    sr.rtpTimestamp = 123456;
    sr.packetCount = 100;
    sr.octetCount = 20000;
    RtcpReportBlock block;
    block.ssrc = 0x55667788;
    block.fractionLost = 26;
    block.cumulativeLost = -3;  // duplicates: signed 24-bit
    block.extendedHighestSeq = 70000;
    block.jitter = 240;
    block.lastSr = 0xdeadbeef;
    block.delaySinceLastSr = 65536;
    sr.blocks.push_back(block);

    RtcpPacket rr;
    rr.senderSsrc = 0x99aabbcc;
    rr.blocks.push_back(block);

    RtcpPacket bye;
    bye.byeSsrcs = {0x11223344};
    bye.byeReason = "leaving";

    Bytes compound = buildRtcpSenderReport(sr);
    Bytes rrBytes = buildRtcpReceiverReport(rr);
    Bytes pli = buildRtcpPli(0x99aabbcc, 0x11223344);
    Bytes nack = buildRtcpNack(0x99aabbcc, 0x11223344,
                               {{100, 0x0005}, {120, 0}});
    Bytes byeBytes = buildRtcpBye(bye);
    CHECK(compound.size() == 28 + 24);
    CHECK(looksLikeRtcp(compound));
    CHECK(!looksLikeRtcp(buildRtp(makePacket(1))));
    compound.insert(compound.end(), rrBytes.begin(), rrBytes.end());
    compound.insert(compound.end(), pli.begin(), pli.end());
    compound.insert(compound.end(), nack.begin(), nack.end());
    compound.insert(compound.end(), byeBytes.begin(), byeBytes.end());

    std::vector<RtcpPacket> packets;
    std::string error;
    CHECK(parseRtcpCompound(compound, packets, error));
    CHECK(packets.size() == 5);
    CHECK(packets[0].type == RtcpType::SenderReport);
    CHECK(packets[0].ntpSeconds == sr.ntpSeconds);
    CHECK(packets[0].packetCount == 100 && packets[0].octetCount == 20000);
    CHECK(packets[0].blocks.size() == 1);
    CHECK(packets[0].blocks[0].fractionLost == 26);
    CHECK(packets[0].blocks[0].cumulativeLost == -3);
    CHECK(packets[0].blocks[0].extendedHighestSeq == 70000);
    CHECK(packets[0].blocks[0].lastSr == 0xdeadbeef);
    CHECK(packets[1].type == RtcpType::ReceiverReport);
    CHECK(packets[2].type == RtcpType::PayloadFeedback);
    CHECK(packets[2].countOrFmt == 1);  // PLI
    CHECK(packets[2].mediaSsrc == 0x11223344);
    CHECK(packets[3].type == RtcpType::TransportFeedback);
    CHECK(packets[3].nackEntries.size() == 2);
    CHECK(packets[3].nackEntries[0].pid == 100);
    CHECK(packets[3].nackEntries[0].blp == 0x0005);
    CHECK(packets[4].type == RtcpType::Bye);
    CHECK(packets[4].byeReason == "leaving");

    // Malformed: truncated, bad length, unknown type.
    Bytes truncated = compound;
    truncated.resize(compound.size() - 2);
    CHECK(!parseRtcpCompound(truncated, packets, error));
    Bytes badLen = buildRtcpPli(1, 2);
    badLen[3] = 9;
    CHECK(!parseRtcpCompound(badLen, packets, error));
    Bytes unknown = {0x80, 209, 0, 0};
    CHECK(!parseRtcpCompound(unknown, packets, error));
    CHECK(!parseRtcpCompound(Bytes{}, packets, error));
}

// --------------------------------------------------------------- jitter
static void testJitter() {
    // Reorder + duplicate + loss, deterministic clock.
    JitterBuffer jb(10, 60, 20, 0);
    CHECK(jb.push(makePacket(10), 1000) == JitterPushResult::Accepted);
    CHECK(jb.push(makePacket(12), 1020) == JitterPushResult::Accepted);
    CHECK(jb.push(makePacket(11), 1030) == JitterPushResult::Accepted);
    CHECK(jb.stats().reordered == 1);
    CHECK(jb.push(makePacket(11), 1031) == JitterPushResult::Duplicate);
    CHECK(jb.push(makePacket(14), 1040) == JitterPushResult::Accepted);
    CHECK(jb.missingSequences() == std::vector<uint16_t>{13});

    // Nothing due before first deadline (1000+60).
    CHECK(jb.playout(1059).kind == JitterPlayout::Kind::None);
    auto p10 = jb.playout(1060);
    CHECK(p10.kind == JitterPlayout::Kind::Packet && p10.sequence == 10);
    auto p11 = jb.playout(1080);
    CHECK(p11.kind == JitterPlayout::Kind::Packet && p11.sequence == 11);
    auto p12 = jb.playout(1100);
    CHECK(p12.kind == JitterPlayout::Kind::Packet && p12.sequence == 12);
    // 13 missing, 14 buffered: loss declared at its deadline.
    CHECK(jb.playout(1119).kind == JitterPlayout::Kind::None);
    auto loss = jb.playout(1120);
    CHECK(loss.kind == JitterPlayout::Kind::Loss && loss.sequence == 13);
    auto p14 = jb.playout(1140);
    CHECK(p14.kind == JitterPlayout::Kind::Packet && p14.sequence == 14);
    CHECK(jb.stats().played == 4 && jb.stats().lost == 1);
    // Late arrival after playout passed it.
    CHECK(jb.push(makePacket(13), 1150) == JitterPushResult::Late);
    // Wrong SSRC refused.
    RtpPacket other = makePacket(15);
    other.ssrc = 0x99999999;
    CHECK(jb.push(other, 1160) == JitterPushResult::WrongSsrc);

    // Burst loss: 5 consecutive missing declared one by one.
    JitterBuffer burst(20, 40, 20, 0);
    burst.push(makePacket(100), 0);
    burst.push(makePacket(106), 20);
    int losses = 0, played = 0;
    for (int64_t t = 40; t <= 200; t += 20) {
        auto out = burst.playout(t);
        if (out.kind == JitterPlayout::Kind::Loss) ++losses;
        if (out.kind == JitterPlayout::Kind::Packet) ++played;
    }
    CHECK(played == 2 && losses == 5);

    // Overflow: window bound enforced.
    JitterBuffer small(3, 60, 20, 0);
    small.push(makePacket(0), 0);
    CHECK(small.push(makePacket(5), 0) == JitterPushResult::Overflow);

    // Sequence wrap across 65535 -> 0.
    JitterBuffer wrap(10, 0, 20, 0);
    wrap.push(makePacket(65535), 0);
    wrap.push(makePacket(0), 0);
    wrap.push(makePacket(1), 0);
    CHECK(wrap.playout(0).sequence == 65535);
    CHECK(wrap.playout(20).sequence == 0);
    CHECK(wrap.playout(40).sequence == 1);
}

// ----------------------------------------------------------------- SRTP
static void testSrtp() {
    // RFC 3711 Appendix B.3 key derivation vectors.
    Bytes masterKey = hex("E1F97A0D3E018BE0D64FA32C06DE4139");
    Bytes masterSalt = hex("0EC675AD498AFEEBB6960B3AABE6");
    SrtpSessionKeys keys = srtpDeriveSessionKeys(masterKey, masterSalt);
    CHECK(keys.encryptionKey == hex("C61E7A93744F39EE10734AFE3FF7A087"));
    CHECK(keys.salt == hex("30CBBC08863D8C85D49DB34A9AE1"));
    CHECK(keys.authKey ==
          hex("CEBE321F6FF7716B6FD4AB49AF256A156D38BAA4"));
    CHECK(keys.rtcpEncryptionKey.size() == 16);
    CHECK(keys.rtcpEncryptionKey != keys.encryptionKey);
    CHECK(srtpDeriveKey(Bytes(8, 0), masterSalt, 0, 16).empty());

    SrtpContext send, recv;
    CHECK(send.init(masterKey, masterSalt));
    CHECK(recv.init(masterKey, masterSalt));
    CHECK(!send.init(Bytes(4, 0), masterSalt));

    Bytes clear = buildRtp(makePacket(777, 0x5A, 60));
    Bytes protectedPacket, recovered;
    CHECK(send.protectRtp(clear, 0, protectedPacket));
    CHECK(protectedPacket.size() == clear.size() + 10);  // auth tag
    // Header in clear, payload encrypted.
    CHECK(std::memcmp(protectedPacket.data(), clear.data(), 12) == 0);
    CHECK(std::memcmp(&protectedPacket[12], &clear[12], 60) != 0);
    CHECK(recv.unprotectRtp(protectedPacket, 0, recovered));
    CHECK(recovered == clear);
    // Replay rejected.
    CHECK(!recv.unprotectRtp(protectedPacket, 0, recovered));
    // Tamper rejected.
    Bytes tampered = protectedPacket;
    tampered[20] ^= 0xff;
    Bytes clear2 = buildRtp(makePacket(778, 0x5A, 60));
    Bytes protected2;
    CHECK(send.protectRtp(clear2, 0, protected2));
    Bytes tampered2 = protected2;
    tampered2[20] ^= 0xff;
    CHECK(!recv.unprotectRtp(tampered2, 0, recovered));
    CHECK(recv.unprotectRtp(protected2, 0, recovered));
    CHECK(recovered == clear2);
    // Wrong ROC fails authentication.
    Bytes clear3 = buildRtp(makePacket(779));
    Bytes protected3;
    CHECK(send.protectRtp(clear3, 0, protected3));
    CHECK(!recv.unprotectRtp(protected3, 1, recovered));

    // SRTCP round-trip, encrypted and plain, replay rejected.
    RtcpPacket rr;
    rr.senderSsrc = 0x11223344;
    RtcpReportBlock block;
    block.ssrc = 0x55667788;
    block.fractionLost = 10;
    rr.blocks.push_back(block);
    Bytes clearRtcp = buildRtcpReceiverReport(rr);
    Bytes protectedRtcp, recoveredRtcp;
    CHECK(send.protectRtcp(clearRtcp, true, protectedRtcp));
    CHECK(protectedRtcp.size() == clearRtcp.size() + 4 + 10);
    CHECK(recv.unprotectRtcp(protectedRtcp, recoveredRtcp));
    CHECK(recoveredRtcp == clearRtcp);
    CHECK(!recv.unprotectRtcp(protectedRtcp, recoveredRtcp));  // replay
    CHECK(send.protectRtcp(clearRtcp, false, protectedRtcp));
    CHECK(recv.unprotectRtcp(protectedRtcp, recoveredRtcp));
    CHECK(recoveredRtcp == clearRtcp);
}

// -------------------------------------------------------- codec honesty
static void testCodecHonesty() {
    NullCodec codec;
    CHECK(!codec.available());
    CHECK(!opusCodecAvailable());
    CHECK(opusStatus().find("TODO(P3)") != std::string::npos);
    Bytes encoded;
    std::vector<int16_t> pcm(960, 0), back;
    CHECK(!codec.encode(pcm, encoded));
    CHECK(!codec.decode(encoded, false, back));
    NullAudioCapture capture;
    NullAudioPlayback playback;
    CHECK(!capture.available() && !playback.available());
    CHECK(!capture.readFrame(back));
    CHECK(!playback.writeFrame(pcm));
    CHECK(!liveCallMediaAvailable());
    CHECK(mediaFoundationStatus().find("TODO(P3)") != std::string::npos);

    telim::calls::LiveTransport live;
    CHECK(live.state() == telim::calls::TransportState::Failed);
    CHECK(live.lastError().find("TODO(P3)") != std::string::npos);
    CHECK(live.lastError().find("media foundation") != std::string::npos);
}

// ------------------------------------------------------------ UDP loop
static void exchange(bool withSrtp) {
    UdpTransportConfig cfgA;
    cfgA.ssrc = 0xAAAA0001;
    cfgA.initialSequence = 1000;
    UdpTransportConfig cfgB;
    cfgB.ssrc = 0xBBBB0002;
    cfgB.initialSequence = 2000;
    UdpCallTransport a(cfgA), b(cfgB);
    CHECK(a.bindLocal(0));
    CHECK(b.bindLocal(0));
    CHECK(a.localPort() != 0 && b.localPort() != 0);
    CHECK(a.setRemote("127.0.0.1", b.localPort()));
    CHECK(b.setRemote("127.0.0.1", a.localPort()));
    if (withSrtp) {
        Bytes keyA = hex("00112233445566778899AABBCCDDEEFF");
        Bytes saltA = hex("102132435465768798A9BACBDCE0");
        Bytes keyB = hex("FFEEDDCCBBAA99887766554433221100");
        Bytes saltB = hex("0F1E2D3C4B5A69788796A5B4C3D2");
        CHECK(a.enableSrtp(keyA, saltA, keyB, saltB));
        CHECK(b.enableSrtp(keyB, saltB, keyA, saltA));
    }
    a.start();
    b.start();
    CHECK(a.state() == telim::calls::TransportState::Connected);
    CHECK(std::string(a.name()) == "udp-rtp-foundation");

    // A sends 5 frames; B polls and plays them out in order.
    for (int i = 0; i < 5; ++i) {
        Bytes frame(40, static_cast<uint8_t>(i));
        bool sentOk = a.sendEncodedFrame(frame, i == 0);
        if (!sentOk) std::printf("diag send: %s\n", a.lastError().c_str());
        CHECK(sentOk);
    }
    int64_t now = 10000;
    int processed = 0;
    for (int spin = 0; spin < 100 && processed < 5; ++spin)
        processed += b.poll(now);
    CHECK(processed == 5);
    CHECK(b.malformedReceived() == 0);
    for (int i = 0; i < 5; ++i) {
        auto out = b.receiveEncodedFrame(now + 60 + i * 20);
        CHECK(out.kind == JitterPlayout::Kind::Packet);
        CHECK(out.sequence == 1000 + i);
        CHECK(out.packet.payload == Bytes(40, static_cast<uint8_t>(i)));
        CHECK(out.packet.ssrc == 0xAAAA0001);
    }
    CHECK(b.stats().audioFramesReceived == 5);
    CHECK(a.stats().audioFramesSent == 5);

    // B replies with RTCP RR; A demuxes it and sets signal bars.
    RtcpPacket rr;
    rr.senderSsrc = 0xBBBB0002;
    RtcpReportBlock block;
    block.ssrc = 0xAAAA0001;
    block.fractionLost = 0;
    block.extendedHighestSeq = 1004;
    rr.blocks.push_back(block);
    CHECK(b.sendRtcp(buildRtcpReceiverReport(rr)));
    processed = 0;
    for (int spin = 0; spin < 100 && processed < 1; ++spin)
        processed += a.poll(now);
    CHECK(processed == 1);
    CHECK(a.rtcpReceived() == 1);
    CHECK(a.lastRtcp().size() == 1);
    if (a.lastRtcp().size() == 1 && !a.lastRtcp()[0].blocks.empty())
        CHECK(a.lastRtcp()[0].blocks[0].extendedHighestSeq == 1004);
    else
        std::printf("diag: rtcpReceived=%llu malformed=%llu processed=%d\n",
                    (unsigned long long)a.rtcpReceived(),
                    (unsigned long long)a.malformedReceived(), processed);
    CHECK(a.stats().signalBars == 4);

    // PCM path fails honestly while NullCodec is the only codec.
    std::vector<int16_t> pcm(960, 0);
    CHECK(!a.sendAudioFrame(pcm));
    CHECK(a.lastError().find("NotAvailable") != std::string::npos);

    // Signalling seam queues bytes.
    std::vector<uint8_t> sig = {1, 2, 3}, sigOut;
    CHECK(a.consumeSignaling(sig));
    CHECK(a.produceSignaling(sigOut));
    CHECK(sigOut == sig);

    a.stop();
    b.stop();
    CHECK(a.state() == telim::calls::TransportState::Disconnected);
    CHECK(!a.sendEncodedFrame(Bytes(10, 0)));
}

static void testUdp() {
    exchange(false);
    exchange(true);  // same exchange under SRTP

    // Unbound / no-remote start fails honestly.
    UdpCallTransport lone;
    lone.start();
    CHECK(lone.state() == telim::calls::TransportState::Failed);
    CHECK(!lone.lastError().empty());
}

int main() {
    testRtp();
    testRtcp();
    testJitter();
    testSrtp();
    testCodecHonesty();
    testUdp();
    std::printf("test_callmedia: %d checks, %d failures\n", g_checks,
                g_failures);
    return g_failures ? 1 : 0;
}
