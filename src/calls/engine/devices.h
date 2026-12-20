// Telim — call devices (batch 12): microphones/speakers over PulseAudio
// (PipeWire serves the same API through pipewire-pulse), cameras over
// V4L2, screens over X11, a microphone check and a speaker test tone.
//
// The ids returned here are the ones the engine takes: PulseAudio
// source/sink names (what tgcalls' WebRTC PulseAudio backend opens),
// /dev/videoN paths for cameras, "desktop_capturer_screen_N" for screens
// (tgcalls' desktop-capture id format).

#pragma once

#include <atomic>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace telim::calls::devices {

struct Device {
    std::string id;    // "" = system default
    std::string name;  // human readable
    bool isDefault = false;
};

struct DeviceLists {
    std::vector<Device> inputs;   // microphones
    std::vector<Device> outputs;  // speakers / headphones
    std::vector<Device> cameras;
    std::vector<Device> screens;
    std::string audioError;  // "" when PulseAudio answered
    bool loaded = false;
};

// Blocking enumeration (PulseAudio has a 2 s timeout). Always puts a
// "System default" entry first in inputs/outputs.
DeviceLists enumerate();
// Mock lists for --mock / tests (no system access).
DeviceLists mockLists();

// Cameras: /dev/video* nodes that report VIDEO_CAPTURE.
std::vector<Device> listCameras();
// Screens on the X display ("" = $DISPLAY); empty without X.
std::vector<Device> listScreens(const char *display = nullptr);

// Turns a PulseAudio error into the message the user sees, e.g. the
// microphone-permission case.
std::string describeAudioError(const std::string &op, int paError);

// Background probe so the settings UI never blocks: start() runs
// enumerate() (or a tone / mic check) on a worker; the UI polls.
class Probe {
public:
    ~Probe();
    void startEnumerate(bool mock);
    // 1 s 440 Hz tone on `sinkId` ("" = default).
    void startTestTone(const std::string &sinkId, bool mock);
    // Records ~300 ms from `sourceId` and reports the peak level.
    void startMicCheck(const std::string &sourceId, bool mock);
    bool busy() const { return busy_.load(); }
    // Results (copy under lock).
    DeviceLists lists() const;
    std::string status() const;  // last tone / mic check result line
    float micLevel() const { return micLevel_.load(); }

private:
    void join();
    mutable std::mutex mu_;
    std::thread worker_;
    std::atomic<bool> busy_{false};
    std::atomic<float> micLevel_{0.f};
    DeviceLists lists_;
    std::string status_;
};

}  // namespace telim::calls::devices
