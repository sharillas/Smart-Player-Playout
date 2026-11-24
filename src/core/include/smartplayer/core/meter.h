#pragma once
// Medidores de nivel "de hardware": escala em dB, zonas de cor e balistica (ataque
// instantaneo, queda lenta e marcador de pico que fica um instante). Logica pura:
// o Studio so desenha o resultado.

namespace smartplayer {

inline constexpr int kMeterSegments = 30;       // segmentos de 2 dB, de -60 a 0 dBFS
inline constexpr double kMeterFloorDb = -60.0;

// Nivel linear (0..1) em dB, limitado a [kMeterFloorDb, 0]. Zero, negativo, NaN
// ou infinito contam como silencio.
double levelToDb(double linear);

// Segmentos acesos para um nivel em dB: clamp(floor((db + 60) / 2), 0, 30).
// Acendem os segmentos 0..n-1 (0 = o de baixo).
int litSegments(double db);

enum class MeterZone { Green, Amber, Red };
// 0..20 verde (ate -18 dB), 21..26 ambar (ate -6 dB), 27..29 vermelho.
MeterZone zoneForSegment(int index);

struct MeterModel {
    double holdSeconds = 1.0;          // o pico fica retido este tempo
    double releaseDbPerSecond = 40.0;  // queda do nivel
    double peakFallDbPerSecond = 30.0; // queda do pico depois da retencao
    double levelDb = kMeterFloorDb;    // o que se mostra (ataque instantaneo)
    double peakDb = kMeterFloorDb;
    double sincePeak = 0.0;

    // `linear` = pico recente enviado pelo motor; dt invalido conta como 0.
    void update(double linear, double dtSeconds);
    void reset();
    int lit() const;         // segmentos acesos do nivel
    int peakSegment() const; // segmento do marcador de pico (-1 = nenhum)
};

} // namespace smartplayer
