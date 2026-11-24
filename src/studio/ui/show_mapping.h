#pragma once
// Do estado do motor e do projeto para o que o ecra mostra (sem widgets, sem estado):
// formato do tempo, dados da faixa e linhas da playlist do modo Espetaculo.

#include "smartplayer/core/countdown.h"
#include "smartplayer/core/project.h"
#include "ui/show_playlist.h"
#include "ui/time_band.h"

#include <QString>

#include <vector>

namespace showmap {

// "mm:ss" ou "h:mm:ss" a partir de 1 h; decimas truncadas (nunca arredondadas para cima).
// Negativo ou nao finito: "00:00" e ".0".
void formatBandTime(double seconds, QString& main, QString& tenths);

// Sem motor: Idle, "--:--" e a etiqueta "Engine offline". Sem cue: "Ready". A tocar: tempo
// restante, titulo (ID visivel ou nome) e progresso decorrido/duracao (0 se a duracao e desconhecida).
TimeBandData makeBandData(const smartplayer::Countdown& c, bool awaitingGo, bool engineConnected, double warnSeconds,
                          double dangerSeconds);

// Uma linha por cue. `progress` so vai para a linha a tocar.
std::vector<ShowCueRow> makeRows(const smartplayer::Project& p, int playingIndex, int nextIndex, double progress);

} // namespace showmap
