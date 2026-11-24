#pragma once
// Veredito verde/amarelo/vermelho para um ficheiro numa maquina (spec codecs, seccao 5).
// Logica pura e portatil. Os limiares sao "a validar" (calibrar na W6800 e noutras maquinas).
#include "smartplayer/core/media_model.h"

#include <optional>
#include <string>
#include <vector>

namespace smartplayer {

inline constexpr double kRedSpeed = 1.2;        // abaixo disto (x tempo real) = vermelho
inline constexpr double kGreenSpeed = 2.0;      // a partir daqui = verde
inline constexpr int kMaxTextureSize = 16384;   // limite de textura D3D11
inline constexpr double kDiskRedFraction = 0.5; // vermelho acima de metade do debito medido
inline constexpr double kDiskUnknownMbps = 100; // sem medida de disco, avisa a partir de aqui

enum class Level { Green, Yellow, Red };
// Gpu = HAP direto para a placa (fase C); Hardware = D3D11VA (fase B); Software = FFmpeg no CPU.
enum class Tier { None, Gpu, Hardware, Software };
enum class ReasonCode {
    CannotOpen, NotTested, SlowDecode, VariableFps, Interlaced, Hdr, TooLarge,
    DiskTooSlow, DiskUnknown, HwProbeFailed, UnsupportedVariant
};

struct Reason {
    ReasonCode code;
    std::string detail; // ex.: "1.5x", "20000 px"
};

struct EngineTiers {
    bool software = true, hardware = false, gpu = false;
};
// Caminhos que o motor tem HOJE: software e hardware (fase B). A fase C liga o gpu (HAP direto) aqui.
EngineTiers currentEngineTiers();

struct DecodeTest {
    bool done = false, ok = false;
    double speed = 0;   // x tempo real, a pior das amostras; 0 = nao medida
    std::string error;
};

struct VerdictContext {
    int canvasWidth = 1920, canvasHeight = 1080;
    int simultaneousDecoders = 2;
    EngineTiers tiers = currentEngineTiers();
    std::optional<DecodeTest> test;
};

struct Verdict {
    Level level = Level::Red;
    Tier tier = Tier::None;
    std::vector<Reason> reasons;
};

// Sem teste de descodificacao real nunca ha verde, exceto em imagens fixas e ficheiros so de audio.
Verdict computeVerdict(const MachineProfile&, const MediaFileInfo&, const VerdictContext&);
std::string reasonText(const Reason&); // portugues

} // namespace smartplayer
