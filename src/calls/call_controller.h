// Telim — 1:1 call controller (batch 12).
//
// Glues TDLib's call API to the media engine (calls/engine):
//   createCall / acceptCall / discardCall with a callProtocol that lists
//   the engine's library versions; updateCall drives the state machine
//   (pending, exchanging keys, ready, hanging up, discarded, error);
//   callStateReady (servers, encryption key, negotiated library version,
//   config, custom parameters) starts the engine; engine signalling goes
//   out with sendCallSignalingData and updateNewCallSignalingData goes
//   into the engine; on discard the engine is stopped, and
//   sendCallDebugInformation / sendCallLog / the rating card follow the
//   server's need_* flags.
//
// Behaviour reference: tdesktop calls/calls_call.cpp (GPLv3, read only,
// nothing copied).
//
// The controller is UI-free and sends through a function, so the tests
// drive it with recorded TDLib frames and a fake sender.

#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "calls/engine/call_engine.h"
#include "json.h"
#include "ui/calls.h"

namespace telim::calls {

// base64 for TDLib `bytes` fields (standard alphabet, padded).
std::string base64EncodeBytes(const std::vector<uint8_t> &bytes);
std::vector<uint8_t> base64DecodeBytes(const std::string &text);

// callProtocol with udp_p2p/udp_reflector, min layer 65, the engine's
// max layer and library versions (newest first).
Json buildCallProtocol(const std::vector<std::string> &libraryVersions,
                       int32_t maxLayer);

// Parses callStateReady into an engine config (version negotiated
// against `ourVersions`). Returns false when the frame is not a
// callStateReady or no common library version exists (`error` says
// which).
bool parseReadyState(const Json &callStateReady, bool isOutgoing,
                     bool isVideo, const std::vector<std::string> &ourVersions,
                     engine::EngineConfig &out, std::string &error);
// Parses one callServer.
bool parseCallServer(const Json &server, engine::ServerEndpoint &out);

class CallController {
public:
    using SendFn = std::function<int64_t(const Json &)>;
    using EngineFactory = std::function<std::unique_ptr<engine::CallEngine>()>;

    // `mockMode`: no TDLib; the controller plays the peer and TDLib
    // locally (state walk, fake key + servers, looped signalling) on
    // the mock engine. Otherwise requests go out through `send` and the
    // engine is the live (tgcalls) one.
    CallController(SendFn send, bool mockMode);

    // Test/debug injection of the engine backend.
    void setEngineFactory(EngineFactory factory);
    bool liveCapable() const;  // a backend that talks to Telegram exists
    std::string backendName() const;
    std::vector<std::string> libraryVersions() const;

    // --- user actions. Each returns false with `error` set when the
    // action cannot run (no engine, wrong state).
    bool startOutgoing(Call &call, int64_t userId, const std::string &name,
                       bool isVideo, std::string &error);
    bool accept(Call &call, std::string &error);
    void decline(Call &call);
    void hangUp(Call &call);
    void setMuted(Call &call, bool muted);
    bool setCamera(Call &call, bool enabled, const std::string &deviceId);
    bool setScreenShare(Call &call, bool enabled, const std::string &source);
    void setAudioDevices(const std::string &input, const std::string &output);
    void sendRating(const Call &call, int32_t rating,
                    const std::string &comment,
                    const std::vector<std::string> &problemTypes);
    void dismissEnded(Call &call);  // Discarded/Error -> Idle
    // Where discarded calls are logged when no list is passed in.
    void setHistory(std::vector<CallHistoryEntry> *history) {
        history_ = history;
    }
    // Mock mode: an incoming call from `userId` starts ringing (the
    // same updateCall frame TDLib sends for a received call).
    // Mock mode: freeze the scripted peer (debug screenshots).
    void setMockPaused(bool paused) { mockPaused_ = paused; }
    void mockIncoming(Call &call, int64_t userId, const std::string &name,
                      bool isVideo);

    // --- TDLib frames. Returns true when the frame was a call frame
    // (updateCall for this or a new call, updateNewCallSignalingData,
    // the callId answer to createCall). A discarded call is appended
    // to `history` once.
    bool handleFrame(Call &call, const Json &frame,
                     std::vector<CallHistoryEntry> *history);

    // --- per frame: drains engine events, advances the mock peer,
    // updates the duration. `nowMs` is a monotonic millisecond clock.
    void tick(Call &call, int64_t nowMs);

    engine::CallEngine *engine() const { return engine_.get(); }
    float micLevel() const { return micLevel_; }
    bool remoteVideoOn() const { return remoteVideo_; }
    const std::string &lastError() const { return lastError_; }
    // Requests sent (live) or that would have been sent (mock): kept for
    // the tests and the debug box.
    const std::vector<Json> &sentLog() const { return sent_; }
    int64_t pendingCreateExtra() const { return createExtra_; }

private:
    int64_t send(const Json &req);
    void startEngine(Call &call, const engine::EngineConfig &config);
    void stopEngine(Call &call);
    void onDiscarded(Call &call, std::vector<CallHistoryEntry> *history);
    void mockAdvance(Call &call, int64_t nowMs);

    SendFn send_;
    bool mock_ = false;
    EngineFactory factory_;
    std::unique_ptr<engine::CallEngine> engine_;
    std::vector<Json> sent_;
    std::string lastError_;
    int64_t createExtra_ = 0;     // @extra of the pending createCall
    bool engineStarted_ = false;
    bool historyLogged_ = false;
    float micLevel_ = 0.f;
    bool remoteVideo_ = false;
    std::string audioIn_, audioOut_;
    std::vector<CallHistoryEntry> *history_ = nullptr;
    // Mock peer script.
    int64_t mockPhaseAtMs_ = -1;
    int mockPhase_ = 0;
    bool mockPaused_ = false;
    int64_t lastTickMs_ = 0;
    int64_t readyAtMs_ = 0;
    int32_t nextMockCallId_ = 500;
};

}  // namespace telim::calls
