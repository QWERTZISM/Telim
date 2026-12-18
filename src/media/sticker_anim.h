// Telim — animated sticker decoding (batch 8).
//
// TGS stickers are gzip-compressed Lottie JSON; they are rendered with
// rlottie (MIT), linked from the system (librlottie-dev) — never
// vendored. Build option TELIM_WITH_RLOTTIE (default ON) looks for it
// with pkg-config; when it is missing the build still succeeds and TGS
// stickers draw their static fallback (the thumbnail, else the emoji).
// WEBM stickers (VP9, usually with alpha) go through the FFmpeg frame
// generator the media viewer already uses. WEBP stills decode through
// FFmpeg as well (stb_image in CUI has no WEBP).
//
// Frames are produced at a requested square size and handed back as
// straight (non-premultiplied) RGBA8; callers keep them in the bounded
// stickers::FrameCache.

#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "media/image.h"

namespace telim::media {

// True when this build links rlottie.
bool lottieAvailable();

// gzip (or raw zlib / plain JSON) -> bytes. Plain JSON passes through.
bool gunzipBytes(const std::vector<uint8_t> &in, std::string &out);
bool gzipBytes(const std::string &in, std::vector<uint8_t> &out);  // tests / mock

class LottieAnimation {
public:
    LottieAnimation();
    ~LottieAnimation();
    LottieAnimation(const LottieAnimation &) = delete;
    LottieAnimation &operator=(const LottieAnimation &) = delete;

    // From Lottie JSON text, a .tgs file's bytes, or a path.
    bool loadJson(const std::string &json, const std::string &cacheKey);
    bool loadTgs(const std::vector<uint8_t> &bytes, const std::string &cacheKey);
    bool loadFile(const std::string &path);
    bool valid() const { return anim_ != nullptr; }
    int frameCount() const { return frames_; }
    double frameRate() const { return fps_; }
    // Render one frame into `out` (size x size, RGBA8, straight alpha).
    bool render(int frame, int size, Image &out);

private:
    void *anim_ = nullptr;  // Lottie_Animation*
    int frames_ = 0;
    double fps_ = 0;
};

// WEBM / animated stickers through FFmpeg: decode every frame up to
// `maxFrames` at `size` (aspect kept, centred). Returns false when the
// file can't be opened. `fps` is derived from the frame durations.
bool decodeVideoSticker(const std::string &path, int size, int maxFrames,
                        std::vector<Image> &frames, double &fps);
// A still (WEBP / PNG / JPEG) at `size`.
bool decodeStillSticker(const std::string &path, int size, Image &out);

}  // namespace telim::media
