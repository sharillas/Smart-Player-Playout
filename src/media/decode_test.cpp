#include "smartplayer/media/decode_test.h"

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/avutil.h>
#include <libavutil/hwcontext.h>
#include <libswscale/swscale.h>
}

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <memory>
#include <vector>

namespace smartplayer {
namespace {
using Clock = std::chrono::steady_clock;

constexpr int kMaxConsecutiveErrors = 30;
constexpr int kMaxWarmupFrames = 4000;
constexpr double kMaxBgraBytes = 1.5e9;

struct Deadline {
    Clock::time_point end;
};
int interruptCb(void* opaque) { return Clock::now() > static_cast<const Deadline*>(opaque)->end ? 1 : 0; }

struct FmtCloser {
    void operator()(AVFormatContext* f) const { avformat_close_input(&f); }
};
struct CodecFreer {
    void operator()(AVCodecContext* c) const { avcodec_free_context(&c); }
};
struct PktFreer {
    void operator()(AVPacket* p) const { av_packet_free(&p); }
};
struct FrameFreer {
    void operator()(AVFrame* f) const { av_frame_free(&f); }
};
struct SwsFreer {
    void operator()(SwsContext* s) const { sws_freeContext(s); }
};
struct BufUnref {
    void operator()(AVBufferRef* b) const { av_buffer_unref(&b); }
};

std::string errText(int rc) {
    char buf[AV_ERROR_MAX_STRING_SIZE] = {};
    av_strerror(rc, buf, sizeof(buf));
    return buf;
}

AVPixelFormat pickD3d11(AVCodecContext*, const AVPixelFormat* formats) {
    for (const AVPixelFormat* p = formats; *p != AV_PIX_FMT_NONE; ++p)
        if (*p == AV_PIX_FMT_D3D11) return *p;
    return AV_PIX_FMT_NONE; // o hardware nao oferece este ficheiro
}

bool isImageFormat(const char* name) {
    if (!name) return false;
    const std::string n = name;
    if (n.rfind("image2", 0) == 0) return true;
    return n.size() > 5 && n.compare(n.size() - 5, 5, "_pipe") == 0;
}

struct SampleResult {
    bool failed = false;
    bool timedOut = false;
    bool measured = false;
    double speed = 0;
    std::string error;
};

struct Decoder {
    AVFormatContext* fmt = nullptr;
    AVCodecContext* cc = nullptr;
    int streamIndex = -1;
    double tb = 0;
    double frameDur = 0.04;
    const DecodeTestOptions* opt = nullptr;
    Clock::time_point end;
};

double ptsSeconds(const AVFrame* f, double tb) {
    const int64_t ts = f->best_effort_timestamp;
    return ts != AV_NOPTS_VALUE ? static_cast<double>(ts) * tb : std::nan("");
}

SampleResult decodeSample(Decoder& d, AVPacket* pkt, AVFrame* frame, std::unique_ptr<SwsContext, SwsFreer>& sws,
                          std::vector<std::uint8_t>& bgra, double startSeconds, bool still, bool first) {
    SampleResult r;
    // Cada amostra recomeca com um seek (tambem a 0 s: a anterior pode ter chegado ao fim do ficheiro).
    if (av_seek_frame(d.fmt, -1, static_cast<int64_t>(startSeconds * AV_TIME_BASE), AVSEEK_FLAG_BACKWARD) >= 0) {
        avcodec_flush_buffers(d.cc);
    } else if (!first) {
        return r; // sem seek nao ha como repetir a amostra
    } else {
        startSeconds = 0;
    }
    bool started = false, eof = false;
    int warmup = 0, consecutiveErrors = 0, framesAfterStart = 0, counter = 0;
    double firstPts = 0, lastPts = 0;
    Clock::time_point t0;

    auto handleFrame = [&]() -> bool { // true = continuar
        consecutiveErrors = 0;
        ++counter;
        double pts = ptsSeconds(frame, d.tb);
        if (std::isnan(pts)) pts = counter * d.frameDur;
        if (!started) {
            if (!still && pts + d.frameDur * 0.5 < startSeconds && ++warmup < kMaxWarmupFrames) return true;
            started = true;
            firstPts = lastPts = pts;
            t0 = Clock::now();
            if (still) {
                r.measured = false;
                return false;
            }
            return true;
        }
        if (d.opt->convertToBgra && frame->format != AV_PIX_FMT_D3D11 && !bgra.empty() && frame->width > 0 &&
            frame->height > 0) {
            sws.reset(sws_getCachedContext(sws.release(), frame->width, frame->height,
                                           static_cast<AVPixelFormat>(frame->format), frame->width, frame->height,
                                           AV_PIX_FMT_BGRA, SWS_BILINEAR, nullptr, nullptr, nullptr));
            if (sws && bgra.size() >= static_cast<std::size_t>(frame->width) * frame->height * 4) {
                std::uint8_t* dst[4] = {bgra.data(), nullptr, nullptr, nullptr};
                const int dstStride[4] = {frame->width * 4, 0, 0, 0};
                sws_scale(sws.get(), frame->data, frame->linesize, 0, frame->height, dst, dstStride);
            }
        }
        ++framesAfterStart;
        lastPts = pts;
        return lastPts - firstPts < d.opt->secondsPerSample;
    };

    bool keepGoing = true;
    while (keepGoing && !eof) {
        if (Clock::now() > d.end) {
            r.timedOut = true;
            break;
        }
        const int rr = av_read_frame(d.fmt, pkt);
        if (rr < 0) {
            avcodec_send_packet(d.cc, nullptr); // esvazia o descodificador
            eof = true;
        } else if (pkt->stream_index != d.streamIndex) {
            av_packet_unref(pkt);
            continue;
        } else {
            const int sr = avcodec_send_packet(d.cc, pkt);
            av_packet_unref(pkt);
            if (sr < 0 && sr != AVERROR(EAGAIN)) {
                if (++consecutiveErrors > kMaxConsecutiveErrors) {
                    r.failed = true;
                    r.error = "Erros de descodificacao seguidos: " + errText(sr);
                    return r;
                }
                continue;
            }
        }
        for (;;) {
            const int fr = avcodec_receive_frame(d.cc, frame);
            if (fr == AVERROR(EAGAIN) || fr == AVERROR_EOF) break;
            if (fr < 0) {
                if (++consecutiveErrors > kMaxConsecutiveErrors) {
                    r.failed = true;
                    r.error = "Erros de descodificacao seguidos: " + errText(fr);
                    return r;
                }
                break;
            }
            keepGoing = handleFrame();
            av_frame_unref(frame);
            if (!keepGoing) break;
            if (Clock::now() > d.end) {
                r.timedOut = true;
                keepGoing = false;
                break;
            }
        }
    }

    if (still) {
        if (!started) {
            r.failed = true;
            r.error = "Nao foi possivel descodificar a imagem";
        }
        return r;
    }
    if (!started) {
        if (!r.timedOut) {
            r.failed = true;
            r.error = "Nao foi possivel descodificar nenhum fotograma";
        }
        return r;
    }
    const double wall = std::max(std::chrono::duration<double>(Clock::now() - t0).count(), 1.0e-6);
    const double media = lastPts - firstPts;
    if (framesAfterStart >= 2 && media > 0) {
        r.measured = true;
        r.speed = media / wall;
    }
    return r;
}

DecodeTest runImpl(const std::string& path, const DecodeTestOptions& opt) {
    DecodeTest res;
    res.done = true;
    if (path.empty()) {
        res.error = "Caminho vazio";
        return res;
    }
    Deadline deadline;
    deadline.end = Clock::now() + std::chrono::duration_cast<Clock::duration>(
                                      std::chrono::duration<double>(std::max(0.0, opt.maxWallSeconds)));
    AVFormatContext* raw = avformat_alloc_context();
    if (!raw) {
        res.error = "Sem memoria";
        return res;
    }
    raw->interrupt_callback.callback = interruptCb;
    raw->interrupt_callback.opaque = &deadline;
    int rc = avformat_open_input(&raw, path.c_str(), nullptr, nullptr); // liberta raw se falhar
    if (rc < 0) {
        res.error = "Nao foi possivel abrir o ficheiro: " + errText(rc);
        return res;
    }
    std::unique_ptr<AVFormatContext, FmtCloser> fmt(raw);
    rc = avformat_find_stream_info(fmt.get(), nullptr);
    if (rc < 0) {
        res.error = "Nao foi possivel ler o ficheiro: " + errText(rc);
        return res;
    }

    int vi = -1;
    bool hasAudio = false;
    for (unsigned i = 0; i < fmt->nb_streams; ++i) {
        const AVStream* st = fmt->streams[i];
        if (st->codecpar->codec_type == AVMEDIA_TYPE_VIDEO && vi < 0 && !(st->disposition & AV_DISPOSITION_ATTACHED_PIC))
            vi = static_cast<int>(i);
        else if (st->codecpar->codec_type == AVMEDIA_TYPE_AUDIO)
            hasAudio = true;
    }
    if (vi < 0) {
        if (hasAudio) {
            res.ok = true; // so audio: abre, e a velocidade nao interessa
        } else {
            res.error = "O ficheiro nao tem video nem audio";
        }
        return res;
    }

    const AVStream* st = fmt->streams[vi];
    const AVCodec* codec = avcodec_find_decoder(st->codecpar->codec_id);
    if (!codec) {
        res.error = std::string("Esta build nao tem descodificador para ") + avcodec_get_name(st->codecpar->codec_id);
        return res;
    }
    std::unique_ptr<AVCodecContext, CodecFreer> cc(avcodec_alloc_context3(codec));
    if (!cc || avcodec_parameters_to_context(cc.get(), st->codecpar) < 0) {
        res.error = "Nao foi possivel preparar o descodificador";
        return res;
    }
    cc->thread_count = 0; // como o motor: o FFmpeg escolhe
    std::unique_ptr<AVBufferRef, BufUnref> hwDevice;
    if (opt.mode == DecodeMode::D3d11va) {
        AVBufferRef* dev = nullptr;
        rc = av_hwdevice_ctx_create(&dev, AV_HWDEVICE_TYPE_D3D11VA, nullptr, nullptr, 0);
        if (rc < 0) {
            res.error = "Descodificacao por hardware (D3D11VA) indisponivel: " + errText(rc);
            return res;
        }
        hwDevice.reset(dev);
        cc->hw_device_ctx = av_buffer_ref(hwDevice.get());
        cc->get_format = pickD3d11;
    }
    rc = avcodec_open2(cc.get(), codec, nullptr);
    if (rc < 0) {
        res.error = "Nao foi possivel abrir o descodificador: " + errText(rc);
        return res;
    }

    const bool still = isImageFormat(fmt->iformat ? fmt->iformat->name : nullptr) || st->nb_frames == 1;
    std::unique_ptr<AVPacket, PktFreer> pkt(av_packet_alloc());
    std::unique_ptr<AVFrame, FrameFreer> frame(av_frame_alloc());
    if (!pkt || !frame) {
        res.error = "Sem memoria";
        return res;
    }

    Decoder d;
    d.fmt = fmt.get();
    d.cc = cc.get();
    d.streamIndex = vi;
    d.tb = av_q2d(st->time_base);
    const double fps = st->avg_frame_rate.num > 0 && st->avg_frame_rate.den > 0 ? av_q2d(st->avg_frame_rate) : 0.0;
    d.frameDur = fps > 1.0 ? 1.0 / fps : 0.04;
    d.opt = &opt;
    d.end = deadline.end;

    std::vector<std::uint8_t> bgra;
    const double bgraBytes = static_cast<double>(cc->width) * cc->height * 4.0;
    if (opt.convertToBgra && opt.mode == DecodeMode::Software && cc->width > 0 && cc->height > 0 &&
        bgraBytes <= kMaxBgraBytes)
        bgra.resize(static_cast<std::size_t>(bgraBytes));
    std::unique_ptr<SwsContext, SwsFreer> sws;

    const double dur = fmt->duration > 0 ? static_cast<double>(fmt->duration) / AV_TIME_BASE : 0.0;
    const int n = still ? 1 : std::max(1, opt.samples);
    double worst = 0;
    bool anyMeasured = false, anyDone = false;
    for (int k = 0; k < n; ++k) {
        const double frac = n == 1 ? 0.1 : 0.1 + 0.8 * k / (n - 1);
        double start = 0;
        if (dur > 0 && !still) start = std::min(dur * frac, std::max(0.0, dur - opt.secondsPerSample));
        const SampleResult s = decodeSample(d, pkt.get(), frame.get(), sws, bgra, start, still, k == 0);
        if (s.failed) {
            res.error = s.error;
            return res;
        }
        if (s.timedOut) {
            if (s.measured) {
                worst = anyMeasured ? std::min(worst, s.speed) : s.speed;
                anyMeasured = true;
            }
            if (!anyDone && !s.measured) {
                res.error = "Tempo esgotado antes de medir a descodificacao";
                return res;
            }
            break;
        }
        anyDone = true;
        if (s.measured) {
            worst = anyMeasured ? std::min(worst, s.speed) : s.speed;
            anyMeasured = true;
        }
    }
    res.ok = true;
    res.speed = anyMeasured ? worst : 0.0;
    return res;
}
} // namespace

DecodeTest runDecodeTest(const std::string& utf8Path, const DecodeTestOptions& options) {
    try {
        return runImpl(utf8Path, options);
    } catch (...) {
        DecodeTest t;
        t.done = true;
        t.error = "Erro inesperado no teste de descodificacao";
        return t;
    }
}

} // namespace smartplayer
