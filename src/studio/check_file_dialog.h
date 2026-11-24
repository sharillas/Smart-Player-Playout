#pragma once
// "Check file": o operador larga (ou escolhe) um ficheiro e a janela diz, em verde/amarelo/vermelho,
// se vai tocar bem NESTE computador, porque, e que formato otimizado convinha. Sem linha de comandos.
// O trabalho pesado (analise, teste de descodificacao, disco) corre em segundo plano e nunca bloqueia a janela.

#include "smartplayer/media/check_service.h"

#include <QDialog>
#include <QObject>

class QLabel;
class QProgressBar;
class QPushButton;
class QTextBrowser;

// Ponte unica e permanente entre a tarefa em segundo plano e as janelas: a tarefa nunca fala com uma
// janela que pode ja ter sido fechada (as janelas filtram pelo numero da tarefa).
class CheckBridge : public QObject {
    Q_OBJECT
public:
    static CheckBridge& instance();
signals:
    void stage(quint64 job, int stage);
    void finished(quint64 job, const smartplayer::CheckResult& result);
};

class CheckFileDialog : public QDialog {
    Q_OBJECT
public:
    CheckFileDialog(int canvasWidth, int canvasHeight, QWidget* parent = nullptr);

    void checkPath(const QString& path);
    bool busy() const { return job_ != 0; }

protected:
    void dragEnterEvent(QDragEnterEvent* event) override;
    void dropEvent(QDropEvent* event) override;

private:
    void chooseFile();
    void onStage(quint64 job, int stage);
    void onFinished(quint64 job, const smartplayer::CheckResult& result);

    int canvasWidth_, canvasHeight_;
    quint64 job_ = 0; // 0 = nada a correr
    QLabel* hint_ = nullptr;
    QLabel* fileName_ = nullptr;
    QLabel* status_ = nullptr;
    QProgressBar* bar_ = nullptr;
    QTextBrowser* report_ = nullptr;
    QPushButton* choose_ = nullptr;
};
