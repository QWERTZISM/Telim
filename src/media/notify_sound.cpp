// Telim — notification tone. Fresh code (see notify_sound.h).

#include "media/notify_sound.h"

#include <atomic>
#include <cmath>
#include <cstdio>
#include <thread>

#ifdef __has_include
#if __has_include(<pulse/simple.h>)
#define TELIM_TONE_PULSE 1
#include <pulse/error.h>
#include <pulse/simple.h>
#endif
#endif

namespace telim::media {

namespace {
std::atomic<bool> g_playing{false};
std::atomic<int> g_started{0};
}  // namespace

std::vector<int16_t> generateNotificationTone(int volume) {
    if (volume < 0) volume = 0;
    if (volume > 100) volume = 100;
    const double kPi = 3.14159265358979323846;
    struct Note {
        double freq;
        double start;  // seconds
        double length;
    };
    const Note notes[] = {{1318.51, 0.0, 0.16}, {1760.0, 0.12, 0.20}};
    const double total = 0.32;
    const size_t frames = (size_t)(total * kToneSampleRate);
    std::vector<int16_t> out(frames, 0);
    const double amp = 0.28 * (volume / 100.0);
    for (size_t i = 0; i < frames; i++) {
        double t = (double)i / kToneSampleRate;
        double v = 0;
        for (const Note &n : notes) {
            double local = t - n.start;
            if (local < 0 || local > n.length) continue;
            double attack = std::fmin(1.0, local / 0.008);
            double decay = std::exp(-local * 14.0);
            double release = std::fmin(1.0, (n.length - local) / 0.01);
            v += std::sin(2 * kPi * n.freq * local) * attack * decay * release;
        }
        double s = v * amp * 32767.0;
        if (s > 32767) s = 32767;
        if (s < -32768) s = -32768;
        out[i] = (int16_t)std::lround(s);
    }
    return out;
}

bool playNotificationTone(int volume) {
#ifdef TELIM_TONE_PULSE
    if (volume <= 0) return false;
    bool expected = false;
    if (!g_playing.compare_exchange_strong(expected, true)) return false;
    g_started++;
    std::vector<int16_t> pcm = generateNotificationTone(volume);
    std::thread([pcm = std::move(pcm)]() {
        pa_sample_spec ss{};
        ss.format = PA_SAMPLE_S16LE;
        ss.rate = kToneSampleRate;
        ss.channels = 1;
        int err = 0;
        pa_simple *pa = pa_simple_new(nullptr, "Telim", PA_STREAM_PLAYBACK,
                                      nullptr, "Notification", &ss, nullptr,
                                      nullptr, &err);
        if (pa) {
            pa_simple_write(pa, pcm.data(), pcm.size() * sizeof(int16_t), &err);
            pa_simple_drain(pa, &err);
            pa_simple_free(pa);
        }
        g_playing = false;
    }).detach();
    return true;
#else
    (void)volume;
    return false;
#endif
}

int notificationTonesStarted() { return g_started.load(); }

}  // namespace telim::media
