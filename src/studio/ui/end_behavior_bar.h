#pragma once
// "No fim deste cue": escolha unica entre Seguir, Loop infinito, Manter ultimo frame,
// Limpar para preto e Ir para... O estado visual so muda por setBehavior (o motor e a
// verdade): um clique apenas pede a mudanca por sinal.

#include "smartplayer/core/cue_end.h"

#include <QPoint>
#include <QString>
#include <QWidget>

class QLabel;
class StageButton;

class EndBehaviorBar : public QWidget {
    Q_OBJECT
public:
    explicit EndBehaviorBar(QWidget* parent = nullptr);

    // So o botao de `b` fica ativo; com GoTo e destino, o texto passa a "Ir para <destino>".
    void setBehavior(smartplayer::EndBehavior b, const QString& gotoTarget = {});
    void setEnabledForCue(bool enabled);

signals:
    void chosen(smartplayer::EndBehavior clicked);
    void gotoRequested(const QPoint& globalPos); // o chamador abre o seletor de cue

private:
    void syncChecked();

    QLabel* caption_ = nullptr;
    StageButton* buttons_[5] = {};
    smartplayer::EndBehavior current_ = smartplayer::EndBehavior::Follow;
};
