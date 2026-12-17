// Telim — call media foundation: audio codec + device interfaces.
//
// Opus finding (16 Dec 2026, this machine): the runtime library
// libopus.so.0 is present, but there are NO opus headers and no
// pkg-config entry (no libopus-dev), so Telim cannot compile
// against Opus here. Per the tranche rules we do not vendor a codec
// copy and do not dlopen-guess the ABI: the codec seam below is
// real, the only implementation is NullCodec, and it refuses
// honestly with NotAvailable. When libopus-dev is available an
// OpusCodec implements IAudioCodec without touching callers.
//
// Capture/playback are interfaces only in this tranche: no device
// is opened by foundation code or tests (mic/speaker access is a
// live-call concern, TODO(P3)).

#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "calls/media/rtp.h"  // Bytes

namespace telim::calls::media {

struct AudioFormat {
    int sampleRate = 48000;  // Opus native rate for calls
    int channels = 1;
    int frameMs = 20;
    int samplesPerFrame() const { return sampleRate * frameMs / 1000; }
};

class IAudioCodec {
public:
    virtual ~IAudioCodec() = default;
    virtual const char *name() const = 0;
    virtual bool available() const = 0;
    virtual std::string lastError() const = 0;
    // Encode one frame of interleaved s16 PCM into `out`.
    virtual bool encode(const std::vector<int16_t> &pcm, Bytes &out) = 0;
    // Decode one encoded frame; `lost=true` requests PLC for a
    // missing packet (encoded may be empty then).
    virtual bool decode(const Bytes &encoded, bool lost,
                        std::vector<int16_t> &pcmOut) = 0;
};

// Honest placeholder: every operation fails NotAvailable.
class NullCodec : public IAudioCodec {
public:
    const char *name() const override { return "null-codec"; }
    bool available() const override { return false; }
    std::string lastError() const override {
        return "NotAvailable: no Opus codec linked (libopus headers "
               "absent on this system; TODO(P3))";
    }
    bool encode(const std::vector<int16_t> &, Bytes &) override {
        return false;
    }
    bool decode(const Bytes &, bool, std::vector<int16_t> &) override {
        return false;
    }
};

// Compile-time truth about Opus on this build. Always false until
// an OpusCodec lands behind a CMake find; kept as a function so UI
// and tests report the same state.
bool opusCodecAvailable();
std::string opusStatus();

// ------------------------------------------------------- audio devices
class IAudioCapture {
public:
    virtual ~IAudioCapture() = default;
    virtual bool available() const = 0;
    virtual std::string lastError() const = 0;
    // Pull one frame of PCM; false when none is ready / no device.
    virtual bool readFrame(std::vector<int16_t> &pcmOut) = 0;
};

class IAudioPlayback {
public:
    virtual ~IAudioPlayback() = default;
    virtual bool available() const = 0;
    virtual std::string lastError() const = 0;
    virtual bool writeFrame(const std::vector<int16_t> &pcm) = 0;
};

class NullAudioCapture : public IAudioCapture {
public:
    bool available() const override { return false; }
    std::string lastError() const override {
        return "NotAvailable: microphone capture not wired (TODO(P3))";
    }
    bool readFrame(std::vector<int16_t> &) override { return false; }
};

class NullAudioPlayback : public IAudioPlayback {
public:
    bool available() const override { return false; }
    std::string lastError() const override {
        return "NotAvailable: speaker playback not wired (TODO(P3))";
    }
    bool writeFrame(const std::vector<int16_t> &) override { return false; }
};

}  // namespace telim::calls::media
