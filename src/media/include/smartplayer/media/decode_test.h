#pragma once
// Teste de descodificacao real (spec codecs, seccao 2): descodifica amostras curtas do ficheiro e
// mede quantas vezes mais depressa que o tempo real a maquina consegue. E isto que decide o verde.
#include "smartplayer/core/verdict.h"

#include <string>

namespace smartplayer {

enum class DecodeMode {
    Software,
    D3d11va // so Windows, com um dispositivo proprio do teste
};

struct DecodeTestOptions {
    double secondsPerSample = 2.0;
    int samples = 3;             // posicoes a 10%..90% da duracao
    DecodeMode mode = DecodeMode::Software;
    bool convertToBgra = true;   // fase A: como o motor de hoje (sws_scale para BGRA); ignorado em hardware
    double maxWallSeconds = 20.0; // limite duro de tempo de relogio para o teste todo
};

// Nunca lanca e nunca excede (muito) maxWallSeconds. speed = segundos de media descodificados por
// segundo de relogio, na PIOR amostra (0 em so audio e imagens fixas). Nunca altera o ficheiro.
DecodeTest runDecodeTest(const std::string& utf8Path, const DecodeTestOptions& options = {});

} // namespace smartplayer
