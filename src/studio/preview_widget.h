#pragma once
// Preview do que está no ar (lido da memória partilhada escrita pelo motor),
// como no Mitti: imagem grande, tempo decorrido em cima à esquerda e tempo que
// falta em cima à direita.

#include <QElapsedTimer>
#include <QImage>
#include <QTimer>
#include <QWidget>

class PreviewWidget : public QWidget {
    Q_OBJECT
public:
    explicit PreviewWidget(QWidget* parent = nullptr);
    ~PreviewWidget() override;

    void setCanvasSize(int w, int h);
    void setFps(double fps) { fps_ = fps; }  // ritmo da saída (motor, segue o ecrã)
    void setMediaFps(double fps) {           // fps do vídeo no ar (0 = nada/imagem fixa)
        if (fps == mediaFps_) return;
        mediaFps_ = fps;
        update();
    }
    // Textos dos cantos ("" = escondido) e cor do tempo que falta.
    void setRemaining(const QString& remaining, const QColor& color); // so o tempo que falta (vazio = nada)

signals:
    void doubleClicked();

protected:
    void paintEvent(QPaintEvent* e) override;
    void mouseDoubleClickEvent(QMouseEvent*) override { emit doubleClicked(); }

private:
    void poll();
    bool openMapping();
    QRectF canvasRect() const;

    void* mapping_ = nullptr;
    const unsigned char* block_ = nullptr;
    QTimer timer_;
    QElapsedTimer lastFrame_;
    QElapsedTimer lastOpenAttempt_;
    quint64 lastFrameNumber_ = 0;
    QImage frame_;
    bool live_ = false;

    int canvasW_ = 1920;
    int canvasH_ = 1080;
    double fps_ = 0.0;
    double mediaFps_ = 0.0;
    QString remaining_;
    QColor remainingColor_ = Qt::white;
};
