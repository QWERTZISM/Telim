// Telim — tgcalls backend of the call engine (batch 12).
//
// Compiled only with -DTELIM_WITH_TGCALLS=ON when tg_owt and tgcalls are
// found (cmake/tgcalls.cmake). Links tgcalls (LGPL-3.0) and tg_owt
// (BSD-3-Clause, WebRTC) as libraries; no tdesktop code is copied —
// tdesktop's calls_call.cpp was read for behaviour only (how the
// callStateReady servers map to tgcalls endpoints / RTC servers).
//
// Mapping (verified against tgcalls at the pinned commit):
//   * callServerTypeTelegramReflector -> tgcalls::Endpoint (UdpRelay /
//     TcpRelay, 16-byte peer tag) AND an RtcServer with login
//     "reflector", password = hex(peer_tag), isTurn = true and a small
//     non-zero id (ReflectorRelayPortFactory matches on these).
//   * callServerTypeWebrtc -> RtcServer STUN and/or TURN entries.
//   * encryption_key (256 bytes) -> tgcalls::EncryptionKey.
// Unverified without a live Telegram account: the whole handshake.

#include "calls/engine/call_engine.h"

#include <algorithm>
#include <array>
#include <cstdlib>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <mutex>

#include "Instance.h"
#include "StaticThreads.h"
#include "VideoCaptureInterface.h"
#include "v2/InstanceV2Impl.h"
#include "v2/InstanceV2ReferenceImpl.h"
#include "v2/InstanceV2CompatImpl.h"

#include "api/video/i420_buffer.h"
#include "api/video/video_frame.h"
#include "api/video/video_sink_interface.h"
#include "libyuv.h"
#include "FakeAudioDeviceModule.h"
#include "api/audio/create_audio_device_module.h"
#include "api/environment/environment_factory.h"
#include "modules/audio_device/include/audio_device.h"

namespace telim::calls::engine {

namespace {

bool registerImplementations() {
    static bool done = [] {
        tgcalls::Register<tgcalls::InstanceV2Impl>();
        tgcalls::Register<tgcalls::InstanceV2ReferenceImpl>();
        tgcalls::Register<tgcalls::InstanceV2CompatImpl>();
        return true;
    }();
    return done;
}

// Audio device for a call. Prefers the platform device (PulseAudio, or
// PipeWire through its Pulse server, falling back to ALSA inside WebRTC).
// When nothing answers (no sound server, no cards: headless sessions, CI,
// containers) WebRTC's voice engine would abort in adm_helpers::Init, so the
// call falls back to tgcalls' FakeAudioDeviceModule: silence in, discard out.
// TELIM_CALLS_FAKE_AUDIO=1 forces the fake device.
std::function<webrtc::scoped_refptr<webrtc::AudioDeviceModule>(webrtc::TaskQueueFactory *)>
audioDeviceModuleCreator(std::atomic<bool> *usedFake) {
    return [usedFake](webrtc::TaskQueueFactory *factory)
               -> webrtc::scoped_refptr<webrtc::AudioDeviceModule> {
        const char *force = std::getenv("TELIM_CALLS_FAKE_AUDIO");
        const bool forceFake = force && *force && *force != '0';
        if (!forceFake) {
            auto adm = webrtc::CreateAudioDeviceModule(
                webrtc::CreateEnvironment(),
                webrtc::AudioDeviceModule::kPlatformDefaultAudio);
            if (adm && adm->Init() == 0 &&
                (adm->PlayoutDevices() > 0 || adm->RecordingDevices() > 0)) {
                if (usedFake) *usedFake = false;
                return adm;
            }
            if (adm) adm->Terminate();
        }
        if (usedFake) *usedFake = true;
        std::fprintf(stderr, "telim: no audio device answered, call uses a silent "
                             "audio device\n");
        return tgcalls::FakeAudioDeviceModule::Creator(
            nullptr, nullptr, tgcalls::FakeAudioDeviceModule::Options())(factory);
    };
}

std::string hexOf(const std::vector<uint8_t> &bytes) {
    static const char kHex[] = "0123456789abcdef";
    std::string out;
    for (uint8_t b : bytes) {
        out += kHex[b >> 4];
        out += kHex[b & 15];
    }
    return out;
}

// Converts webrtc frames to RGBA and keeps the latest one.
class FrameStore final : public webrtc::VideoSinkInterface<webrtc::VideoFrame> {
public:
    void OnFrame(const webrtc::VideoFrame &frame) override {
        auto i420 = frame.video_frame_buffer()->ToI420();
        if (!i420) return;
        int w = i420->width(), h = i420->height();
        std::lock_guard<std::mutex> lock(mu_);
        frame_.width = w;
        frame_.height = h;
        frame_.rgba.resize((size_t)w * h * 4);
        // libyuv "ABGR" is R,G,B,A in memory order.
        libyuv::I420ToABGR(i420->DataY(), i420->StrideY(), i420->DataU(),
                           i420->StrideU(), i420->DataV(), i420->StrideV(),
                           frame_.rgba.data(), w * 4, w, h);
        frame_.sequence = ++seq_;
    }
    bool latest(VideoFrame &out, uint64_t since) {
        std::lock_guard<std::mutex> lock(mu_);
        if (seq_ == 0 || seq_ <= since) return false;
        out = frame_;
        return true;
    }

private:
    std::mutex mu_;
    VideoFrame frame_;
    uint64_t seq_ = 0;
};

class TgcallsEngine final : public CallEngine {
public:
    TgcallsEngine() { registerImplementations(); }
    ~TgcallsEngine() override { (void)stop(); }

    const char *backendName() const override { return "tgcalls"; }
    bool isLive() const override { return true; }
    std::vector<std::string> libraryVersions() const override {
        registerImplementations();
        auto out = tgcalls::Meta::Versions();
        // Newest first, like the official clients (registration order
        // is not version order).
        auto key = [](const std::string &v) {
            std::vector<int> parts;
            size_t i = 0;
            while (i < v.size()) {
                parts.push_back(std::atoi(v.c_str() + i));
                size_t dot = v.find('.', i);
                if (dot == std::string::npos) break;
                i = dot + 1;
            }
            return parts;
        };
        std::sort(out.begin(), out.end(),
                  [&](const std::string &a, const std::string &b) {
                      return key(a) > key(b);
                  });
        return out;
    }
    int32_t maxLayer() const override {
        registerImplementations();
        return tgcalls::Meta::MaxLayer();
    }

    bool start(const EngineConfig &config) override {
        if (instance_) return false;
        if (config.encryptionKey.size() != tgcalls::EncryptionKey::kSize) {
            setError("encryption key has the wrong size");
            return false;
        }
        auto key = std::make_shared<std::array<uint8_t,
                                               tgcalls::EncryptionKey::kSize>>();
        std::copy(config.encryptionKey.begin(), config.encryptionKey.end(),
                  key->begin());

        std::vector<tgcalls::Endpoint> endpoints;
        std::vector<tgcalls::RtcServer> rtcServers;
        uint8_t reflectorId = 0;
        for (const auto &s : config.servers) {
            if (s.kind == ServerEndpoint::Kind::TelegramReflector) {
                if (s.peerTag.size() != 16) continue;
                tgcalls::Endpoint ep;
                ep.endpointId = s.id;
                ep.host.ipv4 = s.ipv4;
                ep.host.ipv6 = s.ipv6;
                ep.port = (uint16_t)s.port;
                ep.type = s.isTcp ? tgcalls::EndpointType::TcpRelay
                                  : tgcalls::EndpointType::UdpRelay;
                std::copy(s.peerTag.begin(), s.peerTag.end(), ep.peerTag);
                endpoints.push_back(ep);
                ++reflectorId;
                for (const std::string *host : {&s.ipv4, &s.ipv6}) {
                    if (host->empty()) continue;
                    tgcalls::RtcServer r;
                    r.id = reflectorId;
                    r.host = *host;
                    r.port = (uint16_t)s.port;
                    r.login = "reflector";
                    r.password = hexOf(s.peerTag);
                    r.isTurn = true;
                    r.isTcp = s.isTcp;
                    rtcServers.push_back(r);
                }
            } else {
                for (const std::string *host : {&s.ipv4, &s.ipv6}) {
                    if (host->empty()) continue;
                    if (s.supportsStun) {
                        tgcalls::RtcServer r;
                        r.host = *host;
                        r.port = (uint16_t)s.port;
                        rtcServers.push_back(r);
                    }
                    if (s.supportsTurn) {
                        tgcalls::RtcServer r;
                        r.host = *host;
                        r.port = (uint16_t)s.port;
                        r.login = s.username;
                        r.password = s.password;
                        r.isTurn = true;
                        rtcServers.push_back(r);
                    }
                }
            }
        }

        tgcalls::Config cfg;
        cfg.initializationTimeout = 30.;
        cfg.receiveTimeout = 20.;
        cfg.dataSaving = tgcalls::DataSaving::Never;
        cfg.enableP2P = config.allowP2p;
        cfg.allowTCP = true;
        cfg.enableStunMarking = false;
        cfg.enableAEC = true;
        cfg.enableNS = config.noiseSuppression;
        cfg.enableAGC = true;
        cfg.enableVolumeControl = true;
        cfg.maxApiLayer = config.maxLayer;
        cfg.logPath.data = config.logPath;
        cfg.customParameters = config.customParameters;
        logPath_ = config.logPath;

        if (!config.cameraId.empty()) {
            capture_ = tgcalls::VideoCaptureInterface::Create(
                tgcalls::StaticThreads::getThreads(),
                config.cameraId == "default" ? std::string() : config.cameraId);
            if (capture_) capture_->setOutput(local_);
        }

        tgcalls::Descriptor d{
            .version = config.version,
            .config = cfg,
            .persistentState = {},
            .endpoints = std::move(endpoints),
            .proxy = nullptr,
            .rtcServers = std::move(rtcServers),
            .initialNetworkType = tgcalls::NetworkType::WiFi,
            .encryptionKey = tgcalls::EncryptionKey(key, config.isOutgoing),
            .mediaDevicesConfig =
                tgcalls::MediaDevicesConfig{
                    .audioInputId = config.audioInputId,
                    .audioOutputId = config.audioOutputId,
                },
            .videoCapture = capture_,
            .stateUpdated =
                [this](tgcalls::State s) {
                    EngineState st = EngineState::Connecting;
                    switch (s) {
                        case tgcalls::State::WaitInit:
                        case tgcalls::State::WaitInitAck:
                            st = EngineState::Connecting;
                            break;
                        case tgcalls::State::Established:
                            st = EngineState::Established;
                            break;
                        case tgcalls::State::Failed:
                            st = EngineState::Failed;
                            break;
                        case tgcalls::State::Reconnecting:
                            st = EngineState::Reconnecting;
                            break;
                    }
                    EngineEvent e;
                    e.kind = EngineEvent::Kind::State;
                    e.state = st;
                    push(std::move(e));
                    state_ = st;
                },
            .signalBarsUpdated =
                [this](int bars) {
                    EngineEvent e;
                    e.kind = EngineEvent::Kind::SignalBars;
                    e.intValue = bars;
                    push(std::move(e));
                },
            .audioLevelUpdated =
                [this](float level) {
                    EngineEvent e;
                    e.kind = EngineEvent::Kind::AudioLevel;
                    e.floatValue = level;
                    push(std::move(e));
                },
            .remoteBatteryLevelIsLowUpdated =
                [this](bool low) {
                    EngineEvent e;
                    e.kind = EngineEvent::Kind::RemoteBattery;
                    e.flag = low;
                    push(std::move(e));
                },
            .remoteMediaStateUpdated =
                [this](tgcalls::AudioState a, tgcalls::VideoState v) {
                    EngineEvent e;
                    e.kind = EngineEvent::Kind::RemoteMedia;
                    e.flag = a == tgcalls::AudioState::Muted;
                    e.flag2 = v == tgcalls::VideoState::Active;
                    push(std::move(e));
                },
            .remotePrefferedAspectRatioUpdated = [](float) {},
            .signalingDataEmitted =
                [this](const std::vector<uint8_t> &data) {
                    EngineEvent e;
                    e.kind = EngineEvent::Kind::SignalingOut;
                    e.bytes = data;
                    push(std::move(e));
                },
        };
        d.createAudioDeviceModule = audioDeviceModuleCreator(&fakeAudio_);
        instance_ = tgcalls::Meta::Create(config.version, std::move(d));
        if (!instance_) {
            setError("tgcalls has no implementation for version " +
                     config.version);
            return false;
        }
        instance_->setIncomingVideoOutput(remote_);
        instance_->setMuteMicrophone(muted_);
        state_ = EngineState::Connecting;
        return true;
    }

    void receiveSignaling(const std::vector<uint8_t> &data) override {
        if (instance_) instance_->receiveSignalingData(data);
    }
    void setMuted(bool muted) override {
        muted_ = muted;
        if (instance_) instance_->setMuteMicrophone(muted);
    }
    void setAudioInput(const std::string &id) override {
        if (instance_) instance_->setAudioInputDevice(id);
    }
    void setAudioOutput(const std::string &id) override {
        if (instance_) instance_->setAudioOutputDevice(id);
    }
    bool setCamera(bool enabled, const std::string &id) override {
        if (!instance_) return false;
        std::string dev = id == "default" ? std::string() : id;
        if (enabled) {
            if (!capture_) {
                capture_ = tgcalls::VideoCaptureInterface::Create(
                    tgcalls::StaticThreads::getThreads(), dev);
                if (!capture_) return false;
                capture_->setOutput(local_);
                instance_->setVideoCapture(capture_);
            } else {
                capture_->switchToDevice(dev, false);
            }
            capture_->setState(tgcalls::VideoState::Active);
        } else if (capture_) {
            capture_->setState(tgcalls::VideoState::Inactive);
        }
        return true;
    }
    bool setScreenShare(bool enabled, const std::string &source) override {
        if (!instance_) return false;
        if (enabled) {
            // tgcalls desktop capture ids look like "desktop_capturer_screen_0".
            if (!capture_) {
                capture_ = tgcalls::VideoCaptureInterface::Create(
                    tgcalls::StaticThreads::getThreads(), source, true);
                if (!capture_) return false;
                capture_->setOutput(local_);
                instance_->setVideoCapture(capture_);
            } else {
                capture_->switchToDevice(source, true);
            }
            capture_->setState(tgcalls::VideoState::Active);
        } else if (capture_) {
            capture_->setState(tgcalls::VideoState::Inactive);
        }
        return true;
    }
    bool supportsVideo() const override {
        return instance_ ? instance_->supportsVideo() : true;
    }
    bool supportsScreenShare() const override { return true; }
    bool remoteFrame(VideoFrame &out, uint64_t since) override {
        return remote_->latest(out, since);
    }
    bool localFrame(VideoFrame &out, uint64_t since) override {
        return local_->latest(out, since);
    }
    void drain(std::vector<EngineEvent> &out) override {
        std::lock_guard<std::mutex> lock(mu_);
        for (auto &e : events_) out.push_back(std::move(e));
        events_.clear();
    }
    void tick(int64_t) override {}
    EngineState state() const override { return state_.load(); }
    std::string lastError() const override {
        std::lock_guard<std::mutex> lock(mu_);
        if (!error_.empty()) return error_;
        return instance_ ? instance_->getLastError() : std::string();
    }
    std::string debugInfo() const override {
        return instance_ ? instance_->getDebugInfo() : std::string();
    }
    int64_t preferredRelayId() const override {
        return instance_ ? instance_->getPreferredRelayId() : 0;
    }
    EngineFinalState stop() override {
        EngineFinalState fin;
        fin.logPath = logPath_;
        if (!instance_) return fin;
        // tgcalls completes stop asynchronously; wait briefly for the
        // final state so the debug log is available for the server.
        std::mutex m;
        std::condition_variable cv;
        bool done = false;
        instance_->stop([&](tgcalls::FinalState f) {
            std::lock_guard<std::mutex> lock(m);
            fin.debugLog = f.debugLog;
            fin.isRatingSuggested = f.isRatingSuggested;
            done = true;
            cv.notify_one();
        });
        {
            std::unique_lock<std::mutex> lock(m);
            cv.wait_for(lock, std::chrono::seconds(3), [&] { return done; });
        }
        instance_.reset();
        capture_.reset();
        state_ = EngineState::Stopped;
        return fin;
    }

private:
    void push(EngineEvent e) {
        std::lock_guard<std::mutex> lock(mu_);
        events_.push_back(std::move(e));
    }
    void setError(std::string text) {
        std::lock_guard<std::mutex> lock(mu_);
        error_ = std::move(text);
        state_ = EngineState::Failed;
    }

    mutable std::mutex mu_;
    std::vector<EngineEvent> events_;
    std::string error_;
    std::string logPath_;
    std::atomic<bool> fakeAudio_{false};
    std::atomic<EngineState> state_{EngineState::Idle};
    bool muted_ = false;
    std::unique_ptr<tgcalls::Instance> instance_;
    std::shared_ptr<tgcalls::VideoCaptureInterface> capture_;
    std::shared_ptr<FrameStore> remote_ = std::make_shared<FrameStore>();
    std::shared_ptr<FrameStore> local_ = std::make_shared<FrameStore>();
};

}  // namespace

std::unique_ptr<CallEngine> createTgcallsEngine() {
    return std::make_unique<TgcallsEngine>();
}

std::vector<std::string> tgcallsLibraryVersions() {
    TgcallsEngine probe;
    return probe.libraryVersions();
}

}  // namespace telim::calls::engine
