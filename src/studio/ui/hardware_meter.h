#pragma once
// Medidor de som estilo "maquina de hardware": duas colunas verticais de 30 segmentos (L e R),
// escala em dB a esquerda e marcador de pico. Sem timers: quem o usa chama tick().

#include "smartplayer/core/meter.h"

#include <QRect>
#include <QWidget>

class HardwareMeter : public QWidget {
    Q_OBJECT
public:
    explicit HardwareMeter(QWidget* parent = nullptr);

    // Niveis lineares (0..1) do motor; lixo (NaN, negativos) e aceite e conta como silencio.
    void setLevels(double left, double right);
    // Avanca os dois modelos `dtSeconds` e repinta.
    void tick(double dtSeconds);
    void reset();

    // Canal 0 = L, 1 = R; indice 0 = segmento de baixo. Coordenadas do widget.
    QRect segmentRect(int channel, int index) const;
    const smartplayer::MeterModel& model(int channel) const { return model_[channel == 0 ? 0 : 1]; }

    QSize sizeHint() const override { return {92, 200}; }
    QSize minimumSizeHint() const override { return {80, 150}; }

protected:
    void paintEvent(QPaintEvent*) override;

private:
    struct Geometry {
        int plotBottom = 0;
        int step = 3;
        int gap = 1;
        int colW = 10;
        int x[2] = {0, 0};
    };
    Geometry geometry() const;

    smartplayer::MeterModel model_[2];
    double level_[2] = {0.0, 0.0};
};
