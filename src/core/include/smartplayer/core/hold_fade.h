#pragma once
// Curva do "fade out e manter": o som desce a zero em `seconds` e a imagem fica
// parada. O motor avanca o relogio real; aqui so ha a matematica (testavel).

namespace smartplayer {

struct HoldFade {
    bool active = false;
    double seconds = 0.0;
    double elapsed = 0.0;

    // Duracao <= 0 ou nao finita: acaba logo (som a zero).
    void begin(double fadeSeconds);
    // dt negativo ou nao finito conta como 0; so anda se estiver ativo.
    void advance(double dtSeconds);
    void cancel();
    // Linear (como os fades dos cues): 1 -> 0. Sem fade ativo devolve 1.
    double gain() const;
    bool finished() const;
};

} // namespace smartplayer
