#include "bink_video.h"

#include <unistd.h>

#include <algorithm>
#include <cstring>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/channel_layout.h>
#include <libavutil/imgutils.h>
}

namespace f3v {

struct BinkVideo::Impl {
    int fd = -1;
    AVFormatContext* fmt = nullptr;
    AVIOContext* io = nullptr;
    AVCodecContext* vdec = nullptr;
    AVCodecContext* adec[8] = {};  // Bink puede llevar varias pistas de sonido: se usa la primera
    int vstream = -1, astream = -1;
    AVRational vbase{1, 1};

    static int readFd(void* op, uint8_t* buf, int size) {
        const int fd = static_cast<Impl*>(op)->fd;
        const ssize_t n = ::read(fd, buf, size_t(size));
        return n > 0 ? int(n) : AVERROR_EOF;
    }
    static int64_t seekFd(void* op, int64_t off, int whence) {
        const int fd = static_cast<Impl*>(op)->fd;
        if (whence == AVSEEK_SIZE) {
            const off_t cur = lseek(fd, 0, SEEK_CUR), end = lseek(fd, 0, SEEK_END);
            lseek(fd, cur, SEEK_SET);
            return end;
        }
        return lseek(fd, off_t(off), whence & ~AVSEEK_FORCE);
    }
    ~Impl() {
        for (AVCodecContext*& a : adec) avcodec_free_context(&a);
        avcodec_free_context(&vdec);
        if (fmt) avformat_close_input(&fmt);
        if (io) {
            av_freep(&io->buffer);
            avio_context_free(&io);
        }
        if (fd >= 0) ::close(fd);
    }
};

BinkVideo::BinkVideo() = default;
BinkVideo::~BinkVideo() { close(); }

void BinkVideo::close() {
    stop_ = true;
    cv_.notify_all();
    if (thread_.joinable()) thread_.join();
    if (videoThread_.joinable()) videoThread_.join();
    std::lock_guard<std::mutex> lk(mu_);
    for (AVPacket*& p : packets_) av_packet_free(&p);
    packets_.clear();
    frames_.clear();
    audio_.clear();
    readDone_ = false;
    d_.reset();
}

bool BinkVideo::open(int fd, std::string* error) {
    close();
    stop_ = done_ = false;
    auto fail = [&](const char* m) {
        if (error) *error = m;
        d_.reset();
        return false;
    };
    d_ = std::make_unique<Impl>();
    Impl& s = *d_;
    s.fd = fd;
    if (fd < 0) return fail("no se puede abrir el fichero");
    const int kBuf = 1 << 16;
    uint8_t* buf = static_cast<uint8_t*>(av_malloc(kBuf));
    s.io = avio_alloc_context(buf, kBuf, 0, &s, &Impl::readFd, nullptr, &Impl::seekFd);
    s.fmt = avformat_alloc_context();
    s.fmt->pb = s.io;
    s.fmt->flags |= AVFMT_FLAG_CUSTOM_IO;
    if (avformat_open_input(&s.fmt, nullptr, nullptr, nullptr) < 0) return fail("no es un vídeo Bink");
    if (avformat_find_stream_info(s.fmt, nullptr) < 0) return fail("no se leen sus pistas");
    for (unsigned i = 0; i < s.fmt->nb_streams; ++i) {
        AVStream* st = s.fmt->streams[i];
        const AVCodec* c = avcodec_find_decoder(st->codecpar->codec_id);
        if (!c) continue;
        if (st->codecpar->codec_type == AVMEDIA_TYPE_VIDEO && s.vstream < 0) {
            s.vdec = avcodec_alloc_context3(c);
            avcodec_parameters_to_context(s.vdec, st->codecpar);
            if (avcodec_open2(s.vdec, c, nullptr) < 0) return fail("no se puede decodificar la imagen");
            s.vstream = int(i);
            s.vbase = st->time_base;
            width_ = s.vdec->width;
            height_ = s.vdec->height;
            if (st->duration > 0) duration_ = double(st->duration) * av_q2d(st->time_base);
        } else if (st->codecpar->codec_type == AVMEDIA_TYPE_AUDIO && s.astream < 0) {
            AVCodecContext* a = avcodec_alloc_context3(c);
            avcodec_parameters_to_context(a, st->codecpar);
            if (avcodec_open2(a, c, nullptr) < 0) {
                avcodec_free_context(&a);
                continue;
            }
            s.adec[0] = a;
            s.astream = int(i);
            audioRate_ = a->sample_rate;
            audioChannels_ = std::min(2, a->ch_layout.nb_channels);
        }
    }
    if (s.vstream < 0) return fail("sin imagen");
    thread_ = std::thread([this] { readLoop(); });
    videoThread_ = std::thread([this] { videoLoop(); });
    return true;
}

namespace {
int16_t toS16(float f) { return int16_t(std::clamp(f, -1.0f, 1.0f) * 32767.0f); }
}  // namespace

void BinkVideo::readLoop() {
    Impl& s = *d_;
    AVPacket* pkt = av_packet_alloc();
    AVFrame* fr = av_frame_alloc();
    auto takeAudio = [&](AVCodecContext* a) {
        while (avcodec_receive_frame(a, fr) == 0) {
            const int n = fr->nb_samples, chans = fr->ch_layout.nb_channels;
            std::vector<int16_t> pcm(size_t(n) * size_t(audioChannels_));
            for (int i = 0; i < n; ++i)
                for (int c = 0; c < audioChannels_; ++c) {
                    const int src = std::min(c, chans - 1);
                    float v = 0;
                    if (fr->format == AV_SAMPLE_FMT_FLTP) v = reinterpret_cast<const float*>(fr->extended_data[src])[i];
                    else if (fr->format == AV_SAMPLE_FMT_FLT) v = reinterpret_cast<const float*>(fr->data[0])[i * chans + src];
                    else if (fr->format == AV_SAMPLE_FMT_S16) v = reinterpret_cast<const int16_t*>(fr->data[0])[i * chans + src] / 32768.0f;
                    pcm[size_t(i) * size_t(audioChannels_) + size_t(c)] = toS16(v);
                }
            std::lock_guard<std::mutex> lk(mu_);
            audio_.insert(audio_.end(), pcm.begin(), pcm.end());
        }
    };
    while (!stop_ && av_read_frame(s.fmt, pkt) >= 0) {
        if (pkt->stream_index == s.vstream) {
            std::unique_lock<std::mutex> lk(mu_);
            cv_.wait(lk, [&] { return stop_ || packets_.size() < 150; });  // unos 5 s por delante
            if (stop_) break;
            packets_.push_back(av_packet_clone(pkt));
            cv_.notify_all();
        } else if (pkt->stream_index == s.astream && s.adec[0]) {
            if (avcodec_send_packet(s.adec[0], pkt) >= 0) takeAudio(s.adec[0]);
        }
        av_packet_unref(pkt);
    }
    if (!stop_ && s.adec[0]) {
        avcodec_send_packet(s.adec[0], nullptr);
        takeAudio(s.adec[0]);
    }
    av_frame_free(&fr);
    av_packet_free(&pkt);
    std::lock_guard<std::mutex> lk(mu_);
    readDone_ = true;
    cv_.notify_all();
}

void BinkVideo::videoLoop() {
    Impl& s = *d_;
    AVFrame* fr = av_frame_alloc();
    auto takeVideo = [&]() {
        while (avcodec_receive_frame(s.vdec, fr) == 0) {
            Frame f;
            f.width = fr->width;
            f.height = fr->height;
            const int64_t pts = fr->best_effort_timestamp != AV_NOPTS_VALUE ? fr->best_effort_timestamp : fr->pts;
            f.time = pts == AV_NOPTS_VALUE ? 0 : double(pts) * av_q2d(s.vbase);
            const int cw = (f.width + 1) / 2, ch = (f.height + 1) / 2;
            auto copy = [](std::vector<uint8_t>& dst, const uint8_t* src, int stride, int w, int h) {
                dst.resize(size_t(w) * size_t(h));
                for (int r = 0; r < h; ++r) std::memcpy(dst.data() + size_t(r) * size_t(w), src + size_t(r) * size_t(stride), size_t(w));
            };
            copy(f.y, fr->data[0], fr->linesize[0], f.width, f.height);
            copy(f.u, fr->data[1], fr->linesize[1], cw, ch);
            copy(f.v, fr->data[2], fr->linesize[2], cw, ch);
            std::unique_lock<std::mutex> lk(mu_);
            cv_.wait(lk, [&] { return stop_ || frames_.size() < 4; });  // pocas por delante: cada una pesa 1,4 MB
            if (stop_) return false;
            frames_.push_back(std::move(f));
        }
        return true;
    };
    for (;;) {
        AVPacket* p = nullptr;
        {
            std::unique_lock<std::mutex> lk(mu_);
            cv_.wait(lk, [&] { return stop_ || !packets_.empty() || readDone_; });
            if (stop_) break;
            if (packets_.empty()) break;  // leído todo y decodificado todo
            p = packets_.front();
            packets_.pop_front();
            cv_.notify_all();
        }
        const bool ok = avcodec_send_packet(s.vdec, p) < 0 || takeVideo();
        av_packet_free(&p);
        if (!ok) break;
    }
    if (!stop_) {
        avcodec_send_packet(s.vdec, nullptr);
        takeVideo();
    }
    av_frame_free(&fr);
    done_ = true;
}

bool BinkVideo::frameAt(double t, Frame& out) {
    std::lock_guard<std::mutex> lk(mu_);
    bool got = false;
    while (!frames_.empty() && frames_.front().time <= t) {
        out = std::move(frames_.front());
        frames_.pop_front();
        got = true;
    }
    if (got) cv_.notify_all();
    return got;
}

size_t BinkVideo::readAudio(int16_t* out, size_t frames) {
    if (!audioChannels_) return 0;
    std::lock_guard<std::mutex> lk(mu_);
    const size_t n = std::min(frames, audio_.size() / size_t(audioChannels_)) * size_t(audioChannels_);
    std::copy(audio_.begin(), audio_.begin() + long(n), out);
    audio_.erase(audio_.begin(), audio_.begin() + long(n));
    return n / size_t(audioChannels_);
}

bool BinkVideo::finished() const {
    std::lock_guard<std::mutex> lk(mu_);
    return done_ && frames_.empty();
}

}  // namespace f3v
