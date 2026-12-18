// Telim — notification tone (batch 9).
//
// Telim ships no Telegram sound files (they are not ours to bundle).
// The default tone is generated: two short sine notes (E6 then A6)
// with a soft attack and an exponential decay, 48 kHz mono S16 —
// pleasant, short (~0.32 s) and free of any third-party audio.
// Playback goes through PulseAudio (libpulse-simple, already linked for
// the audio engine) on a detached worker thread, so a frame never
// blocks; without a sound server playback is a silent no-op.

#pragma once

#include <cstdint>
#include <vector>

namespace telim::media {

constexpr int kToneSampleRate = 48000;

// The generated default tone at `volume` (0..100), mono S16.
std::vector<int16_t> generateNotificationTone(int volume = 100);

// Play the default tone asynchronously. Returns false when playback
// could not start (no PulseAudio support compiled in, volume 0, or a
// tone is already playing — overlapping tones are dropped, not queued).
bool playNotificationTone(int volume);

// Number of tones started since launch (tests / debug log).
int notificationTonesStarted();

}  // namespace telim::media
