// Telim — call engine factory + mock backend (batch 12).
// See call_engine.h for the design; tgcalls_engine.cpp holds the live
// backend (compiled only with TELIM_WITH_TGCALLS).

#include "calls/engine/call_engine.h"

#include <cmath>
#include <mutex>

namespace telim::calls::engine {

#ifdef TELIM_WITH_TGCALLS
// tgcalls_engine.cpp
std::unique_ptr<CallEngine> createTgcallsEngine();
std::vector<std::string> tgcallsLibraryVersions();
#endif

const char *engineStateName(EngineState s) {
    switch (s) {
        case EngineState::Idle: return "idle";
        case EngineState::Connecting: return "connecting";
        case EngineState::Established: return "established";
        case EngineState::Reconnecting: return "reconnecting";
        case EngineState::Failed: return "failed";
        case EngineState::Stopped: return "stopped";
    }
    return "?";
}

bool tgcallsAvailable() {
#ifdef TELIM_WITH_TGCALLS
    return true;
#else
    return false;
#endif
}

const char *defaultBackendName() {
    return tgcallsAvailable() ? "tgcalls" : "mock";
}

std::string negotiateVersion(const std::vector<std::string> &remote,
                             const std::vector<std::string> &ours) {
    for (const auto &r : remote)
        for (const auto &o : ours)
            if (r == o) return r;
    return std::string();
}

namespace {

// Versions registered by tgcalls (InstanceV2Impl 7/8/9/12/13,
// InstanceV2ReferenceImpl 10/11, InstanceV2CompatImpl 14 at the pinned
// commit), newest first. The mock reports the same strings so request
// shapes are identical in tests; the controller never sends them to
// Telegram from a mock build (it refuses to call without tgcalls).
const std::vector<std::string> &mockVersions() {
    static const std::vector<std::string> v = {
        "14.0.0", "13.0.0", "12.0.0", "11.0.0",
        "10.0.0", "9.0.0",  "8.0.0",  "7.0.0",
    };
    return v;
}

// ---------------------------------------------------------- MockCallEngine
class MockCallEngine final : public CallEngine {
public:
    const char *backendName() const override { return "mock"; }
    bool isLive() const override { return false; }
    std::vector<std::string> libraryVersions() const override {
        return mockVersions();
    }
    int32_t maxLayer() const override { return 92; }

    bool start(const EngineConfig &config) override {
        std::lock_guard<std::mutex> lock(mu_);
        if (state_ != EngineState::Idle) return false;
        config_ = config;
        if (config.encryptionKey.empty()) {
            lastError_ = "no encryption key";
            setState(EngineState::Failed);
            return false;
        }
        cameraOn_ = !config.cameraId.empty() || config.isVideo;
        setState(EngineState::Connecting);
        // The handshake the mock "sends": a tagged blob carrying the
        // version, so tests can see it travel through
        // sendCallSignalingData.
        EngineEvent e;
        e.kind = EngineEvent::Kind::SignalingOut;
        std::string hello = "telim-mock-init:" + config.version;
        e.bytes.assign(hello.begin(), hello.end());
        events_.push_back(std::move(e));
        startedMs_ = -1;
        return true;
    }

    void receiveSignaling(const std::vector<uint8_t> &data) override {
        std::lock_guard<std::mutex> lock(mu_);
        received_ += data.size();
        // Any peer signalling completes the mock handshake.
        if (state_ == EngineState::Connecting && !data.empty()) {
            setState(EngineState::Established);
            pushBars(4);
        }
    }

    void setMuted(bool muted) override {
        std::lock_guard<std::mutex> lock(mu_);
        muted_ = muted;
    }
    void setAudioInput(const std::string &id) override {
        std::lock_guard<std::mutex> lock(mu_);
        config_.audioInputId = id;
    }
    void setAudioOutput(const std::string &id) override {
        std::lock_guard<std::mutex> lock(mu_);
        config_.audioOutputId = id;
    }
    bool setCamera(bool enabled, const std::string &id) override {
        std::lock_guard<std::mutex> lock(mu_);
        cameraOn_ = enabled;
        config_.cameraId = id;
        return true;
    }
    bool setScreenShare(bool enabled, const std::string &) override {
        std::lock_guard<std::mutex> lock(mu_);
        screenOn_ = enabled;
        return true;
    }
    bool supportsVideo() const override { return true; }
    bool supportsScreenShare() const override { return true; }

    bool remoteFrame(VideoFrame &out, uint64_t since) override {
        std::lock_guard<std::mutex> lock(mu_);
        if (state_ != EngineState::Established || !config_.isVideo)
            return false;
        if (frameSeq_ <= since) return false;
        paint(out, 320, 180, frameSeq_, false);
        return true;
    }
    bool localFrame(VideoFrame &out, uint64_t since) override {
        std::lock_guard<std::mutex> lock(mu_);
        if (!(cameraOn_ || screenOn_)) return false;
        if (frameSeq_ <= since) return false;
        paint(out, 160, 120, frameSeq_, true);
        return true;
    }

    void drain(std::vector<EngineEvent> &out) override {
        std::lock_guard<std::mutex> lock(mu_);
        for (auto &e : events_) out.push_back(std::move(e));
        events_.clear();
    }

    void tick(int64_t nowMs) override {
        std::lock_guard<std::mutex> lock(mu_);
        if (startedMs_ < 0) startedMs_ = nowMs;
        if (state_ == EngineState::Established) {
            // ~15 fps synthetic frames, a mic level that follows a
            // slow sine (zero while muted).
            uint64_t seq = (uint64_t)((nowMs - startedMs_) / 66) + 1;
            if (seq != frameSeq_) frameSeq_ = seq;
            EngineEvent lv;
            lv.kind = EngineEvent::Kind::AudioLevel;
            lv.floatValue =
                muted_ ? 0.f
                       : (float)(0.5 + 0.5 * std::sin((nowMs - startedMs_) /
                                                      300.0));
            if (std::fabs(lv.floatValue - lastLevel_) > 0.05f) {
                lastLevel_ = lv.floatValue;
                events_.push_back(lv);
            }
        }
    }

    EngineState state() const override {
        std::lock_guard<std::mutex> lock(mu_);
        return state_;
    }
    std::string lastError() const override {
        std::lock_guard<std::mutex> lock(mu_);
        return lastError_;
    }
    std::string debugInfo() const override {
        std::lock_guard<std::mutex> lock(mu_);
        return std::string("{\"backend\":\"mock\",\"version\":\"") +
               config_.version + "\",\"state\":\"" +
               engineStateName(state_) + "\",\"signaling_received\":" +
               std::to_string(received_) + "}";
    }
    int64_t preferredRelayId() const override {
        std::lock_guard<std::mutex> lock(mu_);
        return config_.servers.empty() ? 0 : config_.servers.front().id;
    }
    EngineFinalState stop() override {
        std::lock_guard<std::mutex> lock(mu_);
        EngineFinalState f;
        f.debugLog = "mock call engine log (version " + config_.version +
                     ")\n";
        f.isRatingSuggested = state_ == EngineState::Established;
        f.logPath = config_.logPath;
        setState(EngineState::Stopped);
        return f;
    }

private:
    void setState(EngineState s) {
        if (state_ == s) return;
        state_ = s;
        EngineEvent e;
        e.kind = EngineEvent::Kind::State;
        e.state = s;
        events_.push_back(e);
    }
    void pushBars(int bars) {
        EngineEvent e;
        e.kind = EngineEvent::Kind::SignalBars;
        e.intValue = bars;
        events_.push_back(e);
    }
    static void paint(VideoFrame &out, int w, int h, uint64_t seq,
                      bool local) {
        out.width = w;
        out.height = h;
        out.sequence = seq;
        out.rgba.resize((size_t)w * h * 4);
        int bar = (int)(seq * 4 % (uint64_t)w);
        for (int y = 0; y < h; y++) {
            for (int x = 0; x < w; x++) {
                uint8_t *p = &out.rgba[((size_t)y * w + x) * 4];
                int g = (x * 255) / w;
                int b = (y * 255) / h;
                if (local) {
                    p[0] = (uint8_t)(40 + g / 3);
                    p[1] = (uint8_t)(90 + b / 3);
                    p[2] = 140;
                } else {
                    p[0] = (uint8_t)(30 + b / 4);
                    p[1] = (uint8_t)(60 + g / 4);
                    p[2] = (uint8_t)(110 + g / 3);
                }
                if (x >= bar && x < bar + 6) {
                    p[0] = p[1] = p[2] = 235;
                }
                p[3] = 255;
            }
        }
    }

    mutable std::mutex mu_;
    EngineConfig config_;
    EngineState state_ = EngineState::Idle;
    std::string lastError_;
    std::vector<EngineEvent> events_;
    bool muted_ = false;
    bool cameraOn_ = false;
    bool screenOn_ = false;
    uint64_t received_ = 0;
    uint64_t frameSeq_ = 0;
    int64_t startedMs_ = -1;
    float lastLevel_ = -1.f;
};

}  // namespace

std::unique_ptr<CallEngine> createMockEngine() {
    return std::make_unique<MockCallEngine>();
}

std::unique_ptr<CallEngine> createLiveEngine() {
#ifdef TELIM_WITH_TGCALLS
    return createTgcallsEngine();
#else
    return nullptr;
#endif
}

std::vector<std::string> advertisedLibraryVersions() {
#ifdef TELIM_WITH_TGCALLS
    return tgcallsLibraryVersions();
#else
    return mockVersions();
#endif
}

}  // namespace telim::calls::engine
