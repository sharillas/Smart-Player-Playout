#pragma once
// Conversao "Otimizar video" (spec codecs, seccao 7, fase D): um ficheiro de video para HAP / HAP Alpha /
// HAP Q ou H.264 so com frames chave, numa pasta a parte. Nunca altera a fonte, nunca muda a resolucao
// (so preenche ate ao multiplo de 2 ou 4 que o codificador exige, replicando a ultima linha/coluna) e
// nunca mente: o ficheiro so aparece com o nome final depois de reaberto e verificado.
#include "smartplayer/core/optimize_plan.h"
#include "smartplayer/core/optimized_media.h"

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

namespace smartplayer {

struct OptimizeJob {
    std::string sourcePath;           // UTF-8
    std::filesystem::path outDir;     // pasta "optimized" (criada se nao existir)
    OptTarget target = OptTarget::Hap;
    int chunks = 0;                   // HAP: 0 = hapChunksFor(targetThreads, altura)
    int targetThreads = 0;            // nucleos da maquina de destino (0 = esta)
    int threads = 0;                  // threads desta conversao (0 = automatico)
    std::string h264Encoder;          // preferido ("h264_amf", ...); se falhar usa libopenh264
    std::string machineKey;           // ver machineKey(); gravado na identidade
    std::string toolVersion;
};

struct OptimizeResult {
    bool ok = false;
    bool cancelled = false;
    bool reused = false;              // ja existia um resultado valido: nada foi reescrito
    std::string error;
    std::filesystem::path outputFile;
    OptimizedIdentity identity;
    int outWidth = 0, outHeight = 0;  // dimensao do ficheiro otimizado (>= a da fonte, ate +3 px)
};

// Nunca lanca. `progress` recebe 0..1 (crescente, termina em 1). `cancel` e consultado a cada frame:
// cancelar apaga tudo o que foi escrito. `freeSpaceOverride` != 0 substitui o espaco livre medido (testes).
OptimizeResult runOptimize(const OptimizeJob&, const std::function<void(double)>& progress,
                           const std::atomic<bool>& cancel, std::uint64_t freeSpaceOverride = 0);

struct RgbaImage {
    int width = 0, height = 0;
    std::vector<std::uint8_t> rgba;   // width*height*4, linhas seguidas
};
// Descodifica a frame `frameIndex` (0 = primeira) para RGBA 8 bit, com a mesma matriz e intervalo de cor
// que o motor. Serve para verificar a conversao e para os testes.
bool decodeFrameRgba(const std::string& utf8Path, int frameIndex, RgbaImage& out, std::string* error = nullptr);

} // namespace smartplayer
