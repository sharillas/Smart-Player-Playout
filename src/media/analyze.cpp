#include "smartplayer/media/analyze.h"

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/avutil.h>
#include <libavutil/display.h>
#include <libavutil/pixdesc.h>
}

#include <algorithm>
#include <chrono>
#include <cmath>
#include <memory>
#include <vector>

namespace smartplayer {
namespace {
constexpr double kDeadlineSeconds = 10.0;
constexpr int kMaxSamplePackets = 4000;

struct Deadline {
    std::chrono::steady_clock::time_point end;
};

int interruptCb(void* opaque) {
    return std::chrono::steady_clock::now() > static_cast<const Deadline*>(opaque)->end ? 1 : 0;
}

struct FmtCloser {
    void operator()(AVFormatContext* f) const { avformat_close_input(&f); }
};
struct PktFreer {
    void operator()(AVPacket* p) const { av_packet_free(&p); }
};

std::string errText(int rc) {
    char buf[AV_ERROR_MAX_STRING_SIZE] = {};
    av_strerror(rc, buf, sizeof(buf));
    return buf;
}

std::string fourccOf(unsigned int tag) {
    if (tag == 0) return {};
    std::string s;
    for (int i = 0; i < 4; ++i) {
        const unsigned char c = static_cast<unsigned char>((tag >> (8 * i)) & 0xFF);
        if (c < 0x20 || c > 0x7E) return {};
        s.push_back(static_cast<char>(c));
    }
    return s;
}

std::string hapVariantOf(const std::string& fourcc) {
    if (fourcc == "Hap1") return "hap";
    if (fourcc == "Hap5") return "hap_alpha";
    if (fourcc == "HapY") return "hap_q";
    if (fourcc == "HapM") return "hap_q_alpha";
    if (fourcc == "HapA") return "hap_alpha_only";
    if (fourcc == "Hap7") return "hap_r";
    if (fourcc == "HapH") return "hap_hdr";
    return "hap"; // etiqueta desconhecida (ex. AVI): assume o HAP simples
}

bool isImageFormat(const char* name) {
    if (!name) return false;
    const std::string n = name;
    if (n.rfind("image2", 0) == 0) return true;
    return n.size() > 5 && n.compare(n.size() - 5, 5, "_pipe") == 0;
}

double rateOf(const AVRational& r) { return (r.num > 0 && r.den > 0) ? av_q2d(r) : 0.0; }

const char* chromaOf(const AVPixFmtDescriptor* d) {
    if (!d || d->nb_components < 3) return "";
    if (d->log2_chroma_w == 0 && d->log2_chroma_h == 0) return "444";
    if (d->log2_chroma_w == 1 && d->log2_chroma_h == 0) return "422";
    if (d->log2_chroma_w == 1 && d->log2_chroma_h == 1) return "420";
    if (d->log2_chroma_w == 2 && d->log2_chroma_h == 0) return "411";
    if (d->log2_chroma_w == 2 && d->log2_chroma_h == 2) return "410";
    return "";
}

struct PacketSample {
    double t = 0;       // segundos (dts, ou pts se nao houver dts)
    int size = 0;
    bool key = false;
};

void fillVideo(const AVStream* st, const AVFormatContext* fmt, MediaFileInfo& info) {
    const AVCodecParameters* par = st->codecpar;
    info.hasVideo = true;
    info.codec = avcodec_get_name(par->codec_id);
    if (const char* p = avcodec_profile_name(par->codec_id, par->profile)) info.profile = p;
    info.fourcc = fourccOf(par->codec_tag);
    if (par->codec_id == AV_CODEC_ID_HAP) info.hapVariant = hapVariantOf(info.fourcc);
    info.width = par->width;
    info.height = par->height;

    const AVPixFmtDescriptor* d = par->format >= 0 ? av_pix_fmt_desc_get(static_cast<AVPixelFormat>(par->format)) : nullptr;
    if (d) {
        info.bitDepth = d->comp[0].depth;
        info.chroma = chromaOf(d);
        info.hasAlpha = (d->flags & AV_PIX_FMT_FLAG_ALPHA) != 0;
    }
    if (!info.hapVariant.empty()) // o HAP descodifica sempre para RGBA: o alpha vem da variante
        info.hasAlpha = info.hapVariant == "hap_alpha" || info.hapVariant == "hap_q_alpha" ||
                        info.hapVariant == "hap_alpha_only";

    info.fpsNominal = rateOf(st->r_frame_rate);
    info.fpsAverage = rateOf(st->avg_frame_rate);
    if (info.fpsAverage <= 0) info.fpsAverage = info.fpsNominal;
    if (info.fpsNominal <= 0) info.fpsNominal = info.fpsAverage;
    if (info.fpsNominal > 0 && info.fpsAverage > 0 &&
        std::fabs(info.fpsNominal - info.fpsAverage) / info.fpsAverage > 0.01)
        info.variableFps = true;

    switch (par->field_order) {
    case AV_FIELD_PROGRESSIVE: info.fieldOrder = FieldOrder::Progressive; break;
    case AV_FIELD_TT:
    case AV_FIELD_BB:
    case AV_FIELD_TB:
    case AV_FIELD_BT: info.fieldOrder = FieldOrder::Interlaced; break;
    default: info.fieldOrder = FieldOrder::Unknown; break;
    }

    if (par->color_space != AVCOL_SPC_UNSPECIFIED)
        if (const char* n = av_color_space_name(par->color_space)) info.colorSpace = n;
    if (par->color_trc != AVCOL_TRC_UNSPECIFIED)
        if (const char* n = av_color_transfer_name(par->color_trc)) info.colorTransfer = n;
    if (par->color_range != AVCOL_RANGE_UNSPECIFIED)
        if (const char* n = av_color_range_name(par->color_range)) info.colorRange = n;
    info.hdr = par->color_trc == AVCOL_TRC_SMPTE2084 || par->color_trc == AVCOL_TRC_ARIB_STD_B67;

    if (const AVPacketSideData* sd =
            av_packet_side_data_get(par->coded_side_data, par->nb_coded_side_data, AV_PKT_DATA_DISPLAYMATRIX)) {
        if (sd->size >= 9 * sizeof(int32_t)) {
            const double th = av_display_rotation_get(reinterpret_cast<const int32_t*>(sd->data));
            if (std::isfinite(th)) {
                int r = static_cast<int>(std::lround(-th)) % 360;
                if (r < 0) r += 360;
                info.rotation = r;
            }
        }
    }

    info.isStill = isImageFormat(fmt->iformat ? fmt->iformat->name : nullptr) || st->nb_frames == 1;
}

// Amostra curta de pacotes de video: chaves (intra), regularidade dos tempos e debito de pico.
void sampleVideo(AVFormatContext* fmt, int streamIndex, double sampleSeconds, MediaFileInfo& info) {
    std::unique_ptr<AVPacket, PktFreer> pkt(av_packet_alloc());
    if (!pkt) return;
    const AVStream* st = fmt->streams[streamIndex];
    const double tb = av_q2d(st->time_base);
    std::vector<PacketSample> samples;
    double first = 0;
    for (int n = 0; n < kMaxSamplePackets; ++n) {
        if (av_read_frame(fmt, pkt.get()) < 0) break;
        if (pkt->stream_index == streamIndex) {
            const int64_t ts = pkt->dts != AV_NOPTS_VALUE ? pkt->dts : pkt->pts;
            if (ts != AV_NOPTS_VALUE) {
                PacketSample s;
                s.t = static_cast<double>(ts) * tb;
                s.size = pkt->size;
                s.key = (pkt->flags & AV_PKT_FLAG_KEY) != 0;
                if (samples.empty()) first = s.t;
                samples.push_back(s);
                if (s.t - first >= sampleSeconds) {
                    av_packet_unref(pkt.get());
                    break;
                }
            }
        }
        av_packet_unref(pkt.get());
    }
    if (samples.empty()) return;

    info.intraOnly = std::all_of(samples.begin(), samples.end(), [](const PacketSample& s) { return s.key; });

    // Tempos irregulares: muitos intervalos longe da mediana (tolerando o arredondamento do relogio).
    std::vector<double> deltas;
    for (std::size_t i = 1; i < samples.size(); ++i) {
        const double dt = samples[i].t - samples[i - 1].t;
        if (dt > 0) deltas.push_back(dt);
    }
    if (deltas.size() >= 8) {
        std::vector<double> sorted = deltas;
        std::nth_element(sorted.begin(), sorted.begin() + static_cast<std::ptrdiff_t>(sorted.size() / 2), sorted.end());
        const double median = sorted[sorted.size() / 2];
        std::size_t outliers = 0;
        for (const double dt : deltas)
            if (std::fabs(dt - median) > 0.35 * median + 2.0 * tb) ++outliers;
        if (outliers * 10 > deltas.size()) info.variableFps = true;
    }

    // Pico: o maior total de bytes por segundo inteiro da amostra.
    const double span = samples.back().t - first;
    if (span >= 1.0) {
        std::vector<double> bucket(static_cast<std::size_t>(span), 0.0);
        for (const auto& s : samples) {
            const std::size_t b = static_cast<std::size_t>(s.t - first);
            if (b < bucket.size()) bucket[b] += s.size * 8.0 / 1.0e6;
        }
        for (const double mbps : bucket) info.bitratePeakMbps = std::max(info.bitratePeakMbps, mbps);
    }
}

void analyzeImpl(const std::string& path, double sampleSeconds, MediaFileInfo& info) {
    if (path.empty()) {
        info.error = "Caminho vazio";
        return;
    }
    Deadline deadline;
    deadline.end = std::chrono::steady_clock::now() + std::chrono::duration_cast<std::chrono::steady_clock::duration>(
                                                          std::chrono::duration<double>(kDeadlineSeconds));
    AVFormatContext* raw = avformat_alloc_context();
    if (!raw) {
        info.error = "Sem memoria";
        return;
    }
    raw->interrupt_callback.callback = interruptCb;
    raw->interrupt_callback.opaque = &deadline;
    int rc = avformat_open_input(&raw, path.c_str(), nullptr, nullptr); // liberta raw se falhar
    if (rc < 0) {
        info.error = "Nao foi possivel abrir o ficheiro: " + errText(rc);
        return;
    }
    std::unique_ptr<AVFormatContext, FmtCloser> fmt(raw);
    rc = avformat_find_stream_info(fmt.get(), nullptr);
    if (rc < 0) {
        info.error = "Nao foi possivel ler o ficheiro: " + errText(rc);
        return;
    }

    info.container = fmt->iformat && fmt->iformat->name ? fmt->iformat->name : "";
    if (fmt->duration != AV_NOPTS_VALUE && fmt->duration > 0)
        info.durationSec = static_cast<double>(fmt->duration) / AV_TIME_BASE;
    double bps = static_cast<double>(fmt->bit_rate);
    if (bps <= 0 && info.durationSec > 0 && fmt->pb) {
        const int64_t size = avio_size(fmt->pb);
        if (size > 0) bps = static_cast<double>(size) * 8.0 / info.durationSec;
    }
    if (bps > 0) info.bitrateAvgMbps = bps / 1.0e6;

    int videoIndex = -1;
    for (unsigned i = 0; i < fmt->nb_streams; ++i) {
        const AVStream* st = fmt->streams[i];
        if (st->codecpar->codec_type == AVMEDIA_TYPE_AUDIO) {
            if (info.audioStreams == 0) info.audioCodec = avcodec_get_name(st->codecpar->codec_id);
            ++info.audioStreams;
        } else if (st->codecpar->codec_type == AVMEDIA_TYPE_VIDEO && videoIndex < 0 &&
                   !(st->disposition & AV_DISPOSITION_ATTACHED_PIC)) {
            videoIndex = static_cast<int>(i); // capas de MP3 (imagem anexada) nao contam como video
        }
    }
    if (videoIndex < 0 && info.audioStreams == 0) {
        info.error = "O ficheiro nao tem video nem audio";
        return;
    }
    if (videoIndex >= 0) {
        fillVideo(fmt->streams[videoIndex], fmt.get(), info);
        if (!info.isStill && sampleSeconds > 0) sampleVideo(fmt.get(), videoIndex, sampleSeconds, info);
        info.bitratePeakMbps = std::max(info.bitratePeakMbps, info.bitrateAvgMbps);
    }
    info.ok = true;
}
} // namespace

MediaFileInfo analyzeFile(const std::string& utf8Path, double sampleSeconds) {
    MediaFileInfo info;
    try {
        analyzeImpl(utf8Path, sampleSeconds, info);
    } catch (...) {
        info = MediaFileInfo{};
        info.error = "Erro inesperado ao analisar o ficheiro";
    }
    if (!info.ok && info.error.empty()) info.error = "Ficheiro nao reconhecido";
    return info;
}

std::string ffmpegVersionString() {
    const char* v = av_version_info();
    return v ? v : "";
}

} // namespace smartplayer
