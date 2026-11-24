#include "smartplayer/media/optimize_run.h"

#include "smartplayer/core/atomic_file.h"
#include "smartplayer/core/optimize_rules.h"
#include "smartplayer/core/pixel_format.h"
#include "smartplayer/media/analyze.h"

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/avutil.h>
#include <libavutil/channel_layout.h>
#include <libavutil/imgutils.h>
#include <libavutil/mathematics.h>
#include <libavutil/opt.h>
#include <libavutil/pixdesc.h>
#include <libavutil/samplefmt.h>
#include <libswresample/swresample.h>
#include <libswscale/swscale.h>
}

#include <algorithm>
#include <cmath>
#include <cstring>
#include <memory>
#include <system_error>
#include <tuple>

namespace smartplayer {
namespace {
namespace fs = std::filesystem;

constexpr int kMaxConsecutiveDecodeErrors = 30;
constexpr double kVerifyMaxMeanError = 40.0; // /255; so apanha cor trocada ou imagem partida
constexpr double kH264BitsPerPixel = 0.8;    // so frames chave: precisa de muito mais que o H.264 normal

struct Fail {
    std::string msg;
    bool cancelled = false;
};
[[noreturn]] void fail(const std::string& m) { throw Fail{m, false}; }
[[noreturn]] void failCancelled() { throw Fail{"cancelled", true}; }

std::string errText(int rc) {
    char buf[AV_ERROR_MAX_STRING_SIZE] = {};
    av_strerror(rc, buf, sizeof(buf));
    return buf;
}

struct InFmtCloser {
    void operator()(AVFormatContext* f) const { avformat_close_input(&f); }
};
struct OutFmtCloser {
    void operator()(AVFormatContext* f) const {
        if (!f) return;
        if (f->pb) avio_closep(&f->pb);
        avformat_free_context(f);
    }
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
struct SwrFreer {
    void operator()(SwrContext* s) const { swr_free(&s); }
};
using InFmt = std::unique_ptr<AVFormatContext, InFmtCloser>;
using OutFmt = std::unique_ptr<AVFormatContext, OutFmtCloser>;
using CodecCtx = std::unique_ptr<AVCodecContext, CodecFreer>;
using Pkt = std::unique_ptr<AVPacket, PktFreer>;
using Frm = std::unique_ptr<AVFrame, FrameFreer>;
using Swr = std::unique_ptr<SwrContext, SwrFreer>;

Pkt newPacket() {
    Pkt p(av_packet_alloc());
    if (!p) fail("out of memory");
    return p;
}
Frm newFrame() {
    Frm f(av_frame_alloc());
    if (!f) fail("out of memory");
    return f;
}

int interruptCb(void* opaque) { return static_cast<const std::atomic<bool>*>(opaque)->load() ? 1 : 0; }

InFmt openInput(const std::string& path, const std::atomic<bool>* cancel) {
    AVFormatContext* f = avformat_alloc_context();
    if (!f) fail("out of memory");
    if (cancel) {
        f->interrupt_callback.callback = interruptCb;
        f->interrupt_callback.opaque = const_cast<std::atomic<bool>*>(cancel);
    }
    int rc = avformat_open_input(&f, path.c_str(), nullptr, nullptr); // liberta f se falhar
    if (rc < 0) {
        if (cancel && cancel->load()) failCancelled();
        fail("cannot open the source: " + errText(rc));
    }
    InFmt in(f);
    rc = avformat_find_stream_info(in.get(), nullptr);
    if (rc < 0) {
        if (cancel && cancel->load()) failCancelled();
        fail("cannot read the source streams: " + errText(rc));
    }
    return in;
}

int bestVideoStream(AVFormatContext* f) {
    const int i = av_find_best_stream(f, AVMEDIA_TYPE_VIDEO, -1, -1, nullptr, 0);
    return i >= 0 ? i : -1;
}

CodecCtx openDecoder(const AVCodecParameters* par, int threads) {
    const AVCodec* dec = avcodec_find_decoder(par->codec_id);
    if (!dec) fail("no decoder for this source codec");
    CodecCtx cc(avcodec_alloc_context3(dec));
    if (!cc) fail("out of memory");
    int rc = avcodec_parameters_to_context(cc.get(), par);
    if (rc < 0) fail("decoder parameters: " + errText(rc));
    cc->thread_count = threads > 0 ? threads : 0;
    cc->thread_type = FF_THREAD_FRAME | FF_THREAD_SLICE;
    rc = avcodec_open2(cc.get(), dec, nullptr);
    if (rc < 0) fail("cannot open the decoder: " + errText(rc));
    return cc;
}

std::string nm(const char* s) { return s ? s : ""; }

// Converte frames do descodificador para RGBA ou YUV 8 bit com a mesma matriz e intervalo de cor que o
// motor (resolveColor). A resolucao de saida e a do primeiro frame: nunca reescala por vontade propria.
class Converter {
public:
    Converter() = default;
    Converter(const Converter&) = delete;
    Converter& operator=(const Converter&) = delete;
    ~Converter() { sws_freeContext(sws_); }

    // dst*: ponteiros e passos dos planos de destino (dw x dh validos).
    void convert(const AVFrame* f, AVPixelFormat dfmt, int dw, int dh, uint8_t* const dstData[4], const int dstLines[4]) {
        const auto sfmt = static_cast<AVPixelFormat>(f->format);
        const AVPixFmtDescriptor* sd = av_pix_fmt_desc_get(sfmt);
        const AVPixFmtDescriptor* dd = av_pix_fmt_desc_get(dfmt);
        if (!sd || !dd) fail("unsupported pixel format");
        const bool srcRgb = (sd->flags & AV_PIX_FMT_FLAG_RGB) || (sd->flags & AV_PIX_FMT_FLAG_PAL);
        const bool dstRgb = (dd->flags & AV_PIX_FMT_FLAG_RGB) != 0;
        const std::string name = nm(av_get_pix_fmt_name(sfmt));
        const bool jpeg = name.rfind("yuvj", 0) == 0;
        ColorParams col = resolveColor(nm(av_color_space_name(f->colorspace)), nm(av_color_range_name(f->color_range)),
                                       f->height, jpeg);
        if (classifyPixelFormat(name).gray && f->color_range == AVCOL_RANGE_UNSPECIFIED) col.fullRange = true;
        const auto key = std::make_tuple(f->format, f->width, f->height, static_cast<int>(col.matrix), col.fullRange,
                                         static_cast<int>(dfmt), dw, dh);
        if (!sws_ || key != key_) {
            sws_ = sws_getCachedContext(sws_, f->width, f->height, sfmt, dw, dh, dfmt,
                                        SWS_BICUBIC | SWS_ACCURATE_RND | SWS_FULL_CHR_H_INT, nullptr, nullptr, nullptr);
            if (!sws_) fail("cannot create the colour converter");
            int cs = SWS_CS_ITU709;
            if (col.matrix == YuvMatrix::Bt601) cs = SWS_CS_ITU601;
            else if (col.matrix == YuvMatrix::Bt2020) cs = SWS_CS_BT2020;
            const int* yuvTable = sws_getCoefficients(cs);
            const int* defTable = sws_getCoefficients(SWS_CS_DEFAULT);
            // RGB nao tem matriz; YUV de destino fica em intervalo limitado (o normal do H.264).
            sws_setColorspaceDetails(sws_, srcRgb ? defTable : yuvTable, srcRgb ? 1 : (col.fullRange ? 1 : 0),
                                     dstRgb ? defTable : yuvTable, dstRgb ? 1 : 0, 0, 1 << 16, 1 << 16);
            key_ = key;
        }
        sws_scale(sws_, f->data, f->linesize, 0, f->height, dstData, dstLines);
    }

private:
    SwsContext* sws_ = nullptr;
    std::tuple<int, int, int, int, bool, int, int, int> key_{};
};

// Preenche a margem direita e inferior replicando o ultimo pixel valido (nunca estica nem reamostra).
void padPlane(uint8_t* base, int stride, int bytesPerPx, int validW, int validH, int totalW, int totalH) {
    if (validW <= 0 || validH <= 0) return;
    const std::size_t bpp = static_cast<std::size_t>(bytesPerPx);
    for (int y = 0; y < validH; ++y) {
        uint8_t* row = base + static_cast<std::size_t>(y) * static_cast<std::size_t>(stride);
        for (int x = validW; x < totalW; ++x)
            std::memcpy(row + static_cast<std::size_t>(x) * bpp, row + static_cast<std::size_t>(validW - 1) * bpp, bpp);
    }
    for (int y = validH; y < totalH; ++y)
        std::memcpy(base + static_cast<std::size_t>(y) * static_cast<std::size_t>(stride),
                    base + static_cast<std::size_t>(validH - 1) * static_cast<std::size_t>(stride),
                    static_cast<std::size_t>(totalW) * bpp);
}

double meanAbsError(const RgbaImage& a, const RgbaImage& b, bool alpha) {
    const int w = std::min(a.width, b.width), h = std::min(a.height, b.height);
    if (w <= 0 || h <= 0) return 1e9;
    double sum = 0;
    double n = 0;
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x)
            for (int c = 0; c < (alpha ? 4 : 3); ++c) {
                const int va = a.rgba[(static_cast<std::size_t>(y) * static_cast<std::size_t>(a.width) + static_cast<std::size_t>(x)) * 4 + static_cast<std::size_t>(c)];
                const int vb = b.rgba[(static_cast<std::size_t>(y) * static_cast<std::size_t>(b.width) + static_cast<std::size_t>(x)) * 4 + static_cast<std::size_t>(c)];
                sum += std::abs(va - vb);
                n += 1;
            }
    return sum / n;
}

bool audioCopyAllowed(const AVCodecParameters* p) {
    switch (p->codec_id) {
    case AV_CODEC_ID_AAC: return p->extradata_size > 0; // sem ASC (ADTS cru) o .mov recusa
    case AV_CODEC_ID_MP3:
    case AV_CODEC_ID_MP2:
    case AV_CODEC_ID_AC3:
    case AV_CODEC_ID_EAC3:
    case AV_CODEC_ID_ALAC:
    case AV_CODEC_ID_PCM_S16LE:
    case AV_CODEC_ID_PCM_S16BE:
    case AV_CODEC_ID_PCM_S24LE:
    case AV_CODEC_ID_PCM_S24BE:
    case AV_CODEC_ID_PCM_S32LE:
    case AV_CODEC_ID_PCM_F32LE:
    case AV_CODEC_ID_PCM_U8: return true;
    default: return false;
    }
}

// Escreve os pacotes que o codificador tem prontos (frame == nullptr esvazia).
void encodeAndWrite(AVFormatContext* oc, AVCodecContext* enc, AVStream* st, AVFrame* frame, AVPacket* pkt) {
    int rc = avcodec_send_frame(enc, frame);
    if (rc < 0 && rc != AVERROR_EOF) fail("encoder: " + errText(rc));
    for (;;) {
        rc = avcodec_receive_packet(enc, pkt);
        if (rc == AVERROR(EAGAIN) || rc == AVERROR_EOF) break;
        if (rc < 0) fail("encoder: " + errText(rc));
        pkt->stream_index = st->index;
        av_packet_rescale_ts(pkt, enc->time_base, st->time_base);
        rc = av_interleaved_write_frame(oc, pkt);
        if (rc < 0) fail("cannot write the output: " + errText(rc));
    }
}

struct Cleanup {
    std::vector<fs::path> files;
    void add(const fs::path& p) { files.push_back(p); }
    void run() noexcept {
        std::error_code ec;
        for (const auto& p : files) fs::remove(p, ec);
        files.clear();
    }
};

int countVideoPackets(const std::string& path) {
    InFmt in = openInput(path, nullptr);
    const int vi = bestVideoStream(in.get());
    if (vi < 0) return -1;
    Pkt pkt = newPacket();
    int n = 0;
    while (av_read_frame(in.get(), pkt.get()) >= 0) {
        if (pkt->stream_index == vi) ++n;
        av_packet_unref(pkt.get());
    }
    return n;
}

const char* hapVariantFor(OptTarget t) {
    switch (t) {
    case OptTarget::Hap: return "hap";
    case OptTarget::HapAlpha: return "hap_alpha";
    case OptTarget::HapQ: return "hap_q";
    default: return "";
    }
}

struct Plan {
    MediaFileInfo info;
    SourceFingerprint fp;
    int outW = 0, outH = 0;
    std::string targetName;
    fs::path outFile, partFile, idFile;
};

void implRun(const OptimizeJob& job, const std::function<void(double)>& progress, const std::atomic<bool>& cancel,
             std::uint64_t freeSpaceOverride, OptimizeResult& res, Cleanup& cleanup) {
    auto report = [&progress](double f) {
        if (progress) progress(std::clamp(f, 0.0, 1.0));
    };
    if (job.target == OptTarget::None || job.target == OptTarget::HapQAlpha)
        fail("this target is not available (HAP Q Alpha is not supported by this build)");
    if (cancel.load()) failCancelled();
    const bool hap = job.target == OptTarget::Hap || job.target == OptTarget::HapAlpha || job.target == OptTarget::HapQ;

    Plan p;
    p.info = analyzeFile(job.sourcePath);
    if (!p.info.ok) fail(p.info.error.empty() ? "the source file cannot be analysed" : p.info.error);
    if (!p.info.hasVideo || p.info.isStill) fail("the source is not a video");
    if (p.info.width <= 0 || p.info.height <= 0) fail("the source has no valid picture size");
    if (p.info.hasAlpha && job.target != OptTarget::HapAlpha)
        fail("alpha would be lost: this source has transparency, use HAP Alpha");
    p.fp = fingerprintFile(pathFromUtf8(job.sourcePath));
    if (!p.fp.ok) fail("cannot read the source file");

    const int mult = hap ? 4 : 2; // o hap exige multiplos de 4; o H.264 4:2:0 de 2
    p.outW = (p.info.width + mult - 1) / mult * mult;
    p.outH = (p.info.height + mult - 1) / mult * mult;
    p.targetName = optTargetName(job.target);
    const fs::path src = pathFromUtf8(job.sourcePath);
    const std::string stem = pathToUtf8(src.stem());
    p.outFile = job.outDir / pathFromUtf8(optimizedFileName(stem, p.fp, p.targetName));
    p.partFile = p.outFile;
    p.partFile += ".part";
    p.idFile = identityFileFor(p.outFile);

    std::error_code ec;
    fs::create_directories(job.outDir, ec);
    if (ec) fail("cannot create the output folder: " + ec.message());

    // Ja existe um resultado valido para esta fonte? Reutiliza-o.
    if (fs::exists(p.outFile, ec)) {
        bool valid = false;
        if (const auto text = readFileLimited(p.idFile, 1u << 20)) {
            const OptimizedIdentity id = optimizedIdentityFromJson(*text);
            const std::uint64_t size = fs::file_size(p.outFile, ec);
            if (id.source.ok && !ec && id.source.size == p.fp.size && id.source.headTailHash == p.fp.headTailHash &&
                id.target == p.targetName && id.outputSize == size) {
                const MediaFileInfo oi = analyzeFile(pathToUtf8(p.outFile));
                if (oi.ok && oi.hasVideo) {
                    res.ok = true;
                    res.reused = true;
                    res.outputFile = p.outFile;
                    res.identity = id;
                    res.outWidth = oi.width;
                    res.outHeight = oi.height;
                    valid = true;
                }
            }
        }
        if (valid) {
            report(1.0);
            return;
        }
        fs::remove(p.outFile, ec); // restos de outra conversao ou corrompido
        fs::remove(p.idFile, ec);
    }
    fs::remove(p.partFile, ec);

    // Espaco livre (o estimado e um majorante: a compressao Snappy do HAP reduz bastante).
    const OptimizeEstimate est = estimateOptimize(p.info, job.target, 0);
    std::uint64_t freeBytes = freeSpaceOverride;
    if (freeBytes == 0) {
        const fs::space_info si = fs::space(job.outDir, ec);
        freeBytes = ec ? ~std::uint64_t{0} : static_cast<std::uint64_t>(si.available);
    }
    if (!hasEnoughSpace(freeBytes, est.bytes))
        fail("not enough free space in the output folder (about " + std::to_string(static_cast<std::uint64_t>(est.bytes * kMinFreeSpaceFactor / 1048576.0) + 1) +
             " MB needed)");

    if (cancel.load()) failCancelled();

    // --- Fonte
    InFmt in = openInput(job.sourcePath, &cancel);
    const int vi = bestVideoStream(in.get());
    if (vi < 0) fail("the source has no video stream");
    AVStream* ivs = in->streams[vi];
    CodecCtx vdec = openDecoder(ivs->codecpar, job.threads);
    int ai = av_find_best_stream(in.get(), AVMEDIA_TYPE_AUDIO, -1, vi, nullptr, 0);
    if (ai < 0) ai = -1;
    AVStream* ias = ai >= 0 ? in->streams[ai] : nullptr;
    const bool audioCopy = ias && audioCopyAllowed(ias->codecpar);
    CodecCtx adec;
    if (ias && !audioCopy) adec = openDecoder(ias->codecpar, 1);

    AVRational fps = ivs->avg_frame_rate;
    if (fps.num <= 0 || fps.den <= 0) fps = ivs->r_frame_rate;
    if (fps.num <= 0 || fps.den <= 0) fps = av_d2q(p.info.fpsAverage > 0 ? p.info.fpsAverage : 25.0, 100000);
    const double fpsD = av_q2d(fps);
    double totalFrames = ivs->nb_frames > 0 ? static_cast<double>(ivs->nb_frames) : p.info.durationSec * fpsD;
    if (!(totalFrames > 0)) totalFrames = 1;

    // --- Saida (escreve num .part e so no fim passa ao nome final)
    AVFormatContext* ocRaw = nullptr;
    const std::string partUtf8 = pathToUtf8(p.partFile);
    int rc = avformat_alloc_output_context2(&ocRaw, nullptr, "mov", partUtf8.c_str());
    if (rc < 0 || !ocRaw) fail("cannot create the output: " + errText(rc));
    OutFmt oc(ocRaw);
    const bool globalHeader = (oc->oformat->flags & AVFMT_GLOBALHEADER) != 0;

    // Codificador de video
    std::string encoderUsed;
    CodecCtx venc;
    AVPixelFormat encFmt = AV_PIX_FMT_NONE;
    std::string chunksNote;
    ColorParams fileColor = resolveColor(nm(av_color_space_name(ivs->codecpar->color_space)),
                                         nm(av_color_range_name(ivs->codecpar->color_range)), p.info.height, false);
    auto setupCommon = [&](AVCodecContext* c, AVPixelFormat fmt) {
        c->width = p.outW;
        c->height = p.outH;
        c->pix_fmt = fmt;
        c->time_base = AVRational{fps.den, fps.num};
        c->framerate = fps;
        c->sample_aspect_ratio = ivs->codecpar->sample_aspect_ratio;
        c->thread_count = job.threads > 0 ? job.threads : 0;
        if (globalHeader) c->flags |= AV_CODEC_FLAG_GLOBAL_HEADER;
    };
    if (hap) {
        const AVCodec* codec = avcodec_find_encoder_by_name("hap");
        if (!codec) fail("this build has no HAP encoder");
        venc.reset(avcodec_alloc_context3(codec));
        if (!venc) fail("out of memory");
        setupCommon(venc.get(), AV_PIX_FMT_RGBA);
        encFmt = AV_PIX_FMT_RGBA;
        const int chunks = job.chunks > 0 ? std::min(job.chunks, kMaxHapChunks)
                                          : hapChunksFor(job.targetThreads > 0 ? job.targetThreads : 1, p.outH);
        if (av_opt_set(venc->priv_data, "format", hapVariantFor(job.target), 0) < 0) fail("HAP encoder: unknown format option");
        av_opt_set_int(venc->priv_data, "chunks", chunks, 0);
        av_opt_set(venc->priv_data, "compressor", "snappy", 0);
        chunksNote = "chunks=" + std::to_string(chunks);
        rc = avcodec_open2(venc.get(), codec, nullptr);
        if (rc < 0) fail("cannot open the HAP encoder: " + errText(rc));
        encoderUsed = "hap";
    } else {
        std::vector<std::string> cands;
        if (!job.h264Encoder.empty() && job.h264Encoder != "libopenh264") cands.push_back(job.h264Encoder);
        cands.push_back("libopenh264");
        std::string lastErr = "none of the H.264 encoders exists in this build";
        for (const std::string& name : cands) {
            const AVCodec* codec = avcodec_find_encoder_by_name(name.c_str());
            if (!codec) continue;
            for (const AVPixelFormat fmt : {AV_PIX_FMT_YUV420P, AV_PIX_FMT_NV12}) {
                CodecCtx c(avcodec_alloc_context3(codec));
                if (!c) fail("out of memory");
                setupCommon(c.get(), fmt);
                c->gop_size = 1; // so frames chave
                c->max_b_frames = 0;
                c->bit_rate = static_cast<int64_t>(std::min(static_cast<double>(p.outW) * p.outH * fpsD * kH264BitsPerPixel, 4.0e8));
                c->colorspace = fileColor.matrix == YuvMatrix::Bt601 ? AVCOL_SPC_SMPTE170M
                              : fileColor.matrix == YuvMatrix::Bt2020 ? AVCOL_SPC_BT2020_NCL : AVCOL_SPC_BT709;
                c->color_range = AVCOL_RANGE_MPEG;
                av_opt_set(c->priv_data, "allow_skip_frames", "0", 0); // nunca saltar frames (libopenh264)
                const int orc = avcodec_open2(c.get(), codec, nullptr);
                if (orc >= 0) {
                    venc = std::move(c);
                    encFmt = fmt;
                    encoderUsed = name;
                    break;
                }
                lastErr = name + ": " + errText(orc);
            }
            if (venc) break;
        }
        if (!venc) fail("no usable H.264 encoder (" + lastErr + ")");
    }
    AVStream* ovs = avformat_new_stream(oc.get(), nullptr);
    if (!ovs) fail("out of memory");
    rc = avcodec_parameters_from_context(ovs->codecpar, venc.get());
    if (rc < 0) fail("output parameters: " + errText(rc));
    ovs->time_base = venc->time_base;
    ovs->avg_frame_rate = fps;
    ovs->r_frame_rate = fps;
    const int64_t videoStartPts = ivs->start_time != AV_NOPTS_VALUE ? ivs->start_time : 0;
    const double videoStartSec = static_cast<double>(videoStartPts) * av_q2d(ivs->time_base);

    // Audio: copia quando o .mov aceita; senao PCM 16 bit.
    AVStream* oas = nullptr;
    CodecCtx aenc;
    std::string audioNote = "none";
    int64_t audioShiftTb = 0; // copia: atraso do video em unidades do audio
    int64_t pcmSamples = 0;
    if (ias) {
        oas = avformat_new_stream(oc.get(), nullptr);
        if (!oas) fail("out of memory");
        if (audioCopy) {
            rc = avcodec_parameters_copy(oas->codecpar, ias->codecpar);
            if (rc < 0) fail("audio parameters: " + errText(rc));
            oas->codecpar->codec_tag = 0;
            oas->time_base = ias->time_base;
            audioShiftTb = static_cast<int64_t>(std::llround(videoStartSec / av_q2d(ias->time_base)));
            audioNote = "copy";
        } else {
            const AVCodec* pcm = avcodec_find_encoder(AV_CODEC_ID_PCM_S16LE);
            if (!pcm) fail("this build has no PCM encoder");
            aenc.reset(avcodec_alloc_context3(pcm));
            if (!aenc) fail("out of memory");
            const int sr = ias->codecpar->sample_rate;
            if (sr <= 0) fail("the source audio has no sample rate");
            aenc->sample_rate = sr;
            aenc->sample_fmt = AV_SAMPLE_FMT_S16;
            if (ias->codecpar->ch_layout.nb_channels <= 0) fail("the source audio has no channels");
            av_channel_layout_copy(&aenc->ch_layout, &ias->codecpar->ch_layout);
            if (aenc->ch_layout.order == AV_CHANNEL_ORDER_UNSPEC) av_channel_layout_default(&aenc->ch_layout, aenc->ch_layout.nb_channels);
            aenc->time_base = AVRational{1, sr};
            if (globalHeader) aenc->flags |= AV_CODEC_FLAG_GLOBAL_HEADER;
            rc = avcodec_open2(aenc.get(), pcm, nullptr);
            if (rc < 0) fail("cannot open the PCM encoder: " + errText(rc));
            rc = avcodec_parameters_from_context(oas->codecpar, aenc.get());
            if (rc < 0) fail("audio parameters: " + errText(rc));
            oas->time_base = aenc->time_base;
            const double aStart = ias->start_time != AV_NOPTS_VALUE ? static_cast<double>(ias->start_time) * av_q2d(ias->time_base) : 0.0;
            pcmSamples = static_cast<int64_t>(std::llround(std::max(0.0, aStart - videoStartSec) * sr));
            audioNote = "pcm";
        }
    }

    cleanup.add(p.partFile);
    rc = avio_open(&oc->pb, partUtf8.c_str(), AVIO_FLAG_WRITE);
    if (rc < 0) fail("cannot create the output file: " + errText(rc));
    rc = avformat_write_header(oc.get(), nullptr);
    if (rc < 0) fail("cannot write the output header: " + errText(rc));

    // --- Conversao
    Frm outFrame = newFrame();
    outFrame->format = encFmt;
    outFrame->width = p.outW;
    outFrame->height = p.outH;
    if (av_frame_get_buffer(outFrame.get(), 32) < 0) fail("out of memory");
    Converter conv;
    Pkt opkt = newPacket();
    Pkt ipkt = newPacket();
    Frm dframe = newFrame();
    int64_t framesOut = 0;
    int decodeErrors = 0;
    const int vw = p.info.width, vh = p.info.height;
    double lastReported = -1;

    auto pushVideo = [&](const AVFrame* f) {
        if (cancel.load()) failCancelled();
        if (av_frame_make_writable(outFrame.get()) < 0) fail("out of memory");
        uint8_t* data[4] = {outFrame->data[0], outFrame->data[1], outFrame->data[2], outFrame->data[3]};
        int lines[4] = {outFrame->linesize[0], outFrame->linesize[1], outFrame->linesize[2], outFrame->linesize[3]};
        conv.convert(f, encFmt, vw, vh, data, lines);
        if (encFmt == AV_PIX_FMT_RGBA) {
            padPlane(outFrame->data[0], outFrame->linesize[0], 4, vw, vh, p.outW, p.outH);
        } else {
            padPlane(outFrame->data[0], outFrame->linesize[0], 1, vw, vh, p.outW, p.outH); // Y; o croma ja cobre o preenchimento
        }
        outFrame->pts = framesOut++;
        if (!hap) outFrame->pict_type = AV_PICTURE_TYPE_I;
        encodeAndWrite(oc.get(), venc.get(), ovs, outFrame.get(), opkt.get());
        const double fr = std::min(0.99, static_cast<double>(framesOut) / totalFrames);
        if (fr - lastReported >= 0.002 || framesOut == 1) {
            lastReported = fr;
            report(fr);
        }
    };
    auto drainVideo = [&]() {
        for (;;) {
            const int r = avcodec_receive_frame(vdec.get(), dframe.get());
            if (r == AVERROR(EAGAIN) || r == AVERROR_EOF) break;
            if (r < 0) {
                if (++decodeErrors > kMaxConsecutiveDecodeErrors) fail("too many decode errors: " + errText(r));
                break;
            }
            decodeErrors = 0;
            pushVideo(dframe.get());
            av_frame_unref(dframe.get());
        }
    };

    // Audio PCM: descodifica, converte para S16 com a mesma taxa e canais.
    Swr swr;
    Frm aframe = newFrame();
    auto pushAudio = [&](const AVFrame* f) {
        if (!swr) {
            SwrContext* s = nullptr;
            AVChannelLayout inLayout = {};
            av_channel_layout_copy(&inLayout, &f->ch_layout);
            if (inLayout.order == AV_CHANNEL_ORDER_UNSPEC) av_channel_layout_default(&inLayout, inLayout.nb_channels);
            const int src = swr_alloc_set_opts2(&s, &aenc->ch_layout, AV_SAMPLE_FMT_S16, aenc->sample_rate, &inLayout,
                                                static_cast<AVSampleFormat>(f->format), f->sample_rate, 0, nullptr);
            av_channel_layout_uninit(&inLayout);
            if (src < 0 || !s) fail("audio converter: " + errText(src));
            swr.reset(s);
            if (swr_init(swr.get()) < 0) fail("audio converter: cannot initialise");
        }
        const int cap = std::max(1, swr_get_out_samples(swr.get(), f->nb_samples));
        Frm o = newFrame();
        o->format = AV_SAMPLE_FMT_S16;
        o->sample_rate = aenc->sample_rate;
        o->nb_samples = cap;
        av_channel_layout_copy(&o->ch_layout, &aenc->ch_layout);
        if (av_frame_get_buffer(o.get(), 0) < 0) fail("out of memory");
        const int n = swr_convert(swr.get(), o->data, cap, const_cast<const uint8_t**>(f->extended_data), f->nb_samples);
        if (n < 0) fail("audio converter: " + errText(n));
        if (n == 0) return;
        o->nb_samples = n;
        o->pts = pcmSamples;
        pcmSamples += n;
        encodeAndWrite(oc.get(), aenc.get(), oas, o.get(), opkt.get());
    };
    auto drainAudio = [&]() {
        for (;;) {
            const int r = avcodec_receive_frame(adec.get(), aframe.get());
            if (r == AVERROR(EAGAIN) || r == AVERROR_EOF) break;
            if (r < 0) break; // um frame de audio estragado nao deita a conversao abaixo
            pushAudio(aframe.get());
            av_frame_unref(aframe.get());
        }
    };

    for (;;) {
        if (cancel.load()) failCancelled();
        rc = av_read_frame(in.get(), ipkt.get());
        if (rc == AVERROR_EOF) break;
        if (rc < 0) {
            if (cancel.load()) failCancelled();
            fail("read error in the source: " + errText(rc));
        }
        if (ipkt->stream_index == vi) {
            const int s = avcodec_send_packet(vdec.get(), ipkt.get());
            if (s < 0 && s != AVERROR(EAGAIN) && s != AVERROR_EOF) {
                if (++decodeErrors > kMaxConsecutiveDecodeErrors) fail("too many decode errors: " + errText(s));
            } else {
                drainVideo();
            }
        } else if (ias && ipkt->stream_index == ai) {
            if (audioCopy) {
                ipkt->stream_index = oas->index;
                av_packet_rescale_ts(ipkt.get(), ias->time_base, oas->time_base);
                if (ipkt->pts != AV_NOPTS_VALUE) ipkt->pts -= audioShiftTb;
                if (ipkt->dts != AV_NOPTS_VALUE) ipkt->dts -= audioShiftTb;
                ipkt->pos = -1;
                if (ipkt->pts == AV_NOPTS_VALUE || ipkt->pts >= 0) {
                    const int w = av_interleaved_write_frame(oc.get(), ipkt.get());
                    if (w < 0) fail("cannot write the output: " + errText(w));
                }
            } else if (avcodec_send_packet(adec.get(), ipkt.get()) >= 0) {
                drainAudio();
            }
        }
        av_packet_unref(ipkt.get());
    }
    avcodec_send_packet(vdec.get(), nullptr);
    drainVideo();
    if (framesOut == 0) fail("no video frame could be decoded from the source");
    encodeAndWrite(oc.get(), venc.get(), ovs, nullptr, opkt.get());
    if (aenc && adec) {
        avcodec_send_packet(adec.get(), nullptr);
        drainAudio();
        encodeAndWrite(oc.get(), aenc.get(), oas, nullptr, opkt.get());
    }
    rc = av_write_trailer(oc.get());
    if (rc < 0) fail("cannot finish the output: " + errText(rc));
    avio_closep(&oc->pb);
    if (cancel.load()) failCancelled();

    // --- Verificacao: reabrir o ficheiro e conferir tudo antes de lhe dar o nome final
    const MediaFileInfo oi = analyzeFile(partUtf8);
    if (!oi.ok || !oi.hasVideo) fail("verification failed: the result cannot be reopened");
    const char* wantCodec = hap ? "hap" : "h264";
    if (oi.codec != wantCodec) fail("verification failed: wrong codec in the result (" + oi.codec + ")");
    if (hap && oi.hapVariant != hapVariantFor(job.target)) fail("verification failed: wrong HAP variant (" + oi.hapVariant + ")");
    if (oi.width != p.outW || oi.height != p.outH) fail("verification failed: wrong picture size");
    if (!hap && !oi.intraOnly) fail("verification failed: the result is not made of key frames only");
    const int packets = countVideoPackets(partUtf8);
    if (packets != framesOut)
        fail("verification failed: frame count differs (" + std::to_string(packets) + " instead of " + std::to_string(framesOut) + ")");
    if (std::abs(oi.durationSec - p.info.durationSec) > 2.0 / std::max(fpsD, 1.0) + 0.05)
        fail("verification failed: duration differs from the source");
    {
        RgbaImage a, b;
        std::string e1, e2;
        if (!decodeFrameRgba(job.sourcePath, 0, a, &e1) || !decodeFrameRgba(partUtf8, 0, b, &e2))
            fail("verification failed: cannot decode the first frame (" + (e1.empty() ? e2 : e1) + ")");
        const double err = meanAbsError(a, b, job.target == OptTarget::HapAlpha);
        if (err > kVerifyMaxMeanError) fail("verification failed: the picture differs from the source");
    }
    // A fonte nao pode ter mudado durante a conversao.
    const SourceFingerprint after = fingerprintFile(src);
    if (!after.ok || after.size != p.fp.size || after.headTailHash != p.fp.headTailHash)
        fail("the source file changed during the conversion");

    // --- Nome final e identidade
    const std::uint64_t outSize = fs::file_size(p.partFile, ec);
    if (ec) fail("cannot read the size of the result");
    fs::rename(p.partFile, p.outFile, ec);
    if (ec) fail("cannot place the result: " + ec.message());
    cleanup.add(p.outFile);
    OptimizedIdentity id;
    id.source = p.fp;
    id.target = p.targetName;
    id.options = (hap ? chunksNote : "encoder=" + encoderUsed) + ";audio=" + audioNote;
    if (p.outW != p.info.width || p.outH != p.info.height) id.options += ";pad=" + std::to_string(p.outW) + "x" + std::to_string(p.outH);
    id.toolVersion = job.toolVersion;
    id.machineKey = job.machineKey;
    id.outputSize = outSize;
    std::string werr;
    cleanup.add(p.idFile);
    if (!writeFileAtomic(p.idFile, optimizedIdentityToJson(id), false, &werr)) fail("cannot write the identity file: " + werr);
    res.ok = true;
    res.outputFile = p.outFile;
    res.identity = id;
    res.outWidth = p.outW;
    res.outHeight = p.outH;
    cleanup.files.clear();
    report(1.0);
}

} // namespace

OptimizeResult runOptimize(const OptimizeJob& job, const std::function<void(double)>& progress,
                           const std::atomic<bool>& cancel, std::uint64_t freeSpaceOverride) {
    OptimizeResult res;
    Cleanup cleanup;
    try {
        implRun(job, progress, cancel, freeSpaceOverride, res, cleanup);
    } catch (const Fail& f) {
        cleanup.run();
        res = OptimizeResult{};
        res.cancelled = f.cancelled;
        res.error = f.msg;
    } catch (const std::exception& e) {
        cleanup.run();
        res = OptimizeResult{};
        res.error = std::string("unexpected error: ") + e.what();
    } catch (...) {
        cleanup.run();
        res = OptimizeResult{};
        res.error = "unexpected error";
    }
    return res;
}

bool decodeFrameRgba(const std::string& utf8Path, int frameIndex, RgbaImage& out, std::string* error) {
    try {
        if (frameIndex < 0) fail("negative frame index");
        InFmt in = openInput(utf8Path, nullptr);
        const int vi = bestVideoStream(in.get());
        if (vi < 0) fail("no video stream");
        CodecCtx dec = openDecoder(in->streams[vi]->codecpar, 2);
        Pkt pkt = newPacket();
        Frm frame = newFrame();
        Converter conv;
        int index = 0;
        int errors = 0;
        bool done = false;
        auto take = [&]() {
            for (;;) {
                const int r = avcodec_receive_frame(dec.get(), frame.get());
                if (r == AVERROR(EAGAIN) || r == AVERROR_EOF) return;
                if (r < 0) {
                    if (++errors > kMaxConsecutiveDecodeErrors) fail("decode error: " + errText(r));
                    return;
                }
                errors = 0;
                if (index++ == frameIndex) {
                    out.width = frame->width;
                    out.height = frame->height;
                    out.rgba.assign(static_cast<std::size_t>(frame->width) * static_cast<std::size_t>(frame->height) * 4, 0);
                    uint8_t* data[4] = {out.rgba.data(), nullptr, nullptr, nullptr};
                    int lines[4] = {frame->width * 4, 0, 0, 0};
                    conv.convert(frame.get(), AV_PIX_FMT_RGBA, frame->width, frame->height, data, lines);
                    done = true;
                    return;
                }
                av_frame_unref(frame.get());
            }
        };
        while (!done && av_read_frame(in.get(), pkt.get()) >= 0) {
            if (pkt->stream_index == vi && avcodec_send_packet(dec.get(), pkt.get()) >= 0) take();
            av_packet_unref(pkt.get());
        }
        if (!done) {
            avcodec_send_packet(dec.get(), nullptr);
            take();
        }
        if (!done) fail("the file has no such frame");
        return true;
    } catch (const Fail& f) {
        if (error) *error = f.msg;
    } catch (...) {
        if (error) *error = "unexpected error";
    }
    out = RgbaImage{};
    return false;
}

} // namespace smartplayer
