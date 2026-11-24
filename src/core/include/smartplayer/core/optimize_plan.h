#pragma once
// Escolha do formato para otimizar um ficheiro nesta maquina (spec codecs, seccao 7).
// So decide: a conversao em si chega na fase D. Nunca inventa qualidade: nao muda resolucao nem fps
// (so o fps variavel passa a constante igual ao medio) e nao ha upscale.
#include "smartplayer/core/media_model.h"
#include "smartplayer/core/verdict.h"

#include <string>
#include <vector>

namespace smartplayer {

enum class OptTarget { None, Hap, HapAlpha, HapQ, HapQAlpha, H264Intra };
enum class OptQuality { Balanced, Quality };
enum class OptWarning { AlphaLost, BitDepthReduced, ChromaReduced, VfrToCfr, DiskMayBeSlow, NoSolution };

struct OptimizeContext {
    int canvasWidth = 1920, canvasHeight = 1080;
    int simultaneousDecoders = 2;
    OptQuality quality = OptQuality::Balanced;
    bool hapQAlphaAvailable = false; // so se o codificador HAP da build suportar Q com alpha
};

struct OptimizeProposal {
    OptTarget target = OptTarget::None;
    int outWidth = 0, outHeight = 0;
    double outFps = 0;
    std::vector<OptWarning> warnings;
    std::string reason; // resumo curto, em portugues (o Studio compoe o texto final com tr())
};

OptimizeProposal chooseOptimizeTarget(const MachineProfile&, const MediaFileInfo&, const Verdict&,
                                      const OptimizeContext&);

} // namespace smartplayer
