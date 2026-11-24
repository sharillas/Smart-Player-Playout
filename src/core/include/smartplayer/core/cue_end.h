#pragma once
// O que o cue faz no fim, como escolha unica (Seguir, Loop, Manter, Limpar, Ir para).
// O motor continua a ler os campos de sempre (playCount, pauseAtEnd, clearAtEnd,
// gotoCue); esta camada garante que o Studio guarda exatamente uma opcao.

#include "smartplayer/core/project.h"

#include <string>

namespace smartplayer {

enum class EndBehavior { Follow, Loop, Hold, Clear, GoTo };

// Precedencia para projetos antigos com varias opcoes:
// Loop (playCount == 0) > Hold (pauseAtEnd) > Clear (clearAtEnd) > GoTo (gotoCue) > Follow.
EndBehavior endBehaviorOf(const Cue& c);

// Repoe tudo ao valor por omissao e aplica `b`. GoTo sem id fica em Follow.
void setEndBehavior(Cue& c, EndBehavior b, const std::string& gotoCue = {});

// Clique do operador: tocar na opcao ativa volta a Follow; Follow sobre Follow nao
// altera nada (nao apaga um playCount N>1 antigo).
void applyEndChoice(Cue& c, EndBehavior clicked, const std::string& gotoCue = {});

} // namespace smartplayer
