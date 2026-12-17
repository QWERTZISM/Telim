// Telim — voice message recorder (batch 3). See voice_recorder.h.
#include "media/voice_recorder.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/channel_layout.h>
#include <libavutil/opt.h>
#include <pulse/error.h>
#include <pulse/simple.h>
}

#include "ui/composer.h"

namespace telim::media {

std::vector<float> chunkLevels(const int16_t *pcm, size_t count,
                               size_t chunk) {
    std::vector<float> out;
    if (!pcm || chunk == 0) return out;
    for (size_t i = 0; i < count; i += chunk) {
        int peak = 0;
        size_t end = std::min(count, i + chunk);
        for (size_t k = i; k < end; k++) peak = std::max(peak, std::abs((int)pcm[k]));
        out.push_back(std::min(1.0f, (float)peak / 32767.0f));
    }
    return out;
}

static std::string averr(int e) {
    char buf[AV_ERROR_MAX_STRING_SIZE] = {};
    av_strerror(e, buf, sizeof buf);
    return buf;
}

bool encodeOpusOgg(const std::vector<int16_t> &pcm, int sampleRate,
                   const std::string &path, std::string &error) {
    const AVCodec *codec = avcodec_find_encoder_by_name("libopus");
    if (!codec) {
        error = "FFmpeg has no libopus encoder";
        return false;
    }
    AVFormatContext *fmt = nullptr;
    int e = avformat_alloc_output_context2(&fmt, nullptr, "ogg", path.c_str());
    if (e < 0 || !fmt) {
        error = "ogg muxer: " + averr(e);
        return false;
    }
    AVCodecContext *enc = avcodec_alloc_context3(codec);
    AVStream *st = avformat_new_stream(fmt, nullptr);
    bool ok = false;
    AVFrame *frame = nullptr;
    AVPacket *pkt = av_packet_alloc();
    do {
        if (!enc || !st || !pkt) {
            error = "out of memory";
            break;
        }
        enc->sample_fmt = AV_SAMPLE_FMT_S16;
        enc->sample_rate = sampleRate;
        av_channel_layout_default(&enc->ch_layout, 1);
        enc->bit_rate = 32000;
        enc->time_base = AVRational{1, sampleRate};
        av_opt_set(enc->priv_data, "application", "voip", 0);
        if (fmt->oformat->flags & AVFMT_GLOBALHEADER)
            enc->flags |= AV_CODEC_FLAG_GLOBAL_HEADER;
        if ((e = avcodec_open2(enc, codec, nullptr)) < 0) {
            error = "libopus: " + averr(e);
            break;
        }
        avcodec_parameters_from_context(st->codecpar, enc);
        st->time_base = enc->time_base;
        if (!(fmt->oformat->flags & AVFMT_NOFILE) &&
            (e = avio_open(&fmt->pb, path.c_str(), AVIO_FLAG_WRITE)) < 0) {
            error = "open " + path + ": " + averr(e);
            break;
        }
        if ((e = avformat_write_header(fmt, nullptr)) < 0) {
            error = "ogg header: " + averr(e);
            break;
        }
        int fs = enc->frame_size > 0 ? enc->frame_size : 960;
        bool failed = false;
        auto drain = [&](AVFrame *f) {
            if (avcodec_send_frame(enc, f) < 0) return false;
            while (avcodec_receive_packet(enc, pkt) == 0) {
                av_packet_rescale_ts(pkt, enc->time_base, st->time_base);
                pkt->stream_index = st->index;
                if (av_interleaved_write_frame(fmt, pkt) < 0) return false;
            }
            return true;
        };
        for (size_t done = 0; done < pcm.size() && !failed; done += (size_t)fs) {
            frame = av_frame_alloc();
            frame->format = AV_SAMPLE_FMT_S16;
            frame->sample_rate = sampleRate;
            av_channel_layout_default(&frame->ch_layout, 1);
            frame->nb_samples = fs;
            if (av_frame_get_buffer(frame, 0) < 0) {
                failed = true;
                break;
            }
            int16_t *dst = (int16_t *)frame->data[0];
            for (int i = 0; i < fs; i++)
                dst[i] = done + (size_t)i < pcm.size() ? pcm[done + (size_t)i] : 0;
            frame->pts = (int64_t)done;
            if (!drain(frame)) failed = true;
            av_frame_free(&frame);
        }
        if (failed || !drain(nullptr)) {
            error = "opus encode failed";
            break;
        }
        if ((e = av_write_trailer(fmt)) < 0) {
            error = "ogg trailer: " + averr(e);
            break;
        }
        ok = true;
    } while (false);
    if (frame) av_frame_free(&frame);
    av_packet_free(&pkt);
    avcodec_free_context(&enc);
    if (fmt && !(fmt->oformat->flags & AVFMT_NOFILE) && fmt->pb)
        avio_closep(&fmt->pb);
    avformat_free_context(fmt);
    return ok;
}

double probeDurationSeconds(const std::string &path, std::string *codec) {
    AVFormatContext *fmt = nullptr;
    if (avformat_open_input(&fmt, path.c_str(), nullptr, nullptr) < 0) return -1;
    double d = -1;
    if (avformat_find_stream_info(fmt, nullptr) >= 0) {
        if (fmt->nb_streams > 0 && codec)
            *codec = avcodec_get_name(fmt->streams[0]->codecpar->codec_id);
        if (fmt->duration > 0) d = (double)fmt->duration / AV_TIME_BASE;
        else if (fmt->nb_streams > 0 && fmt->streams[0]->duration > 0)
            d = fmt->streams[0]->duration * av_q2d(fmt->streams[0]->time_base);
    }
    avformat_close_input(&fmt);
    return d;
}

VoiceRecorder::~VoiceRecorder() { stopThread(); }

bool VoiceRecorder::start(double now) {
    if (running_.load()) return false;
    stopThread();
    {
        std::lock_guard<std::mutex> lk(mu_);
        pcm_.clear();
        levels_.clear();
        error_.clear();
    }
    failed_ = false;
    stop_ = false;
    level_ = 0;
    startedAt_ = now;
    running_ = true;
    thread_ = std::thread([this] { run(); });
    return true;
}

void VoiceRecorder::run() {
    pa_sample_spec ss{};
    ss.format = PA_SAMPLE_S16LE;
    ss.rate = kVoiceSampleRate;
    ss.channels = 1;
    pa_buffer_attr attr{};
    attr.maxlength = (uint32_t)-1;
    attr.fragsize = kVoiceSampleRate / 1000 * kVoiceLevelChunkMs * 2;
    int err = 0;
    pa_simple *pa = pa_simple_new(nullptr, "Telim", PA_STREAM_RECORD, nullptr,
                                  "Voice message", &ss, nullptr, &attr, &err);
    if (!pa) {
        std::lock_guard<std::mutex> lk(mu_);
        error_ = std::string("No microphone available (") + pa_strerror(err) + ")";
        failed_ = true;
        running_ = false;
        return;
    }
    const size_t chunk = kVoiceSampleRate / 1000 * kVoiceLevelChunkMs;
    std::vector<int16_t> buf(chunk);
    while (!stop_.load()) {
        if (pa_simple_read(pa, buf.data(), buf.size() * 2, &err) < 0) {
            std::lock_guard<std::mutex> lk(mu_);
            error_ = std::string("Microphone read failed (") + pa_strerror(err) + ")";
            failed_ = true;
            break;
        }
        std::vector<float> lv = chunkLevels(buf.data(), buf.size(), chunk);
        std::lock_guard<std::mutex> lk(mu_);
        pcm_.insert(pcm_.end(), buf.begin(), buf.end());
        if (!lv.empty()) {
            levels_.push_back(lv[0]);
            level_ = lv[0];
        }
    }
    pa_simple_free(pa);
    running_ = false;
}

void VoiceRecorder::stopThread() {
    stop_ = true;
    if (thread_.joinable()) thread_.join();
    running_ = false;
}

void VoiceRecorder::cancel() {
    stopThread();
    std::lock_guard<std::mutex> lk(mu_);
    pcm_.clear();
    levels_.clear();
}

std::string VoiceRecorder::error() const {
    std::lock_guard<std::mutex> lk(mu_);
    return error_;
}

std::vector<float> VoiceRecorder::levels() const {
    std::lock_guard<std::mutex> lk(mu_);
    return levels_;
}

void VoiceRecorder::feedForTest(const std::vector<int16_t> &pcm) {
    const size_t chunk = kVoiceSampleRate / 1000 * kVoiceLevelChunkMs;
    std::vector<float> lv = chunkLevels(pcm.data(), pcm.size(), chunk);
    std::lock_guard<std::mutex> lk(mu_);
    pcm_.insert(pcm_.end(), pcm.begin(), pcm.end());
    levels_.insert(levels_.end(), lv.begin(), lv.end());
    if (!lv.empty()) level_ = lv.back();
}

void VoiceRecorder::useTestFeed() {
    stopThread();
    std::lock_guard<std::mutex> lk(mu_);
    failed_ = false;
    error_.clear();
}

VoiceRecorder::Result VoiceRecorder::finish(const std::string &outPath) {
    stopThread();
    Result r;
    std::vector<int16_t> pcm;
    std::vector<float> lv;
    {
        std::lock_guard<std::mutex> lk(mu_);
        pcm.swap(pcm_);
        lv.swap(levels_);
        if (failed_.load()) r.error = error_;
    }
    if (!r.error.empty()) return r;
    if (pcm.empty()) {
        r.error = "Nothing was recorded";
        return r;
    }
    if (!encodeOpusOgg(pcm, kVoiceSampleRate, outPath, r.error)) return r;
    r.ok = true;
    r.path = outPath;
    r.durationSeconds = std::max(
        1, (int)std::lround((double)pcm.size() / kVoiceSampleRate));
    r.waveform = composer::waveformFromLevels(lv, 100);
    return r;
}

}  // namespace telim::media
