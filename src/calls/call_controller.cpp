// Telim — 1:1 call controller (batch 12). See call_controller.h.

#include "calls/call_controller.h"

#include <ctime>

namespace telim::calls {

namespace {

Json obj(const char *type) {
    Json j = Json::makeObj();
    j.set("@type", Json::makeStr(type));
    return j;
}
std::string str(const Json &o, const char *key) {
    const Json *v = o.find(key);
    return v ? v->asString() : std::string();
}
int64_t num(const Json &o, const char *key, int64_t fb = 0) {
    const Json *v = o.find(key);
    return v ? v->asInt(fb) : fb;
}
bool flag(const Json &o, const char *key) {
    const Json *v = o.find(key);
    return v ? v->asBool(false) : false;
}
int64_t unixNow() { return (int64_t)std::time(nullptr); }

const char kB64[] =
    "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

}  // namespace

std::string base64EncodeBytes(const std::vector<uint8_t> &bytes) {
    std::string out;
    out.reserve((bytes.size() + 2) / 3 * 4);
    for (size_t i = 0; i < bytes.size(); i += 3) {
        uint32_t v = (uint32_t)bytes[i] << 16;
        if (i + 1 < bytes.size()) v |= (uint32_t)bytes[i + 1] << 8;
        if (i + 2 < bytes.size()) v |= bytes[i + 2];
        out += kB64[(v >> 18) & 63];
        out += kB64[(v >> 12) & 63];
        out += (i + 1 < bytes.size()) ? kB64[(v >> 6) & 63] : '=';
        out += (i + 2 < bytes.size()) ? kB64[v & 63] : '=';
    }
    return out;
}

std::vector<uint8_t> base64DecodeBytes(const std::string &text) {
    auto val = [](char c) -> int {
        if (c >= 'A' && c <= 'Z') return c - 'A';
        if (c >= 'a' && c <= 'z') return c - 'a' + 26;
        if (c >= '0' && c <= '9') return c - '0' + 52;
        if (c == '+' || c == '-') return 62;
        if (c == '/' || c == '_') return 63;
        return -1;
    };
    std::vector<uint8_t> out;
    uint32_t acc = 0;
    int bits = 0;
    for (char c : text) {
        if (c == '=') break;
        int v = val(c);
        if (v < 0) continue;  // skip whitespace/newlines
        acc = (acc << 6) | (uint32_t)v;
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            out.push_back((uint8_t)((acc >> bits) & 0xFF));
        }
    }
    return out;
}

Json buildCallProtocol(const std::vector<std::string> &libraryVersions,
                       int32_t maxLayer) {
    Json p = obj("callProtocol");
    p.set("udp_p2p", Json::makeBool(true));
    p.set("udp_reflector", Json::makeBool(true));
    p.set("min_layer", Json::makeInt(65));
    p.set("max_layer", Json::makeInt(maxLayer));
    Json versions = Json::makeArr();
    for (const auto &v : libraryVersions) versions.push(Json::makeStr(v));
    p.set("library_versions", std::move(versions));
    return p;
}

bool parseCallServer(const Json &server, engine::ServerEndpoint &out) {
    if (server.tdType() != "callServer") return false;
    out = engine::ServerEndpoint{};
    out.id = num(server, "id");
    out.ipv4 = str(server, "ip_address");
    out.ipv6 = str(server, "ipv6_address");
    out.port = (int32_t)num(server, "port");
    const Json *type = server.find("type");
    if (!type) return false;
    std::string t = type->tdType();
    if (t == "callServerTypeTelegramReflector") {
        out.kind = engine::ServerEndpoint::Kind::TelegramReflector;
        out.peerTag = base64DecodeBytes(str(*type, "peer_tag"));
        out.isTcp = flag(*type, "is_tcp");
    } else if (t == "callServerTypeWebrtc") {
        out.kind = engine::ServerEndpoint::Kind::Webrtc;
        out.username = str(*type, "username");
        out.password = str(*type, "password");
        out.supportsTurn = flag(*type, "supports_turn");
        out.supportsStun = flag(*type, "supports_stun");
    } else {
        return false;
    }
    return true;
}

bool parseReadyState(const Json &ready, bool isOutgoing, bool isVideo,
                     const std::vector<std::string> &ourVersions,
                     engine::EngineConfig &out, std::string &error) {
    if (ready.tdType() != "callStateReady") {
        error = "not callStateReady";
        return false;
    }
    out = engine::EngineConfig{};
    out.isOutgoing = isOutgoing;
    out.isVideo = isVideo;
    out.allowP2p = flag(ready, "allow_p2p");
    out.configJson = str(ready, "config");
    out.customParameters = str(ready, "custom_parameters");
    std::vector<std::string> remote;
    if (const Json *proto = ready.find("protocol")) {
        if (const Json *mx = proto->find("max_layer"))
            out.maxLayer = (int32_t)mx->asInt(92);
        if (const Json *lv = proto->find("library_versions"))
            if (lv->isArray())
                for (const Json &v : lv->arr) remote.push_back(v.asString());
    }
    out.version = engine::negotiateVersion(remote, ourVersions);
    if (out.version.empty()) {
        error = "no common call library version";
        return false;
    }
    out.encryptionKey = base64DecodeBytes(str(ready, "encryption_key"));
    if (out.encryptionKey.empty()) {
        error = "missing encryption key";
        return false;
    }
    if (const Json *servers = ready.find("servers")) {
        if (servers->isArray()) {
            for (const Json &s : servers->arr) {
                engine::ServerEndpoint ep;
                if (parseCallServer(s, ep)) out.servers.push_back(ep);
            }
        }
    }
    return true;
}

// ------------------------------------------------------------ controller
CallController::CallController(SendFn send, bool mockMode)
    : send_(std::move(send)), mock_(mockMode) {
    if (mock_)
        factory_ = [] { return engine::createMockEngine(); };
    else
        factory_ = [] { return engine::createLiveEngine(); };
}

void CallController::setEngineFactory(EngineFactory factory) {
    factory_ = std::move(factory);
}

bool CallController::liveCapable() const {
    return engine::tgcallsAvailable();
}

std::string CallController::backendName() const {
    if (engine_) return engine_->backendName();
    return mock_ ? "mock" : engine::defaultBackendName();
}

std::vector<std::string> CallController::libraryVersions() const {
    if (engine_) return engine_->libraryVersions();
    return engine::advertisedLibraryVersions();
}

int64_t CallController::send(const Json &req) {
    sent_.push_back(req);
    if (sent_.size() > 64) sent_.erase(sent_.begin());
    if (mock_ || !send_) return 0;
    return send_(req);
}

bool CallController::startOutgoing(Call &call, int64_t userId,
                                   const std::string &name, bool isVideo,
                                   std::string &error) {
    if (call.state != CallState::Idle && call.state != CallState::Discarded &&
        call.state != CallState::Error) {
        error = "You are already in a call.";
        return false;
    }
    engine_ = factory_ ? factory_() : nullptr;
    if (!engine_) {
        error = "Calls need the tgcalls engine, and this build of Telim "
                "was made without it.";
        lastError_ = error;
        return false;
    }
    call = Call{};
    call.userId = userId;
    call.peerName = name;
    call.isVideo = isVideo;
    call.isOutgoing = true;
    call.cameraOn = isVideo;
    call.state = CallState::Pending;
    engineStarted_ = false;
    historyLogged_ = false;
    remoteVideo_ = false;
    Json req = obj("createCall");
    req.set("user_id", Json::makeInt(userId));
    req.set("protocol",
            buildCallProtocol(engine_->libraryVersions(), engine_->maxLayer()));
    req.set("is_video", Json::makeBool(isVideo));
    createExtra_ = send(req);
    if (mock_) {
        call.id = nextMockCallId_++;
        mockPhase_ = 1;  // ringing the peer
        mockPhaseAtMs_ = -1;
    }
    return true;
}

bool CallController::accept(Call &call, std::string &error) {
    if (call.state != CallState::Ringing) {
        error = "There is no incoming call to answer.";
        return false;
    }
    engine_ = factory_ ? factory_() : nullptr;
    if (!engine_) {
        error = "This build of Telim can't answer calls: it was made "
                "without the tgcalls engine.";
        lastError_ = error;
        return false;
    }
    Json req = obj("acceptCall");
    req.set("call_id", Json::makeInt(call.id));
    req.set("protocol",
            buildCallProtocol(engine_->libraryVersions(), engine_->maxLayer()));
    send(req);
    (void)transitionCall(call.state, CallState::ExchangingKeys);
    if (mock_) {
        mockPhase_ = 2;  // keys
        mockPhaseAtMs_ = -1;
    }
    return true;
}

namespace {
Json discardReq(const Call &call, bool disconnected, int64_t connectionId) {
    Json req = obj("discardCall");
    req.set("call_id", Json::makeInt(call.id));
    req.set("is_disconnected", Json::makeBool(disconnected));
    req.set("invite_link", Json::makeStr(""));
    req.set("duration", Json::makeInt(call.state == CallState::Ready
                                          ? call.durationSec
                                          : 0));
    req.set("is_video", Json::makeBool(call.isVideo || call.cameraOn));
    req.set("connection_id", Json::makeInt(connectionId));
    return req;
}
}  // namespace

void CallController::decline(Call &call) {
    if (call.state != CallState::Ringing) return;
    send(discardReq(call, false, 0));
    (void)transitionCall(call.state, CallState::HangingUp);
    if (mock_) {
        mockPhase_ = 9;  // discard
        mockPhaseAtMs_ = -1;
    }
}

void CallController::hangUp(Call &call) {
    if (call.state == CallState::Idle || call.state == CallState::Discarded ||
        call.state == CallState::HangingUp)
        return;
    int64_t relay = engine_ ? engine_->preferredRelayId() : 0;
    send(discardReq(call, false, relay));
    if (!transitionCall(call.state, CallState::HangingUp))
        call.state = CallState::HangingUp;
    if (mock_) {
        mockPhase_ = 9;
        mockPhaseAtMs_ = -1;
    }
}

void CallController::setMuted(Call &call, bool muted) {
    call.muted = muted;
    if (engine_) engine_->setMuted(muted);
}

bool CallController::setCamera(Call &call, bool enabled,
                               const std::string &deviceId) {
    if (!engine_ || !engine_->supportsVideo()) return false;
    if (!engine_->setCamera(enabled, deviceId)) return false;
    call.cameraOn = enabled;
    if (enabled) call.isVideo = true;
    return true;
}

bool CallController::setScreenShare(Call &call, bool enabled,
                                    const std::string &source) {
    if (!engine_ || !engine_->supportsScreenShare()) return false;
    if (!engine_->setScreenShare(enabled, source)) return false;
    call.screenSharing = enabled;
    return true;
}

void CallController::setAudioDevices(const std::string &input,
                                     const std::string &output) {
    audioIn_ = input;
    audioOut_ = output;
    if (engine_) {
        engine_->setAudioInput(input);
        engine_->setAudioOutput(output);
    }
}

void CallController::sendRating(const Call &call, int32_t rating,
                                const std::string &comment,
                                const std::vector<std::string> &problems) {
    send(buildSendCallRating(call.id, rating, comment, problems));
}

void CallController::dismissEnded(Call &call) {
    if (call.state == CallState::Discarded || call.state == CallState::Error ||
        call.state == CallState::Busy) {
        stopEngine(call);
        call = Call{};
        mockPhase_ = 0;
    }
}

void CallController::startEngine(Call &call,
                                 const engine::EngineConfig &config) {
    if (engineStarted_) return;
    if (!engine_) engine_ = factory_ ? factory_() : nullptr;
    if (!engine_) {
        lastError_ = "No call engine";
        call.error = lastError_;
        return;
    }
    engine::EngineConfig cfg = config;
    cfg.audioInputId = audioIn_;
    cfg.audioOutputId = audioOut_;
    engineStarted_ = engine_->start(cfg);
    if (!engineStarted_) {
        lastError_ = engine_->lastError();
        call.error = "The call engine could not start: " + lastError_;
    }
    if (engineStarted_ && call.muted) engine_->setMuted(true);
}

void CallController::stopEngine(Call &) {
    if (engine_ && engineStarted_) (void)engine_->stop();
    engineStarted_ = false;
}

void CallController::onDiscarded(Call &call,
                                 std::vector<CallHistoryEntry> *history) {
    engine::EngineFinalState fin;
    if (engine_ && engineStarted_) fin = engine_->stop();
    engineStarted_ = false;
    if (call.needDebugInformation) {
        std::string info = engine_ ? engine_->debugInfo() : std::string();
        if (info.empty()) info = fin.debugLog;
        send(buildSendCallDebugInformation(call.id, info));
    }
    if (call.needLog && !fin.logPath.empty())
        send(buildSendCallLog(call.id, fin.logPath));
    if (!history) history = history_;
    if (history && !historyLogged_) {
        CallHistoryEntry h;
        h.userId = call.userId;
        h.peerName = call.peerName;
        h.isOutgoing = call.isOutgoing;
        h.isVideo = call.isVideo;
        h.missed = !call.isOutgoing &&
                   (call.discardReason == "callDiscardReasonMissed" ||
                    call.discardReason == "callDiscardReasonDeclined") &&
                   call.durationSec == 0;
        h.date = unixNow();
        h.durationSec = call.durationSec;
        history->insert(history->begin(), h);
        historyLogged_ = true;
    }
}

bool CallController::handleFrame(Call &call, const Json &frame,
                                 std::vector<CallHistoryEntry> *history) {
    std::string type = frame.tdType();
    if (type == "callId") {
        const Json *extra = frame.find("@extra");
        if (extra && createExtra_ != 0 && extra->asInt() == createExtra_) {
            call.id = (int32_t)num(frame, "id");
            createExtra_ = 0;
            return true;
        }
        return false;
    }
    if (type == "updateNewCallSignalingData") {
        int32_t id = (int32_t)num(frame, "call_id");
        if (id != call.id || !engine_) return true;
        engine_->receiveSignaling(base64DecodeBytes(str(frame, "data")));
        return true;
    }
    if (type != "updateCall") return false;
    const Json *inner = frame.find("call");
    if (!inner) return false;
    int32_t id = (int32_t)num(*inner, "id");
    bool ours = call.id == id ||
                (call.id == 0 && call.isOutgoing &&
                 call.state == CallState::Pending &&
                 num(*inner, "user_id") == call.userId);
    bool free = call.state == CallState::Idle;
    if (!ours && !free) {
        // A second call while busy: decline it as busy, like the
        // official clients (one call at a time).
        const Json *st = inner->find("state");
        if (st && st->tdType() == "callStatePending" &&
            flag(*st, "is_received") && !flag(*inner, "is_outgoing")) {
            Call other;
            other.id = id;
            send(discardReq(other, false, 0));
        }
        return true;
    }
    if (free) {
        // New call (incoming, or an outgoing one from another device
        // of ours that TDLib reports): start fresh.
        call = Call{};
        engineStarted_ = false;
        historyLogged_ = false;
        remoteVideo_ = false;
        if (!mock_) engine_.reset();
    }
    std::string peer = call.peerName;
    (void)applyCallObject(call, *inner);
    call.peerName = peer;
    const Json *state = inner->find("state");
    std::string st = state ? state->tdType() : std::string();
    if (st == "callStateReady" && !engineStarted_) {
        engine::EngineConfig cfg;
        std::string err;
        std::vector<std::string> ours =
            engine_ ? engine_->libraryVersions()
                    : engine::advertisedLibraryVersions();
        if (parseReadyState(*state, call.isOutgoing, call.isVideo, ours, cfg,
                            err)) {
            cfg.cameraId = call.cameraOn ? "default" : "";
            startEngine(call, cfg);
            readyAtMs_ = lastTickMs_;
        } else {
            call.error = "Call setup failed: " + err;
            lastError_ = call.error;
            hangUp(call);
        }
    } else if (st == "callStateDiscarded" || st == "callStateError") {
        onDiscarded(call, history);
    }
    return true;
}

void CallController::tick(Call &call, int64_t nowMs) {
    lastTickMs_ = nowMs;
    if (mock_) mockAdvance(call, nowMs);
    if (engine_) {
        engine_->tick(nowMs);
        std::vector<engine::EngineEvent> events;
        engine_->drain(events);
        for (auto &e : events) {
            switch (e.kind) {
                case engine::EngineEvent::Kind::SignalingOut: {
                    Json req = obj("sendCallSignalingData");
                    req.set("call_id", Json::makeInt(call.id));
                    req.set("data", Json::makeStr(base64EncodeBytes(e.bytes)));
                    send(req);
                    if (mock_) {
                        // The mock peer answers with its own init.
                        Json up = obj("updateNewCallSignalingData");
                        up.set("call_id", Json::makeInt(call.id));
                        std::string ack = "telim-mock-ack";
                        up.set("data", Json::makeStr(base64EncodeBytes(
                                           std::vector<uint8_t>(ack.begin(),
                                                                ack.end()))));
                        handleFrame(call, up, nullptr);
                    }
                    break;
                }
                case engine::EngineEvent::Kind::SignalBars:
                    call.signalBars = e.intValue;
                    break;
                case engine::EngineEvent::Kind::RemoteMedia:
                    call.remoteAudioMuted = e.flag;
                    remoteVideo_ = e.flag2;
                    break;
                case engine::EngineEvent::Kind::AudioLevel:
                    micLevel_ = e.floatValue;
                    break;
                case engine::EngineEvent::Kind::RemoteBattery:
                    call.remoteLowBattery = e.flag;
                    break;
                case engine::EngineEvent::Kind::State:
                    if (e.state == engine::EngineState::Failed &&
                        call.state == CallState::Ready) {
                        call.error = "Connection failed.";
                        int64_t relay = engine_->preferredRelayId();
                        send(discardReq(call, true, relay));
                        (void)transitionCall(call.state, CallState::HangingUp);
                        if (mock_) {
                            mockPhase_ = 9;
                            mockPhaseAtMs_ = -1;
                        }
                    } else if (e.state == engine::EngineState::Reconnecting) {
                        call.signalBars = 0;
                    }
                    break;
                case engine::EngineEvent::Kind::Error:
                    call.error = e.text;
                    break;
            }
        }
        if (mock_ && call.isVideo && call.state == CallState::Ready)
            remoteVideo_ = true;
    }
    if (call.state == CallState::Ready && call.startedAt > 0)
        call.durationSec = (int32_t)(unixNow() - call.startedAt);
}

void CallController::mockIncoming(Call &call, int64_t userId,
                                  const std::string &name, bool isVideo) {
    Json st = obj("callStatePending");
    st.set("is_created", Json::makeBool(false));
    st.set("is_received", Json::makeBool(true));
    Json c = obj("call");
    c.set("id", Json::makeInt(nextMockCallId_++));
    c.set("unique_id", Json::makeInt(9100));
    c.set("user_id", Json::makeInt(userId));
    c.set("is_outgoing", Json::makeBool(false));
    c.set("is_video", Json::makeBool(isVideo));
    c.set("state", std::move(st));
    Json up = obj("updateCall");
    up.set("call", std::move(c));
    handleFrame(call, up, nullptr);
    call.peerName = name;
}

// ------------------------------------------------------------ mock peer
// Plays TDLib + the other side in mock mode by feeding the same
// updateCall frames TDLib would send through handleFrame().
void CallController::mockAdvance(Call &call, int64_t nowMs) {
    if (mockPhase_ == 0 || mockPaused_) return;
    if (mockPhaseAtMs_ < 0) mockPhaseAtMs_ = nowMs;
    int64_t elapsed = nowMs - mockPhaseAtMs_;
    auto update = [&](Json state) {
        Json c = obj("call");
        c.set("id", Json::makeInt(call.id));
        c.set("unique_id", Json::makeInt(9000 + call.id));
        c.set("user_id", Json::makeInt(call.userId));
        c.set("is_outgoing", Json::makeBool(call.isOutgoing));
        c.set("is_video", Json::makeBool(call.isVideo));
        c.set("state", std::move(state));
        Json up = obj("updateCall");
        up.set("call", std::move(c));
        handleFrame(call, up, nullptr);
    };
    if (mockPhase_ == 1 && elapsed > 1500) {
        // Peer picked up: keys are being exchanged.
        update(obj("callStateExchangingKeys"));
        mockPhase_ = 2;
        mockPhaseAtMs_ = nowMs;
    } else if (mockPhase_ == 2 && elapsed > 700) {
        Json ready = obj("callStateReady");
        Json proto = buildCallProtocol(engine::advertisedLibraryVersions(), 92);
        ready.set("protocol", std::move(proto));
        Json servers = Json::makeArr();
        Json s = obj("callServer");
        s.set("id", Json::makeInt(7001));
        s.set("ip_address", Json::makeStr("192.0.2.10"));
        s.set("ipv6_address", Json::makeStr(""));
        s.set("port", Json::makeInt(596));
        Json t = obj("callServerTypeTelegramReflector");
        t.set("peer_tag", Json::makeStr(base64EncodeBytes(
                              std::vector<uint8_t>(16, 0x2a))));
        t.set("is_tcp", Json::makeBool(false));
        s.set("type", std::move(t));
        servers.push(std::move(s));
        ready.set("servers", std::move(servers));
        ready.set("config", Json::makeStr("{}"));
        std::vector<uint8_t> key(256);
        for (size_t i = 0; i < key.size(); i++)
            key[i] = (uint8_t)(i * 37 + call.id);
        ready.set("encryption_key", Json::makeStr(base64EncodeBytes(key)));
        Json emojis = Json::makeArr();
        for (const auto &e : fingerprintFromKeyBytes(key))
            emojis.push(Json::makeStr(e));
        ready.set("emojis", std::move(emojis));
        ready.set("allow_p2p", Json::makeBool(true));
        ready.set("is_group_call_supported", Json::makeBool(true));
        ready.set("custom_parameters", Json::makeStr("{}"));
        update(std::move(ready));
        mockPhase_ = 3;  // in call
        mockPhaseAtMs_ = nowMs;
    } else if (mockPhase_ == 9 && elapsed > 400) {
        Json d = obj("callStateDiscarded");
        Json reason = obj(call.state == CallState::HangingUp &&
                                  call.durationSec == 0 && !call.isOutgoing
                              ? "callDiscardReasonDeclined"
                              : "callDiscardReasonHungUp");
        d.set("reason", std::move(reason));
        d.set("need_rating", Json::makeBool(call.durationSec > 0 ||
                                            call.startedAt > 0));
        d.set("need_debug_information", Json::makeBool(false));
        d.set("need_log", Json::makeBool(false));
        mockPhase_ = 0;
        update(std::move(d));
    }
}

}  // namespace telim::calls
