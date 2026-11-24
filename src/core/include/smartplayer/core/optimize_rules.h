#pragma once
// Regras puras da fase D ("Otimizar video"): quantos chunks, quanto espaco e tempo, quando e seguro
// converter e que ficheiros um perfil importado precisa de otimizar. Portatil, sem Windows nem Qt.
#include "smartplayer/core/media_model.h"
#include "smartplayer/core/optimize_plan.h"
#include "smartplayer/core/show_state.h"

#include <cstdint>
#include <string>

namespace smartplayer {

// A validar (spec codecs, seccao 7).
inline constexpr double kMinFreeSpaceFactor = 1.2;          // espaco livre >= estimado * 1.2
inline constexpr double kOptimizerShowStateMaxAgeSec = 5.0; // show_state mais novo que isto = motor vivo
inline constexpr int kMaxHapChunks = 64;                    // limite do codificador hap

// 1..kMaxHapChunks, proporcional aos nucleos da maquina de destino, nunca mais de altura/16.
int hapChunksFor(int targetCpuThreads, int height);

struct OptimizeEstimate {
    double bytes = 0;   // tamanho do ficheiro otimizado (majorante: sem a compressao Snappy)
    double seconds = 0; // tempo de conversao
};
// decodeSpeedX = velocidade de descodificacao da fonte em multiplos do tempo real (0 = desconhecida: 1x).
OptimizeEstimate estimateOptimize(const MediaFileInfo&, OptTarget, double decodeSpeedX);

bool hasEnoughSpace(std::uint64_t freeBytes, double estimatedBytes);

// false se o Show Mode esta ligado e o motor escreveu o estado ha pouco (nao competir com um show),
// a menos de force.
bool optimizerMayRun(const ShowState&, double showStateAgeSec, bool force);

// Perfil importado (so um palpite: o teste de descodificacao real e desta maquina). Verdadeiro se o
// ficheiro nao e HAP, o hardware do perfil nao o cobre e e pesado (> 1080p, > 100 Mbps de pico,
// entrelacado ou fps variavel).
bool needsOptimizeForProfile(const MachineProfile& target, const MediaFileInfo&);

// "hap", "hap_alpha", "hap_q", "hap_q_alpha", "h264_intra"; None <-> "".
std::string optTargetName(OptTarget);
OptTarget optTargetFromName(const std::string&);

// Codificador H.264 por hardware do perfil para a conversao so com frames chave: h264_nvenc, h264_amf ou
// h264_qsv (por esta ordem); "" = nenhum (a conversao usa o libopenh264, em software).
std::string pickH264Encoder(const MachineProfile&);

// Texto curto sobre o que se perde com a proposta ("" se nada).
std::string describeLoss(const OptimizeProposal&, const MediaFileInfo&);

} // namespace smartplayer
