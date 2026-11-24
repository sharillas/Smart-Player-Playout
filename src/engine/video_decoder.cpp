#include "video_decoder.h"

#include "hap_decoder.h"
#include "hw_decode.h"
#include "reaper.h"
#include "smartplayer/core/log.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <functional>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/hwcontext.h>
#include <libavutil/imgutils.h>
#include <libavutil/pixdesc.h>
#include <libswscale/swscale.h>
}

namespace smartplayer {
namespace {

constexpr std::size_t kMaxQueuedFrames = 3;
constexpr int kMaxConsecutiveErrors = 64;
constexpr int kMaxDimension = 16384;
// Falhas seguidas do caminho HAP direto antes de o resto do ficheiro ir pelo FFmpeg (a validar).
constexpr int kHapDirectMaxErrors = 5;

int interruptCallback(void* opaque) {
    return static_cast<std::atomic<bool>*>(opaque)->load() ? 1 : 0;
}

std::string avErr(int code) {
    char buf[AV_ERROR_MAX_STRING_SIZE] = {};
    av_strerror(code, buf, sizeof(buf));
    return buf;
}

// RAII para as estruturas do FFmpeg: libertadas em qualquer caminho de saída.
struct FormatCtx {
    AVFormatContext* p = nullptr;
    ~FormatCtx() { if (p) avformat_close_input(&p); }
};
struct CodecCtx {
    AVCodecContext* p = nullptr;
    ~CodecCtx() { if (p) avcodec_free_context(&p); }
};
struct Packet {
    AVPacket* p = av_packet_alloc();
    ~Packet() { av_packet_free(&p); }
};
struct Frame {
    AVFrame* p = av_frame_alloc();
    ~Frame() { av_frame_free(&p); }
};
struct Sws {
    SwsContext* p = nullptr;
    ~Sws() { sws_freeContext(p); }
};

// Formatos planares que a placa gráfica converte: guarda o AVFrame (sem cópia) no VideoFrame.
// false = formato sem suporte (ou frame estranho): quem chama usa o sws_scale.
bool fillPlanar(const AVFrame* f, const PixelFormatInfo& pf, VideoFrame& out) {
    if (!pf.supported) return false;
    for (int i = 0; i < pf.planes; ++i)
        if (!f->data[i] || f->linesize[i] <= 0) return false;
    AVFrame* clone = av_frame_clone(f);
    if (!clone) return false;
    out.holder = std::shared_ptr<void>(clone, [](void* p) {
        AVFrame* fr = static_cast<AVFrame*>(p);
        av_frame_free(&fr);
    });
    out.kind = VideoFrame::Kind::Planar;
    for (int i = 0; i < 4; ++i) {
        out.plane[i] = i < pf.planes ? clone->data[i] : nullptr;
        out.stride[i] = i < pf.planes ? clone->linesize[i] : 0;
    }
    out.format = pf;
    const char* space = av_color_space_name(f->colorspace);
    const char* range = av_color_range_name(f->color_range);
    out.color = resolveColor(space ? space : "", range ? range : "", f->height, pf.jpegRange);
    // Cinzento sem etiqueta de intervalo é completo (como no swscale).
    if (pf.gray && f->color_range == AVCOL_RANGE_UNSPECIFIED) out.color.fullRange = true;
    const char* loc = av_chroma_location_name(f->chroma_location);
    const ChromaOffset co = resolveChromaOffset(loc ? loc : "", pf);
    out.chromaOffset[0] = co.x;
    out.chromaOffset[1] = co.y;
    out.d3dTexture = nullptr;
    out.d3dIndex = 0;
    return true;
}

// Reserva (sws_scale -> BGRA): mesma matriz e intervalo que o caminho planar, em vez do BT.601 por omissão.
void applySwsColor(SwsContext* sws, const AVFrame* f) {
    const AVPixFmtDescriptor* desc = av_pix_fmt_desc_get(static_cast<AVPixelFormat>(f->format));
    if (!desc || (desc->flags & AV_PIX_FMT_FLAG_RGB) || (desc->flags & AV_PIX_FMT_FLAG_PAL)) return;
    const char* name = av_get_pix_fmt_name(static_cast<AVPixelFormat>(f->format));
    const bool jpeg = name && std::string(name).rfind("yuvj", 0) == 0;
    const char* space = av_color_space_name(f->colorspace);
    const char* range = av_color_range_name(f->color_range);
    const ColorParams c = resolveColor(space ? space : "", range ? range : "", f->height, jpeg);
    int cs = SWS_CS_ITU709;
    if (c.matrix == YuvMatrix::Bt601) cs = SWS_CS_ITU601;
    else if (c.matrix == YuvMatrix::Bt2020) cs = SWS_CS_BT2020;
    sws_setColorspaceDetails(sws, sws_getCoefficients(cs), c.fullRange ? 1 : 0, sws_getCoefficients(SWS_CS_DEFAULT), 1, 0,
                             1 << 16, 1 << 16);
}

// Frame de hardware (D3D11VA): a textura (matriz) e o índice ficam no VideoFrame; o AVFrame clonado segura a
// fatia do reservatório até o renderer a copiar. false = formato que o renderer não converte.
bool fillHardware(const AVFrame* f, VideoFrame& out, std::string& formatName) {
    if (!f->hw_frames_ctx || !f->data[0]) return false;
    const auto* fc = reinterpret_cast<const AVHWFramesContext*>(f->hw_frames_ctx->data);
    PixelFormatInfo pf; // supported=false: NV12/P010 não passam pelo caminho planar
    pf.planes = 2;
    pf.chromaShiftX = pf.chromaShiftY = 1;
    if (fc->sw_format == AV_PIX_FMT_NV12) pf.bitDepth = 8;
    else if (fc->sw_format == AV_PIX_FMT_P010LE) pf.bitDepth = 10;
    else return false;
    AVFrame* clone = av_frame_clone(f);
    if (!clone) return false;
    out.holder = std::shared_ptr<void>(clone, [](void* p) {
        AVFrame* fr = static_cast<AVFrame*>(p);
        av_frame_free(&fr);
    });
    out.kind = VideoFrame::Kind::D3d11;
    for (int i = 0; i < 4; ++i) {
        out.plane[i] = nullptr;
        out.stride[i] = 0;
    }
    out.format = pf;
    const char* space = av_color_space_name(f->colorspace);
    const char* range = av_color_range_name(f->color_range);
    out.color = resolveColor(space ? space : "", range ? range : "", f->height, false);
    const char* loc = av_chroma_location_name(f->chroma_location);
    const ChromaOffset co = resolveChromaOffset(loc ? loc : "", pf);
    out.chromaOffset[0] = co.x;
    out.chromaOffset[1] = co.y;
    out.d3dTexture = f->data[0];
    out.d3dIndex = static_cast<unsigned>(reinterpret_cast<std::uintptr_t>(f->data[1]));
    const char* n = av_get_pix_fmt_name(fc->sw_format);
    formatName = n ? n : "";
    return true;
}

// HAP, HAP Alpha e HAP Q (etiquetas Hap1, Hap5, HapY). HapM (HAP Q Alpha) fica no FFmpeg.
bool isDirectHapTag(unsigned tag) {
    return tag == MKTAG('H', 'a', 'p', '1') || tag == MKTAG('H', 'a', 'p', '5') || tag == MKTAG('H', 'a', 'p', 'Y');
}

const char* hapFormatName(HapTexFormat f) {
    switch (f) {
    case HapTexFormat::Dxt1: return "hap";
    case HapTexFormat::Dxt5: return "hap_alpha";
    case HapTexFormat::YcocgDxt5: return "hap_q";
    }
    return "hap";
}

// So para testes: forca a falha do caminho direto (para ver o plano B).
bool forceHapFailure() {
    char* v = nullptr;
    std::size_t n = 0;
    const bool on = _dupenv_s(&v, &n, "SMARTPLAYER_TEST_FORCE_HAP_FAIL") == 0 && v && v[0] == '1';
    std::free(v);
    return on;
}

} // namespace

VideoDecoder::VideoDecoder(std::string utf8Path, DecodeRange range, double startTime, DecodeMode mode,
                           ID3D11Device* device, bool gpuDirect)
    : path_(std::move(utf8Path)),
      range_(range),
      startTime_(std::isfinite(startTime) ? std::max(0.0, startTime) : 0.0),
      mode_(mode),
      device_(device),
      gpuDirect_(gpuDirect) {
    thread_ = std::thread([this] { run(); });
}

VideoDecoder::~VideoDecoder() {
    stop_ = true;
    cv_.notify_all();
    if (thread_.joinable()) thread_.join();
}

bool VideoDecoder::drained() const {
    if (state_.load() != State::Ended) return false;
    std::lock_guard lock(mutex_);
    return queue_.empty();
}

DecoderStats VideoDecoder::stats() const {
    DecoderStats s;
    {
        std::lock_guard lock(mutex_);
        double sum = 0.0;
        for (int i = 0; i < decodeCount_; ++i) {
            sum += decodeMs_[i];
            s.decodeMsWorst = std::max(s.decodeMsWorst, static_cast<double>(decodeMs_[i]));
        }
        s.decodeMsAvg = decodeCount_ > 0 ? sum / decodeCount_ : 0.0;
        s.framesDecoded = framesDecoded_;
        s.samples = decodeCount_;
    }
    s.framesDropped = framesDropped_.load();
    s.framesLate = framesLate_.load();
    return s;
}

std::string VideoDecoder::pixelFormatName() const {
    std::lock_guard lock(mutex_);
    return pixelFormat_;
}

std::string VideoDecoder::error() const {
    std::lock_guard lock(mutex_);
    return error_;
}

void VideoDecoder::fail(const std::string& message) {
    {
        std::lock_guard lock(mutex_);
        error_ = message;
    }
    state_ = State::Error;
    log::error("decoder [" + path_ + "]: " + message);
}

std::shared_ptr<VideoFrame> VideoDecoder::takeFrameFor(double mediaTime) {
    std::shared_ptr<VideoFrame> chosen;
    {
        std::lock_guard lock(mutex_);
        while (!queue_.empty() && queue_.front()->time <= mediaTime) {
            if (chosen) {
                chosen->holder.reset(); // liberta já o AVFrame
                pool_.push_back(std::move(chosen));
                ++framesDropped_;
            }
            chosen = std::move(queue_.front());
            queue_.pop_front();
        }
    }
    if (chosen && mediaTime - chosen->time > 2.0 * frameDur_.load()) ++framesLate_;
    if (chosen) cv_.notify_all(); // há espaço na fila
    return chosen;
}

std::shared_ptr<VideoFrame> VideoDecoder::takeOldest() {
    std::shared_ptr<VideoFrame> f;
    {
        std::lock_guard lock(mutex_);
        if (queue_.empty()) return nullptr;
        f = std::move(queue_.front());
        queue_.pop_front();
    }
    cv_.notify_all();
    return f;
}

void VideoDecoder::retireAsync(std::unique_ptr<VideoDecoder> decoder) {
    if (!decoder) return;
    decoder->stop_ = true; // começa já a parar
    decoder->cv_.notify_all();
    retireLater(std::shared_ptr<VideoDecoder>(std::move(decoder)));
}

void VideoDecoder::recycle(std::shared_ptr<VideoFrame> frame) {
    if (!frame) return;
    frame->holder.reset(); // o descodificador reutiliza os buffers do AVFrame logo que são largados
    frame->d3dTexture = nullptr;
    std::lock_guard lock(mutex_);
    if (pool_.size() < kMaxQueuedFrames + 1) pool_.push_back(std::move(frame));
}

std::shared_ptr<VideoFrame> VideoDecoder::allocFrame() {
    std::lock_guard lock(mutex_);
    if (!pool_.empty()) {
        auto f = std::move(pool_.back());
        pool_.pop_back();
        return f;
    }
    return std::make_shared<VideoFrame>();
}

void VideoDecoder::run() {
    try {
        FormatCtx fmt;
        fmt.p = avformat_alloc_context();
        if (!fmt.p) return fail("sem memória");
        fmt.p->interrupt_callback.callback = interruptCallback;
        fmt.p->interrupt_callback.opaque = &stop_;

        int rc = avformat_open_input(&fmt.p, path_.c_str(), nullptr, nullptr);
        if (rc < 0) {
            opened_ = true;
            return fail("não foi possível abrir: " + avErr(rc));
        }
        rc = avformat_find_stream_info(fmt.p, nullptr);
        if (rc < 0) {
            opened_ = true;
            return fail("ficheiro ilegível: " + avErr(rc));
        }
        if (fmt.p->duration != AV_NOPTS_VALUE && fmt.p->duration > 0)
            duration_ = static_cast<double>(fmt.p->duration) / AV_TIME_BASE;

        const AVCodec* codec = nullptr;
        const int streamIndex = av_find_best_stream(fmt.p, AVMEDIA_TYPE_VIDEO, -1, -1, &codec, 0);
        // Capas de álbum (mp3 com imagem) contam como "sem vídeo".
        if (streamIndex < 0 || !codec || (fmt.p->streams[streamIndex]->disposition & AV_DISPOSITION_ATTACHED_PIC)) {
            opened_ = true;
            if (av_find_best_stream(fmt.p, AVMEDIA_TYPE_AUDIO, -1, -1, nullptr, 0) >= 0) {
                state_ = State::NoVideo;
                return;
            }
            return fail("sem stream de vídeo nem de áudio suportada");
        }
        AVStream* stream = fmt.p->streams[streamIndex];

        // Hardware (D3D11VA) quando há dispositivo e o codec tem esse caminho; qualquer falha passa a software.
        HwDevice hwdev;
        HwOpenState hwState;
        bool hwConfigured = false;
        CodecCtx cc;
        auto noteHwFallback = [&](const std::string& why) {
            if (!fellBack_.exchange(true))
                log::warn("hardware decode failed: " + why + ", a usar software [" + path_ + "]");
        };
        auto openCodec = [&](bool tryHardware) -> int {
            if (cc.p) avcodec_free_context(&cc.p);
            cc.p = avcodec_alloc_context3(codec);
            if (!cc.p) return AVERROR(ENOMEM);
            const int r = avcodec_parameters_to_context(cc.p, stream->codecpar);
            if (r < 0) return r;
            cc.p->thread_count = 0; // automático
            hwState = HwOpenState{};
            hwConfigured = tryHardware;
            if (tryHardware) configureHardware(cc.p, hwdev, &hwState, static_cast<int>(kMaxQueuedFrames) + 4);
            return avcodec_open2(cc.p, codec, nullptr);
        };
        bool wantHw = mode_ == DecodeMode::Auto && device_ && codecSupportsD3d11(codec);
        if (wantHw) {
            std::string why;
            if (!hwdev.create(device_.Get(), &why)) {
                noteHwFallback(why);
                wantHw = false;
            }
        }
        rc = openCodec(wantHw);
        if (rc < 0 && wantHw) {
            noteHwFallback("avcodec_open2: " + avErr(rc));
            hwdev.reset();
            rc = openCodec(false);
        }
        if (rc < 0) return fail("codec não suportado: " + avErr(rc));
        hwSession_ = hwConfigured;

        // HAP direto: o contexto do FFmpeg (aberto acima) fica para o plano B, pacote a pacote.
        const bool hapEligible = gpuDirect_ && mode_ == DecodeMode::Auto && codec->id == AV_CODEC_ID_HAP &&
                                 isDirectHapTag(stream->codecpar->codec_tag) && stream->codecpar->width > 0 &&
                                 stream->codecpar->height > 0;
        std::unique_ptr<HapDecoder> hapDec;
        if (hapEligible) {
            const int cores = static_cast<int>(std::thread::hardware_concurrency());
            hapDec = std::make_unique<HapDecoder>(std::clamp(cores / 2, 1, kHapMaxWorkers));
        }
        const bool forceHapFail = hapEligible && forceHapFailure();
        int hapErrors = 0;

        const double tb = av_q2d(stream->time_base);
        opened_ = true;
        const AVRational fr = av_guess_frame_rate(fmt.p, stream, nullptr);
        const double frameDur = (fr.num > 0 && fr.den > 0) ? av_q2d(av_inv_q(fr)) : 1.0 / 30.0;
        frameDur_ = frameDur;

        // Zona In..Out e passagem inicial (recuperação / saltos a meio).
        const double fileDur = duration_.load();
        const double effOut = range_.effectiveOut(fileDur); // 0 = desconhecido (até ao EOF)
        const double passLen = range_.passLength(fileDur);
        int passIndex = 0;
        double seekTarget = range_.in;
        range_.split(startTime_, fileDur, passIndex, seekTarget);
        double passOffset = passLen > 0.0 ? passIndex * passLen : 0.0;
        const int64_t startPtsStream = stream->start_time != AV_NOPTS_VALUE ? stream->start_time : 0;
        auto seekTo = [&](double target) -> bool {
            if (target <= 0.0) {
                if (av_seek_frame(fmt.p, streamIndex, startPtsStream, AVSEEK_FLAG_BACKWARD) < 0 &&
                    avformat_seek_file(fmt.p, -1, INT64_MIN, 0, INT64_MAX, 0) < 0)
                    return false;
            } else if (av_seek_frame(fmt.p, streamIndex, startPtsStream + static_cast<int64_t>(target / tb),
                                     AVSEEK_FLAG_BACKWARD) < 0) {
                return false;
            }
            avcodec_flush_buffers(cc.p);
            return true;
        };
        if (seekTarget > 0.0 && !seekTo(seekTarget)) seekTarget = 0.0;

        Packet pkt;
        Frame frame;
        Sws sws;
        if (!pkt.p || !frame.p) return fail("sem memória");

        double lastTime = -1.0;
        double lastLocal = 0.0;
        int64_t framesThisPass = 0;
        int64_t framesTotal = 0;
        int consecutiveErrors = 0;
        bool draining = false;
        bool skipUntilTarget = seekTarget > 0.0;
        bool passDone = false; // chegou ao ponto Out
        bool hwBroken = false; // o último frame de hardware não se converte: plano B
        using SteadyClock = std::chrono::steady_clock;
        // Tempo de trabalho por frame: do frame anterior ao seguinte (ler do disco, descodificar, copiar/converter),
        // menos o tempo parado à espera de lugar na fila. O FFmpeg descodifica em várias threads, por isso cronometrar só
        // send/receive não mede nada (as chamadas quase não bloqueiam); o tempo entre frames é o que importa.
        SteadyClock::time_point workMark = SteadyClock::now();
        double waitedMs = 0.0;
        double decodeAccumMs = 0.0;
        auto timedMs = [](SteadyClock::time_point a) {
            return std::chrono::duration<double, std::milli>(SteadyClock::now() - a).count();
        };

        state_ = State::Playing;

        // Quem conhece a origem da imagem (FFmpeg ou HAP direto) preenche o frame de saída e diz como correu.
        enum class Fill { Ok, SkipError, HwBroken, HapFailed };
        struct FillInfo {
            std::string formatName;
            DecodePath path = DecodePath::Software;
        };
        bool hapFailed = false;

        // Tempo, zona In..Out, fila limitada e medições são comuns; `fill` põe a imagem no frame.
        auto emitCommon = [&](int w, int h, int64_t pts, auto&& fill) -> bool {
            if (w <= 0 || h <= 0 || w > kMaxDimension || h > kMaxDimension) {
                ++consecutiveErrors;
                return true; // salta frame estranho
            }
            const double prevLocal = lastLocal;
            double local = (pts != AV_NOPTS_VALUE) ? (pts - startPtsStream) * tb : lastLocal + frameDur;
            if (!std::isfinite(local) || local < 0.0) local = framesThisPass * frameDur;
            lastLocal = local;
            ++framesThisPass;
            ++framesTotal;

            if (skipUntilTarget) {
                if (local + frameDur * 0.5 < seekTarget) {
                    workMark = SteadyClock::now(); // frames saltados depois de um seek não contam
                    waitedMs = 0.0;
                    return true;
                }
                skipUntilTarget = false;
            }
            if (effOut > 0.0 && local >= effOut - frameDur * 0.25) {
                passDone = true; // depois do ponto Out: esta passagem acabou
                return true;
            }

            double t = local + passOffset;
            if (t <= lastTime) t = lastTime + frameDur * 0.5; // tempos sempre crescentes
            const double prevLastTime = lastTime;
            lastTime = t;

            // Espera por espaço na fila (memória limitada).
            {
                std::unique_lock lock(mutex_);
                const auto waitStart = SteadyClock::now();
                cv_.wait(lock, [&] { return stop_.load() || queue_.size() < kMaxQueuedFrames; });
                waitedMs += timedMs(waitStart);
                if (stop_) return false;
            }

            auto out = allocFrame();
            out->width = w;
            out->height = h;
            out->time = t;
            FillInfo info;
            switch (fill(*out, info)) {
            case Fill::Ok:
                break;
            case Fill::SkipError:
                ++consecutiveErrors;
                return true;
            case Fill::HwBroken:
                hwBroken = true; // o renderer não converte este frame: o hardware passa a software
                lastTime = prevLastTime;
                return true;
            case Fill::HapFailed: // o pacote vai a seguir pelo FFmpeg: este frame não conta
                hapFailed = true;
                lastTime = prevLastTime;
                lastLocal = prevLocal;
                --framesThisPass;
                --framesTotal;
                recycle(std::move(out));
                return true;
            }

            if (decodePath_.exchange(info.path) != info.path) {
                if (info.path == DecodePath::Hardware)
                    log::info("decoder [" + path_ + "]: hardware (D3D11VA, " + info.formatName + ")");
                else if (info.path == DecodePath::Gpu)
                    log::info("decoder [" + path_ + "]: GPU direto (" + info.formatName + ")");
            }
            decodeAccumMs = std::max(0.0, timedMs(workMark) - waitedMs);
            {
                std::lock_guard lock(mutex_);
                pixelFormat_ = info.formatName;
                if (framesDecoded_ > 0) { // o 1.º frame paga a abertura do contexto (no hardware, >100 ms)
                    decodeMs_[decodeNext_] = static_cast<float>(decodeAccumMs);
                    decodeNext_ = (decodeNext_ + 1) % kStatSamples;
                    decodeCount_ = std::min(decodeCount_ + 1, kStatSamples);
                }
                ++framesDecoded_;
                queue_.push_back(std::move(out));
            }
            workMark = SteadyClock::now();
            waitedMs = 0.0;
            consecutiveErrors = 0;
            return true;
        };

        auto emitFrame = [&](AVFrame* f) -> bool {
            return emitCommon(f->width, f->height, f->best_effort_timestamp, [&](VideoFrame& out, FillInfo& info) -> Fill {
                const bool hwFrame = f->format == AV_PIX_FMT_D3D11;
                const char* pixName = hwFrame ? nullptr : av_get_pix_fmt_name(static_cast<AVPixelFormat>(f->format));
                const PixelFormatInfo pixInfo = pixName ? classifyPixelFormat(pixName) : PixelFormatInfo{};
                info.formatName = pixName ? pixName : "";
                if (!hwFrame && hwConfigured && hwState.decided && !hwState.gotHardware) {
                    noteHwFallback(hwState.reason);
                    hwSession_ = false; // o hardware foi recusado: já não é uma sessão de hardware
                }
                if (hwFrame) {
                    if (!fillHardware(f, out, info.formatName)) return Fill::HwBroken;
                } else if (!fillPlanar(f, pixInfo, out)) {
                    // Formato sem caminho planar (RGB, paleta, big-endian...): sws_scale para BGRA.
                    sws.p = sws_getCachedContext(sws.p, f->width, f->height, static_cast<AVPixelFormat>(f->format),
                                                 f->width, f->height, AV_PIX_FMT_BGRA, SWS_BILINEAR, nullptr, nullptr,
                                                 nullptr);
                    if (!sws.p) return Fill::SkipError;
                    applySwsColor(sws.p, f);
                    out.kind = VideoFrame::Kind::Bgra;
                    out.holder.reset();
                    for (int i = 0; i < 4; ++i) {
                        out.plane[i] = nullptr;
                        out.stride[i] = 0;
                    }
                    out.format = PixelFormatInfo{};
                    out.bgra.resize(static_cast<std::size_t>(f->width) * f->height * 4);
                    uint8_t* dst[4] = {out.bgra.data(), nullptr, nullptr, nullptr};
                    int dstStride[4] = {f->width * 4, 0, 0, 0};
                    sws_scale(sws.p, f->data, f->linesize, 0, f->height, dst, dstStride);
                }
                info.path = hwFrame ? DecodePath::Hardware : DecodePath::Software;
                return Fill::Ok;
            });
        };

        // HAP direto: o pacote é descomprimido (Snappy) em blocos BC e a placa faz o resto. true = o pacote ficou
        // tratado; false = falhou e quem chama entrega-o ao FFmpeg (e, com falhas seguidas, desiste do caminho direto).
        bool hapWarned = false;
        auto emitHapPacket = [&](const AVPacket* p) -> bool {
            const int w = stream->codecpar->width, h = stream->codecpar->height;
            const int64_t pts = p->pts != AV_NOPTS_VALUE ? p->pts : p->dts;
            hapFailed = false;
            emitCommon(w, h, pts, [&](VideoFrame& out, FillInfo& info) -> Fill {
                std::string err = "forced failure (test)";
                if (!forceHapFail && p->data && p->size > 0 &&
                    hapDec->decode(p->data, static_cast<std::size_t>(p->size), w, h, out, &err)) {
                    out.holder.reset();
                    out.d3dTexture = nullptr;
                    info.formatName = hapFormatName(out.hapFormat);
                    info.path = DecodePath::Gpu;
                    return Fill::Ok;
                }
                if (!hapWarned) {
                    hapWarned = true;
                    log::warn("decoder [" + path_ + "]: HAP direto falhou (" + err + "), pacote pelo FFmpeg");
                }
                return Fill::HapFailed;
            });
            if (!hapFailed) {
                hapErrors = 0;
                return true;
            }
            if (++hapErrors >= kHapDirectMaxErrors) {
                hapDec.reset(); // o resto do ficheiro vai pelo FFmpeg
                fellBack_ = true;
                log::warn("decoder [" + path_ + "]: HAP direto desligado depois de falhas seguidas, a usar FFmpeg");
            }
            return false;
        };

        // Hardware ainda em uso (ou ainda por decidir): um erro dele passa a software, não conta como ficheiro mau.
        auto hwActive = [&] { return hwConfigured && !(hwState.decided && !hwState.gotHardware); };
        // Plano B a meio: fecha o hardware, reabre em software e volta ao último frame emitido (o hardware
        // consome pacotes, por isso é preciso reposicionar). false = não foi possível (já está em Error).
        auto fallbackToSoftware = [&](const std::string& why) -> bool {
            noteHwFallback(why);
            hwSession_ = false;
            hwdev.reset();
            const int r = openCodec(false);
            if (r < 0) {
                fail("codec não suportado: " + avErr(r));
                return false;
            }
            if (lastTime >= 0.0 && lastTime >= passOffset) seekTarget = lastTime - passOffset + frameDur * 0.75;
            skipUntilTarget = seekTarget > 0.0;
            if (!seekTo(seekTarget)) {
                fail("não foi possível repor a posição depois da falha do hardware");
                return false;
            }
            draining = false;
            consecutiveErrors = 0;
            return true;
        };

        while (!stop_) {
            if (!draining) {
                rc = av_read_frame(fmt.p, pkt.p);
                if (rc == AVERROR_EOF) {
                    draining = true;
                    avcodec_send_packet(cc.p, nullptr); // flush
                } else if (rc < 0) {
                    if (stop_) break;
                    if (++consecutiveErrors > kMaxConsecutiveErrors)
                        return fail("erros de leitura repetidos: " + avErr(rc));
                    std::this_thread::sleep_for(std::chrono::milliseconds(5));
                    continue;
                } else {
                    if (pkt.p->stream_index == streamIndex && hapDec && emitHapPacket(pkt.p)) {
                        // tratado pelo caminho direto: nada para o FFmpeg
                    } else if (pkt.p->stream_index == streamIndex) {
                        rc = avcodec_send_packet(cc.p, pkt.p);
                        if (rc < 0 && rc != AVERROR(EAGAIN)) {
                            if (hwActive()) {
                                av_packet_unref(pkt.p);
                                if (!fallbackToSoftware("send_packet: " + avErr(rc))) return;
                                continue;
                            }
                            ++consecutiveErrors; // pacote corrompido: salta
                        }
                    }
                    av_packet_unref(pkt.p);
                }
            }

            // Recebe todos os frames disponíveis.
            bool reopened = false;
            while (!stop_) {
                rc = avcodec_receive_frame(cc.p, frame.p);
                if (rc == AVERROR(EAGAIN)) break;
                if (rc == AVERROR_EOF) break;
                if (rc < 0) {
                    if (hwActive()) {
                        if (!fallbackToSoftware("receive_frame: " + avErr(rc))) return;
                        reopened = true;
                    } else {
                        ++consecutiveErrors;
                    }
                    break;
                }
                const bool keepGoing = emitFrame(frame.p);
                av_frame_unref(frame.p);
                if (hwBroken) {
                    hwBroken = false;
                    if (!fallbackToSoftware("frame de hardware inválido")) return;
                    reopened = true;
                    break;
                }
                if (!keepGoing) break;
            }
            if (reopened) continue;
            if (consecutiveErrors > kMaxConsecutiveErrors) return fail("demasiados erros de descodificação");

            if (passDone || (draining && rc == AVERROR_EOF)) {
                // Fim de uma passagem (ponto Out ou fim do ficheiro).
                if (framesTotal <= 1 && !passDone) {
                    still_ = true; // imagem fixa: o frame único fica no ecrã
                    state_ = State::Ended;
                    break;
                }
                ++passIndex;
                if (range_.passes > 0 && passIndex >= range_.passes) {
                    state_ = State::Ended;
                    break;
                }
                // Próxima passagem: volta ao ponto In.
                passOffset = passLen > 0.0 ? passIndex * passLen : lastTime + frameDur - range_.in;
                framesThisPass = 0;
                lastLocal = range_.in;
                passDone = false;
                seekTarget = range_.in;
                skipUntilTarget = seekTarget > 0.0;
                if (!seekTo(seekTarget)) return fail("não foi possível voltar ao ponto In para repetir");
                draining = false;
            }
        }
    } catch (const std::bad_alloc&) {
        fail("sem memória");
    } catch (const std::exception& e) {
        fail(std::string("excepção: ") + e.what());
    } catch (...) {
        fail("excepção desconhecida");
    }
}

} // namespace smartplayer
