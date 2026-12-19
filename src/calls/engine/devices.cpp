// Telim — call devices (batch 12). See devices.h.

#include "calls/engine/devices.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <ctime>

#include <dirent.h>
#include <fcntl.h>
#include <sys/ioctl.h>
#include <unistd.h>

#if defined(__linux__)
#include <linux/videodev2.h>
#endif

#include <pulse/error.h>
#include <pulse/pulseaudio.h>
#include <pulse/simple.h>

#include <X11/Xlib.h>

namespace telim::calls::devices {

namespace {

struct EnumCtx {
    DeviceLists *out = nullptr;
    int pending = 0;
    std::string defaultSource;
    std::string defaultSink;
    bool failed = false;
    int error = 0;
};

void onSource(pa_context *, const pa_source_info *i, int eol, void *ud) {
    auto *c = (EnumCtx *)ud;
    if (eol) {
        c->pending--;
        return;
    }
    if (!i) return;
    // Skip monitors of outputs: they are not microphones.
    if (i->monitor_of_sink != PA_INVALID_INDEX) return;
    Device d;
    d.id = i->name ? i->name : "";
    d.name = i->description ? i->description : d.id;
    d.isDefault = d.id == c->defaultSource;
    c->out->inputs.push_back(d);
}

void onSink(pa_context *, const pa_sink_info *i, int eol, void *ud) {
    auto *c = (EnumCtx *)ud;
    if (eol) {
        c->pending--;
        return;
    }
    if (!i) return;
    Device d;
    d.id = i->name ? i->name : "";
    d.name = i->description ? i->description : d.id;
    d.isDefault = d.id == c->defaultSink;
    c->out->outputs.push_back(d);
}

void onServer(pa_context *, const pa_server_info *i, void *ud) {
    auto *c = (EnumCtx *)ud;
    if (i) {
        c->defaultSource = i->default_source_name ? i->default_source_name : "";
        c->defaultSink = i->default_sink_name ? i->default_sink_name : "";
    }
    c->pending--;
}

int64_t nowMs() {
    timespec ts{};
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

void enumeratePulse(DeviceLists &out) {
    pa_mainloop *ml = pa_mainloop_new();
    if (!ml) {
        out.audioError = "PulseAudio is not available.";
        return;
    }
    pa_context *ctx =
        pa_context_new(pa_mainloop_get_api(ml), "Telim device list");
    EnumCtx c;
    c.out = &out;
    if (!ctx ||
        pa_context_connect(ctx, nullptr, PA_CONTEXT_NOAUTOSPAWN, nullptr) < 0) {
        out.audioError = describeAudioError(
            "connect", ctx ? pa_context_errno(ctx) : PA_ERR_CONNECTIONREFUSED);
        if (ctx) pa_context_unref(ctx);
        pa_mainloop_free(ml);
        return;
    }
    int64_t deadline = nowMs() + 2000;
    bool asked = false;
    while (nowMs() < deadline) {
        pa_mainloop_iterate(ml, 0, nullptr);
        pa_context_state_t st = pa_context_get_state(ctx);
        if (st == PA_CONTEXT_FAILED || st == PA_CONTEXT_TERMINATED) {
            out.audioError = describeAudioError("connect", pa_context_errno(ctx));
            break;
        }
        if (st == PA_CONTEXT_READY && !asked) {
            asked = true;
            c.pending = 1;
            pa_operation_unref(pa_context_get_server_info(ctx, onServer, &c));
            // Wait for defaults before listing so isDefault is right.
            while (c.pending > 0 && nowMs() < deadline)
                pa_mainloop_iterate(ml, 1, nullptr);
            c.pending = 2;
            pa_operation_unref(
                pa_context_get_source_info_list(ctx, onSource, &c));
            pa_operation_unref(pa_context_get_sink_info_list(ctx, onSink, &c));
        }
        if (asked && c.pending <= 0) break;
        usleep(2000);
    }
    if (!asked && out.audioError.empty())
        out.audioError = "PulseAudio did not answer in time.";
    pa_context_disconnect(ctx);
    pa_context_unref(ctx);
    pa_mainloop_free(ml);
}

void addDefaults(DeviceLists &l) {
    Device def;
    def.name = "System default";
    def.isDefault = true;
    l.inputs.insert(l.inputs.begin(), def);
    l.outputs.insert(l.outputs.begin(), def);
}

}  // namespace

std::string describeAudioError(const std::string &op, int paError) {
    switch (paError) {
        case PA_ERR_ACCESS:
            return "Telim isn't allowed to use the microphone. Allow "
                   "microphone access for Telim in your system's privacy "
                   "settings, then try again.";
        case PA_ERR_CONNECTIONREFUSED:
        case PA_ERR_INVALIDSERVER:
            return "No sound server is running (PulseAudio or PipeWire), so "
                   "calls have no microphone or speaker.";
        case PA_ERR_NOENTITY:
            return "That audio device is gone. Pick another one.";
        default:
            break;
    }
    return "Audio " + op + " failed: " + pa_strerror(paError);
}

std::vector<Device> listCameras() {
    std::vector<Device> out;
#if defined(__linux__)
    DIR *dir = opendir("/dev");
    if (!dir) return out;
    std::vector<std::string> nodes;
    while (dirent *e = readdir(dir))
        if (std::strncmp(e->d_name, "video", 5) == 0)
            nodes.push_back(std::string("/dev/") + e->d_name);
    closedir(dir);
    std::sort(nodes.begin(), nodes.end());
    for (const auto &path : nodes) {
        int fd = open(path.c_str(), O_RDONLY | O_NONBLOCK);
        if (fd < 0) continue;
        v4l2_capability cap{};
        if (ioctl(fd, VIDIOC_QUERYCAP, &cap) == 0) {
            uint32_t caps = (cap.capabilities & V4L2_CAP_DEVICE_CAPS)
                                ? cap.device_caps
                                : cap.capabilities;
            if (caps & V4L2_CAP_VIDEO_CAPTURE) {
                Device d;
                d.id = path;
                d.name = (const char *)cap.card;
                d.isDefault = out.empty();
                out.push_back(d);
            }
        }
        close(fd);
    }
#endif
    return out;
}

std::vector<Device> listScreens(const char *display) {
    std::vector<Device> out;
    Display *dpy = XOpenDisplay(display);
    if (!dpy) return out;
    int n = ScreenCount(dpy);
    for (int i = 0; i < n; i++) {
        Screen *s = ScreenOfDisplay(dpy, i);
        Device d;
        d.id = "desktop_capturer_screen_" + std::to_string(i);
        d.name = "Screen " + std::to_string(i + 1) + " (" +
                 std::to_string(WidthOfScreen(s)) + "×" +
                 std::to_string(HeightOfScreen(s)) + ")";
        d.isDefault = i == DefaultScreen(dpy);
        out.push_back(d);
    }
    XCloseDisplay(dpy);
    return out;
}

DeviceLists enumerate() {
    DeviceLists l;
    enumeratePulse(l);
    addDefaults(l);
    l.cameras = listCameras();
    l.screens = listScreens();
    l.loaded = true;
    return l;
}

DeviceLists mockLists() {
    DeviceLists l;
    l.inputs = {{"alsa_input.usb-headset", "USB Headset Microphone", false},
                {"alsa_input.pci-analog", "Built-in Microphone", true}};
    l.outputs = {{"alsa_output.usb-headset", "USB Headset", false},
                 {"alsa_output.pci-analog", "Built-in Speakers", true}};
    addDefaults(l);
    l.cameras = {{"/dev/video0", "Integrated Camera", true}};
    l.screens = {{"desktop_capturer_screen_0", "Screen 1 (1440×900)", true}};
    l.loaded = true;
    return l;
}

// ---------------------------------------------------------------- Probe
Probe::~Probe() { join(); }

void Probe::join() {
    if (worker_.joinable()) worker_.join();
}

void Probe::startEnumerate(bool mock) {
    if (busy_) return;
    join();
    busy_ = true;
    worker_ = std::thread([this, mock] {
        DeviceLists l = mock ? mockLists() : enumerate();
        std::lock_guard<std::mutex> lock(mu_);
        lists_ = std::move(l);
        busy_ = false;
    });
}

void Probe::startTestTone(const std::string &sinkId, bool mock) {
    if (busy_) return;
    join();
    busy_ = true;
    worker_ = std::thread([this, sinkId, mock] {
        std::string result;
        if (mock) {
            result = "Played a test tone.";
        } else {
            pa_sample_spec ss{};
            ss.format = PA_SAMPLE_S16LE;
            ss.rate = 48000;
            ss.channels = 1;
            int err = 0;
            pa_simple *s = pa_simple_new(
                nullptr, "Telim", PA_STREAM_PLAYBACK,
                sinkId.empty() ? nullptr : sinkId.c_str(), "Call test tone",
                &ss, nullptr, nullptr, &err);
            if (!s) {
                result = describeAudioError("playback", err);
            } else {
                std::vector<int16_t> buf(48000);
                for (size_t i = 0; i < buf.size(); i++) {
                    double env = std::min(1.0, std::min(i, buf.size() - i) /
                                                   2400.0);
                    buf[i] = (int16_t)(8000 * env *
                                       std::sin(2 * M_PI * 440 * i / 48000.0));
                }
                if (pa_simple_write(s, buf.data(), buf.size() * 2, &err) < 0 ||
                    pa_simple_drain(s, &err) < 0)
                    result = describeAudioError("playback", err);
                else
                    result = "Played a test tone.";
                pa_simple_free(s);
            }
        }
        std::lock_guard<std::mutex> lock(mu_);
        status_ = result;
        busy_ = false;
    });
}

void Probe::startMicCheck(const std::string &sourceId, bool mock) {
    if (busy_) return;
    join();
    busy_ = true;
    worker_ = std::thread([this, sourceId, mock] {
        std::string result;
        if (mock) {
            micLevel_ = 0.6f;
            result = "Microphone works.";
        } else {
            pa_sample_spec ss{};
            ss.format = PA_SAMPLE_S16LE;
            ss.rate = 48000;
            ss.channels = 1;
            int err = 0;
            pa_simple *s = pa_simple_new(
                nullptr, "Telim", PA_STREAM_RECORD,
                sourceId.empty() ? nullptr : sourceId.c_str(),
                "Microphone check", &ss, nullptr, nullptr, &err);
            if (!s) {
                result = describeAudioError("recording", err);
                micLevel_ = 0.f;
            } else {
                std::vector<int16_t> buf(14400);
                if (pa_simple_read(s, buf.data(), buf.size() * 2, &err) < 0) {
                    result = describeAudioError("recording", err);
                } else {
                    int peak = 0;
                    for (int16_t v : buf) peak = std::max(peak, std::abs((int)v));
                    micLevel_ = peak / 32768.f;
                    result = peak < 40 ? "The microphone is silent — check "
                                         "that it isn't muted."
                                       : "Microphone works.";
                }
                pa_simple_free(s);
            }
        }
        std::lock_guard<std::mutex> lock(mu_);
        status_ = result;
        busy_ = false;
    });
}

DeviceLists Probe::lists() const {
    std::lock_guard<std::mutex> lock(mu_);
    return lists_;
}

std::string Probe::status() const {
    std::lock_guard<std::mutex> lock(mu_);
    return status_;
}

}  // namespace telim::calls::devices
