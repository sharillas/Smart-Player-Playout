#pragma once
// Janela principal: player de playlist (estilo Mitti).
//
//   ┌──────────────── barra de transporte (play, anterior/seguinte, PANIC, tempo) ───────┐
//   │  Playlist (cues)   │  Preview (decorrido / restante)  │  Inspector da cue       │
//   │                    ├──────────────────────────────────┤                          │
//   │                    │  Forma de onda (In/Out, saltar)  │                          │
//   └────────────────────┴──────────────────────────────────┴──────────────────────────┘

#include "engine_client.h"
#include "media_cache.h"
#include "playlist_view.h"
#include "system_stats.h"
#include "update_checker.h"
#include "smartplayer/core/countdown.h"
#include "smartplayer/core/cue_end.h"
#include "smartplayer/core/project.h"

#include <QElapsedTimer>
#include <QMainWindow>
#include <QTimer>

#include <QPointer>
#include <QSet>

#include <deque>
#include <optional>
#include <string>

class OscServer;
namespace smartplayer::osc { struct Message; }
class UpdateDialog;
class CheckFileDialog;
class HardwareMeter;
class InspectorPanel;
class SideDrawer;
class PreviewWidget;
class QAction;
class QLabel;
class QSlider;
class QSplitter;
class QStackedWidget;
class ShowView;
class PanicButton;
class QMenu;
class QToolButton;
class WaveformView;

class MainWindow : public QMainWindow {
    Q_OBJECT
public:
    explicit MainWindow(QWidget* parent = nullptr);

protected:
    void closeEvent(QCloseEvent* event) override;

private:
    void buildUi();
    QWidget* buildTransportBar();
    void buildMenus();

    // Projecto
    void newProject();
    void openProject();
    bool saveProject();
    bool saveProjectAs();
    bool confirmDiscard();
    void loadFrom(const QString& path);
    void setProject(smartplayer::Project p, const QString& path);
    void markChanged();
    void pushToEngine();
    QString livePath() const;

    // Playlist
    void addMedia();
    void addFiles(int row, const QStringList& paths);
    void deleteCue(int index);
    void duplicateCue(int index);
    void moveCue(int from, int to);
    void replaceFile(int index);
    void onIconClicked(int index, CueIcon icon, const QPoint& globalPos);
    bool pickGotoTarget(int cueIndex, const QPoint& globalPos); // menu "Ir para"; true se escolheu
    void showCueMenu(int index, const QPoint& globalPos);
    void onCueEdited(const smartplayer::Cue& cue);
    void applyAnalysis(const QString& path); // grava loudness/pico medidos nas cues desse ficheiro
    void refreshPlaylist();
    void updateSelection();      // inspector + forma de onda da cue selecionada
    void fillWaveform(WaveformView* w, const smartplayer::Cue& q); // onda de uma cue (Preparar e Espetaculo)

    // Reprodução
    void playCue(int index, bool forceCut = false); // com SHIFT = corte
    void playPause();            // ESPAÇO
    void stopPlayback();
    void nextCue();
    void previousCue();
    void gotoRemaining(double seconds);
    void panic();                 // PANIC confirmado: para tudo, preto, recomeca do zero
    void updateCueBox();          // caixa do transporte: duracao fixa da cue + nome do ficheiro
    void rebuildOutputsInfo();    // menu Saidas: ecras e saidas (com check se estao ativos)
    void seekTo(double fileTime);
    void toggleLoopPlaylist();
    void setMasterVolume(double db);
    double playingMediaTime() const; // posição no ficheiro da cue no ar (-1 = nada)
    void thumbnailFromPlayhead();    // Ctrl+P / botão da câmara

    // Desfazer / refazer (Ctrl+Z / Ctrl+Shift+Z): instantâneos do projecto.
    void recordUndo();
    void clearUndo();
    void undo();
    void redo();
    void restoreSnapshot(const std::string& json);
    void updateUndoActions();

    // Tempo restante (preview e lista). A API de rede vive no motor.
    smartplayer::Countdown currentCountdown() const;

    // Pagina Espetaculo (o Show Mode): estado do motor e do projeto -> ecra, e as acoes do operador
    void refreshShowPage();                              // ~20x/s com o estado do motor
    void tickShowPage(const smartplayer::Countdown& c);  // ~25x/s: tempos, medidores, progresso
    void showGo();
    void showPause();
    void sendFade(bool hold);
    void endChoice(smartplayer::EndBehavior b);          // "No fim deste cue" do cue no ar
    void afterEndChange();

    // Show
    void applyPreferences();
    void sendEngineSettings();
    void sendApiReload();
    void setShowMode(bool on);
    void openOutputs();
    void openCheckFile();
    void openOptimize();

    // Motor
    void startEngine();
    void stopEngine();
    // Espera pela resposta do motor (max. 5 s) sem bloquear a interface. Devolve false so se o motor
    // RECUSOU o comando (erro em *refusedError); timeout ou desligacao contam como feito.
    bool sendAndWait(const smartplayer::protocol::Command& c, bool disconnectIsOk, QString* refusedError);
    bool shutdownEngine(QString* error); // grava a marca "saida intencional" e para o motor
    void syncStartupConfig();            // startup.json: politica + ultimo projeto (para o arranque do PC)
    void updateResumeBanner();
    void restartEngine(); // reinicia e retoma o show (ex. outra placa gráfica)
    void onEngineConnection(bool connected);
    void onEngineStatus();

    // Definições e atualizações
    void openSettings(int tab = 0);
    void checkForUpdates(bool userInitiated);
    void onUpdateAvailable(const UpdateInfo& info);
    void showUpdateDialog();
    void installUpdate(const QString& installerPath, bool ask = true);
    void setUpdateLabel(const QString& html);

    void updateTitle();
    void updateEditingEnabled();
    int selectedCue() const;

    EngineClient* engine_ = nullptr;
    QWidget* resumeBanner_ = nullptr; // faixa "estado seguro": Retomar / Descartar
    QLabel* resumeLabel_ = nullptr;
    UpdateChecker* updater_ = nullptr;
    MediaCache* media_ = nullptr;
    bool updateCheckIsManual_ = false;
    std::optional<UpdateInfo> availableUpdate_; // última versão nova encontrada
    QString readyInstaller_;                    // instalador já descarregado e verificado
    bool downloading_ = false;
    QSet<QString> promptedVersions_;            // janela automática: uma vez por versão
    QPointer<UpdateDialog> updateDialog_;
    QLabel* updateLabel_ = nullptr;             // rodapé: "Versão X disponível — ver novidades"
    QTimer updateTimer_;                        // procura de 30 em 30 minutos

    smartplayer::Project project_;
    QString projectPath_;
    bool dirty_ = false;
    bool showMode_ = false;
    bool adoptedEngineProject_ = false;
    int playingCue_ = -1;
    QTimer pushTimer_;
    QTimer uiTimer_; // tempos no ecrã a ~25 fps (interpolados entre estados do motor)

    std::deque<std::string> undoStack_;
    std::deque<std::string> redoStack_;
    std::string undoBase_;
    QElapsedTimer lastUndoPush_;
    bool restoring_ = false;

    smartplayer::Countdown countdown_;
    QElapsedTimer countdownClock_;
    double statusMediaTime_ = 0.0; // posição no ficheiro no último estado

    QStackedWidget* pages_ = nullptr; // 0 = Preparar, 1 = Espetaculo
    ShowView* showView_ = nullptr;
    QToolButton* showToggle_ = nullptr;
    bool showRowsDirty_ = true;     // projeto mudou: refazer as linhas da playlist do Espetaculo
    int showRowsPlaying_ = -2;
    int showRowsNext_ = -2;
    int showWaveformCue_ = -2;
    double quickFadeSeconds_ = 3.0; // copias das preferencias (evitam ler o registo 25x/s)
    double warnSeconds_ = 30.0;
    double dangerSeconds_ = 10.0;

    QSplitter* mainSplit_ = nullptr;
    QSplitter* centerSplit_ = nullptr;
    PlaylistView* playlist_ = nullptr;
    PreviewWidget* preview_ = nullptr;
    WaveformView* waveform_ = nullptr;
    InspectorPanel* inspector_ = nullptr;
    SideDrawer* inspectorDrawer_ = nullptr; // aba lateral "Cue settings" que guarda o Inspector
    QAction* inspectorAction_ = nullptr;

    QToolButton* playBtn_ = nullptr;
    QToolButton* loopBtn_ = nullptr;
    QLabel* timecode_ = nullptr;
    QLabel* cueLabel_ = nullptr;
    QSlider* master_ = nullptr;
    QLabel* masterLabel_ = nullptr;
    HardwareMeter* meter_ = nullptr;
    QToolButton* testBtn_ = nullptr;
    PanicButton* panicBtn_ = nullptr;
    QAction* testCardAction_ = nullptr;
    QMenu* outputsMenu_ = nullptr;
    QAction* outputsInfoAnchor_ = nullptr; // as linhas dinamicas entram antes deste separador
    QList<QAction*> outputsInfoActions_;
    bool startFromZero_ = false; // depois do PANIC: o "a seguir" e a primeira cue
    QLabel* engineLabel_ = nullptr;
    QLabel* infoLabel_ = nullptr;
    QLabel* perfLabel_ = nullptr; // CPU, RAM, VRAM e fps (discreto, no rodapé)
    QTimer perfTimer_;
    SystemStats sysStats_;
    void updatePerf();

    // OSC (Bitfocus Companion, protocolo do Mitti)
    void applyOsc();
    void onOscMessage(const smartplayer::osc::Message& m);
    void sendOscState(bool force);
    QString cueOscId(int index) const;      // ID que o Companion vê: o ID escrito ou o número
    int cueByOscId(const QString& id) const;
    void showOscHelp();
    OscServer* osc_ = nullptr;
    QTimer oscTimer_;
    QString oscPlaylistSignature_;
    QAction* showModeAction_ = nullptr;
    QAction* undoAction_ = nullptr;
    QAction* redoAction_ = nullptr;
    QAction* loopAction_ = nullptr;
    QList<QWidget*> editWidgets_;
    QPointer<CheckFileDialog> checkDialog_;
    QList<QAction*> editActions_;
};
