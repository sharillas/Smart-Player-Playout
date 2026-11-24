#pragma once
// Botão PANIC: pára tudo e deixa a saída preta. Um só clique, sem confirmação: numa emergência
// cada segundo conta. Só emite o sinal; quem o usa fala com o motor.

#include "ui/stage_button.h"

class PanicButton : public StageButton {
    Q_OBJECT
public:
    explicit PanicButton(QWidget* parent = nullptr);

signals:
    void panicRequested();
};
