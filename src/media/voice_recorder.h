// Telim — voice message recorder (batch 3).
//
// Captures the default PulseAudio source (libpulse-simple, 48 kHz mono
// s16) on a worker thread, keeps per-50 ms peak levels for the live
// waveform, and on finish encodes the PCM to Opus in an OGG container
// through FFmpeg's libopus encoder — the format Telegram expects for
// inputMessageVoiceNote. The waveform sent with the note is built from
// the levels (composer::waveformFromLevels + packWaveform5).
//
// No audio input (no PulseAudio server, no source, permission refused)
// is reported honestly: start() succeeds but the worker sets failed()
// with the PulseAudio error, and the composer shows a toast instead of
// pretending to record. Nothing is recorded or sent in that case.
#pragma once

#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace telim::media {

constexpr int kVoiceSampleRate = 48000;
constexpr int kVoiceLevelChunkMs = 50;

// Peak level (0..1) of each `chunk`-sample block of `pcm`.
std::vector<float> chunkLevels(const int16_t *pcm, size_t count, size_t chunk);

// Encode mono s16 PCM to OGG/Opus (libopus, 32 kbit/s) at `path`.
// Returns false with `error` set when the encoder or muxer fails.
bool encodeOpusOgg(const std::vector<int16_t> &pcm, int sampleRate,
                   const std::string &path, std::string &error);

// Duration in whole seconds (rounded) of an OGG/Opus file, via FFmpeg
// probing; -1 when it cannot be opened. Used by tests to check output.
double probeDurationSeconds(const std::string &path, std::string *codec);

class VoiceRecorder {
public:
    VoiceRecorder() = default;
    ~VoiceRecorder();
    VoiceRecorder(const VoiceRecorder &) = delete;
    VoiceRecorder &operator=(const VoiceRecorder &) = delete;

    // Begin capture on a worker thread. Returns false only when a
    // recording is already running.
    bool start(double now);
    // Stop and discard.
    void cancel();
    struct Result {
        bool ok = false;
        std::string path;
        int durationSeconds = 0;
        std::vector<uint8_t> waveform;  // 0..31 samples (unpacked)
        std::string error;
    };
    // Stop and encode to `outPath`.
    Result finish(const std::string &outPath);

    bool active() const { return running_.load(); }
    bool failed() const { return failed_.load(); }
    std::string error() const;
    double elapsed(double now) const { return active() ? now - startedAt_ : 0; }
    float level() const { return level_.load(); }
    std::vector<float> levels() const;

    // Test/mock hook: feed PCM as if captured (used when the worker is
    // not running — mock mode synthesises a tone so the flow can be
    // exercised without a microphone).
    void feedForTest(const std::vector<int16_t> &pcm);
    // Mock mode only: after a capture failure, keep the recording going
    // on the test feed (clears the failure so finish() encodes the fed
    // PCM instead of reporting the missing microphone).
    void useTestFeed();

private:
    void stopThread();
    void run();

    std::thread thread_;
    std::atomic<bool> running_{false};
    std::atomic<bool> stop_{false};
    std::atomic<bool> failed_{false};
    std::atomic<float> level_{0};
    mutable std::mutex mu_;
    std::vector<int16_t> pcm_;
    std::vector<float> levels_;
    std::string error_;
    double startedAt_ = 0;
};

}  // namespace telim::media
