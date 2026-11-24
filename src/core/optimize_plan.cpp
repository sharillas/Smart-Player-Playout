#include "smartplayer/core/optimize_plan.h"

#include <algorithm>

namespace smartplayer {
namespace {
bool hasReason(const Verdict& v, ReasonCode c) {
    return std::any_of(v.reasons.begin(), v.reasons.end(), [c](const Reason& r) { return r.code == c; });
}

// So estes problemas se resolvem convertendo; "nao testado" ou "nao abre" nao.
bool fixableByConversion(const Verdict& v) {
    if (v.level == Level::Green) return false;
    if (hasReason(v, ReasonCode::CannotOpen) || hasReason(v, ReasonCode::UnsupportedVariant)) return false;
    return hasReason(v, ReasonCode::SlowDecode) || hasReason(v, ReasonCode::VariableFps) ||
           hasReason(v, ReasonCode::DiskTooSlow);
}

bool canDecodeH264(const MachineProfile& m, const MediaFileInfo& info) {
    for (const auto& c : m.hwDecode)
        if (c.codec == "h264" && c.bitDepth == 8 && c.chroma == "420" && info.width <= c.maxWidth &&
            info.height <= c.maxHeight)
            return true;
    return false;
}

bool hasH264Encoder(const MachineProfile& m) {
    return std::any_of(m.hwEncoders.begin(), m.hwEncoders.end(),
                       [](const std::string& e) { return e.rfind("h264_", 0) == 0; });
}
} // namespace

OptimizeProposal chooseOptimizeTarget(const MachineProfile& m, const MediaFileInfo& info, const Verdict& verdict,
                                      const OptimizeContext& ctx) {
    OptimizeProposal p;
    if (!info.ok || !info.hasVideo || info.isStill) return p;
    if (info.width > kMaxTextureSize || info.height > kMaxTextureSize) {
        p.warnings.push_back(OptWarning::NoSolution);
        p.reason = "Maior do que a placa grafica consegue mostrar; nao ha otimizacao possivel";
        return p;
    }
    if (!fixableByConversion(verdict)) return p;

    p.outWidth = info.width;
    p.outHeight = info.height;
    p.outFps = info.fpsAverage > 0 ? info.fpsAverage : info.fpsNominal;
    if (info.variableFps) p.warnings.push_back(OptWarning::VfrToCfr);

    const bool quality = ctx.quality == OptQuality::Quality;
    bool heavyHap = true; // HAP Alpha e HAP Q gastam 1 byte por pixel; HAP simples 0,5
    if (info.hasAlpha) {
        p.target = (quality && ctx.hapQAlphaAvailable) ? OptTarget::HapQAlpha : OptTarget::HapAlpha;
    } else if (quality) {
        p.target = OptTarget::HapQ;
    } else {
        p.target = OptTarget::Hap;
        heavyHap = false;
    }

    // O HAP e leve na CPU mas pesado no disco: se o disco medido nao aguenta, tenta H.264 intra.
    if (m.diskReadMBps > 0) {
        const double bytesPerPixel = heavyHap ? 1.0 : 0.5;
        const double hapMBps = static_cast<double>(info.width) * info.height * bytesPerPixel * p.outFps *
                               std::max(1, ctx.simultaneousDecoders) / 1.0e6;
        if (hapMBps > kDiskRedFraction * m.diskReadMBps) {
            if (!info.hasAlpha && canDecodeH264(m, info) && hasH264Encoder(m))
                p.target = OptTarget::H264Intra;
            else
                p.warnings.push_back(OptWarning::DiskMayBeSlow);
        }
    }

    if (info.bitDepth > 8) p.warnings.push_back(OptWarning::BitDepthReduced);
    if (info.chroma == "422" || info.chroma == "444") p.warnings.push_back(OptWarning::ChromaReduced);
    p.reason = p.target == OptTarget::H264Intra ? "H.264 intra: o disco nao aguenta o HAP"
                                               : "HAP: descodifica na placa grafica, muito leve no CPU";
    return p;
}

} // namespace smartplayer
