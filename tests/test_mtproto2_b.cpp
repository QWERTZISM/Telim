// Telim MTProto stage 2 worker B: session layer tests.
// Offline only: fake clock, deterministic randomness, server bodies
// constructed with TlWriter. No network, no credentials.
// Build: g++ -std=c++17 -Wall -Wextra -I src tests/test_mtproto2_b.cpp
//        src/mtproto/session.cpp src/mtproto/tl.cpp
//        src/mtproto/crypto.cpp src/mtproto/framing.cpp
//        -lcrypto -lz -o /tmp/test_mt2b

#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include <zlib.h>

#include "mtproto/session.h"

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

struct Fixture {
    int64_t now = 1700000000;
    uint32_t fraction = 0x12345678u;
    uint64_t rngState = 0x9e3779b97f4a7c15ULL;
    Bytes authKey = Bytes(256, 0x42);

    RandomFill random() {
        return [this](uint8_t *out, size_t len) {
            for (size_t i = 0; i < len; ++i) {
                rngState = rngState * 6364136223846793005ULL + 1442695040888963407ULL;
                out[i] = static_cast<uint8_t>(rngState >> 56);
            }
        };
    }
    SessionClock clock() {
        return {[this]() { return now; }, [this]() { return fraction; }};
    }
    MtprotoSessionLayer layer(int64_t salt = 111, int64_t sessionId = 222) {
        return MtprotoSessionLayer(authKey, salt, sessionId, clock(), random());
    }
    // Server msg_id at `now`: low bits 1 (response) or 3 (notification).
    int64_t serverMsgId(uint32_t low = 1, int64_t at = -1) const {
        const int64_t t = at >= 0 ? at : now;
        return static_cast<int64_t>((static_cast<uint64_t>(t) << 32) |
                                    (0x1000u | low));
    }
};

Bytes rpcResultBody(int64_t reqMsgId, const Bytes &result) {
    TlWriter w;
    w.constructorId(kRpcResultId);
    w.i64(reqMsgId);
    w.raw(result);
    return w.take();
}

Bytes containerBody(const std::vector<std::pair<int64_t, Bytes>> &inners,
                    int32_t seqBase = 1) {
    TlWriter w;
    w.constructorId(kMsgContainerId);
    w.i32(static_cast<int32_t>(inners.size()));  // bare count
    int32_t seq = seqBase;
    for (const auto &in : inners) {
        w.i64(in.first);
        w.i32(seq);
        seq += 2;
        w.i32(static_cast<int32_t>(in.second.size()));
        w.raw(in.second);
    }
    return w.take();
}

Bytes gzipBody(const Bytes &plain) {
    z_stream zs{};
    zs.next_in = const_cast<Bytef *>(plain.data());
    zs.avail_in = static_cast<uInt>(plain.size());
    CHECK(deflateInit2(&zs, Z_DEFAULT_COMPRESSION, Z_DEFLATED, 15 + 16, 8,
                       Z_DEFAULT_STRATEGY) == Z_OK);
    Bytes packed;
    uint8_t chunk[4096];
    int rc = Z_OK;
    while (rc == Z_OK) {
        zs.next_out = chunk;
        zs.avail_out = sizeof(chunk);
        rc = deflate(&zs, Z_FINISH);
        packed.insert(packed.end(), chunk, chunk + (sizeof(chunk) - zs.avail_out));
    }
    deflateEnd(&zs);
    CHECK(rc == Z_STREAM_END);
    TlWriter w;
    w.constructorId(kGzipPackedId);
    w.bytes(packed);
    return w.take();
}

void testWrapAndMsgIds() {
    Fixture f;
    auto layer = f.layer();
    CHECK(layer.sessionId() == 222);
    CHECK(layer.currentSalt() == 111);

    // Random session id when 0.
    auto randomSession = f.layer(111, 0);
    CHECK(randomSession.sessionId() != 0);

    const Bytes body = {1, 2, 3, 4};
    EncryptedMessage m1 = layer.wrap(body, true);
    CHECK(m1.salt == 111 && m1.sessionId == 222 && m1.body == body);
    CHECK(m1.seqNo == 1);                       // content: 2*0+1
    CHECK((m1.msgId & 3) == 0);                 // client low bits
    CHECK((m1.msgId >> 32) == f.now);
    EncryptedMessage m2 = layer.wrap(body, false);
    CHECK(m2.seqNo == 2);                       // non-content: 2*1
    CHECK(m2.msgId > m1.msgId);                 // monotonic, frozen clock
    EncryptedMessage m3 = layer.wrap(body, true);
    CHECK(m3.seqNo == 3);                       // content: 2*1+1
    CHECK(m3.msgId > m2.msgId);
    f.now -= 1000;                              // clock runs backwards
    EncryptedMessage m4 = layer.wrap(body, true);
    CHECK(m4.msgId > m3.msgId);
    CHECK((m4.msgId & 3) == 0);
    f.now += 1000;
    CHECK(layer.pending().size() == 4);
    CHECK(layer.isPending(m1.msgId));
    CHECK(layer.pendingOlderThan(0).size() == 4);
    CHECK(layer.pendingOlderThan(100000).empty());

    // encodeOutgoing round-trips through stage-1 framing (client dir).
    Bytes wire;
    std::string error;
    CHECK(layer.encodeOutgoing(body, true, wire, error));
    EncryptedMessage decoded;
    CHECK(decodeEncrypted(f.authKey, true, wire, decoded, error));
    CHECK(decoded.body == body && decoded.sessionId == 222);
}

void testRpcResultAndAck() {
    Fixture f;
    auto layer = f.layer();
    EncryptedMessage req = layer.wrap(Bytes{9}, true);
    EncryptedMessage req2 = layer.wrap(Bytes{8}, true);

    auto events = layer.parse(rpcResultBody(req.msgId, Bytes{0xaa, 0xbb}));
    CHECK(events.size() == 1);
    CHECK(events[0].type == SessionEventType::RpcResult);
    CHECK(events[0].reqMsgId == req.msgId);
    CHECK(events[0].resultBytes == Bytes({0xaa, 0xbb}));
    CHECK(!layer.isPending(req.msgId));  // result implies ack
    CHECK(layer.isPending(req2.msgId));

    // msgs_ack builder round-trip + clears pending.
    auto ackEvents = layer.parse(MtprotoSessionLayer::buildMsgsAck({req2.msgId, 424242}));
    CHECK(ackEvents.size() == 1);
    CHECK(ackEvents[0].type == SessionEventType::MsgsAck);
    CHECK(ackEvents[0].msgIds.size() == 2);
    CHECK(ackEvents[0].msgIds[0] == req2.msgId);
    CHECK(!layer.isPending(req2.msgId));
}

void testContainerAndNesting() {
    Fixture f;
    auto layer = f.layer();
    Bytes pong;
    {
        TlWriter w;
        w.constructorId(kPongId);
        w.i64(555);
        w.i64(777);
        pong = w.take();
    }
    Bytes innerContainer = containerBody(
        {{f.serverMsgId(3) + 16, rpcResultBody(123, Bytes{1})}});
    // Pong is content-related (odd seq), container non-content (even).
    Bytes outer;
    {
        TlWriter w;
        w.constructorId(kMsgContainerId);
        w.i32(2);
        w.i64(f.serverMsgId(1));
        w.i32(1);
        w.i32(static_cast<int32_t>(pong.size()));
        w.raw(pong);
        w.i64(f.serverMsgId(3));
        w.i32(2);
        w.i32(static_cast<int32_t>(innerContainer.size()));
        w.raw(innerContainer);
        outer = w.take();
    }
    // Container envelope is non-content (even seq).
    EncryptedMessage env;
    env.salt = 111;
    env.sessionId = 222;
    env.msgId = f.serverMsgId(3) + 4096;
    env.seqNo = 0;
    env.body = outer;
    auto events = layer.parseEncrypted(env);
    // container, pong, container, rpc_result
    CHECK(events.size() == 4);
    CHECK(events[0].type == SessionEventType::MsgContainer);
    CHECK(events[0].innerCount == 2);
    CHECK(events[1].type == SessionEventType::Pong);
    CHECK(events[1].pingId == 777 && events[1].msgId == 555);
    CHECK(events[2].type == SessionEventType::MsgContainer);
    CHECK(events[3].type == SessionEventType::RpcResult);
    CHECK(events[3].reqMsgId == 123);
}

void testGzip() {
    Fixture f;
    auto layer = f.layer();
    Bytes plain = rpcResultBody(999, Bytes{5, 6, 7});
    auto events = layer.parse(gzipBody(plain));
    CHECK(events.size() == 2);
    CHECK(events[0].type == SessionEventType::GzipPacked);
    CHECK(events[0].error.empty());
    CHECK(events[0].unpackedBytes == plain);
    CHECK(events[1].type == SessionEventType::RpcResult);
    CHECK(events[1].reqMsgId == 999);

    // Corrupt gzip: honest error event, no crash.
    TlWriter w;
    w.constructorId(kGzipPackedId);
    w.bytes(Bytes{1, 2, 3, 4, 5});
    auto bad = layer.parse(w.take());
    CHECK(bad.size() == 1);
    CHECK(bad[0].type == SessionEventType::GzipPacked);
    CHECK(!bad[0].error.empty());
}

void testBadSaltAndBadMsg() {
    Fixture f;
    auto layer = f.layer();
    EncryptedMessage a = layer.wrap(Bytes{1}, true);
    EncryptedMessage b = layer.wrap(Bytes{2}, true);

    TlWriter w;
    w.constructorId(kBadServerSaltId);
    w.i64(a.msgId);
    w.i32(a.seqNo);
    w.i32(48);
    w.i64(333);
    auto events = layer.parse(w.take());
    CHECK(events.size() == 1);
    CHECK(events[0].type == SessionEventType::BadServerSalt);
    CHECK(events[0].newSalt == 333);
    CHECK(events[0].errorCode == 48);
    CHECK(events[0].badMsgId == a.msgId);
    CHECK(!events[0].classification.empty());
    CHECK(layer.currentSalt() == 333);  // adopted immediately
    CHECK(events[0].resendMsgIds.size() == 2);
    CHECK(layer.resendNeeded().size() == 2);
    CHECK(layer.pending().at(b.msgId).body == Bytes{2});  // resendable
    EncryptedMessage c = layer.wrap(Bytes{3}, true);
    CHECK(c.salt == 333);
    layer.clearResendNeeded();
    CHECK(layer.resendNeeded().empty());

    for (int32_t code : {16, 17, 18, 19, 20, 32, 33, 34, 35, 48, 64, 999}) {
        TlWriter bw;
        bw.constructorId(kBadMsgNotificationId);
        bw.i64(a.msgId);
        bw.i32(1);
        bw.i32(code);
        auto ev = layer.parse(bw.take());
        CHECK(ev.size() == 1);
        CHECK(ev[0].type == SessionEventType::BadMsgNotification);
        CHECK(ev[0].errorCode == code);
        CHECK(!ev[0].classification.empty());
    }
    CHECK(MtprotoSessionLayer::classifyBadMsgError(16) !=
          MtprotoSessionLayer::classifyBadMsgError(17));
}

void testFutureSalts() {
    Fixture f;
    auto layer = f.layer();
    EncryptedMessage req = layer.wrap(
        MtprotoSessionLayer::buildGetFutureSalts(2), true);
    // Builder wire check.
    TlReader br(req.body);
    CHECK(br.constructorId() == kGetFutureSaltsId);
    CHECK(br.i32() == 2);

    TlWriter w;
    w.constructorId(kFutureSaltsId);
    w.i64(req.msgId);
    w.i32(static_cast<int32_t>(f.now));
    w.vectorHeader(2);
    w.constructorId(kFutureSaltId);
    w.i32(static_cast<int32_t>(f.now - 10));
    w.i32(static_cast<int32_t>(f.now + 100));
    w.i64(1001);
    w.constructorId(kFutureSaltId);
    w.i32(static_cast<int32_t>(f.now + 100));
    w.i32(static_cast<int32_t>(f.now + 200));
    w.i64(1002);
    auto events = layer.parse(w.take());
    CHECK(events.size() == 1);
    CHECK(events[0].type == SessionEventType::FutureSalts);
    CHECK(events[0].salts.size() == 2);
    CHECK(events[0].salts[0].salt == 1001);
    CHECK(events[0].serverNow == f.now);
    CHECK(!layer.isPending(req.msgId));
    CHECK(layer.currentSalt() == 1001);       // inside first window
    f.now += 150;
    CHECK(layer.currentSalt() == 1002);       // inside second window
    f.now += 100;                             // past both windows
    CHECK(layer.currentSalt() == 111);        // fallback stored salt
    EncryptedMessage m = layer.wrap(Bytes{1}, true);
    CHECK(m.salt == 111);
}

void testNewSessionAndStateInfo() {
    Fixture f;
    auto layer = f.layer();
    {
        TlWriter w;
        w.constructorId(kNewSessionCreatedId);
        w.i64(1111);
        w.i64(2222);
        w.i64(444);
        auto ev = layer.parse(w.take());
        CHECK(ev.size() == 1);
        CHECK(ev[0].type == SessionEventType::NewSessionCreated);
        CHECK(ev[0].firstMsgId == 1111 && ev[0].uniqueId == 2222);
        CHECK(layer.currentSalt() == 444);  // adopted
    }
    {
        TlWriter w;
        w.constructorId(kMsgsStateInfoId);
        w.i64(31337);
        w.string(std::string("\x01\x02", 2));
        auto ev = layer.parse(w.take());
        CHECK(ev.size() == 1 && ev[0].type == SessionEventType::MsgsStateInfo);
        CHECK(ev[0].reqMsgId == 31337 && ev[0].info.size() == 2);
    }
    {
        TlWriter w;
        w.constructorId(kMsgsAllInfoId);
        w.vectorHeader(2);
        w.i64(10);
        w.i64(20);
        w.string(std::string("\x03", 1));
        auto ev = layer.parse(w.take());
        CHECK(ev.size() == 1 && ev[0].type == SessionEventType::MsgsAllInfo);
        CHECK(ev[0].msgIds.size() == 2 && ev[0].info.size() == 1);
    }
    {
        TlWriter w;
        w.constructorId(kMsgDetailedInfoId);
        w.i64(50);
        w.i64(60);
        w.i32(128);
        w.i32(3);
        auto ev = layer.parse(w.take());
        CHECK(ev.size() == 1 && ev[0].type == SessionEventType::MsgDetailedInfo);
        CHECK(ev[0].msgId == 50 && ev[0].answerMsgId == 60);
        CHECK(ev[0].byteCount == 128 && ev[0].status == 3);
    }
    {
        TlWriter w;
        w.constructorId(kMsgNewDetailedInfoId);
        w.i64(70);
        w.i32(64);
        w.i32(1);
        auto ev = layer.parse(w.take());
        CHECK(ev.size() == 1 &&
              ev[0].type == SessionEventType::MsgNewDetailedInfo);
        CHECK(ev[0].answerMsgId == 70 && ev[0].byteCount == 64);
    }
}

void testPingPongAndBuilders() {
    Fixture f;
    auto layer = f.layer();
    auto pingEv = layer.parse(MtprotoSessionLayer::buildPing(0xdead));
    CHECK(pingEv.size() == 1 && pingEv[0].type == SessionEventType::Ping);
    CHECK(pingEv[0].pingId == 0xdead);
    auto pdEv = layer.parse(
        MtprotoSessionLayer::buildPingDelayDisconnect(0xbeef, 75));
    CHECK(pdEv.size() == 1 && pdEv[0].pingId == 0xbeef);
    CHECK(pdEv[0].disconnectDelay == 75);

    TlWriter w;
    w.constructorId(kPongId);
    w.i64(12345);
    w.i64(0xdead);
    auto pongEv = layer.parse(w.take());
    CHECK(pongEv.size() == 1 && pongEv[0].type == SessionEventType::Pong);
    CHECK(pongEv[0].msgId == 12345 && pongEv[0].pingId == 0xdead);

    auto resendEv = layer.parse(
        MtprotoSessionLayer::buildMsgResendReq({11, 22}));
    CHECK(resendEv.size() == 1 &&
          resendEv[0].type == SessionEventType::MsgResendReq);
    CHECK(resendEv[0].msgIds == std::vector<int64_t>({11, 22}));

    auto dropEv = layer.parse(MtprotoSessionLayer::buildRpcDropAnswer(99));
    CHECK(dropEv.size() == 1 &&
          dropEv[0].type == SessionEventType::RpcDropAnswer);
    CHECK(dropEv[0].reqMsgId == 99);

    auto stateReqEv = layer.parse(
        MtprotoSessionLayer::buildMsgsStateReq({7}));
    CHECK(stateReqEv.size() == 1 &&
          stateReqEv[0].type == SessionEventType::MsgsStateReq);

    // rpc_answer_* variants.
    for (uint32_t id : {kRpcAnswerUnknownId, kRpcAnswerDroppedRunningId}) {
        TlWriter aw;
        aw.constructorId(id);
        auto ev = layer.parse(aw.take());
        CHECK(ev.size() == 1);
        CHECK(ev[0].constructorId == id);
        CHECK(ev[0].type != SessionEventType::Unknown);
    }
    {
        TlWriter aw;
        aw.constructorId(kRpcAnswerDroppedId);
        aw.i64(80);
        aw.i32(5);
        aw.i32(256);
        auto ev = layer.parse(aw.take());
        CHECK(ev.size() == 1 &&
              ev[0].type == SessionEventType::RpcAnswerDropped);
        CHECK(ev[0].msgId == 80 && ev[0].byteCount == 256);
    }
}

void testServerMsgIdValidation() {
    Fixture f;
    auto layer = f.layer();
    auto envelope = [&](int64_t msgId, int32_t seqNo, const Bytes &body) {
        EncryptedMessage env;
        env.salt = 111;
        env.sessionId = 222;
        env.msgId = msgId;
        env.seqNo = seqNo;
        env.body = body;
        return layer.parseEncrypted(env);
    };
    const Bytes pongBody = [] {
        TlWriter w;
        w.constructorId(kPongId);
        w.i64(1);
        w.i64(2);
        return w.take();
    }();

    // Valid response (%4==1) and notification (%4==3).
    auto ok1 = envelope(f.serverMsgId(1), 1, pongBody);
    CHECK(ok1.size() == 1 && ok1[0].type == SessionEventType::Pong);
    auto ok3 = envelope(f.serverMsgId(3) + 16, 3, pongBody);
    CHECK(ok3.size() == 1 && ok3[0].type == SessionEventType::Pong);

    // Replay of the first id rejected, body not dispatched.
    auto replay = envelope(f.serverMsgId(1), 1, pongBody);
    CHECK(replay.size() == 1 && replay[0].type == SessionEventType::Error);
    CHECK(replay[0].error.find("replay") != std::string::npos);

    // Client-style low bits (0 and 2) rejected.
    for (uint32_t low : {0u, 2u}) {
        auto ev = envelope(f.serverMsgId(low) + 8192, 1, pongBody);
        CHECK(ev.size() == 1 && ev[0].type == SessionEventType::Error);
    }
    // Too old / too future rejected with honest errors.
    auto old = envelope(f.serverMsgId(1, f.now - 301), 1, pongBody);
    CHECK(old.size() == 1 && old[0].type == SessionEventType::Error);
    CHECK(old[0].error.find("too old") != std::string::npos);
    auto future = envelope(f.serverMsgId(1, f.now + 31), 1, pongBody);
    CHECK(future.size() == 1 && future[0].type == SessionEventType::Error);
    CHECK(future[0].error.find("future") != std::string::npos);
    // Boundary values accepted.
    CHECK(envelope(f.serverMsgId(1, f.now - 300) + 32, 1, pongBody)[0].type ==
          SessionEventType::Pong);
    CHECK(envelope(f.serverMsgId(1, f.now + 30) + 32, 1, pongBody)[0].type ==
          SessionEventType::Pong);

    // Session mismatch rejected.
    EncryptedMessage wrong;
    wrong.sessionId = 999;
    wrong.msgId = f.serverMsgId(1) + 16384;
    wrong.seqNo = 1;
    wrong.body = pongBody;
    auto ev = layer.parseEncrypted(wrong);
    CHECK(ev.size() == 1 && ev[0].type == SessionEventType::Error);

    // Container inner replay: second copy rejected, first dispatched.
    Bytes dup = containerBody({{f.serverMsgId(3) + 32768, pongBody},
                               {f.serverMsgId(3) + 32768, pongBody}});
    auto dupEv = layer.parse(dup);
    CHECK(dupEv.size() == 3);
    CHECK(dupEv[1].type == SessionEventType::Pong);
    CHECK(dupEv[2].type == SessionEventType::Error);
}

void testSeqParity() {
    Fixture f;
    auto layer = f.layer();
    auto envelope = [&](int64_t msgId, int32_t seqNo, const Bytes &body) {
        EncryptedMessage env;
        env.sessionId = 222;
        env.msgId = msgId;
        env.seqNo = seqNo;
        env.body = body;
        return layer.parseEncrypted(env);
    };
    // Content-related rpc_result with even seq: violation + dispatch.
    auto ev = envelope(f.serverMsgId(1), 2, rpcResultBody(1, Bytes{1}));
    CHECK(ev.size() == 2);
    CHECK(ev[0].type == SessionEventType::SeqParityViolation);
    CHECK(ev[1].type == SessionEventType::RpcResult);
    // Non-content msgs_ack with odd seq: violation + dispatch.
    auto ev2 = envelope(f.serverMsgId(3), 1,
                        MtprotoSessionLayer::buildMsgsAck({1}));
    CHECK(ev2.size() == 2);
    CHECK(ev2[0].type == SessionEventType::SeqParityViolation);
    CHECK(ev2[1].type == SessionEventType::MsgsAck);
    // Correct parity: no violation.
    auto ev3 = envelope(f.serverMsgId(3) + 16, 2,
                        MtprotoSessionLayer::buildMsgsAck({1}));
    CHECK(ev3.size() == 1 && ev3[0].type == SessionEventType::MsgsAck);
    CHECK(MtprotoSessionLayer::isContentRelatedConstructor(kRpcResultId));
    CHECK(!MtprotoSessionLayer::isContentRelatedConstructor(kMsgsAckId));
}

void testUnknownAndMalformed() {
    Fixture f;
    auto layer = f.layer();
    TlWriter w;
    w.constructorId(0xdeadbeefu);
    w.i64(42);
    auto ev = layer.parse(w.take());
    CHECK(ev.size() == 1 && ev[0].type == SessionEventType::Unknown);
    CHECK(ev[0].constructorId == 0xdeadbeefu);
    CHECK(ev[0].resultBytes.size() == 8);

    // Empty and truncated bodies: Error, never crash.
    CHECK(layer.parse(Bytes{})[0].type == SessionEventType::Error);
    TlWriter tw;
    tw.constructorId(kPongId);
    tw.i32(1);  // truncated long
    CHECK(layer.parse(tw.take())[0].type == SessionEventType::Error);
    TlWriter cw;
    cw.constructorId(kMsgContainerId);
    cw.i32(5);  // claims 5 inners, none follow
    auto cev = layer.parse(cw.take());
    CHECK(cev.size() == 1 && cev[0].type == SessionEventType::Error);
}

void testDecodeIncomingWire() {
    Fixture f;
    auto layer = f.layer();
    // Fake server: encode with fromClient=false.
    EncryptedMessage serverMsg;
    serverMsg.salt = 111;
    serverMsg.sessionId = 222;
    serverMsg.msgId = f.serverMsgId(1);
    serverMsg.seqNo = 1;
    serverMsg.body = rpcResultBody(777, Bytes{3, 1, 4});
    Bytes wire;
    std::string error;
    auto random = f.random();
    CHECK(encodeEncrypted(f.authKey, false, serverMsg, random, wire, error));
    auto events = layer.decodeIncoming(wire);
    CHECK(events.size() == 1 && events[0].type == SessionEventType::RpcResult);
    CHECK(events[0].reqMsgId == 777);
    // Tampered wire: Error event.
    wire[40] ^= 0xff;
    auto bad = layer.decodeIncoming(wire);
    CHECK(bad.size() == 1 && bad[0].type == SessionEventType::Error);
}

}  // namespace

int main() {
    testWrapAndMsgIds();
    testRpcResultAndAck();
    testContainerAndNesting();
    testGzip();
    testBadSaltAndBadMsg();
    testFutureSalts();
    testNewSessionAndStateInfo();
    testPingPongAndBuilders();
    testServerMsgIdValidation();
    testSeqParity();
    testUnknownAndMalformed();
    testDecodeIncomingWire();
    std::printf("%s: %d checks, %d failures\n",
                failures == 0 ? "PASS" : "FAIL", checks, failures);
    return failures == 0 ? 0 : 1;
}
