#pragma once
// Tema do Studio: todas as cores, raios e tipos de letra num so sitio. Nenhum widget
// escolhe cores por conta propria; pedem-nas aqui (trocar a cor da marca = mudar accent()).

#include "smartplayer/core/time_state.h"

#include <QColor>
#include <QFont>
#include <QString>

class QApplication;

namespace theme {

inline constexpr int kRadius = 8;
inline constexpr int kRadiusSmall = 6;

inline QColor bg() { return QColor(0x0b0e14); }
inline QColor panel() { return QColor(0x131822); }
inline QColor line() { return QColor(0x232b3a); }
inline QColor text() { return QColor(0xe6eaf0); }
inline QColor textDim() { return QColor(0x8b97a8); }
inline QColor textMuted() { return QColor(0x6b7788); }
inline QColor accent() { return QColor(0x38bdf8); }
inline QColor accentDim() { return QColor(0x0f3347); }
inline QColor ok() { return QColor(0x3ddc84); }
inline QColor warn() { return QColor(0xf5b73d); }
inline QColor danger() { return QColor(0xff5a52); }
inline QColor programTag() { return QColor(0xc0392b); }
inline QColor meterOff() { return QColor(0x1a2230); }

// Faixa de tempo: fundo, parte ja decorrida e cor do texto por estado.
QColor stateBand(smartplayer::TimeState s);
QColor stateFill(smartplayer::TimeState s);
QColor stateText(smartplayer::TimeState s);

// Segoe UI (os digitos ja tem largura fixa).
QFont font(int pixelSize, bool medium = false);

// Regras so para os botoes de palco, dicas e barras de scroll (os dialogos ficam para a fase 4).
QString styleSheet();

// Estilo Fusion, paleta escura e a folha de estilo acima.
void apply(QApplication& app);

} // namespace theme
