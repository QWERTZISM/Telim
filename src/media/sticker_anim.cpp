// Telim — animated sticker decoding (batch 8). See sticker_anim.h.

#include "media/sticker_anim.h"

#include <algorithm>
#include <cstring>
#include <fstream>
#include <iterator>

#include <zlib.h>

#ifdef TELIM_HAVE_RLOTTIE
#include <rlottie_capi.h>
#endif

#include "media/ffmpeg_util.h"

namespace telim::media {

namespace {
// Premultiplied -> straight alpha, in place (RGBA8).
void unpremultiply(std::vector<uint8_t> &px) {
    for (size_t i = 0; i + 3 < px.size(); i += 4) {
        unsigned a = px[i + 3];
        if (a == 0 || a == 255) continue;
        for (int c = 0; c < 3; c++)
            px[i + c] = (uint8_t)std::min(255u, (px[i + c] * 255u + a / 2) / a);
    }
}
// Fit `src` into a size x size transparent square, centred.
Image fitSquare(const Image &src, int size) {
    Image out;
    out.w = out.h = size;
    out.rgba.assign((size_t)size * size * 4, 0);
    if (!src.valid()) return out;
    double sc = std::min((double)size / src.w, (double)size / src.h);
    int w = std::max(1, (int)(src.w * sc)), h = std::max(1, (int)(src.h * sc));
    int ox = (size - w) / 2, oy = (size - h) / 2;
    for (int y = 0; y < h; y++) {
        int sy = std::min(src.h - 1, (int)(y / sc));
        for (int x = 0; x < w; x++) {
            int sx = std::min(src.w - 1, (int)(x / sc));
            std::memcpy(&out.rgba[((size_t)(y + oy) * size + x + ox) * 4],
                        &src.rgba[((size_t)sy * src.w + sx) * 4], 4);
        }
    }
    return out;
}
}  // namespace

bool lottieAvailable() {
#ifdef TELIM_HAVE_RLOTTIE
    return true;
#else
    return false;
#endif
}

bool gunzipBytes(const std::vector<uint8_t> &in, std::string &out) {
    out.clear();
    if (in.empty()) return false;
    if (in[0] == '{') {  // already JSON
        out.assign(in.begin(), in.end());
        return true;
    }
    z_stream zs{};
    if (inflateInit2(&zs, 15 + 32) != Z_OK) return false;  // gzip or zlib
    zs.next_in = const_cast<Bytef *>(in.data());
    zs.avail_in = (uInt)in.size();
    char buf[16384];
    int rc;
    do {
        zs.next_out = (Bytef *)buf;
        zs.avail_out = sizeof buf;
        rc = inflate(&zs, Z_NO_FLUSH);
        if (rc != Z_OK && rc != Z_STREAM_END) {
            inflateEnd(&zs);
            out.clear();
            return false;
        }
        out.append(buf, sizeof buf - zs.avail_out);
        // TGS is capped at 64 KiB compressed; refuse absurd expansions.
        if (out.size() > (16u << 20)) {
            inflateEnd(&zs);
            out.clear();
            return false;
        }
    } while (rc != Z_STREAM_END);
    inflateEnd(&zs);
    return true;
}

bool gzipBytes(const std::string &in, std::vector<uint8_t> &out) {
    z_stream zs{};
    if (deflateInit2(&zs, 9, Z_DEFLATED, 15 + 16, 8, Z_DEFAULT_STRATEGY) != Z_OK) return false;
    out.resize(deflateBound(&zs, (uLong)in.size()) + 32);
    zs.next_in = (Bytef *)in.data();
    zs.avail_in = (uInt)in.size();
    zs.next_out = out.data();
    zs.avail_out = (uInt)out.size();
    int rc = deflate(&zs, Z_FINISH);
    out.resize(zs.total_out);
    deflateEnd(&zs);
    return rc == Z_STREAM_END;
}

LottieAnimation::LottieAnimation() = default;
LottieAnimation::~LottieAnimation() {
#ifdef TELIM_HAVE_RLOTTIE
    if (anim_) lottie_animation_destroy((Lottie_Animation *)anim_);
#endif
}

bool LottieAnimation::loadJson(const std::string &json, const std::string &cacheKey) {
#ifdef TELIM_HAVE_RLOTTIE
    if (anim_) {
        lottie_animation_destroy((Lottie_Animation *)anim_);
        anim_ = nullptr;
    }
    Lottie_Animation *a = lottie_animation_from_data(json.c_str(), cacheKey.c_str(), "");
    if (!a) return false;
    anim_ = a;
    frames_ = (int)lottie_animation_get_totalframe(a);
    fps_ = lottie_animation_get_framerate(a);
    if (frames_ <= 0 || fps_ <= 0) {
        lottie_animation_destroy(a);
        anim_ = nullptr;
        return false;
    }
    return true;
#else
    (void)json;
    (void)cacheKey;
    return false;
#endif
}

bool LottieAnimation::loadTgs(const std::vector<uint8_t> &bytes, const std::string &cacheKey) {
    std::string json;
    if (!gunzipBytes(bytes, json)) return false;
    return loadJson(json, cacheKey);
}

bool LottieAnimation::loadFile(const std::string &path) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return false;
    std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    return loadTgs(bytes, path);
}

bool LottieAnimation::render(int frame, int size, Image &out) {
#ifdef TELIM_HAVE_RLOTTIE
    if (!anim_ || size <= 0 || size > 1024) return false;
    std::vector<uint32_t> buf((size_t)size * size, 0);
    frame = std::max(0, std::min(frames_ - 1, frame));
    lottie_animation_render((Lottie_Animation *)anim_, (size_t)frame, buf.data(), (size_t)size,
                            (size_t)size, (size_t)size * 4);
    out.w = out.h = size;
    out.rgba.resize(buf.size() * 4);
    // rlottie: premultiplied ARGB32 words -> RGBA8 bytes.
    for (size_t i = 0; i < buf.size(); i++) {
        uint32_t p = buf[i];
        out.rgba[i * 4 + 0] = (uint8_t)((p >> 16) & 0xFF);
        out.rgba[i * 4 + 1] = (uint8_t)((p >> 8) & 0xFF);
        out.rgba[i * 4 + 2] = (uint8_t)(p & 0xFF);
        out.rgba[i * 4 + 3] = (uint8_t)((p >> 24) & 0xFF);
    }
    unpremultiply(out.rgba);
    return true;
#else
    (void)frame;
    (void)size;
    (void)out;
    return false;
#endif
}

bool decodeVideoSticker(const std::string &path, int size, int maxFrames,
                        std::vector<Image> &frames, double &fps) {
    frames.clear();
    fps = 0;
    FrameGenerator gen;
    DecodeOptions opts;
    opts.needAlpha = true;  // libvpx-vp9 keeps the sticker's alpha
    opts.multithread = false;
    if (!gen.openFile(path, opts)) return false;
    double total = 0;
    Image img;
    double dur = 0;
    while ((int)frames.size() < maxFrames && gen.renderNext(img, size, size, dur)) {
        unpremultiply(img.rgba);
        frames.push_back(fitSquare(img, size));
        total += dur > 0 ? dur : 1.0 / 30;
    }
    if (frames.empty()) return false;
    // Packet durations are often missing in WEBM stickers (the decoder
    // then reports 100 ms each); the container duration is reliable.
    MediaInfo info = probeFile(path);
    if (info.durationSeconds > 0 && (int)frames.size() < maxFrames)
        fps = frames.size() / info.durationSeconds;
    else
        fps = total > 0 ? frames.size() / total : 30;
    if (fps <= 0 || fps > 120) fps = 30;
    return true;
}

bool decodeStillSticker(const std::string &path, int size, Image &out) {
    Image img;
    if (!decodeImageFile(path, img)) return false;
    out = fitSquare(img, size);
    return true;
}

}  // namespace telim::media
