#pragma once
// Estado visual do tempo restante (faixa de tempo do modo Espetaculo): decide a cor.
// Logica pura, partilhada pelo Studio e pelos testes.

#include "smartplayer/core/countdown.h"

namespace smartplayer {

enum class TimeState { Idle, Playing, Warn, Danger, Paused, Loading, AwaitingGo };

// awaitingGo (estado seguro) manda sobre tudo. Sem cue: Idle. Em loop infinito nunca
// avisa (o tempo da passagem recomeca sempre). Os limites sao inclusivos.
TimeState timeStateFor(const Countdown& c, bool awaitingGo, double warnSeconds, double dangerSeconds);

const char* timeStateName(TimeState s);

} // namespace smartplayer
