#pragma once
// Pagina do modo Espetaculo: o que o operador ve e carrega durante o show.
// So desenha e emite sinais; o MainWindow alimenta-a com o estado do motor e executa as acoes.
//
//   faixa de tempo (toda a largura)
//   playlist | PROGRAMA | medidores
//   forma de onda do cue a tocar
//   Agora / No fim deste cue          |  A seguir + GO, Pausa, Stop
//   linha de estado

#include <QString>
#include <QWidget>

class EndBehaviorBar;
class HardwareMeter;
class MediaCache;
class PanicButton;
class PreviewWidget;
class QLabel;
class ShowPlaylist;
class StageActionsBar;
class StageButton;
class TimeBand;
class WaveformView;

class ShowView : public QWidget {
    Q_OBJECT
public:
    explicit ShowView(MediaCache* media, QWidget* parent = nullptr);

    TimeBand* timeBand() const { return timeBand_; }
    ShowPlaylist* playlist() const { return playlist_; }
    PreviewWidget* preview() const { return preview_; }
    WaveformView* waveform() const { return waveform_; }
    HardwareMeter* meter() const { return meter_; }
    EndBehaviorBar* endBar() const { return endBar_; }
    StageActionsBar* actions() const { return actions_; }

    void setNext(const QString& title, const QString& duration); // cartao "A seguir"
    void setPaused(bool paused);                                 // o botao passa a "Retomar"
    void setControlsEnabled(bool enabled);                       // GO, Pausa, Stop e PANIC
    // Linha de estado em baixo; vazio = a amarelo ("sem dados").
    void setHealth(bool engineOk, const QString& output, const QString& audio, double fps, bool outputOk = true,
                   bool audioOk = true);

signals:
    void goRequested();
    void pauseRequested();
    void stopRequested();
    void leaveRequested(); // sair do modo Espetaculo (o MainWindow pede a confirmacao)
    void panicRequested(); // o PANIC ja foi confirmado (dois cliques)

private:
    MediaCache* media_ = nullptr; // reservado para as miniaturas do cartao "A seguir"
    TimeBand* timeBand_ = nullptr;
    ShowPlaylist* playlist_ = nullptr;
    PreviewWidget* preview_ = nullptr;
    WaveformView* waveform_ = nullptr;
    HardwareMeter* meter_ = nullptr;
    EndBehaviorBar* endBar_ = nullptr;
    StageActionsBar* actions_ = nullptr;
    StageButton* go_ = nullptr;
    StageButton* pause_ = nullptr;
    StageButton* stop_ = nullptr;
    PanicButton* panic_ = nullptr;
    QLabel* nextTitle_ = nullptr;
    QLabel* nextDuration_ = nullptr;
    QLabel* health_ = nullptr;
};
