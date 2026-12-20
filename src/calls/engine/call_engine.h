// Telim — call media engine seam (batch 12).
//
// The live call path for Telegram 1:1 calls is tgcalls, Telegram's own
// call library (LGPL-3.0) on its WebRTC fork tg_owt (BSD-3-Clause +
// bundled third-party licences). Telim links it as an optional
// dependency (CMake option TELIM_WITH_TGCALLS, see docs/DEVELOPMENT.md);
// no tdesktop code is copied (tdesktop is behaviour reference only).
//
// CallEngine is the one interface the call controller talks to. Two
// backends implement it:
//   * TgcallsEngine (tgcalls_engine.cpp) — compiled only when
//     TELIM_WITH_TGCALLS is on and tg_owt + tgcalls were found. It wraps
//     tgcalls::Meta::Create() and is the only backend that can talk to
//     real Telegram clients.
//   * MockCallEngine (mock_engine.cpp) — always compiled. Deterministic
//     and local: it walks the connection states, loops signalling back,
//     produces audio levels and synthetic video frames. It is what mock
//     mode, the debug hooks and the tests use. It never claims to be
//     live (isLive() == false), and the controller refuses to start or
//     answer a real Telegram call with it.
//
// The old own RTP/SRTP engine (src/calls/media/, PR #6) stays compiled
// as tested groundwork but is NOT on the live call path: it does not
// interoperate with Telegram.
//
// Threading: backends may produce events on their own threads (tgcalls
// does). Every event is queued and handed to the UI thread by drain();
// nothing calls back into the controller from a foreign thread.

#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace telim::calls::engine {

// One server from callStateReady.servers (td_api.tl callServer).
struct ServerEndpoint {
    enum class Kind { TelegramReflector, Webrtc };
    int64_t id = 0;
    std::string ipv4;
    std::string ipv6;
    int32_t port = 0;
    Kind kind = Kind::TelegramReflector;
    // TelegramReflector: 16-byte peer tag, TCP flag.
    std::vector<uint8_t> peerTag;
    bool isTcp = false;
    // Webrtc: STUN/TURN credentials.
    std::string username;
    std::string password;
    bool supportsTurn = false;
    bool supportsStun = false;
};

// Everything a backend needs to start a 1:1 call (from callStateReady
// plus local settings).
struct EngineConfig {
    std::string version;                // negotiated library version
    bool isOutgoing = false;
    bool allowP2p = false;
    bool isVideo = false;
    std::vector<uint8_t> encryptionKey;  // 256 bytes for tgcalls
    std::vector<ServerEndpoint> servers;
    std::string configJson;              // callStateReady.config
    std::string customParameters;        // callStateReady.custom_parameters
    int32_t maxLayer = 92;
    std::string audioInputId;            // "" = system default
    std::string audioOutputId;
    std::string cameraId;                // "" = no camera at start
    std::string logPath;                 // engine log, "" = none
    bool noiseSuppression = true;
};

enum class EngineState {
    Idle,          // not started
    Connecting,    // WaitInit / WaitInitAck
    Established,   // media flowing
    Reconnecting,  // network lost, retrying
    Failed,        // gave up (see lastError)
    Stopped,       // stopped cleanly
};
const char *engineStateName(EngineState s);

// A decoded video frame, RGBA8, ready for cui_image_update.
struct VideoFrame {
    int width = 0;
    int height = 0;
    std::vector<uint8_t> rgba;
    uint64_t sequence = 0;  // increases with every new frame
};

struct EngineEvent {
    enum class Kind {
        State,          // state
        SignalBars,     // intValue 0..4
        SignalingOut,   // bytes -> sendCallSignalingData
        RemoteMedia,    // flag = remote audio muted, flag2 = remote video on
        AudioLevel,     // floatValue 0..1 (local mic)
        RemoteBattery,  // flag = low
        Error,          // text
    };
    Kind kind = Kind::State;
    EngineState state = EngineState::Idle;
    int intValue = 0;
    float floatValue = 0.f;
    bool flag = false;
    bool flag2 = false;
    std::vector<uint8_t> bytes;
    std::string text;
};

// What a stopped engine leaves behind for sendCallDebugInformation /
// sendCallLog and the rating gate.
struct EngineFinalState {
    std::string debugLog;
    bool isRatingSuggested = false;
    std::string logPath;
};

class CallEngine {
public:
    virtual ~CallEngine() = default;
    virtual const char *backendName() const = 0;
    // True only for a backend that interoperates with Telegram.
    virtual bool isLive() const = 0;
    // Library versions this backend speaks, newest first; they go into
    // callProtocol.library_versions of createCall/acceptCall.
    virtual std::vector<std::string> libraryVersions() const = 0;
    virtual int32_t maxLayer() const = 0;

    virtual bool start(const EngineConfig &config) = 0;
    virtual void receiveSignaling(const std::vector<uint8_t> &data) = 0;
    virtual void setMuted(bool muted) = 0;
    virtual void setAudioInput(const std::string &deviceId) = 0;
    virtual void setAudioOutput(const std::string &deviceId) = 0;
    // Camera on/off (deviceId "" = default camera).
    virtual bool setCamera(bool enabled, const std::string &deviceId) = 0;
    // Screen share on/off (sourceId from the screen-source list).
    virtual bool setScreenShare(bool enabled, const std::string &sourceId) = 0;
    virtual bool supportsVideo() const = 0;
    virtual bool supportsScreenShare() const = 0;
    // Latest frames; return false when there is no new frame since
    // `sinceSequence`.
    virtual bool remoteFrame(VideoFrame &out, uint64_t sinceSequence) = 0;
    virtual bool localFrame(VideoFrame &out, uint64_t sinceSequence) = 0;
    // Moves all pending events into `out` (UI thread).
    virtual void drain(std::vector<EngineEvent> &out) = 0;
    // Advances time-driven backends (the mock); tgcalls ignores it.
    virtual void tick(int64_t nowMs) = 0;
    virtual EngineState state() const = 0;
    virtual std::string lastError() const = 0;
    virtual std::string debugInfo() const = 0;
    virtual int64_t preferredRelayId() const = 0;
    virtual EngineFinalState stop() = 0;
};

// Which backend this build has.
bool tgcallsAvailable();             // TELIM_WITH_TGCALLS built + linked
const char *defaultBackendName();    // "tgcalls" or "mock"
// The backend for live calls: tgcalls when available, nullptr otherwise
// (the controller then reports that calls need the tgcalls build).
std::unique_ptr<CallEngine> createLiveEngine();
// Always available: the deterministic local backend.
std::unique_ptr<CallEngine> createMockEngine();
// Library versions to advertise: the tgcalls build's list when linked;
// the mock's list (identical strings, from tgcalls' registry) otherwise.
std::vector<std::string> advertisedLibraryVersions();

// ---------------------------------------------------------------- helpers
// Picks the version both sides speak: the first entry of
// callStateReady.protocol.library_versions that we also support;
// "" when there is none.
std::string negotiateVersion(const std::vector<std::string> &remote,
                             const std::vector<std::string> &ours);

}  // namespace telim::calls::engine
