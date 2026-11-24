#pragma once
// Faixa de tempo do modo Espetaculo: a cor e o preenchimento dizem o estado do cue
// (verde a tocar, ambar a acabar, vermelho a pulsar nos ultimos segundos, azul a espera de GO).
// O texto ja chega formatado (ui/show_mapping); aqui so se pinta.

#include "smartplayer/core/time_state.h"

#include <QString>
#include <QWidget>

struct TimeBandData {
    smartplayer::TimeState state = smartplayer::TimeState::Idle;
    QString label;  // "AGORA", "PAUSA", ...
    QString title;  // nome do cue
    QString time;   // "00:42"
    QString tenths; // ".3"
    double progress = 0.0; // 0..1 da parte ja decorrida
};

class TimeBand : public QWidget {
    Q_OBJECT
public:
    explicit TimeBand(QWidget* parent = nullptr);

    void setData(const TimeBandData& d);
    const TimeBandData& data() const { return data_; }

    // Fase do pulso: so avanca em Danger (1 ciclo por segundo).
    void tick(double dtSeconds);
    // 0..1; 0 fora de Danger e na fase 0.
    double pulse() const;

    QSize sizeHint() const override { return {680, 84}; }
    QSize minimumSizeHint() const override { return {240, 84}; }

protected:
    void paintEvent(QPaintEvent*) override;

private:
    TimeBandData data_;
    double phase_ = 0.0; // segundos dentro do ciclo do pulso
};
