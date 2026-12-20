// Telim — batch 12 tests: call engine seam + 1:1 call controller.
// State machine through recorded TDLib frames, createCall/acceptCall
// protocol + library_versions shapes, signalling routing both ways
// (base64), callStateReady parsing (servers, key, version), discard ->
// debug info / history / rating gate, busy handling, the mock engine's
// frames and levels, devices and the emoji fingerprint.

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include <pulse/def.h>
#include <pulse/error.h>
#include <unistd.h>

#include "calls/call_controller.h"
#include "calls/engine/call_engine.h"
#include "calls/engine/devices.h"
#include "ui/calls.h"

using telim::Json;
using namespace telim::calls;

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

static std::string type(const Json &j) { return j.tdType(); }
static std::string s(const Json &j, const char *k) {
    const Json *v = j.find(k);
    return v ? v->asString() : std::string();
}
static int64_t n(const Json &j, const char *k) {
    const Json *v = j.find(k);
    return v ? v->asInt() : -1;
}
static bool b(const Json &j, const char *k) {
    const Json *v = j.find(k);
    return v && v->asBool();
}
static Json parse(const std::string &text) {
    Json out;
    telim::JsonParser p(text);
    p.parse(out);
    return out;
}

// ------------------------------------------------------------- base64
static void testBase64() {
    CHECK(base64EncodeBytes({}) == "");
    std::string f = "foobar";
    const char *want[] = {"", "Zg==", "Zm8=", "Zm9v", "Zm9vYg==", "Zm9vYmE=",
                          "Zm9vYmFy"};
    for (size_t i = 0; i <= f.size(); i++) {
        std::vector<uint8_t> in(f.begin(), f.begin() + i);
        CHECK(base64EncodeBytes(in) == want[i]);
        CHECK(base64DecodeBytes(want[i]) == in);
    }
    std::vector<uint8_t> all(256);
    for (int i = 0; i < 256; i++) all[i] = (uint8_t)i;
    CHECK(base64DecodeBytes(base64EncodeBytes(all)) == all);
    // URL-safe alphabet and whitespace tolerated on input.
    CHECK(base64DecodeBytes("-_8=") == base64DecodeBytes("+/8="));
    CHECK(base64DecodeBytes("Zm9v\nYmFy") == std::vector<uint8_t>(f.begin(), f.end()));
}

// ------------------------------------------------- protocol / versions
static void testProtocol() {
    auto versions = engine::advertisedLibraryVersions();
    CHECK(!versions.empty());
    CHECK(versions.front() == "14.0.0");  // newest first (tgcalls' top)
    for (size_t i = 1; i < versions.size(); i++)
        CHECK(std::atoi(versions[i - 1].c_str()) > std::atoi(versions[i].c_str()));
    bool has7 = false, has11 = false;
    for (auto &v : versions) {
        has7 |= v == "7.0.0";
        has11 |= v == "11.0.0";
    }
    CHECK(has7 && has11);

    Json p = buildCallProtocol(versions, 92);
    CHECK(type(p) == "callProtocol");
    CHECK(b(p, "udp_p2p") && b(p, "udp_reflector"));
    CHECK(n(p, "min_layer") == 65);
    CHECK(n(p, "max_layer") == 92);
    const Json *lv = p.find("library_versions");
    CHECK(lv && lv->isArray() && lv->arr.size() == versions.size());
    CHECK(lv && lv->arr[0].asString() == "14.0.0");

    Json create = buildCreateCall(77, false);
    CHECK(type(create) == "createCall");
    CHECK(n(create, "user_id") == 77);
    const Json *cp = create.find("protocol");
    CHECK(cp && cp->find("library_versions")->arr.size() == versions.size());
    Json acc = buildAcceptCall(5);
    CHECK(type(acc) == "acceptCall" && n(acc, "call_id") == 5);
    CHECK(acc.find("protocol") &&
          acc.find("protocol")->find("library_versions")->arr.size() ==
              versions.size());
    // The serialized request is what TdClient sends: check the dump.
    std::string dump = create.dump();
    CHECK(dump.find("\"library_versions\":[\"14.0.0\"") != std::string::npos);

    // Negotiation picks the first remote version we also speak.
    CHECK(engine::negotiateVersion({"99.0.0", "11.0.0", "7.0.0"}, versions) ==
          "11.0.0");
    CHECK(engine::negotiateVersion({"2.4.4"}, versions).empty());
    CHECK(engine::negotiateVersion({}, versions).empty());

    CHECK(std::string(engine::defaultBackendName()) ==
          (engine::tgcallsAvailable() ? "tgcalls" : "mock"));
    CHECK(std::string(engine::engineStateName(engine::EngineState::Established)) ==
          "established");
}

// ---------------------------------------------------- ready parsing
static std::string key256b64() {
    std::vector<uint8_t> key(256);
    for (int i = 0; i < 256; i++) key[i] = (uint8_t)(i ^ 0x5a);
    return base64EncodeBytes(key);
}

static std::string readyJson(const char *versions) {
    std::string tag = base64EncodeBytes(std::vector<uint8_t>(16, 7));
    return std::string(
               "{\"@type\":\"callStateReady\",\"protocol\":{\"@type\":"
               "\"callProtocol\",\"udp_p2p\":true,\"udp_reflector\":true,"
               "\"min_layer\":65,\"max_layer\":92,\"library_versions\":[") +
           versions +
           "]},\"servers\":[{\"@type\":\"callServer\",\"id\":\"123456789\","
           "\"ip_address\":\"149.154.167.1\",\"ipv6_address\":\"2001:b28::1\","
           "\"port\":596,\"type\":{\"@type\":\"callServerTypeTelegramReflector\","
           "\"peer_tag\":\"" + tag + "\",\"is_tcp\":false}},"
           "{\"@type\":\"callServer\",\"id\":\"5\",\"ip_address\":\"203.0.113.9\","
           "\"ipv6_address\":\"\",\"port\":3478,\"type\":{\"@type\":"
           "\"callServerTypeWebrtc\",\"username\":\"u\",\"password\":\"p\","
           "\"supports_turn\":true,\"supports_stun\":true}},"
           "{\"@type\":\"callServer\",\"id\":\"6\",\"ip_address\":\"x\","
           "\"ipv6_address\":\"\",\"port\":1,\"type\":{\"@type\":\"bogus\"}}],"
           "\"config\":\"{\\\"audio_frame_size\\\":60}\",\"encryption_key\":\"" +
           key256b64() +
           "\",\"emojis\":[\"🐶\",\"🍎\",\"🚗\",\"⚽\"],\"allow_p2p\":true,"
           "\"is_group_call_supported\":false,\"custom_parameters\":\"{}\"}";
}

static void testReadyParsing() {
    Json ready = parse(readyJson("\"11.0.0\",\"7.0.0\""));
    CHECK(type(ready) == "callStateReady");
    engine::EngineConfig cfg;
    std::string err;
    CHECK(parseReadyState(ready, true, false,
                          engine::advertisedLibraryVersions(), cfg, err));
    CHECK(cfg.version == "11.0.0");
    CHECK(cfg.isOutgoing && !cfg.isVideo && cfg.allowP2p);
    CHECK(cfg.encryptionKey.size() == 256);
    CHECK(cfg.encryptionKey[1] == (0x01 ^ 0x5a));
    CHECK(cfg.maxLayer == 92);
    CHECK(cfg.configJson == "{\"audio_frame_size\":60}");
    CHECK(cfg.customParameters == "{}");
    CHECK(cfg.servers.size() == 2);  // the bogus type is dropped
    if (cfg.servers.size() == 2) {
        auto &r = cfg.servers[0];
        CHECK(r.kind == engine::ServerEndpoint::Kind::TelegramReflector);
        CHECK(r.id == 123456789);
        CHECK(r.ipv4 == "149.154.167.1" && r.ipv6 == "2001:b28::1");
        CHECK(r.port == 596 && !r.isTcp);
        CHECK(r.peerTag.size() == 16 && r.peerTag[0] == 7);
        auto &w = cfg.servers[1];
        CHECK(w.kind == engine::ServerEndpoint::Kind::Webrtc);
        CHECK(w.username == "u" && w.password == "p");
        CHECK(w.supportsTurn && w.supportsStun);
    }
    // No common version.
    Json old = parse(readyJson("\"2.4.4\""));
    CHECK(!parseReadyState(old, true, false, engine::advertisedLibraryVersions(),
                           cfg, err));
    CHECK(err.find("version") != std::string::npos);
    // Wrong type.
    CHECK(!parseReadyState(parse("{\"@type\":\"callStatePending\"}"), true,
                           false, engine::advertisedLibraryVersions(), cfg, err));
}

// ------------------------------------------------- controller (live)
struct Sent {
    std::vector<Json> reqs;
    int64_t nextExtra = 100;
};

static Json updateCall(int id, int64_t user, bool outgoing, bool video,
                       const std::string &stateJson) {
    return parse("{\"@type\":\"updateCall\",\"call\":{\"@type\":\"call\","
                 "\"id\":" + std::to_string(id) +
                 ",\"unique_id\":\"1\",\"user_id\":" + std::to_string(user) +
                 ",\"is_outgoing\":" + (outgoing ? "true" : "false") +
                 ",\"is_video\":" + (video ? "true" : "false") +
                 ",\"state\":" + stateJson + "}}");
}

static void testControllerOutgoing() {
    Sent sent;
    CallController ctl(
        [&](const Json &r) {
            sent.reqs.push_back(r);
            return sent.nextExtra++;
        },
        /*mockMode=*/false);
    // Inject the mock engine as if it were the live one (the routing is
    // what is under test).
    ctl.setEngineFactory([] { return engine::createMockEngine(); });
    Call call;
    std::string err;
    CHECK(ctl.startOutgoing(call, 42, "Alice", false, err));
    CHECK(call.state == CallState::Pending && call.isOutgoing);
    CHECK(sent.reqs.size() == 1 && type(sent.reqs[0]) == "createCall");
    CHECK(n(sent.reqs[0], "user_id") == 42);
    CHECK(sent.reqs[0].find("protocol")->find("library_versions")->arr.size() ==
          engine::advertisedLibraryVersions().size());
    CHECK(ctl.pendingCreateExtra() == 100);
    // Starting a second call while one is pending is refused.
    CHECK(!ctl.startOutgoing(call, 43, "Bob", false, err));

    // TDLib answers createCall with callId (matched by @extra).
    CHECK(ctl.handleFrame(call, parse("{\"@type\":\"callId\",\"id\":9,\"@extra\":100}"),
                          nullptr));
    CHECK(call.id == 9);
    CHECK(!ctl.handleFrame(call, parse("{\"@type\":\"callId\",\"id\":3,\"@extra\":5}"),
                           nullptr));

    std::vector<CallHistoryEntry> history;
    CHECK(ctl.handleFrame(call,
                          updateCall(9, 42, true, false,
                                     "{\"@type\":\"callStatePending\",\"is_created\":true,"
                                     "\"is_received\":true}"),
                          &history));
    CHECK(call.state == CallState::Pending);
    CHECK(ctl.handleFrame(call,
                          updateCall(9, 42, true, false,
                                     "{\"@type\":\"callStateExchangingKeys\"}"),
                          &history));
    CHECK(call.state == CallState::ExchangingKeys);
    CHECK(ctl.handleFrame(call, updateCall(9, 42, true, false,
                                           readyJson("\"13.0.0\"")),
                          &history));
    CHECK(call.state == CallState::Ready);
    CHECK(call.emojis.size() == 4 && call.emojis[0] == "🐶");
    CHECK(ctl.engine() && ctl.engine()->state() == engine::EngineState::Connecting);

    // The engine's first signalling goes out base64-encoded.
    size_t before = sent.reqs.size();
    ctl.tick(call, 1000);
    CHECK(sent.reqs.size() == before + 1);
    const Json &sig = sent.reqs.back();
    CHECK(type(sig) == "sendCallSignalingData" && n(sig, "call_id") == 9);
    auto bytes = base64DecodeBytes(s(sig, "data"));
    std::string text(bytes.begin(), bytes.end());
    CHECK(text == "telim-mock-init:13.0.0");

    // Peer signalling for another call is ignored; ours reaches the engine.
    CHECK(ctl.handleFrame(call, parse("{\"@type\":\"updateNewCallSignalingData\","
                                      "\"call_id\":8,\"data\":\"AQID\"}"),
                          nullptr));
    CHECK(ctl.engine()->state() == engine::EngineState::Connecting);
    CHECK(ctl.handleFrame(call, parse("{\"@type\":\"updateNewCallSignalingData\","
                                      "\"call_id\":9,\"data\":\"AQID\"}"),
                          nullptr));
    CHECK(ctl.engine()->state() == engine::EngineState::Established);
    ctl.tick(call, 1100);
    CHECK(call.signalBars == 4);

    // Mute reaches the engine (mock level drops to 0).
    ctl.setMuted(call, true);
    CHECK(call.muted);
    ctl.tick(call, 2000);
    ctl.tick(call, 2600);
    CHECK(ctl.micLevel() == 0.f);

    // Hang up -> discardCall with the relay id + duration field.
    call.startedAt -= 65;  // pretend a 65 s call
    ctl.tick(call, 3000);
    CHECK(call.durationSec >= 65);
    ctl.hangUp(call);
    CHECK(call.state == CallState::HangingUp);
    const Json &disc = sent.reqs.back();
    CHECK(type(disc) == "discardCall");
    CHECK(n(disc, "call_id") == 9);
    CHECK(n(disc, "connection_id") == 123456789);
    CHECK(!b(disc, "is_disconnected"));
    CHECK(n(disc, "duration") == 0 || n(disc, "duration") >= 65);

    // Discarded with need_debug_information: engine stopped, debug sent,
    // history logged once, rating gate kept on the call.
    size_t beforeD = sent.reqs.size();
    std::string discarded =
        "{\"@type\":\"callStateDiscarded\",\"reason\":{\"@type\":"
        "\"callDiscardReasonHungUp\"},\"need_rating\":true,"
        "\"need_debug_information\":true,\"need_log\":false}";
    CHECK(ctl.handleFrame(call, updateCall(9, 42, true, false, discarded),
                          &history));
    CHECK(call.state == CallState::Discarded);
    CHECK(call.needRating);
    CHECK(sent.reqs.size() == beforeD + 1);
    CHECK(type(sent.reqs.back()) == "sendCallDebugInformation");
    CHECK(s(sent.reqs.back(), "debug_information").find("\"backend\":\"mock\"") !=
          std::string::npos);
    CHECK(ctl.engine()->state() == engine::EngineState::Stopped);
    CHECK(history.size() == 1 && history[0].userId == 42 &&
          history[0].isOutgoing && !history[0].missed);
    CHECK(ctl.handleFrame(call, updateCall(9, 42, true, false, discarded),
                          &history));
    CHECK(history.size() == 1);

    // Rating: sendCallRating with inputCallDiscarded.
    ctl.sendRating(call, 4, "ok", {"callProblemEcho"});
    const Json &rate = sent.reqs.back();
    CHECK(type(rate) == "sendCallRating" && n(rate, "rating") == 4);
    CHECK(rate.find("call_id") && type(*rate.find("call_id")) == "inputCallDiscarded");

    ctl.dismissEnded(call);
    CHECK(call.state == CallState::Idle && call.id == 0);
}

static void testControllerIncomingAndBusy() {
    Sent sent;
    CallController ctl(
        [&](const Json &r) {
            sent.reqs.push_back(r);
            return sent.nextExtra++;
        },
        false);
    ctl.setEngineFactory([] { return engine::createMockEngine(); });
    Call call;
    std::string pend =
        "{\"@type\":\"callStatePending\",\"is_created\":true,\"is_received\":true}";
    CHECK(ctl.handleFrame(call, updateCall(21, 7, false, true, pend), nullptr));
    CHECK(call.state == CallState::Ringing);
    CHECK(call.id == 21 && call.isVideo && !call.isOutgoing);

    // A second incoming call while ringing is declined (busy).
    size_t before = sent.reqs.size();
    CHECK(ctl.handleFrame(call, updateCall(22, 8, false, false, pend), nullptr));
    CHECK(sent.reqs.size() == before + 1);
    CHECK(type(sent.reqs.back()) == "discardCall" && n(sent.reqs.back(), "call_id") == 22);
    CHECK(call.id == 21 && call.state == CallState::Ringing);

    std::string err;
    CHECK(ctl.accept(call, err));
    CHECK(type(sent.reqs.back()) == "acceptCall" && n(sent.reqs.back(), "call_id") == 21);
    CHECK(sent.reqs.back().find("protocol")->find("library_versions")->arr.size() > 0);
    CHECK(call.state == CallState::ExchangingKeys);
    CHECK(!ctl.accept(call, err));  // not ringing any more

    // Ready with no common version: the call is hung up honestly.
    CHECK(ctl.handleFrame(call, updateCall(21, 7, false, true, readyJson("\"1.0.0\"")),
                          nullptr));
    CHECK(call.error.find("no common call library version") != std::string::npos);
    CHECK(call.state == CallState::HangingUp);
    CHECK(type(sent.reqs.back()) == "discardCall");

    // Missed incoming call goes to history as missed.
    Call c2;
    std::vector<CallHistoryEntry> history;
    CallController ctl2([&](const Json &) { return (int64_t)1; }, false);
    ctl2.setEngineFactory([] { return engine::createMockEngine(); });
    CHECK(ctl2.handleFrame(c2, updateCall(30, 9, false, false, pend), &history));
    CHECK(ctl2.handleFrame(c2, updateCall(30, 9, false, false,
                                          "{\"@type\":\"callStateDiscarded\",\"reason\":"
                                          "{\"@type\":\"callDiscardReasonMissed\"},"
                                          "\"need_rating\":false,\"need_debug_information\":"
                                          "false,\"need_log\":false}"),
                           &history));
    CHECK(history.size() == 1 && history[0].missed);
    CHECK(!c2.needRating);

    // Decline sends discardCall and moves to HangingUp.
    Call c3;
    CallController ctl3([&](const Json &r) { sent.reqs.push_back(r); return (int64_t)1; },
                        false);
    ctl3.setEngineFactory([] { return engine::createMockEngine(); });
    CHECK(ctl3.handleFrame(c3, updateCall(40, 9, false, false, pend), nullptr));
    ctl3.decline(c3);
    CHECK(c3.state == CallState::HangingUp);
    CHECK(type(sent.reqs.back()) == "discardCall" && n(sent.reqs.back(), "duration") == 0);

    // callStateError ends the call.
    Call c4;
    CHECK(ctl3.handleFrame(c4, updateCall(41, 9, false, false, pend), nullptr));
    CHECK(ctl3.handleFrame(c4, updateCall(41, 9, false, false,
                                          "{\"@type\":\"callStateError\",\"error\":{\"@type\":"
                                          "\"error\",\"code\":400,\"message\":\"CALL_PEER_INVALID\"}}"),
                           nullptr));
    CHECK(c4.state == CallState::Error && c4.error == "CALL_PEER_INVALID");

    // Unrelated frames are not consumed.
    CHECK(!ctl3.handleFrame(c4, parse("{\"@type\":\"updateNewMessage\"}"), nullptr));
}

static void testNoEngine() {
    Sent sent;
    CallController ctl(
        [&](const Json &r) {
            sent.reqs.push_back(r);
            return (int64_t)1;
        },
        false);
    ctl.setEngineFactory([] { return std::unique_ptr<engine::CallEngine>(); });
    Call call;
    std::string err;
    CHECK(!ctl.startOutgoing(call, 1, "X", false, err));
    CHECK(err.find("tgcalls") != std::string::npos);
    CHECK(sent.reqs.empty());  // nothing goes to Telegram
    CHECK(ctl.handleFrame(call, updateCall(3, 1, false, false,
                                           "{\"@type\":\"callStatePending\",\"is_created\":true,"
                                           "\"is_received\":true}"),
                          nullptr));
    CHECK(call.state == CallState::Ringing);
    CHECK(!ctl.accept(call, err));
    CHECK(err.find("tgcalls") != std::string::npos);
    ctl.decline(call);  // declining still works without an engine
    CHECK(sent.reqs.size() == 1 && type(sent.reqs[0]) == "discardCall");
}

// --------------------------------------------------- controller (mock)
static void testMockWalk() {
    CallController ctl(nullptr, /*mockMode=*/true);
    std::vector<CallHistoryEntry> history;
    ctl.setHistory(&history);
    Call call;
    std::string err;
    CHECK(ctl.startOutgoing(call, -2, "Alice", true, err));
    CHECK(call.id != 0 && call.state == CallState::Pending);
    int64_t t = 0;
    for (; t < 5000 && call.state != CallState::Ready; t += 100) ctl.tick(call, t);
    CHECK(call.state == CallState::Ready);
    CHECK(call.emojis.size() == 4);
    for (int i = 0; i < 5; i++) ctl.tick(call, t += 100);
    CHECK(ctl.engine() && ctl.engine()->state() == engine::EngineState::Established);
    CHECK(call.signalBars == 4);
    CHECK(ctl.remoteVideoOn());
    engine::VideoFrame frame;
    CHECK(ctl.engine()->remoteFrame(frame, 0));
    CHECK(frame.width == 320 && frame.height == 180 &&
          frame.rgba.size() == 320u * 180u * 4u);
    uint64_t seq = frame.sequence;
    CHECK(!ctl.engine()->remoteFrame(frame, seq));  // no new frame yet
    ctl.tick(call, t += 200);
    CHECK(ctl.engine()->remoteFrame(frame, seq));
    CHECK(ctl.engine()->localFrame(frame, 0));  // camera on for video
    CHECK(frame.width == 160);
    CHECK(ctl.setCamera(call, false, ""));
    CHECK(!call.cameraOn);
    CHECK(!ctl.engine()->localFrame(frame, 0));
    CHECK(ctl.setScreenShare(call, true, "desktop_capturer_screen_0"));
    CHECK(call.screenSharing);
    CHECK(ctl.sentLog().size() >= 2);
    CHECK(type(ctl.sentLog()[0]) == "createCall");
    call.startedAt -= 30;
    ctl.tick(call, t += 100);
    ctl.hangUp(call);
    for (int i = 0; i < 10 && call.state != CallState::Discarded; i++)
        ctl.tick(call, t += 100);
    CHECK(call.state == CallState::Discarded);
    CHECK(call.needRating);
    CHECK(history.size() == 1 && history[0].durationSec >= 30);

    // Incoming mock call rings, accepts, reaches Ready.
    ctl.dismissEnded(call);
    ctl.mockIncoming(call, -5, "Bob", false);
    CHECK(call.state == CallState::Ringing && call.peerName == "Bob");
    CHECK(ctl.accept(call, err));
    for (; t < 20000 && call.state != CallState::Ready; t += 100) ctl.tick(call, t);
    CHECK(call.state == CallState::Ready);
    ctl.decline(call);  // not ringing: no-op
    CHECK(call.state == CallState::Ready);
}

// ----------------------------------------------------------- engine
static void testMockEngine() {
    auto e = engine::createMockEngine();
    CHECK(std::string(e->backendName()) == "mock");
    CHECK(!e->isLive());
    CHECK(e->maxLayer() == 92);
    engine::EngineConfig cfg;
    cfg.version = "11.0.0";
    CHECK(!e->start(cfg));  // no key
    CHECK(e->state() == engine::EngineState::Failed);
    CHECK(e->lastError() == "no encryption key");
    auto e2 = engine::createMockEngine();
    cfg.encryptionKey.assign(256, 1);
    CHECK(e2->start(cfg));
    CHECK(!e2->start(cfg));  // once
    std::vector<engine::EngineEvent> ev;
    e2->drain(ev);
    CHECK(ev.size() == 2);
    CHECK(ev[0].kind == engine::EngineEvent::Kind::State &&
          ev[0].state == engine::EngineState::Connecting);
    CHECK(ev[1].kind == engine::EngineEvent::Kind::SignalingOut);
    ev.clear();
    e2->drain(ev);
    CHECK(ev.empty());
    e2->receiveSignaling({});  // empty does nothing
    CHECK(e2->state() == engine::EngineState::Connecting);
    e2->receiveSignaling({1});
    CHECK(e2->state() == engine::EngineState::Established);
    engine::EngineFinalState fin = e2->stop();
    CHECK(fin.isRatingSuggested);
    CHECK(fin.debugLog.find("11.0.0") != std::string::npos);
    // Without tgcalls there is no live engine.
    if (!engine::tgcallsAvailable()) CHECK(engine::createLiveEngine() == nullptr);
}

// With the tgcalls backend linked: the registry answers, an instance
// starts from a parsed callStateReady and stops cleanly (no network
// peer here, so it never reaches Established).
static void testTgcallsBackend() {
    if (!engine::tgcallsAvailable()) {
        std::printf("calls_engine: tgcalls backend not built, skipping its checks\n");
        return;
    }
    auto e = engine::createLiveEngine();
    CHECK(e != nullptr);
    if (!e) return;
    CHECK(std::string(e->backendName()) == "tgcalls");
    CHECK(e->isLive());
    auto v = e->libraryVersions();
    CHECK(!v.empty());
    CHECK(v == engine::advertisedLibraryVersions());
    CHECK(e->maxLayer() >= 92);
    engine::EngineConfig cfg;
    std::string err;
    std::string versions = "\"" + v.front() + "\"";
    CHECK(parseReadyState(parse(readyJson(versions.c_str())), true, false, v,
                          cfg, err));
    CHECK(cfg.version == v.front());
    CHECK(e->start(cfg));
    CHECK(e->state() == engine::EngineState::Connecting);
    engine::EngineFinalState fin = e->stop();
    CHECK(e->state() == engine::EngineState::Stopped);
    (void)fin;
    // Forced silent audio device (what a machine without a sound server
    // gets): the call still starts and stops instead of aborting.
    setenv("TELIM_CALLS_FAKE_AUDIO", "1", 1);
    auto ef = engine::createLiveEngine();
    CHECK(ef->start(cfg));
    CHECK(ef->state() == engine::EngineState::Connecting);
    (void)ef->stop();
    CHECK(ef->state() == engine::EngineState::Stopped);
    unsetenv("TELIM_CALLS_FAKE_AUDIO");
    // A wrong-size key is refused before tgcalls sees it.
    auto e2 = engine::createLiveEngine();
    cfg.encryptionKey.resize(10);
    CHECK(!e2->start(cfg));
    CHECK(e2->lastError().find("key") != std::string::npos);
}

// ---------------------------------------------------------- devices
static void testDevices() {
    auto l = devices::mockLists();
    CHECK(l.loaded);
    CHECK(l.inputs.size() == 3 && l.inputs[0].id.empty() &&
          l.inputs[0].name == "System default");
    CHECK(l.outputs.size() == 3);
    CHECK(l.cameras.size() == 1 && l.cameras[0].id == "/dev/video0");
    CHECK(l.screens.size() == 1 &&
          l.screens[0].id.rfind("desktop_capturer_screen_", 0) == 0);
    CHECK(devices::describeAudioError("recording", PA_ERR_ACCESS).find("allowed") !=
          std::string::npos);
    CHECK(devices::describeAudioError("connect", PA_ERR_CONNECTIONREFUSED)
              .find("No sound server") != std::string::npos);
    // Real enumeration must not crash or hang without a sound server.
    auto real = devices::enumerate();
    CHECK(real.loaded);
    CHECK(!real.inputs.empty() && real.inputs[0].name == "System default");
    (void)devices::listCameras();
    CHECK(devices::listScreens(":987").empty());  // no such display

    devices::Probe probe;
    probe.startEnumerate(true);
    for (int i = 0; i < 200 && probe.busy(); i++) usleep(5000);
    CHECK(probe.lists().loaded);
    probe.startTestTone("", true);
    for (int i = 0; i < 200 && probe.busy(); i++) usleep(5000);
    CHECK(probe.status() == "Played a test tone.");
    probe.startMicCheck("", true);
    for (int i = 0; i < 200 && probe.busy(); i++) usleep(5000);
    CHECK(probe.status() == "Microphone works." && probe.micLevel() > 0.f);
}

// --------------------------------------------------------- fingerprint
static void testFingerprint() {
    std::vector<uint8_t> key(256);
    for (int i = 0; i < 256; i++) key[i] = (uint8_t)(i * 3);
    auto a = fingerprintFromKeyBytes(key);
    auto b2 = fingerprintFromKeyBytes(key);
    CHECK(a.size() == 4);
    CHECK(fingerprintMatches(a, b2));
    key[0] ^= 1;
    auto c = fingerprintFromKeyBytes(key);
    CHECK(c.size() == 4);
    // The server's emojis win: the ready frame's list is what the
    // call shows.
    Json ready = parse(readyJson("\"11.0.0\""));
    auto em = parseReadyEmojis(ready);
    CHECK(em.size() == 4 && em[3] == "⚽");
}

int main() {
    testBase64();
    testProtocol();
    testReadyParsing();
    testControllerOutgoing();
    testControllerIncomingAndBusy();
    testNoEngine();
    testMockWalk();
    testMockEngine();
    testTgcallsBackend();
    testDevices();
    testFingerprint();
    std::printf("calls_engine: %d checks, %d failures\n", g_checks, g_failures);
    return g_failures ? 1 : 0;
}
