// Testes dos caminhos de reprodução do motor (renderer + descodificador). Só Windows: precisam de
// Direct3D 11. Usam clips minúsculos de tests/fixtures e um canvas pequeno; sem dispositivo D3D11
// imprimem "sem GPU" e saem com 0. Nada aqui descodifica vídeo grande.

#include "hap_decoder.h"
#include "renderer.h"
#include "video_decoder.h"

#include "smartplayer/core/log.h"
#include "smartplayer/core/pixel_format.h"

extern "C" {
#include <libavcodec/packet.h>
#include <libavformat/avformat.h>
#include <libavutil/frame.h>
#include <libavutil/opt.h>
#include <libavutil/pixdesc.h>
#include <libswscale/swscale.h>
}

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <thread>
#include <vector>

namespace {
int g_failures = 0;
int g_checks = 0;
} // namespace

#define CHECK(cond)                                                                 \
    do {                                                                            \
        ++g_checks;                                                                 \
        if (!(cond)) {                                                              \
            ++g_failures;                                                           \
            std::fprintf(stderr, "FALHOU %s:%d: %s\n", __FILE__, __LINE__, #cond); \
        }                                                                           \
    } while (0)

using namespace smartplayer;
namespace fs = std::filesystem;

namespace {

std::string fx(const char* name) {
    const auto u = (fs::path(SMARTPLAYER_FIXTURES_DIR) / name).u8string();
    return std::string(reinterpret_cast<const char*>(u.data()), u.size());
}

// Renderer + um canvas pequeno. `ok()==false` quando não há dispositivo D3D11.
struct GpuHarness {
    Renderer renderer;
    bool initialised = false;
    std::string canvasId;
    int counter = 0;
    explicit GpuHarness(int w, int h) {
        std::string err;
        if (!renderer.init(&err)) {
            std::printf("sem GPU: %s\n", err.c_str());
            return;
        }
        initialised = setSize(w, h);
    }
    bool ok() const { return initialised; }

    // Cada tamanho (e cada chamada) usa um canvas novo: o anel de leitura assíncrona começa vazio e
    // nunca devolve uma imagem do teste anterior.
    bool setSize(int w, int h) {
        const std::string id = "t" + std::to_string(++counter);
        if (!renderer.ensureCanvas(id, w, h)) return false;
        renderer.keepOnlyCanvases({id});
        canvasId = id;
        return true;
    }

    // Desenha a textura a cobrir o canvas e lê-o. A cópia é assíncrona: repete até o `sink` ser chamado.
    bool drawAndRead(const GpuTexture& tex, std::vector<std::uint8_t>& out, int& w, int& h) {
        bool got = false;
        for (int i = 0; i < 12 && !got; ++i) {
            renderer.beginCanvas(canvasId);
            renderer.drawLayer(tex, LayerProps{}, 1.0f);
            renderer.captureCanvas(canvasId, [&](const std::uint8_t* data, int pitch, int cw, int ch) {
                w = cw;
                h = ch;
                out.resize(static_cast<std::size_t>(cw) * ch * 4);
                for (int y = 0; y < ch; ++y)
                    std::memcpy(out.data() + static_cast<std::size_t>(y) * cw * 4, data + static_cast<std::size_t>(y) * pitch,
                                static_cast<std::size_t>(cw) * 4);
                got = true;
            });
            if (!got) std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        return got;
    }
};

// Primeiro frame de um ficheiro (espera até 10 s), com o descodificador que o produziu para se poder
// ver o caminho que usou. `frame` fica nullptr se não houver descodificador ou der erro.
struct Decoded {
    std::unique_ptr<VideoDecoder> dec;
    std::shared_ptr<VideoFrame> frame;
};
Decoded firstFrameWith(const std::string& path, DecodeMode mode, ID3D11Device* device, bool gpuDirect = false) {
    Decoded d;
    d.dec = std::make_unique<VideoDecoder>(path, DecodeRange{}, 0.0, mode, device, gpuDirect);
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (std::chrono::steady_clock::now() < deadline) {
        if (auto f = d.dec->takeOldest()) {
            d.frame = std::move(f);
            return d;
        }
        if (d.dec->state() == VideoDecoder::State::Error || d.dec->state() == VideoDecoder::State::NoVideo) return d;
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    return d;
}

// Sempre em software: é a referência dos testes do caminho S.
std::shared_ptr<VideoFrame> firstFrame(const std::string& path) {
    return firstFrameWith(path, DecodeMode::SoftwareOnly, nullptr).frame;
}

// O frame passa pelo renderer (uploadFrame) e lê-se do canvas: é o que a saída vê.
bool renderFrame(GpuHarness& gpu, const VideoFrame& f, std::vector<std::uint8_t>& out) {
    if (!gpu.setSize(f.width, f.height)) return false;
    GpuTexture tex;
    if (!gpu.renderer.uploadFrame(tex, f)) return false;
    int w = 0, h = 0;
    return gpu.drawAndRead(tex, out, w, h) && w == f.width && h == f.height;
}

std::string pathUtf8(const fs::path& p) {
    const auto u = p.u8string();
    return std::string(reinterpret_cast<const char*>(u.data()), u.size());
}

// Referência: o MESMO AVFrame convertido pelo swscale com a mesma matriz, intervalo e posição do croma
// que o shader usa (nunca com o comportamento antigo do motor, que usava sempre BT.601).
bool referenceBgra(const VideoFrame& vf, std::vector<std::uint8_t>& out) {
    const AVFrame* f = static_cast<const AVFrame*>(vf.holder.get());
    if (!f) return false;
    SwsContext* sws = sws_alloc_context();
    if (!sws) return false;
    av_opt_set_int(sws, "srcw", f->width, 0);
    av_opt_set_int(sws, "srch", f->height, 0);
    av_opt_set_int(sws, "dstw", f->width, 0);
    av_opt_set_int(sws, "dsth", f->height, 0);
    av_opt_set_int(sws, "src_format", f->format, 0);
    av_opt_set_int(sws, "dst_format", AV_PIX_FMT_BGRA, 0);
    av_opt_set(sws, "sws_flags", "bilinear+accurate_rnd+full_chroma_int", 0);
    av_opt_set_int(sws, "src_h_chr_pos", (vf.format.chromaShiftX == 0 || vf.chromaOffset[0] > 0.f) ? 0 : 128, 0);
    av_opt_set_int(sws, "src_v_chr_pos", (vf.format.chromaShiftY == 0 || vf.chromaOffset[1] > 0.f) ? 0 : 128, 0);
    if (sws_init_context(sws, nullptr, nullptr) < 0) {
        sws_freeContext(sws);
        return false;
    }
    int cs = SWS_CS_ITU709;
    if (vf.color.matrix == YuvMatrix::Bt601) cs = SWS_CS_ITU601;
    else if (vf.color.matrix == YuvMatrix::Bt2020) cs = SWS_CS_BT2020;
    sws_setColorspaceDetails(sws, sws_getCoefficients(cs), vf.color.fullRange ? 1 : 0,
                             sws_getCoefficients(SWS_CS_DEFAULT), 1, 0, 1 << 16, 1 << 16);
    out.assign(static_cast<std::size_t>(f->width) * f->height * 4, 0);
    uint8_t* dst[4] = {out.data(), nullptr, nullptr, nullptr};
    int dstStride[4] = {f->width * 4, 0, 0, 0};
    const int rc = sws_scale(sws, f->data, f->linesize, 0, f->height, dst, dstStride);
    sws_freeContext(sws);
    return rc == f->height;
}

struct DiffStats {
    double mean = 0.0;        // erro médio absoluto por canal (0..255)
    double fracOver8 = 0.0;   // fração de canais com erro > 8
    int worstAlpha = 0;
};

// `premultiplyRef`: o canvas guarda cor pré-multiplicada pelo alpha; a referência do swscale é direta.
DiffStats compareBgra(const std::vector<std::uint8_t>& got, const std::vector<std::uint8_t>& ref, bool premultiplyRef) {
    DiffStats s;
    const std::size_t pixels = got.size() / 4;
    double sum = 0.0;
    std::size_t over = 0, n = 0;
    for (std::size_t i = 0; i < pixels; ++i) {
        const int a = ref[i * 4 + 3];
        for (int c = 0; c < 3; ++c) {
            double r = ref[i * 4 + c];
            if (premultiplyRef) r = r * a / 255.0;
            const double d = std::fabs(static_cast<double>(got[i * 4 + c]) - r);
            sum += d;
            if (d > 8.0) ++over;
            ++n;
        }
        s.worstAlpha = std::max(s.worstAlpha, std::abs(static_cast<int>(got[i * 4 + 3]) - a));
    }
    s.mean = n ? sum / n : 0.0;
    s.fracOver8 = n ? static_cast<double>(over) / n : 0.0;
    return s;
}

void testRendererRoundTrip() {
    constexpr int W = 64, H = 64;
    GpuHarness gpu(W, H);
    if (!gpu.ok()) return;

    VideoFrame frame;
    frame.width = W;
    frame.height = H;
    frame.bgra.resize(static_cast<std::size_t>(W) * H * 4);
    for (int y = 0; y < H; ++y)
        for (int x = 0; x < W; ++x) {
            std::uint8_t* p = frame.bgra.data() + (static_cast<std::size_t>(y) * W + x) * 4;
            p[0] = static_cast<std::uint8_t>(x * 4);       // B
            p[1] = static_cast<std::uint8_t>(y * 4);       // G
            p[2] = static_cast<std::uint8_t>((x + y) * 2); // R
            p[3] = 255;
        }
    GpuTexture tex;
    CHECK(gpu.renderer.upload(tex, frame));
    CHECK(tex.valid());

    std::vector<std::uint8_t> read;
    int rw = 0, rh = 0;
    CHECK(gpu.drawAndRead(tex, read, rw, rh));
    CHECK(rw == W && rh == H);
    if (rw != W || rh != H) return;
    int worst = 0;
    for (std::size_t i = 0; i < read.size(); ++i)
        worst = std::max(worst, std::abs(static_cast<int>(read[i]) - static_cast<int>(frame.bgra[i])));
    if (worst > 1) std::fprintf(stderr, "ida e volta: pior diferença %d\n", worst);
    CHECK(worst <= 1);
}

// Cada clip suportado em software: o 1.º frame, convertido na GPU, tem de ser igual ao do swscale
// (mesma matriz, mesmo intervalo, mesma posição do croma).
void testPlanarMatchesReference() {
    GpuHarness gpu(64, 64);
    if (!gpu.ok()) return;
    const char* files[] = {"h264.mp4",  "hevc.mp4",           "prores422.mov", "prores4444_alpha.mov", "dnxhr.mov",
                           "mjpeg.mov", "vp9.webm",           "av1.mp4",       "h264_hd.mp4"};
    int tested = 0;
    for (const char* name : files) {
        std::error_code ec;
        if (!fs::exists(fx(name), ec)) {
            std::printf("sem amostra: %s\n", name);
            continue;
        }
        auto f = firstFrame(fx(name));
        if (!f) {
            std::printf("sem amostra (sem descodificador nesta build): %s\n", name);
            continue;
        }
        CHECK(f->kind == VideoFrame::Kind::Planar);
        if (f->kind != VideoFrame::Kind::Planar) continue;
        CHECK(gpu.setSize(f->width, f->height));
        GpuTexture tex;
        CHECK(gpu.renderer.uploadFrame(tex, *f));
        std::vector<std::uint8_t> got, ref;
        int w = 0, h = 0;
        CHECK(gpu.drawAndRead(tex, got, w, h));
        CHECK(w == f->width && h == f->height);
        CHECK(referenceBgra(*f, ref));
        if (w != f->width || h != f->height || got.size() != ref.size()) continue;
        const DiffStats d = compareBgra(got, ref, f->format.hasAlpha);
        std::printf("%-22s %dx%d mean=%.2f >8: %.4f alpha=%d\n", name, f->width, f->height, d.mean, d.fracOver8,
                    d.worstAlpha);
        CHECK(d.mean <= 2.0);
        CHECK(d.fracOver8 <= 0.001);
        CHECK(d.worstAlpha <= 2);
        ++tested;
    }
    CHECK(tested >= 6); // h264, hevc, prores422, prores4444, dnxhr, mjpeg, vp9 existem nesta build
}

// Frame planar montado à mão: larguras e alturas ímpares, stride maior que a largura (com lixo no
// padding), todos os tamanhos de croma e profundidades. Luma em gradiente, croma constante: o resultado
// esperado calcula-se em double, e qualquer erro de índice, de stride ou de borda aparece.
struct SyntheticPlanes {
    std::vector<std::uint8_t> p[3];
};
void runSynthetic(GpuHarness& gpu, const char* fmtName, int W, int H, bool full) {
    const PixelFormatInfo info = classifyPixelFormat(fmtName);
    CHECK(info.supported && info.planes == 3);
    if (!info.supported) return;
    const int bytes = info.bitDepth > 8 ? 2 : 1;
    const int cw = (W + (1 << info.chromaShiftX) - 1) >> info.chromaShiftX;
    const int ch = (H + (1 << info.chromaShiftY) - 1) >> info.chromaShiftY;
    const int yStride = (W + 13) * bytes, cStride = (cw + 7) * bytes; // com padding
    auto planes = std::make_shared<SyntheticPlanes>();
    planes->p[0].assign(static_cast<std::size_t>(yStride) * H, 0xFF);
    planes->p[1].assign(static_cast<std::size_t>(cStride) * ch, 0xFF);
    planes->p[2].assign(static_cast<std::size_t>(cStride) * ch, 0xFF);
    const int shift = info.bitDepth - 8;
    auto put = [&](std::vector<std::uint8_t>& plane, int stride, int x, int y, int v8) {
        std::uint8_t* d = plane.data() + static_cast<std::size_t>(y) * stride + static_cast<std::size_t>(x) * bytes;
        if (bytes == 1) d[0] = static_cast<std::uint8_t>(v8);
        else {
            const int code = v8 << shift;
            d[0] = static_cast<std::uint8_t>(code & 0xFF);
            d[1] = static_cast<std::uint8_t>(code >> 8);
        }
    };
    const int lo = full ? 10 : 20, span = full ? 230 : 200;
    auto lumaAt = [&](int x, int y) { return lo + (x * 7 + y * 3) % span; };
    for (int y = 0; y < H; ++y)
        for (int x = 0; x < W; ++x) put(planes->p[0], yStride, x, y, lumaAt(x, y));
    const int cbv = 90, crv = 170;
    for (int y = 0; y < ch; ++y)
        for (int x = 0; x < cw; ++x) {
            put(planes->p[1], cStride, x, y, cbv);
            put(planes->p[2], cStride, x, y, crv);
        }

    VideoFrame vf;
    vf.kind = VideoFrame::Kind::Planar;
    vf.width = W;
    vf.height = H;
    vf.holder = planes;
    vf.plane[0] = planes->p[0].data();
    vf.plane[1] = planes->p[1].data();
    vf.plane[2] = planes->p[2].data();
    vf.stride[0] = yStride;
    vf.stride[1] = vf.stride[2] = cStride;
    vf.format = info;
    vf.color = ColorParams{YuvMatrix::Bt709, full};

    CHECK(gpu.setSize(W, H));
    GpuTexture tex;
    CHECK(gpu.renderer.uploadFrame(tex, vf));
    std::vector<std::uint8_t> got;
    int rw = 0, rh = 0;
    CHECK(gpu.drawAndRead(tex, got, rw, rh));
    CHECK(rw == std::max(W, 16) || rw == W);
    if (rw != W || rh != H) return; // canvas mínimo de 16: tamanhos menores não se comparam

    const YuvToRgb p = yuvToRgbParams(vf.color, 8); // as amostras de 8 bit e as deslocadas dão o mesmo valor normalizado
    int worst = 0;
    for (int y = 0; y < H; ++y)
        for (int x = 0; x < W; ++x) {
            const double Y = lumaAt(x, y) / 255.0 * p.yScale + p.yBias;
            const double U = cbv / 255.0 * p.cScale + p.cBias, V = crv / 255.0 * p.cScale + p.cBias;
            for (int c = 0; c < 3; ++c) {
                double v = p.m[c][0] * Y + p.m[c][1] * U + p.m[c][2] * V;
                v = std::clamp(v, 0.0, 1.0) * 255.0;
                const int idx = (y * W + x) * 4 + (2 - c); // BGRA: c=0 -> R está no byte 2
                worst = std::max(worst, static_cast<int>(std::lround(std::fabs(got[idx] - v))));
            }
        }
    if (worst > 2) std::fprintf(stderr, "sintético %s %dx%d full=%d: pior diferença %d\n", fmtName, W, H, full, worst);
    CHECK(worst <= 2);
}

void testOddSizes() {
    GpuHarness gpu(64, 64);
    if (!gpu.ok()) return;
    runSynthetic(gpu, "yuv420p", 63, 37, false);
    runSynthetic(gpu, "yuv420p", 17, 19, true);
    runSynthetic(gpu, "yuv422p", 33, 21, false);
    runSynthetic(gpu, "yuv444p", 31, 17, false);
    runSynthetic(gpu, "yuv420p10le", 63, 37, false);
    runSynthetic(gpu, "yuv422p10le", 41, 23, true);
    runSynthetic(gpu, "yuv444p12le", 29, 29, false);
    runSynthetic(gpu, "yuv420p16le", 35, 18, false);
    runSynthetic(gpu, "yuvj420p", 63, 37, true);
}

void testFallbackFormats() {
    GpuHarness gpu(64, 64);
    if (!gpu.ok()) return;
    // PNG (rgb24/rgba): formato sem caminho planar, o descodificador cai no sws_scale e entrega BGRA.
    if (auto f = firstFrame(fx("still.png"))) {
        CHECK(f->kind == VideoFrame::Kind::Bgra);
        CHECK(f->bgra.size() >= static_cast<std::size_t>(f->width) * f->height * 4);
        CHECK(gpu.setSize(f->width, f->height));
        GpuTexture tex;
        CHECK(gpu.renderer.uploadFrame(tex, *f));
        CHECK(tex.valid());
    } else {
        std::printf("sem amostra: still.png\n");
        CHECK(false);
    }
    // Um frame que diz "planar" mas com um formato sem suporte, ou sem planos, é recusado sem rebentar.
    {
        VideoFrame bad;
        bad.kind = VideoFrame::Kind::Planar;
        bad.width = bad.height = 16;
        GpuTexture tex;
        CHECK(!gpu.renderer.uploadFrame(tex, bad));
        bad.format = classifyPixelFormat("yuv420p");
        CHECK(!gpu.renderer.uploadFrame(tex, bad)); // sem ponteiros de planos
    }
    {
        VideoFrame empty; // Bgra sem dados
        GpuTexture tex;
        CHECK(!gpu.renderer.uploadFrame(tex, empty));
        VideoFrame d3d;
        d3d.kind = VideoFrame::Kind::D3d11; // sem textura
        d3d.width = d3d.height = 16;
        CHECK(!gpu.renderer.uploadFrame(tex, d3d));
    }
}


bool hardwareOrSkip(GpuHarness& gpu) {
    if (gpu.renderer.hardwareDecodeAvailable()) return true;
    std::printf("sem hardware de descodificação nesta máquina: teste saltado\n");
    return false;
}

// Hardware e software têm de mostrar a mesma imagem (mesmo shader, mesma cor, mesmo croma).
void testHardwareMatchesSoftware() {
    GpuHarness gpu(64, 64);
    if (!gpu.ok() || !hardwareOrSkip(gpu)) return;
    for (const char* name : {"h264_hd.mp4", "hevc_hd.mp4"}) {
        Decoded hw = firstFrameWith(fx(name), DecodeMode::Auto, gpu.renderer.device());
        Decoded sw = firstFrameWith(fx(name), DecodeMode::SoftwareOnly, nullptr);
        CHECK(hw.frame != nullptr);
        CHECK(sw.frame != nullptr);
        if (!hw.frame || !sw.frame) continue;
        CHECK(hw.dec->path() == DecodePath::Hardware);
        CHECK(!hw.dec->fellBackToSoftware());
        CHECK(hw.frame->kind == VideoFrame::Kind::D3d11);
        CHECK(sw.frame->kind == VideoFrame::Kind::Planar);
        CHECK(sw.dec->path() == DecodePath::Software);
        CHECK(hw.frame->width == sw.frame->width && hw.frame->height == sw.frame->height);
        std::vector<std::uint8_t> a, b;
        CHECK(renderFrame(gpu, *hw.frame, a));
        CHECK(renderFrame(gpu, *sw.frame, b));
        if (a.empty() || a.size() != b.size()) {
            CHECK(false);
            continue;
        }
        const DiffStats d = compareBgra(a, b, false);
        std::printf("hardware vs software %-12s %dx%d mean=%.2f >8: %.4f (formato %s)\n", name, hw.frame->width,
                    hw.frame->height, d.mean, d.fracOver8, hw.dec->pixelFormatName().c_str());
        CHECK(d.mean <= 2.0);
        CHECK(d.fracOver8 <= 0.001);
    }
}

// NV12 (8 bit) e P010 (10 bit) montados à mão numa textura maior que a imagem visível (como o descodificador:
// altura/largura alinhadas, com lixo fora da zona visível): têm de dar a mesma imagem que o mesmo conteúdo
// em planos separados (yuv420p / yuv420p10le). Cobre o P010, que não tem amostra real.
void semiCase(GpuHarness& gpu, bool wide, int texW, int texH, int W, int H) {
    const int bytes = wide ? 2 : 1;
    const int cwT = texW / 2, chT = texH / 2;
    const int cw = (W + 1) / 2, ch = (H + 1) / 2;
    auto lumaAt = [](int x, int y) { return 20 + (x * 7 + y * 3) % 200; };
    auto cbAt = [](int x, int y) { return 60 + (x * 5 + y * 3) % 120; };
    auto crAt = [](int x, int y) { return 80 + (x * 3 + y * 7) % 120; };
    auto code = [&](int v8, int x) { return wide ? ((v8 << 2) | (x & 3)) : v8; }; // código nativo de 8 ou 10 bits

    std::vector<std::uint8_t> semi(static_cast<std::size_t>(texW) * bytes * (texH + chT), 0xFF);
    auto storeSemi = [&](std::size_t off, int c) {
        if (wide) {
            const int v = c << 6; // P010: 10 bits nos bits altos
            semi[off] = static_cast<std::uint8_t>(v & 0xFF);
            semi[off + 1] = static_cast<std::uint8_t>(v >> 8);
        } else {
            semi[off] = static_cast<std::uint8_t>(c);
        }
    };
    auto planes = std::make_shared<SyntheticPlanes>();
    const int yStride = W * bytes, cStride = cw * bytes;
    planes->p[0].assign(static_cast<std::size_t>(yStride) * H, 0);
    planes->p[1].assign(static_cast<std::size_t>(cStride) * ch, 0);
    planes->p[2].assign(static_cast<std::size_t>(cStride) * ch, 0);
    auto storePlanar = [&](std::vector<std::uint8_t>& plane, std::size_t off, int c) {
        plane[off] = static_cast<std::uint8_t>(c & 0xFF);
        if (wide) plane[off + 1] = static_cast<std::uint8_t>(c >> 8);
    };
    for (int y = 0; y < H; ++y)
        for (int x = 0; x < W; ++x) {
            const int c = code(lumaAt(x, y), x);
            storeSemi((static_cast<std::size_t>(y) * texW + x) * bytes, c);
            storePlanar(planes->p[0], (static_cast<std::size_t>(y) * W + x) * bytes, c);
        }
    for (int y = 0; y < ch; ++y)
        for (int x = 0; x < cw; ++x) {
            const int cb = code(cbAt(x, y), x), cr = code(crAt(x, y), x);
            const std::size_t o = (static_cast<std::size_t>(texH + y) * texW + 2 * x) * bytes;
            storeSemi(o, cb);
            storeSemi(o + bytes, cr);
            storePlanar(planes->p[1], (static_cast<std::size_t>(y) * cw + x) * bytes, cb);
            storePlanar(planes->p[2], (static_cast<std::size_t>(y) * cw + x) * bytes, cr);
        }
    (void)cwT;

    D3D11_TEXTURE2D_DESC td{};
    td.Width = static_cast<UINT>(texW);
    td.Height = static_cast<UINT>(texH);
    td.MipLevels = 1;
    td.ArraySize = 1;
    td.Format = wide ? DXGI_FORMAT_P010 : DXGI_FORMAT_NV12;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_DEFAULT;
    td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    D3D11_SUBRESOURCE_DATA init{};
    init.pSysMem = semi.data();
    init.SysMemPitch = static_cast<UINT>(texW * bytes);
    Microsoft::WRL::ComPtr<ID3D11Texture2D> texture;
    CHECK(SUCCEEDED(gpu.renderer.device()->CreateTexture2D(&td, &init, &texture)));
    if (!texture) return;

    VideoFrame hw;
    hw.kind = VideoFrame::Kind::D3d11;
    hw.width = W;
    hw.height = H;
    hw.d3dTexture = texture.Get();
    hw.d3dIndex = 0;
    hw.format.planes = 2;
    hw.format.bitDepth = wide ? 10 : 8;
    hw.format.chromaShiftX = hw.format.chromaShiftY = 1;
    hw.color = ColorParams{YuvMatrix::Bt709, false};
    hw.chromaOffset[0] = 0.25f;

    VideoFrame pl;
    pl.kind = VideoFrame::Kind::Planar;
    pl.width = W;
    pl.height = H;
    pl.holder = planes;
    for (int i = 0; i < 3; ++i) pl.plane[i] = planes->p[i].data();
    pl.stride[0] = yStride;
    pl.stride[1] = pl.stride[2] = cStride;
    pl.format = classifyPixelFormat(wide ? "yuv420p10le" : "yuv420p");
    pl.color = hw.color;
    pl.chromaOffset[0] = 0.25f;

    std::vector<std::uint8_t> a, b;
    CHECK(renderFrame(gpu, hw, a));
    CHECK(renderFrame(gpu, pl, b));
    if (a.empty() || a.size() != b.size()) {
        CHECK(false);
        return;
    }
    int worst = 0;
    for (std::size_t i = 0; i < a.size(); ++i)
        worst = std::max(worst, std::abs(static_cast<int>(a[i]) - static_cast<int>(b[i])));
    if (worst > 2)
        std::fprintf(stderr, "semi-planar %s textura %dx%d visível %dx%d: pior diferença %d\n", wide ? "P010" : "NV12",
                     texW, texH, W, H, worst);
    CHECK(worst <= 2);
}

void testSemiPlanarMatchesPlanar() {
    GpuHarness gpu(64, 64);
    if (!gpu.ok() || !hardwareOrSkip(gpu)) return;
    semiCase(gpu, false, 64, 48, 62, 46);
    semiCase(gpu, false, 48, 32, 33, 17);
    semiCase(gpu, true, 64, 48, 62, 46);
    semiCase(gpu, true, 48, 32, 33, 17);
}

// Plano B: o hardware recusa-se (variável só de testes) e o 1.º frame sai por software, igual ao software.
void testHardwareFallback() {
    GpuHarness gpu(64, 64);
    if (!gpu.ok() || !hardwareOrSkip(gpu)) return;
    _putenv_s("SMARTPLAYER_TEST_FORCE_HW_FAIL", "1");
    Decoded fb = firstFrameWith(fx("h264_hd.mp4"), DecodeMode::Auto, gpu.renderer.device());
    _putenv_s("SMARTPLAYER_TEST_FORCE_HW_FAIL", ""); // vazio apaga a variável
    Decoded sw = firstFrameWith(fx("h264_hd.mp4"), DecodeMode::SoftwareOnly, nullptr);
    CHECK(fb.frame != nullptr);
    CHECK(sw.frame != nullptr);
    if (!fb.frame || !sw.frame) return;
    CHECK(fb.dec->fellBackToSoftware());
    CHECK(fb.dec->path() == DecodePath::Software);
    CHECK(!fb.dec->hardwareSession()); // o hardware foi recusado: a sessão não conta nem aparece como hardware
    CHECK(fb.frame->kind == VideoFrame::Kind::Planar);
    std::vector<std::uint8_t> a, b;
    CHECK(renderFrame(gpu, *fb.frame, a));
    CHECK(renderFrame(gpu, *sw.frame, b));
    if (a.empty() || a.size() != b.size()) {
        CHECK(false);
        return;
    }
    const DiffStats d = compareBgra(a, b, false);
    CHECK(d.mean <= 0.5);
    CHECK(d.fracOver8 <= 0.0001);
}

struct StreamResult {
    int frames = 0;
    bool timedOut = false;
    bool drained = false;
    VideoDecoder::State state = VideoDecoder::State::Opening;
    bool fellBack = false;
    DecodePath path = DecodePath::Software;
    bool hwSession = false;
    DecoderStats stats;
};
// Descodifica tudo (todas as passagens) e, com `gpu`, passa cada frame pelo renderer. Limite de 10 s.
StreamResult streamAll(const std::string& path, DecodeMode mode, GpuHarness* gpu, int passes, bool gpuDirect = false) {
    StreamResult r;
    DecodeRange range;
    range.passes = passes;
    VideoDecoder dec(path, range, 0.0, mode, gpu ? gpu->renderer.device() : nullptr, gpuDirect);
    GpuTexture tex;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (std::chrono::steady_clock::now() < deadline) {
        if (auto f = dec.takeOldest()) {
            ++r.frames;
            if (gpu) {
                if (r.frames == 1) gpu->setSize(f->width, f->height);
                gpu->renderer.uploadFrame(tex, *f);
            }
            dec.recycle(std::move(f));
            continue;
        }
        if (dec.drained() || dec.state() == VideoDecoder::State::Error) break;
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    r.timedOut = std::chrono::steady_clock::now() >= deadline;
    r.drained = dec.drained();
    r.state = dec.state();
    r.fellBack = dec.fellBackToSoftware();
    r.path = dec.path();
    r.hwSession = dec.hardwareSession();
    r.stats = dec.stats();
    return r;
}

// Seek/flush por hardware: 3 passagens seguidas, até ao fim, sem erros nem bloqueios.
void testHardwareStream() {
    GpuHarness gpu(64, 64);
    if (!gpu.ok() || !hardwareOrSkip(gpu)) return;
    const std::string path = fx("h264_hd.mp4");
    const StreamResult ref = streamAll(path, DecodeMode::SoftwareOnly, nullptr, 1);
    CHECK(ref.frames > 0);
    const StreamResult hw = streamAll(path, DecodeMode::Auto, &gpu, 3);
    std::printf("hardware: %d frames em 3 passagens (1 passagem em software: %d)\n", hw.frames, ref.frames);
    CHECK(!hw.timedOut);
    CHECK(hw.drained);
    CHECK(hw.state == VideoDecoder::State::Ended);
    CHECK(hw.path == DecodePath::Hardware);
    CHECK(hw.hwSession);
    CHECK(!hw.fellBack);
    CHECK(hw.frames == ref.frames * 3);
    // Abrir o hardware (criar o contexto de descodificação) custa >100 ms uma vez: não é tempo "por frame",
    // por isso não entra nas medições (senão o pior das últimas 100 ficava sempre sujo por esse arranque).
    std::printf("hardware: descodificação %.2f ms em média, pior %.2f ms\n", hw.stats.decodeMsAvg, hw.stats.decodeMsWorst);
    CHECK(hw.stats.decodeMsAvg > 0.0);
    CHECK(hw.stats.decodeMsWorst < 100.0);
}

// Ficheiro truncado: acaba em erro, depressa, sem bloquear (por hardware ou software).
void testBrokenFile() {
    GpuHarness gpu(64, 64);
    if (!gpu.ok()) return;
    const fs::path tmp = fs::temp_directory_path() / "smartplayer_broken_test.mp4";
    {
        std::ifstream in(fs::path(fx("h264_hd.mp4")), std::ios::binary);
        std::vector<char> head(1500);
        in.read(head.data(), static_cast<std::streamsize>(head.size()));
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        out.write(head.data(), in.gcount());
    }
    ID3D11Device* dev = gpu.renderer.hardwareDecodeAvailable() ? gpu.renderer.device() : nullptr;
    {
        VideoDecoder dec(pathUtf8(tmp), DecodeRange{}, 0.0, DecodeMode::Auto, dev);
        const auto t0 = std::chrono::steady_clock::now();
        const auto deadline = t0 + std::chrono::seconds(10);
        while (std::chrono::steady_clock::now() < deadline && dec.state() != VideoDecoder::State::Error &&
               dec.state() != VideoDecoder::State::Ended)
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        CHECK(dec.state() == VideoDecoder::State::Error);
        CHECK(!dec.error().empty());
        CHECK(std::chrono::steady_clock::now() - t0 < std::chrono::seconds(10));
    }
    std::error_code ec;
    fs::remove(tmp, ec);
}

// Medições do descodificador: tempo por frame e frames saltados porque o relógio já ia à frente.
void testDecoderStats() {
    VideoDecoder dec(fx("h264_hd.mp4"), DecodeRange{}, 0.0, DecodeMode::SoftwareOnly, nullptr);
    std::this_thread::sleep_for(std::chrono::milliseconds(500)); // a fila enche-se (3 frames)
    auto latest = dec.takeFrameFor(1.0e9); // relógio muito à frente: devolve o último e salta os anteriores
    CHECK(latest != nullptr);
    const DecoderStats mid = dec.stats();
    CHECK(mid.framesDropped >= 1);
    CHECK(mid.framesLate >= 1);
    dec.recycle(std::move(latest));
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (!dec.drained() && dec.state() != VideoDecoder::State::Error && std::chrono::steady_clock::now() < deadline) {
        if (auto f = dec.takeOldest()) dec.recycle(std::move(f));
        else std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    const DecoderStats end = dec.stats();
    std::printf("descodificador: %lld frames, %.3f ms em média, pior %.3f ms, %lld saltados\n", end.framesDecoded,
                end.decodeMsAvg, end.decodeMsWorst, end.framesDropped);
    CHECK(dec.drained());
    CHECK(end.framesDecoded == 10);
    CHECK(end.samples == 9); // o 1.º frame (custo de abrir) não conta como tempo por frame
    CHECK(end.decodeMsAvg > 0.0);
    CHECK(end.decodeMsWorst >= end.decodeMsAvg);
}

// O tempo parado com a fila cheia (ninguém a ler) não é custo de descodificar: não entra nas medições.
void testDecoderStatsIgnoreQueueWait() {
    VideoDecoder dec(fx("h264_hd.mp4"), DecodeRange{}, 0.0, DecodeMode::SoftwareOnly, nullptr);
    std::this_thread::sleep_for(std::chrono::milliseconds(700)); // enche a fila e espera
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (!dec.drained() && dec.state() != VideoDecoder::State::Error && std::chrono::steady_clock::now() < deadline) {
        if (auto f = dec.takeOldest()) dec.recycle(std::move(f));
        else std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    const DecoderStats s = dec.stats();
    CHECK(s.samples == 9);
    CHECK(s.decodeMsWorst < 300.0); // a espera de 700 ms ficaria aqui se contasse
    CHECK(s.decodeMsWorst > 0.0);
}

// Pré-carregar: um descodificador aberto e ninguém a ler já tem o 1.º frame à espera (é o ganho do GO).
void testPreloadedDecoderHasFrameAtOnce() {
    VideoDecoder dec(fx("h264_hd.mp4"), DecodeRange{}, 0.0, DecodeMode::SoftwareOnly, nullptr);
    std::shared_ptr<VideoFrame> first;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(3);
    while (!first && std::chrono::steady_clock::now() < deadline) {
        first = dec.takeOldest();
        if (!first) std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    CHECK(first != nullptr);
    // Sem leitor a fila enche-se e o descodificador espera: não acaba nem dá erro (o clip tem mais que a fila).
    std::this_thread::sleep_for(std::chrono::milliseconds(300));
    CHECK(dec.state() == VideoDecoder::State::Playing);
}

// Um descodificador em plena descodificação (clip em loop infinito) é entregue ao reaper sem atrasar quem chama.
void testBusyDecoderIsRetiredFast() {
    DecodeRange range;
    range.passes = 0;
    auto dec = std::make_unique<VideoDecoder>(fx("h264_hd.mp4"), range, 0.0, DecodeMode::SoftwareOnly, nullptr);
    int n = 0;
    const auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds(300);
    while (std::chrono::steady_clock::now() < until) {
        if (auto f = dec->takeOldest()) {
            ++n;
            dec->recycle(std::move(f));
        } else {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
    }
    CHECK(n > 0);
    const auto t0 = std::chrono::steady_clock::now();
    VideoDecoder::retireAsync(std::move(dec));
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    std::printf("retireAsync em %.2f ms\n", ms);
    CHECK(ms < 50.0);
}

// ---------------------------------------------------------------- HAP direto (blocos BC montados à mão)

std::uint16_t rgb565(int r5, int g6, int b5) { return static_cast<std::uint16_t>((r5 << 11) | (g6 << 5) | b5); }

void putBc1(std::vector<std::uint8_t>& v, std::uint16_t c) { // bloco de uma só cor (color0 == color1, índices 0)
    for (int k = 0; k < 2; ++k) {
        v.push_back(static_cast<std::uint8_t>(c & 0xFF));
        v.push_back(static_cast<std::uint8_t>(c >> 8));
    }
    for (int k = 0; k < 4; ++k) v.push_back(0);
}

void putBc3(std::vector<std::uint8_t>& v, int alpha, std::uint16_t c) { // alpha a0 == a1, índices 0, + cor
    v.push_back(static_cast<std::uint8_t>(alpha));
    v.push_back(static_cast<std::uint8_t>(alpha));
    for (int k = 0; k < 6; ++k) v.push_back(0);
    putBc1(v, c);
}

template <class F>
VideoFrame hapFrame(HapTexFormat fmt, int w, int h, F block) {
    VideoFrame f;
    f.kind = VideoFrame::Kind::Hap;
    f.hapFormat = fmt;
    f.width = w;
    f.height = h;
    for (int by = 0; by < (h + 3) / 4; ++by)
        for (int bx = 0; bx < (w + 3) / 4; ++bx) block(f.hap, bx, by);
    return f;
}

// Referência: os mesmos valores pelo caminho BGRA (sem alterações de alpha pelo caminho HAP).
VideoFrame solidBgra(int w, int h, int r, int g, int b, int a) {
    VideoFrame f;
    f.kind = VideoFrame::Kind::Bgra;
    f.width = w;
    f.height = h;
    f.bgra.resize(static_cast<std::size_t>(w) * h * 4);
    for (std::size_t i = 0; i < f.bgra.size(); i += 4) {
        f.bgra[i] = static_cast<std::uint8_t>(b);
        f.bgra[i + 1] = static_cast<std::uint8_t>(g);
        f.bgra[i + 2] = static_cast<std::uint8_t>(r);
        f.bgra[i + 3] = static_cast<std::uint8_t>(a);
    }
    return f;
}

int maxDiff(const std::vector<std::uint8_t>& a, const std::vector<std::uint8_t>& b) {
    if (a.size() != b.size() || a.empty()) return 999;
    int worst = 0;
    for (std::size_t i = 0; i < a.size(); ++i) worst = std::max(worst, std::abs(static_cast<int>(a[i]) - static_cast<int>(b[i])));
    return worst;
}

void testHapSolidColours() {
    GpuHarness gpu(64, 48);
    if (!gpu.ok()) return;
    CHECK(gpu.renderer.usingSoftwareFallback() || gpu.renderer.hapDirectAvailable());
    const int W = 64, H = 48;
    const int R = 206, G = 101, B = 49; // r5=25, g6=25, b5=6
    std::vector<std::uint8_t> got, ref;

    // BC1 opaco
    VideoFrame bc1 = hapFrame(HapTexFormat::Dxt1, W, H, [&](std::vector<std::uint8_t>& v, int, int) { putBc1(v, rgb565(25, 25, 6)); });
    CHECK(renderFrame(gpu, bc1, got) && renderFrame(gpu, solidBgra(W, H, R, G, B, 255), ref));
    CHECK(maxDiff(got, ref) <= 2);

    // BC3 com alpha 128
    VideoFrame bc3 = hapFrame(HapTexFormat::Dxt5, W, H, [&](std::vector<std::uint8_t>& v, int, int) { putBc3(v, 128, rgb565(25, 25, 6)); });
    CHECK(renderFrame(gpu, bc3, got) && renderFrame(gpu, solidBgra(W, H, R, G, B, 128), ref));
    CHECK(maxDiff(got, ref) <= 2);
    CHECK(got.size() >= 4 && std::abs(static_cast<int>(got[3]) - 128) <= 1);

    // YCoCg (HAP Q): a cor (R,G,B) convertida com a transformada directa, escala 1 (canal azul a 0);
    // Co em R (5 bits), Cg em G (6 bits), Y no alpha.
    const double co = (R - B) / 2.0 + 128.0;
    const double cg = (-R + 2.0 * G - B) / 4.0 + 128.0;
    const double yy = (R + 2.0 * G + B) / 4.0;
    const int r5 = static_cast<int>(std::lround(co / 255.0 * 31.0));
    const int g6 = static_cast<int>(std::lround(cg / 255.0 * 63.0));
    const int ya = static_cast<int>(std::lround(yy));
    VideoFrame q = hapFrame(HapTexFormat::YcocgDxt5, W, H, [&](std::vector<std::uint8_t>& v, int, int) { putBc3(v, ya, rgb565(r5, g6, 0)); });
    CHECK(renderFrame(gpu, q, got) && renderFrame(gpu, solidBgra(W, H, R, G, B, 255), ref));
    CHECK(maxDiff(got, ref) <= 3);

    // Frames inválidos: false, sem estragar o estado
    GpuTexture tex;
    VideoFrame empty = bc1;
    empty.hap.clear();
    CHECK(!gpu.renderer.uploadFrame(tex, empty));
    VideoFrame shortFrame = bc1;
    shortFrame.hap.resize(shortFrame.hap.size() - 1);
    CHECK(!gpu.renderer.uploadFrame(tex, shortFrame));
    CHECK(gpu.renderer.uploadFrame(tex, bc1)); // um frame bom a seguir continua a funcionar
}

// Textura codificada 64x48, visível 62x46: só a parte visível aparece, sem esticar.
void testHapVisibleSize() {
    GpuHarness gpu(62, 46);
    if (!gpu.ok()) return;
    const int W = 62, H = 46;
    auto rgbOf = [](int bx, int by, int& r, int& g, int& b) {
        const int r5 = bx * 2, g6 = 20, b5 = by * 2;
        r = (r5 << 3) | (r5 >> 2);
        g = (g6 << 2) | (g6 >> 4);
        b = (b5 << 3) | (b5 >> 2);
    };
    VideoFrame f = hapFrame(HapTexFormat::Dxt1, W, H, [&](std::vector<std::uint8_t>& v, int bx, int by) {
        putBc1(v, rgb565(bx * 2, 20, by * 2));
    });
    CHECK(f.hap.size() == hapTextureBytes(HapTexFormat::Dxt1, W, H));
    std::vector<std::uint8_t> got;
    CHECK(renderFrame(gpu, f, got) && got.size() == static_cast<std::size_t>(W) * H * 4);
    int worst = 0;
    for (int y = 0; y < H && got.size() == static_cast<std::size_t>(W) * H * 4; ++y) {
        for (int x = 0; x < W; ++x) {
            int r = 0, g = 0, b = 0;
            rgbOf(x / 4, y / 4, r, g, b);
            const std::uint8_t* p = &got[(static_cast<std::size_t>(y) * W + x) * 4];
            worst = std::max({worst, std::abs(p[0] - b), std::abs(p[1] - g), std::abs(p[2] - r)});
        }
    }
    CHECK(worst <= 2);
}

// ---------------------------------------------------------------- HapDecoder (pacote -> blocos BC)

// Pacotes do 1.º fluxo de vídeo de um ficheiro (só demux, sem descodificar).
struct HapPackets {
    std::vector<std::vector<std::uint8_t>> packets;
    int width = 0;
    int height = 0;
};
bool readHapPackets(const std::string& path, HapPackets& out) {
    AVFormatContext* fmt = nullptr;
    if (avformat_open_input(&fmt, path.c_str(), nullptr, nullptr) < 0) return false;
    bool ok = avformat_find_stream_info(fmt, nullptr) >= 0;
    const int idx = ok ? av_find_best_stream(fmt, AVMEDIA_TYPE_VIDEO, -1, -1, nullptr, 0) : -1;
    if (idx >= 0) {
        out.width = fmt->streams[idx]->codecpar->width;
        out.height = fmt->streams[idx]->codecpar->height;
        AVPacket* pkt = av_packet_alloc();
        while (av_read_frame(fmt, pkt) >= 0) {
            if (pkt->stream_index == idx) out.packets.emplace_back(pkt->data, pkt->data + pkt->size);
            av_packet_unref(pkt);
        }
        av_packet_free(&pkt);
    }
    avformat_close_input(&fmt);
    return idx >= 0 && !out.packets.empty();
}

void testHapDecoderFixtures() {
    struct Case { const char* file; HapTexFormat fmt; };
    const Case cases[] = {{"hap.mov", HapTexFormat::Dxt1},        {"hap_alpha.mov", HapTexFormat::Dxt5},
                          {"hap_q.mov", HapTexFormat::YcocgDxt5}, {"hap_chunks.mov", HapTexFormat::Dxt5},
                          {"hap_none.mov", HapTexFormat::Dxt1}};
    for (const Case& c : cases) {
        HapPackets p;
        CHECK(readHapPackets(fx(c.file), p));
        if (p.packets.empty()) continue;
        HapDecoder dec(1);
        VideoFrame out;
        bool all = true;
        for (const auto& pkt : p.packets) {
            std::string err;
            const bool ok = dec.decode(pkt.data(), pkt.size(), p.width, p.height, out, &err);
            all = all && ok && out.kind == VideoFrame::Kind::Hap && out.hapFormat == c.fmt &&
                  out.hap.size() == hapTextureBytes(c.fmt, p.width, p.height) && out.width == p.width && out.height == p.height;
        }
        CHECK(all);
        // O fixture de chunks tem mesmo vários chunks (senão o teste das threads não prova nada).
        if (std::string(c.file) == "hap_chunks.mov") {
            const HapParse parsed = parseHapFrame(p.packets[0].data(), p.packets[0].size(), p.width, p.height);
            CHECK(parsed.ok && parsed.frame.texture.chunks.size() >= 2);
        }
    }
}

void testHapDecoderThreadsIdentical() {
    HapPackets p;
    CHECK(readHapPackets(fx("hap_chunks.mov"), p));
    if (p.packets.empty()) return;
    HapDecoder one(1), four(4);
    VideoFrame a, b;
    bool same = true;
    for (const auto& pkt : p.packets) {
        const bool okA = one.decode(pkt.data(), pkt.size(), p.width, p.height, a, nullptr);
        const bool okB = four.decode(pkt.data(), pkt.size(), p.width, p.height, b, nullptr);
        same = same && okA && okB && a.hap == b.hap && !a.hap.empty();
    }
    CHECK(same);
}

void testHapDecoderRejects() {
    HapPackets p;
    CHECK(readHapPackets(fx("hap_q.mov"), p));
    if (p.packets.empty()) return;
    const std::vector<std::uint8_t>& good = p.packets[0];
    const std::size_t want = hapTextureBytes(HapTexFormat::YcocgDxt5, p.width, p.height);
    HapDecoder dec(2);
    VideoFrame out;
    std::string err;

    // Cortado a meio: recusa com uma frase
    CHECK(!dec.decode(good.data(), good.size() / 2, p.width, p.height, out, &err) && !err.empty());
    // Vazio
    err.clear();
    CHECK(!dec.decode(nullptr, 0, p.width, p.height, out, &err) && !err.empty());
    // 200 posições alteradas, uma de cada vez: ou recusa com frase, ou dá uma textura do tamanho certo
    bool sane = true;
    for (int i = 0; i < 200; ++i) {
        std::vector<std::uint8_t> bad = good;
        bad[static_cast<std::size_t>(i) * 7919u % bad.size()] ^= 0xFF;
        err.clear();
        const bool ok = dec.decode(bad.data(), bad.size(), p.width, p.height, out, &err);
        sane = sane && (ok ? out.hap.size() == want : !err.empty());
    }
    CHECK(sane);

    // Um decoder com threads, destruído logo a seguir a descodificar, não bloqueia
    HapPackets c;
    CHECK(readHapPackets(fx("hap_chunks.mov"), c));
    if (c.packets.empty()) return;
    const auto t0 = std::chrono::steady_clock::now();
    {
        HapDecoder threaded(4);
        VideoFrame f;
        CHECK(threaded.decode(c.packets[0].data(), c.packets[0].size(), c.width, c.height, f, nullptr));
    }
    const double destroyMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    CHECK(destroyMs < 200.0);
}

// ---------------------------------------------------------------- HAP direto no VideoDecoder (GPU)

struct EnvGuard { // põe uma variável de ambiente só durante o teste
    const char* name;
    EnvGuard(const char* n, const char* v) : name(n) { _putenv_s(n, v); }
    ~EnvGuard() { _putenv_s(name, ""); }
};

// O mesmo ficheiro pelo caminho direto (blocos BC para a placa) e por FFmpeg (software) dá a mesma imagem.
void testHapDirectMatchesFfmpeg() {
    GpuHarness gpu(64, 64);
    if (!gpu.ok() || !gpu.renderer.hapDirectAvailable()) return;
    const char* files[] = {"hap.mov", "hap_alpha.mov", "hap_q.mov", "hap_chunks.mov", "hap_none.mov"};
    for (const char* name : files) {
        const std::string path = fx(name);
        Decoded direct = firstFrameWith(path, DecodeMode::Auto, gpu.renderer.device(), true);
        const auto soft = firstFrame(path);
        CHECK(direct.frame != nullptr && soft != nullptr);
        if (!direct.frame || !soft) continue;
        CHECK(direct.frame->kind == VideoFrame::Kind::Hap);
        CHECK(direct.dec->path() == DecodePath::Gpu);
        CHECK(!direct.dec->fellBackToSoftware());
        CHECK(!direct.dec->hardwareSession());
        std::vector<std::uint8_t> a, b;
        CHECK(renderFrame(gpu, *direct.frame, a));
        CHECK(renderFrame(gpu, *soft, b));
        if (a.empty() || a.size() != b.size()) {
            CHECK(a.size() == b.size());
            continue;
        }
        const DiffStats d = compareBgra(a, b, false);
        std::printf("hap direto vs FFmpeg %-15s mean=%.2f >8: %.4f alpha=%d\n", name, d.mean, d.fracOver8, d.worstAlpha);
        CHECK(d.mean < 2.0);
        CHECK(d.fracOver8 < 0.02);
        CHECK(d.worstAlpha <= 8);
    }
}

// Só HAP, só em modo Auto e só quando pedido: tudo o resto fica como estava.
void testHapDirectOnlyWhenAsked() {
    GpuHarness gpu(64, 64);
    if (!gpu.ok() || !gpu.renderer.hapDirectAvailable()) return;
    ID3D11Device* dev = gpu.renderer.device();
    const std::string hap = fx("hap.mov");
    {
        Decoded d = firstFrameWith(hap, DecodeMode::Auto, dev, false); // não pedido
        CHECK(d.frame != nullptr && d.frame->kind == VideoFrame::Kind::Bgra && d.dec->path() == DecodePath::Software);
    }
    {
        Decoded d = firstFrameWith(hap, DecodeMode::SoftwareOnly, dev, true); // software forçado
        CHECK(d.frame != nullptr && d.frame->kind == VideoFrame::Kind::Bgra && d.dec->path() == DecodePath::Software);
    }
    {
        Decoded d = firstFrameWith(fx("mjpeg.mov"), DecodeMode::Auto, dev, true); // não é HAP
        CHECK(d.frame != nullptr && d.frame->kind != VideoFrame::Kind::Hap && d.dec->path() == DecodePath::Software);
        CHECK(!d.dec->fellBackToSoftware());
    }
}

// Passagens, loop e arranque a meio: tempos crescentes, todos os frames, sem cair para o FFmpeg.
void testHapDirectStream() {
    GpuHarness gpu(64, 64);
    if (!gpu.ok() || !gpu.renderer.hapDirectAvailable()) return;
    const StreamResult ref = streamAll(fx("hap_chunks.mov"), DecodeMode::SoftwareOnly, nullptr, 1);
    CHECK(ref.frames == 10);
    const StreamResult r = streamAll(fx("hap_chunks.mov"), DecodeMode::Auto, &gpu, 3, true);
    CHECK(!r.timedOut);
    CHECK(r.drained);
    CHECK(r.state == VideoDecoder::State::Ended);
    CHECK(r.path == DecodePath::Gpu);
    CHECK(!r.fellBack);
    CHECK(r.frames == ref.frames * 3);

    // Começar a meio (0,5 s num clip de 1 s a 10 fps)
    VideoDecoder dec(fx("hap_chunks.mov"), DecodeRange{}, 0.5, DecodeMode::Auto, gpu.renderer.device(), true);
    std::shared_ptr<VideoFrame> first;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (!first && std::chrono::steady_clock::now() < deadline) {
        first = dec.takeOldest();
        if (!first) std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    CHECK(first != nullptr);
    if (first) {
        CHECK(first->kind == VideoFrame::Kind::Hap);
        CHECK(first->time >= 0.45 && first->time < 0.65);
    }
}

// Falha forçada do caminho direto: cada pacote vai pelo FFmpeg, depois de 5 seguidas o resto também, e todos os
// frames chegam à mesma, pela ordem.
void testHapDirectFallback() {
    GpuHarness gpu(64, 64);
    if (!gpu.ok() || !gpu.renderer.hapDirectAvailable()) return;
    EnvGuard force("SMARTPLAYER_TEST_FORCE_HAP_FAIL", "1");
    const StreamResult r = streamAll(fx("hap_chunks.mov"), DecodeMode::Auto, &gpu, 1, true);
    CHECK(!r.timedOut);
    CHECK(r.drained);
    CHECK(r.state == VideoDecoder::State::Ended);
    CHECK(r.frames == 10);
    CHECK(r.fellBack);
    CHECK(r.path == DecodePath::Software);
}

// Ficheiro com o miolo estragado e o descodificador ocupado: acaba (erro ou fim), nunca bloqueia nem rebenta.
void testHapDirectBrokenAndBusy() {
    GpuHarness gpu(64, 64);
    if (!gpu.ok() || !gpu.renderer.hapDirectAvailable()) return;
    const fs::path tmp = fs::temp_directory_path() / "smartplayer_hap_broken_test.mov";
    {
        std::ifstream in(fs::path(fx("hap_chunks.mov")), std::ios::binary);
        std::vector<char> all((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        for (std::size_t i = all.size() * 4 / 10; i < all.size() * 6 / 10; ++i) all[i] = static_cast<char>(0xA5);
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        out.write(all.data(), static_cast<std::streamsize>(all.size()));
    }
    {
        VideoDecoder dec(pathUtf8(tmp), DecodeRange{}, 0.0, DecodeMode::Auto, gpu.renderer.device(), true);
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
        while (std::chrono::steady_clock::now() < deadline && dec.state() != VideoDecoder::State::Error && !dec.drained()) {
            if (auto f = dec.takeOldest()) dec.recycle(std::move(f));
            else std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        CHECK(std::chrono::steady_clock::now() < deadline);
        CHECK(dec.state() == VideoDecoder::State::Error || dec.drained());
    }
    std::error_code ec;
    fs::remove(tmp, ec);

    // Loop infinito em curso: entregar ao reaper não atrasa quem chama.
    DecodeRange range;
    range.passes = 0;
    auto busy = std::make_unique<VideoDecoder>(fx("hap_chunks.mov"), range, 0.0, DecodeMode::Auto, gpu.renderer.device(), true);
    int n = 0;
    const auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds(300);
    while (std::chrono::steady_clock::now() < until) {
        if (auto f = busy->takeOldest()) {
            ++n;
            busy->recycle(std::move(f));
        } else {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
    }
    CHECK(n > 0);
    const auto t0 = std::chrono::steady_clock::now();
    VideoDecoder::retireAsync(std::move(busy));
    const double retireMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    CHECK(retireMs < 50.0);
}

} // namespace

int main() {
    log::setMinLevel(log::Level::Warn);
    testRendererRoundTrip();
    testPlanarMatchesReference();
    testOddSizes();
    testFallbackFormats();
    testHardwareMatchesSoftware();
    testSemiPlanarMatchesPlanar();
    testHardwareFallback();
    testHardwareStream();
    testBrokenFile();
    testDecoderStats();
    testDecoderStatsIgnoreQueueWait();
    testPreloadedDecoderHasFrameAtOnce();
    testBusyDecoderIsRetiredFast();
    testHapSolidColours();
    testHapVisibleSize();
    testHapDecoderFixtures();
    testHapDecoderThreadsIdentical();
    testHapDecoderRejects();
    testHapDirectMatchesFfmpeg();
    testHapDirectOnlyWhenAsked();
    testHapDirectStream();
    testHapDirectFallback();
    testHapDirectBrokenAndBusy();
    if (g_failures == 0) std::printf("OK: %d verificações\n", g_checks);
    else std::printf("FALHARAM %d de %d verificações\n", g_failures, g_checks);
    return g_failures == 0 ? 0 : 1;
}
