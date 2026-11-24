#include "hw_decode.h"

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavutil/hwcontext.h>
#include <libavutil/hwcontext_d3d11va.h>
#include <libavutil/pixdesc.h>
}

namespace smartplayer {
namespace {

bool forcedFailure() {
    char buf[8] = {};
    const DWORD n = GetEnvironmentVariableA("SMARTPLAYER_TEST_FORCE_HW_FAIL", buf, static_cast<DWORD>(sizeof(buf)));
    return n > 0 && n < sizeof(buf) && buf[0] == '1';
}

const char* fmtName(AVPixelFormat f) {
    const char* n = av_get_pix_fmt_name(f);
    return n ? n : "?";
}

// get_format: D3D11 só quando o hardware o oferece e o formato é 4:2:0 de 8 ou 10 bits (NV12 / P010);
// em qualquer outro caso o primeiro formato de software, e `reason` diz porquê.
AVPixelFormat hwGetFormat(AVCodecContext* ctx, const AVPixelFormat* fmts) {
    auto* st = static_cast<HwOpenState*>(ctx->opaque);
    bool offered = false;
    AVPixelFormat firstSoftware = AV_PIX_FMT_NONE;
    for (const AVPixelFormat* p = fmts; *p != AV_PIX_FMT_NONE; ++p) {
        if (*p == AV_PIX_FMT_D3D11) {
            offered = true;
        } else if (firstSoftware == AV_PIX_FMT_NONE) {
            const AVPixFmtDescriptor* d = av_pix_fmt_desc_get(*p);
            if (d && !(d->flags & AV_PIX_FMT_FLAG_HWACCEL)) firstSoftware = *p;
        }
    }
    auto software = [&](const std::string& why) {
        if (st) {
            st->decided = true;
            st->gotHardware = false;
            st->reason = why;
        }
        return firstSoftware;
    };
    if (!st) return software("sem estado");
    if (st->refuse) return software("recusado (teste)");
    if (!offered) return software("perfil não suportado pelo hardware");
    switch (ctx->sw_pix_fmt) {
    case AV_PIX_FMT_YUV420P:
    case AV_PIX_FMT_YUVJ420P:
    case AV_PIX_FMT_YUV420P10LE:
        break;
    default:
        return software(std::string("formato ") + fmtName(ctx->sw_pix_fmt) + " sem suporte no hardware");
    }
    st->decided = true;
    st->gotHardware = true;
    st->reason.clear();
    return AV_PIX_FMT_D3D11;
}

} // namespace

bool HwDevice::create(ID3D11Device* device, std::string* error) {
    reset();
    if (!device) {
        if (error) *error = "sem dispositivo Direct3D";
        return false;
    }
    AVBufferRef* ref = av_hwdevice_ctx_alloc(AV_HWDEVICE_TYPE_D3D11VA);
    if (!ref) {
        if (error) *error = "sem memória";
        return false;
    }
    auto* hw = reinterpret_cast<AVHWDeviceContext*>(ref->data);
    auto* d3d = static_cast<AVD3D11VADeviceContext*>(hw->hwctx);
    device->AddRef(); // o contexto do FFmpeg liberta-o ao ser destruído
    d3d->device = device;
    // lock/unlock, contexto de imediato e dispositivo de vídeo: omissões do FFmpeg (o contexto de imediato
    // do renderer está protegido por ID3D11Multithread).
    const int rc = av_hwdevice_ctx_init(ref);
    if (rc < 0) {
        char buf[AV_ERROR_MAX_STRING_SIZE] = {};
        av_strerror(rc, buf, sizeof(buf));
        if (error) *error = std::string("D3D11VA: ") + buf;
        av_buffer_unref(&ref);
        return false;
    }
    ref_ = ref;
    return true;
}

void HwDevice::reset() {
    if (ref_) av_buffer_unref(&ref_);
}

bool codecSupportsD3d11(const AVCodec* codec) {
    if (!codec) return false;
    for (int i = 0;; ++i) {
        const AVCodecHWConfig* c = avcodec_get_hw_config(codec, i);
        if (!c) return false;
        if ((c->methods & AV_CODEC_HW_CONFIG_METHOD_HW_DEVICE_CTX) && c->device_type == AV_HWDEVICE_TYPE_D3D11VA &&
            c->pix_fmt == AV_PIX_FMT_D3D11)
            return true;
    }
}

void configureHardware(AVCodecContext* cc, const HwDevice& device, HwOpenState* state, int extraFrames) {
    state->refuse = forcedFailure();
    cc->opaque = state;
    cc->get_format = hwGetFormat;
    cc->hw_device_ctx = av_buffer_ref(device.ref());
    cc->extra_hw_frames = extraFrames;
}

} // namespace smartplayer
