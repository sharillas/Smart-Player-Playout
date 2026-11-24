#pragma once
// Onde abre uma saida. Regra de seguranca do show: o ecra do operador (Studio, Windows) nunca
// pode ser a saida. Se o PC so tem um ecra (ou nenhum), uma saida do tipo Display abre numa
// janela pequena e normal, sem erro. Com dois ou mais ecras, o ecra principal do Windows
// continua reservado ao operador: so um ecra que nao seja o principal fica inteiro para a saida.

#include "smartplayer/core/project.h"

namespace smartplayer {

enum class PlacementKind {
    Fullscreen,    // ecra inteiro, sem bordas, no ecra configurado
    SmallWindow,   // saida Display sem ecra livre (so um ecra, ou o principal): janela pequena, no ecra do operador
    Window,        // tipo Window: janela normal com o tamanho configurado
    MissingScreen, // ecra configurado nao existe (havendo outros): janela de aviso
};

// `displayCount` = ecras ligados agora; `targetFound` = o ecra configurado foi encontrado;
// `targetIsPrimary` = esse ecra e o principal do Windows (o do operador).
PlacementKind decideOutputPlacement(OutputType type, int displayCount, bool targetFound, bool targetIsPrimary = false);

struct SmallOutputSize {
    int width = 640;
    int height = 360;
};

// Tamanho da janela pequena: cabe em 640x360 e mantem a proporcao do canvas.
SmallOutputSize smallOutputSize(int canvasWidth, int canvasHeight);

} // namespace smartplayer
