#include "smartplayer/core/optimize_rules.h"

#include <algorithm>
#include <cmath>

namespace smartplayer {
namespace {

double bytesPerPixel(OptTarget t) {
    switch (t) {
    case OptTarget::Hap: return 0.5;   // DXT1
    case OptTarget::HapAlpha:
    case OptTarget::HapQ:
    case OptTarget::HapQAlpha: return 1.0; // DXT5
    case OptTarget::H264Intra: return 0.2; // so frames chave: majorante grosseiro
    case OptTarget::None: break;
    }
    return 0.0;
}

bool hapDirect(const MediaFileInfo& i) {
    return i.codec == "hap" &&
           (i.hapVariant == "hap" || i.hapVariant == "hap_alpha" || i.hapVariant == "hap_q");
}

bool coveredByHardware(const MachineProfile& m, const MediaFileInfo& i) {
    for (const auto& c : m.hwDecode) {
        if (c.codec != i.codec) continue;
        if (c.bitDepth < i.bitDepth) continue;
        if (!c.chroma.empty() && !i.chroma.empty() && c.chroma != i.chroma) continue;
        if (c.maxWidth < i.width || c.maxHeight < i.height) continue;
        return true;
    }
    return false;
}

} // namespace

int hapChunksFor(int targetCpuThreads, int height) {
    int cap = height / 16;
    if (cap < 1) cap = 1;
    cap = std::min(cap, kMaxHapChunks);
    return std::clamp(targetCpuThreads, 1, cap);
}

OptimizeEstimate estimateOptimize(const MediaFileInfo& info, OptTarget target, double decodeSpeedX) {
    OptimizeEstimate e;
    const double bpp = bytesPerPixel(target);
    if (bpp <= 0.0 || !info.ok || info.width <= 0 || info.height <= 0 || info.durationSec <= 0.0) return e;
    double fps = info.fpsAverage > 0 ? info.fpsAverage : info.fpsNominal;
    if (!(fps > 0)) fps = 25.0;
    const double frames = info.durationSec * fps;
    e.bytes = static_cast<double>(info.width) * info.height * bpp * frames;
    const double speed = decodeSpeedX > 0 ? decodeSpeedX : 1.0;
    e.seconds = info.durationSec / speed;
    return e;
}

bool hasEnoughSpace(std::uint64_t freeBytes, double estimatedBytes) {
    if (!(estimatedBytes > 0)) return true;
    return static_cast<double>(freeBytes) >= estimatedBytes * kMinFreeSpaceFactor;
}

bool optimizerMayRun(const ShowState& s, double showStateAgeSec, bool force) {
    if (force || !s.showMode) return true;
    return showStateAgeSec >= kOptimizerShowStateMaxAgeSec; // negativo (relogio estranho) = recente
}

bool needsOptimizeForProfile(const MachineProfile& target, const MediaFileInfo& i) {
    if (!i.ok || !i.hasVideo || i.isStill) return false;
    if (hapDirect(i)) return false;
    if (coveredByHardware(target, i)) return false;
    const bool heavy = i.width > 1920 || i.height > 1080 || i.bitratePeakMbps > 100.0 ||
                       i.fieldOrder == FieldOrder::Interlaced || i.variableFps;
    return heavy;
}

std::string optTargetName(OptTarget t) {
    switch (t) {
    case OptTarget::Hap: return "hap";
    case OptTarget::HapAlpha: return "hap_alpha";
    case OptTarget::HapQ: return "hap_q";
    case OptTarget::HapQAlpha: return "hap_q_alpha";
    case OptTarget::H264Intra: return "h264_intra";
    case OptTarget::None: break;
    }
    return "";
}

OptTarget optTargetFromName(const std::string& n) {
    for (const OptTarget t : {OptTarget::Hap, OptTarget::HapAlpha, OptTarget::HapQ, OptTarget::HapQAlpha, OptTarget::H264Intra})
        if (n == optTargetName(t)) return t;
    return OptTarget::None;
}

std::string pickH264Encoder(const MachineProfile& m) {
    for (const char* name : {"h264_nvenc", "h264_amf", "h264_qsv"})
        if (std::find(m.hwEncoders.begin(), m.hwEncoders.end(), name) != m.hwEncoders.end()) return name;
    return "";
}

std::string describeLoss(const OptimizeProposal& p, const MediaFileInfo& info) {
    std::string out;
    auto add = [&out](const std::string& s) {
        if (!out.empty()) out += "; ";
        out += s;
    };
    for (const OptWarning w : p.warnings) {
        switch (w) {
        case OptWarning::AlphaLost: add("perde o canal alfa"); break;
        case OptWarning::BitDepthReduced:
            add(info.bitDepth > 8 ? "cor de " + std::to_string(info.bitDepth) + " bit passa a 8 bit"
                                  : std::string("reduz a profundidade de cor"));
            break;
        case OptWarning::ChromaReduced: add("reduz a resolucao da cor (croma)"); break;
        case OptWarning::VfrToCfr: add("fps variavel passa a constante"); break;
        case OptWarning::DiskMayBeSlow: add("o disco pode ser lento"); break;
        case OptWarning::NoSolution: add("sem solucao nesta maquina"); break;
        }
    }
    return out;
}

} // namespace smartplayer
