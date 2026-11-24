#include "main_window.h"

#include "app_info.h"
#include "osc_server.h"
#include "inspector_panel.h"
#include "ui/hardware_meter.h"
#include "ui/panic_button.h"
#include "outputs_dialog.h"
#include "prefs.h"
#include "preview_widget.h"
#include "settings_dialog.h"
#include "show_view.h"
#include "ui/end_behavior_bar.h"
#include "ui/show_mapping.h"
#include "ui/show_playlist.h"
#include "ui/side_drawer.h"
#include "ui/stage_actions_bar.h"
#include "ui/time_band.h"
#include "update_dialog.h"
#include "waveform_view.h"
#include "smartplayer/core/outputs_overview.h"
#include "smartplayer/core/paths.h"
#include "smartplayer/core/startup.h"

#include <QAction>
#include <QApplication>
#include <QClipboard>
#include <QCloseEvent>
#include <QDesktopServices>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QEventLoop>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QLabel>
#include <QMenu>
#include <QMenuBar>
#ifdef SMARTPLAYER_HAVE_MEDIA_CHECK
#include "check_file_dialog.h"
#include "optimize_dialog.h"
#endif
#include <QMessageBox>
#include <QPainter>
#include <QProcess>
#include <QProgressDialog>
#include <QPushButton>
#include <QSettings>
#include <QSignalBlocker>
#include <QSlider>
#include <QSplitter>
#include <QStackedWidget>
#include <QStatusBar>
#include <QStyle>
#include <QToolButton>
#include <QUrl>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <functional>
#include <memory>

#ifdef Q_OS_WIN
#include "displays.h" // a mesma detecao de ecras que o motor usa
#endif

using namespace smartplayer;

namespace {

QString qs(const std::string& s) { return QString::fromStdString(s); }
std::string ss(const QString& s) { return s.toStdString(); }

constexpr std::size_t kMaxUndo = 100;
const QColor kBlue(42, 160, 255);

// Mantem `child` no centro horizontal e vertical de `bar`; se faltar largura, nunca passa por cima dos botoes
// da esquerda (`minLeft` diz onde acabam).
class CenterFilter : public QObject {
public:
    CenterFilter(QWidget* bar, QWidget* child, std::function<int()> minLeft)
        : QObject(bar), bar_(bar), child_(child), minLeft_(std::move(minLeft)) {}
    bool eventFilter(QObject* o, QEvent* e) override {
        if (o == bar_ && (e->type() == QEvent::Resize || e->type() == QEvent::Show || e->type() == QEvent::LayoutRequest)) {
            const int x = std::max((bar_->width() - child_->width()) / 2, minLeft_());
            child_->move(x, (bar_->height() - child_->height()) / 2);
            child_->raise();
        }
        return QObject::eventFilter(o, e);
    }

private:
    QWidget* bar_;
    QWidget* child_;
    std::function<int()> minLeft_;
};

QIcon cueIcon(CueIcon kind) {
    QPixmap pm(48, 48);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    paintCueIcon(&p, QRectF(4, 4, 40, 40), kind, true);
    return QIcon(pm);
}

// Ícones da barra de transporte, desenhados em cor clara (os do sistema ficam pretos no tema escuro).
enum class TIcon { Play, Pause, Stop, Prev, Next };
QIcon transportIcon(TIcon kind, const QColor& color) {
    QPixmap pm(64, 64);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(Qt::NoPen);
    p.setBrush(color);
    switch (kind) {
    case TIcon::Play:
        p.drawPolygon(QPolygonF({QPointF(18, 10), QPointF(54, 32), QPointF(18, 54)}));
        break;
    case TIcon::Pause:
        p.drawRoundedRect(QRectF(15, 10, 12, 44), 2, 2);
        p.drawRoundedRect(QRectF(37, 10, 12, 44), 2, 2);
        break;
    case TIcon::Stop:
        p.drawRoundedRect(QRectF(13, 13, 38, 38), 3, 3);
        break;
    case TIcon::Prev:
        p.drawRect(QRectF(10, 14, 6, 36));
        p.drawPolygon(QPolygonF({QPointF(36, 14), QPointF(16, 32), QPointF(36, 50)}));
        p.drawPolygon(QPolygonF({QPointF(56, 14), QPointF(36, 32), QPointF(56, 50)}));
        break;
    case TIcon::Next:
        p.drawRect(QRectF(48, 14, 6, 36));
        p.drawPolygon(QPolygonF({QPointF(8, 14), QPointF(28, 32), QPointF(8, 50)}));
        p.drawPolygon(QPolygonF({QPointF(28, 14), QPointF(48, 32), QPointF(28, 50)}));
        break;
    }
    return QIcon(pm);
}

const QColor kIconLight(225, 225, 225);

bool isImageFile(const QString& path) {
    static const QStringList ext = {QStringLiteral("png"), QStringLiteral("jpg"), QStringLiteral("jpeg"),
                                    QStringLiteral("bmp"), QStringLiteral("tif"), QStringLiteral("tiff"),
                                    QStringLiteral("gif"), QStringLiteral("webp"), QStringLiteral("tga"),
                                    QStringLiteral("exr"), QStringLiteral("dpx")};
    return ext.contains(QFileInfo(path).suffix().toLower());
}

} // namespace

MainWindow::MainWindow(QWidget* parent) : QMainWindow(parent) {
    engine_ = new EngineClient(this);
    connect(engine_, &EngineClient::connectionChanged, this, &MainWindow::onEngineConnection);
    connect(engine_, &EngineClient::statusUpdated, this, &MainWindow::onEngineStatus);

    media_ = new MediaCache(this);
    connect(media_, &MediaCache::updated, this, [this](const QString&) {
        playlist_->refresh();
        updateSelection();
        showRowsDirty_ = true;
    });
    connect(media_, &MediaCache::audioAnalyzed, this, &MainWindow::applyAnalysis);

    updater_ = new UpdateChecker(this);
    connect(updater_, &UpdateChecker::updateAvailable, this, &MainWindow::onUpdateAvailable);
    connect(updater_, &UpdateChecker::upToDate, this, [this](const QString& latest) {
        if (!updateCheckIsManual_) return;
        QMessageBox::information(this, tr("Updates"),
                                 latest.isEmpty() ? tr("No releases have been published yet.")
                                                  : tr("Smart Player is up to date (version %1).").arg(appinfo::kVersion));
    });
    connect(updater_, &UpdateChecker::checkFailed, this, [this](const QString& err) {
        if (updateCheckIsManual_) QMessageBox::warning(this, tr("Updates"), err);
    });
    connect(updater_, &UpdateChecker::downloadProgress, this, [this](qint64 rec, qint64 total) {
        if (updateDialog_) updateDialog_->setProgress(rec, total);
        if (total > 0 && availableUpdate_)
            setUpdateLabel(tr("Downloading Smart Player %1... %2%").arg(availableUpdate_->version).arg(rec * 100 / total));
    });
    connect(updater_, &UpdateChecker::downloadFailed, this, [this](const QString& err) {
        downloading_ = false;
        if (updateDialog_) updateDialog_->setFailed(err);
        if (availableUpdate_)
            setUpdateLabel(tr("Version %1 available — <a href=\"#\">see what's new</a>").arg(availableUpdate_->version));
    });
    connect(updater_, &UpdateChecker::downloadReady, this, [this](const QString& path) {
        downloading_ = false;
        readyInstaller_ = path;
        if (updateDialog_) updateDialog_->setReady();
        if (availableUpdate_)
            setUpdateLabel(tr("Version %1 ready — <a href=\"#\">restart and install</a>").arg(availableUpdate_->version));
    });
    // Enquanto o Studio está aberto, procura de 30 em 30 minutos (se a opção estiver ligada).
    updateTimer_.setInterval(30 * 60 * 1000);
    connect(&updateTimer_, &QTimer::timeout, this, [this] {
        if (SettingsDialog::checkUpdatesOnStartup() && !downloading_ && readyInstaller_.isEmpty()) checkForUpdates(false);
    });
    updateTimer_.start();

    // Alterações ao projecto chegam ao motor agrupadas (no máximo ~12x/s; os pedidos de
    // carregamento são coalescidos: só segue o mais recente).
    pushTimer_.setSingleShot(true);
    pushTimer_.setInterval(80);
    connect(&pushTimer_, &QTimer::timeout, this, &MainWindow::pushToEngine);

    // Countdown: o servidor web responde com o estado interpolado no momento do pedido.
    osc_ = new OscServer(this);
    connect(osc_, &OscServer::messageReceived, this, &MainWindow::onOscMessage);
    oscTimer_.setInterval(100); // tempo que falta para o Companion, 10×/s
    connect(&oscTimer_, &QTimer::timeout, this, [this] { sendOscState(false); });

    countdownClock_.start();

    // Tempos no ecrã (preview, código de tempo, cabeça de leitura) a ~25 fps.
    uiTimer_.setInterval(40);
    connect(&uiTimer_, &QTimer::timeout, this, [this] {
        meter_->tick(0.040);
        const Countdown c = currentCountdown();
        const int idx = playingCue_;
        const Cue* q = idx >= 0 && idx < static_cast<int>(project_.cues.size()) ? &project_.cues[static_cast<std::size_t>(idx)] : nullptr;
        const double fps = q ? std::max(1.0, media_->info(qs(q->path)).fps) : 25.0;
        if (c.active) {
            const QString rem = QStringLiteral("-") + formatTimecode(c.remaining, fps);
            QColor col = Qt::white;
            if (c.running && c.remaining <= prefs::countdownDangerSeconds()) col = QColor(255, 70, 60);
            else if (c.running && c.remaining <= prefs::countdownWarnSeconds()) col = QColor(255, 170, 0);
            preview_->setRemaining(rem, col);
        } else {
            preview_->setRemaining(QString(), Qt::white);
        }
        updateCueBox();
        // Cabeça de leitura na forma de onda (só se a cue selecionada for a que está no ar).
        const double head = q && selectedCue() == idx && c.active ? playingMediaTime() : -1.0;
        waveform_->setPlayhead(head);
        inspector_->setPlayhead(head);
        if (q && c.active && c.duration > 0.0) playlist_->setPlaying(idx, std::clamp(c.elapsed / c.duration, 0.0, 1.0), qs(c.state));
        tickShowPage(c);
    });
    uiTimer_.start();

    buildUi();
    buildMenus();

    project_ = Project::makeDefault();
    project_.name = ss(tr("Untitled"));
    clearUndo();
    refreshPlaylist();

    resize(1440, 900);
    const QSettings st;
    restoreGeometry(st.value(QStringLiteral("ui/geometry")).toByteArray());
    inspectorDrawer_->setOpenWidth(st.value(QStringLiteral("ui/inspectorWidth"), 340).toInt());
    inspectorDrawer_->setOpen(st.value(QStringLiteral("ui/inspectorOpen"), true).toBool(), false);
    mainSplit_->restoreState(st.value(QStringLiteral("ui/playerSplit")).toByteArray());
    centerSplit_->restoreState(st.value(QStringLiteral("ui/centerSplit")).toByteArray());

    applyPreferences();

    // Arranque: se o motor já estiver a tocar um show, o Studio adota-o (onEngineStatus).
    // Senão, abre o último projeto e, se pedido, arranca o motor.
    QTimer::singleShot(1500, this, [this] {
        if (adoptedEngineProject_ && !projectPath_.isEmpty()) return;
        const QString last = QSettings().value(QStringLiteral("lastProject")).toString();
        if (!engine_->hasStatus() && prefs::openLastProject() && !last.isEmpty() && QFileInfo::exists(last) && !dirty_)
            loadFrom(last);
        if (!engine_->isConnected() && prefs::autoStartEngine()) startEngine();
    });

    // Verificação automática pouco depois de arrancar (sem incomodar se falhar).
    if (SettingsDialog::checkUpdatesOnStartup())
        QTimer::singleShot(4000, this, [this] { checkForUpdates(false); });
}


// ------------------------------------------------------------------ UI

QWidget* MainWindow::buildTransportBar() {
    auto* bar = new QWidget(this);
    bar->setObjectName(QStringLiteral("transport"));
    // Botoes ao estilo do PANIC: cor suave por funcao, icones claros; so o play e bem vivo.
    bar->setStyleSheet(QStringLiteral(
        "#transport { background: #1d1d1d; border-bottom: 1px solid #111; }"
        "QToolButton { border-radius: 6px; padding: 2px; }"
        "QToolButton:hover { background: #333; }"
        "QToolButton:checked { background: #1d3d5c; }"
        "QToolButton[tone=\"play\"] { background: #2f9e63; border: 1px solid #46c485; min-width: 58px; min-height: 36px; }"
        "QToolButton[tone=\"play\"]:hover { background: #38b573; }"
        "QToolButton[tone=\"play\"]:pressed { background: #27855a; }"
        "QToolButton[tone=\"stop\"] { background: #3b3418; border: 1px solid #7d6c26; min-width: 44px; min-height: 36px; }"
        "QToolButton[tone=\"stop\"]:hover { background: #4b4220; }"
        "QToolButton[tone=\"stop\"]:pressed { background: #5a4f26; }"
        "QToolButton[tone=\"nav\"] { background: #17314b; border: 1px solid #2b5f91; min-width: 44px; min-height: 36px; }"
        "QToolButton[tone=\"nav\"]:hover { background: #1d3d5c; }"
        "QToolButton[tone=\"nav\"]:pressed { background: #26507a; }"
        "QToolButton[tone=\"loop\"] { background: #3d2a14; border: 1px solid #8f5e24; min-width: 44px; min-height: 36px; }"
        "QToolButton[tone=\"loop\"]:hover { background: #4d3418; }"
        "QToolButton[tone=\"loop\"]:checked { background: #8a5518; border: 1px solid #e0993a; }"));
    auto* l = new QHBoxLayout(bar);
    l->setContentsMargins(8, 6, 8, 6);
    l->setSpacing(6);
    auto button = [&](const QIcon& icon, const QString& tip, int size, const char* tone, auto slot) {
        auto* b = new QToolButton(bar);
        b->setIcon(icon);
        b->setIconSize(QSize(size, size));
        b->setToolTip(tip);
        b->setProperty("tone", QString::fromLatin1(tone));
        connect(b, &QToolButton::clicked, this, slot);
        l->addWidget(b);
        return b;
    };
    playBtn_ = button(transportIcon(TIcon::Play, kIconLight), tr("Play / pause (Space)"), 30, "play", [this] { playPause(); });
    button(transportIcon(TIcon::Stop, kIconLight), tr("Stop (Esc)"), 22, "stop", [this] { stopPlayback(); });
    l->addSpacing(6);
    button(transportIcon(TIcon::Prev, kIconLight), tr("Previous cue (Ctrl+Left)"), 22, "nav", [this] { previousCue(); });
    button(transportIcon(TIcon::Next, kIconLight), tr("Next cue (Ctrl+Right)"), 22, "nav", [this] { nextCue(); });
    loopBtn_ = button(cueIcon(CueIcon::Loop), tr("Loop the playlist (Ctrl+R)"), 22, "loop", [this] { toggleLoopPlaylist(); });
    loopBtn_->setCheckable(true);
    l->addSpacing(10);
    panicBtn_ = new PanicButton(bar);
    panicBtn_->setFixedHeight(36);
    panicBtn_->setMinimumWidth(96);
    panicBtn_->setStyleSheet(QStringLiteral("font-size: 13px; padding: 0 10px;"));
    connect(panicBtn_, &PanicButton::panicRequested, this, &MainWindow::panic);
    l->addWidget(panicBtn_);
    l->addSpacing(10);
    auto* tcBox = new QWidget(bar);
    tcBox->setStyleSheet(QStringLiteral("background: #101010; border: 1px solid #333; border-radius: 4px;"));
    auto* tcl = new QVBoxLayout(tcBox);
    tcl->setContentsMargins(12, 2, 12, 2);
    tcl->setSpacing(0);
    timecode_ = new QLabel(QStringLiteral("--:--:--:--"), tcBox);
    QFont tf(QStringLiteral("Consolas"));
    tf.setStyleHint(QFont::Monospace);
    tf.setPixelSize(26);
    tf.setBold(true);
    timecode_->setFont(tf);
    timecode_->setAlignment(Qt::AlignHCenter);
    timecode_->setStyleSheet(QStringLiteral("border: none; color: #e6eaf0;"));
    cueLabel_ = new QLabel(tcBox);
    cueLabel_->setStyleSheet(QStringLiteral("border: none; color: #8aa; font-size: 10px;"));
    cueLabel_->setFixedWidth(280);
    cueLabel_->setAlignment(Qt::AlignHCenter);
    tcl->addWidget(timecode_);
    tcl->addWidget(cueLabel_);
    // A caixa fica no centro da janela (nao no que sobra entre os botoes): fora do layout, posta pelo filtro.
    tcBox->setFixedWidth(310);
    tcBox->adjustSize();
    bar->installEventFilter(new CenterFilter(bar, tcBox, [this] { return panicBtn_ ? panicBtn_->geometry().right() + 12 : 0; }));
    l->addStretch();

    // Volume geral + medidor.
    auto* volIcon = new QLabel(bar);
    volIcon->setPixmap(cueIcon(CueIcon::Audio).pixmap(18, 18));
    l->addWidget(volIcon);
    master_ = new QSlider(Qt::Horizontal, bar);
    master_->setRange(-600, 120);
    master_->setFixedWidth(130);
    master_->setToolTip(tr("Master volume"));
    masterLabel_ = new QLabel(QStringLiteral("0.0 dB"), bar);
    masterLabel_->setMinimumWidth(56);
    connect(master_, &QSlider::valueChanged, this, [this](int v) { setMasterVolume(v / 10.0); });
    l->addWidget(master_);
    l->addWidget(masterLabel_);
    l->addSpacing(10);
    testBtn_ = new QToolButton(bar);
    testBtn_->setText(tr("Test card"));
    testBtn_->setCheckable(true);
    connect(testBtn_, &QToolButton::toggled, this, [this](bool on) {
        protocol::Command c;
        c.type = protocol::CommandType::SetTestCard;
        c.on = on;
        engine_->send(c);
    });
    l->addWidget(testBtn_);
    auto* outputsBtn = new QToolButton(bar);
    outputsBtn->setText(tr("Outputs..."));
    connect(outputsBtn, &QToolButton::clicked, this, &MainWindow::openOutputs);
    l->addWidget(outputsBtn);
    editWidgets_ << outputsBtn;
#ifdef SMARTPLAYER_HAVE_MEDIA_CHECK
    // Verificar se um ficheiro toca bem neste computador (so a preparar: o teste usa CPU).
    auto* checkBtn = new QToolButton(bar);
    checkBtn->setText(tr("Check file..."));
    checkBtn->setToolTip(tr("Test whether a video, image or audio file will play well on this computer"));
    connect(checkBtn, &QToolButton::clicked, this, &MainWindow::openCheckFile);
    l->addWidget(checkBtn);
    editWidgets_ << checkBtn;
    // Converter os videos que esta maquina nao toca bem (so a preparar: a conversao usa CPU e disco).
    auto* optimizeBtn = new QToolButton(bar);
    optimizeBtn->setText(tr("Optimize video..."));
    optimizeBtn->setToolTip(tr("Convert the videos of this project that play poorly into a format that plays smoothly"));
    connect(optimizeBtn, &QToolButton::clicked, this, &MainWindow::openOptimize);
    l->addWidget(optimizeBtn);
    editWidgets_ << optimizeBtn;
#endif
    return bar;
}

void MainWindow::buildUi() {
    playlist_ = new PlaylistView(media_, this);
    connect(playlist_, &QListWidget::currentRowChanged, this, [this](int) { updateSelection(); });
    connect(playlist_, &PlaylistView::playRequested, this, [this](int i) { playCue(i); });
    connect(playlist_, &PlaylistView::iconClicked, this, &MainWindow::onIconClicked);
    connect(playlist_, &PlaylistView::filesDropped, this, &MainWindow::addFiles);
    connect(playlist_, &PlaylistView::cueMoved, this, &MainWindow::moveCue);
    connect(playlist_, &PlaylistView::deleteRequested, this, &MainWindow::deleteCue);
    connect(playlist_, &PlaylistView::contextMenuRequested, this, &MainWindow::showCueMenu);
    connect(playlist_, &PlaylistView::thumbnailRequested, this, [this](int) { thumbnailFromPlayhead(); });
    connect(playlist_, &PlaylistView::spacePressed, this, &MainWindow::playPause);

    preview_ = new PreviewWidget(this);
    waveform_ = new WaveformView(this);
    connect(waveform_, &WaveformView::seekRequested, this, [this](double t, bool) { seekTo(t); });
    connect(waveform_, &WaveformView::inOutChanged, this, [this](double in, double out, bool finished) {
        const int i = selectedCue();
        if (i < 0 || showMode_) return;
        Cue& q = project_.cues[static_cast<std::size_t>(i)];
        q.inPoint = in;
        q.outPoint = out;
        q.clamp();
        playlist_->refresh();
        if (finished) {
            markChanged();
            updateSelection();
        }
    });
    inspector_ = new InspectorPanel(this);
    connect(inspector_, &InspectorPanel::cueChanged, this, &MainWindow::onCueEdited);
    connect(inspector_, &InspectorPanel::reanalyzeRequested, this, [this](const QString& path) {
        media_->forget(path);
        for (auto& q : project_.cues)
            if (qs(q.path) == path) {
                q.loudness.reset();
                q.peakDb.reset();
            }
        media_->info(path);
        media_->audio(path);
        updateSelection();
    });

    // Preview com os VUs (L/R) ao lado, discretos.
    auto* previewBox = new QWidget(this);
    auto* pb = new QHBoxLayout(previewBox);
    pb->setContentsMargins(0, 0, 0, 0);
    pb->setSpacing(2);
    pb->addWidget(preview_, 1);
    meter_ = new HardwareMeter(previewBox);
    meter_->setToolTip(tr("Audio level (L / R)"));
    pb->addWidget(meter_);

    centerSplit_ = new QSplitter(Qt::Vertical, this);
    centerSplit_->addWidget(previewBox);
    centerSplit_->addWidget(waveform_);
    centerSplit_->setStretchFactor(0, 4);
    centerSplit_->setStretchFactor(1, 1);
    centerSplit_->setSizes({520, 150});

    mainSplit_ = new QSplitter(Qt::Horizontal, this);
    mainSplit_->addWidget(playlist_);
    mainSplit_->addWidget(centerSplit_);
    // As definicoes da cue ficam numa aba lateral que desliza (F4), em vez de um painel fixo.
    inspectorDrawer_ = new SideDrawer(tr("Cue settings"), inspector_, this);
    inspectorDrawer_->setTabToolTip(tr("Show or hide the cue settings (F4)"));
    mainSplit_->addWidget(inspectorDrawer_);
    mainSplit_->setStretchFactor(0, 0);
    mainSplit_->setStretchFactor(1, 1);
    mainSplit_->setStretchFactor(2, 0);
    mainSplit_->setSizes({440, 740, SideDrawer::kTabWidth + 340});

    auto* mediaPage = new QWidget(this);
    auto* v = new QVBoxLayout(mediaPage);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(0);
    // Faixa de estado seguro: depois de um reinicio do PC o motor espera pelo go do operador.
    resumeBanner_ = new QWidget(mediaPage);
    resumeBanner_->setStyleSheet(QStringLiteral("background: #ff8800;"));
    auto* rbl = new QHBoxLayout(resumeBanner_);
    rbl->setContentsMargins(10, 6, 10, 6);
    resumeLabel_ = new QLabel(resumeBanner_);
    resumeLabel_->setWordWrap(true);
    resumeLabel_->setStyleSheet(QStringLiteral("color: #000; font-weight: bold;"));
    auto* resumeBtn = new QPushButton(tr("Resume show"), resumeBanner_);
    auto* discardBtn = new QPushButton(tr("Discard position"), resumeBanner_);
    rbl->addWidget(resumeLabel_, 1);
    rbl->addWidget(resumeBtn);
    rbl->addWidget(discardBtn);
    resumeBanner_->hide();
    connect(resumeBtn, &QPushButton::clicked, this, [this] {
        protocol::Command c;
        c.type = protocol::CommandType::ResumeShow;
        engine_->send(c, [this](const protocol::ParsedResponse& r) {
            if (!r.ok) QMessageBox::warning(this, tr("Engine"), qs(r.error));
        });
    });
    connect(discardBtn, &QPushButton::clicked, this, [this] {
        if (QMessageBox::question(this, tr("Discard position"),
                                  tr("Discard the saved position? The outputs stay black until you play a cue.")) !=
            QMessageBox::Yes)
            return;
        protocol::Command c;
        c.type = protocol::CommandType::DiscardResume;
        engine_->send(c, [this](const protocol::ParsedResponse& r) {
            if (!r.ok) QMessageBox::warning(this, tr("Engine"), qs(r.error));
        });
    });
    v->addWidget(resumeBanner_);
    v->addWidget(buildTransportBar());
    v->addWidget(mainSplit_, 1);

    // Duas paginas: Preparar (a de sempre) e Espetaculo (o Show Mode, so para operar).
    pages_ = new QStackedWidget(this);
    pages_->addWidget(mediaPage);
    showView_ = new ShowView(media_, this);
    pages_->addWidget(showView_);
    setCentralWidget(pages_);
    connect(showView_, &ShowView::goRequested, this, &MainWindow::showGo);
    connect(showView_, &ShowView::pauseRequested, this, &MainWindow::showPause);
    connect(showView_, &ShowView::stopRequested, this, &MainWindow::stopPlayback);
    connect(showView_, &ShowView::leaveRequested, this, [this] { setShowMode(false); });
    connect(showView_->actions(), &StageActionsBar::fadeOutRequested, this, [this] { sendFade(false); });
    connect(showView_->actions(), &StageActionsBar::fadeOutHoldRequested, this, [this] { sendFade(true); });
    connect(showView_, &ShowView::panicRequested, this, &MainWindow::panic);
    connect(showView_->endBar(), &EndBehaviorBar::chosen, this, &MainWindow::endChoice);
    connect(showView_->endBar(), &EndBehaviorBar::gotoRequested, this, [this](const QPoint& p) {
        if (playingCue_ >= 0 && pickGotoTarget(playingCue_, p)) afterEndChange();
    });
    connect(showView_->playlist(), &ShowPlaylist::playRequested, this, [this](int i) { playCue(i); });
    connect(showView_->waveform(), &WaveformView::seekRequested, this, [this](double t, bool) { seekTo(t); });

    engineLabel_ = new QLabel(this);
    infoLabel_ = new QLabel(this);
    statusBar()->addWidget(engineLabel_);
    statusBar()->addWidget(infoLabel_, 1);
    perfLabel_ = new QLabel(this);
    perfLabel_->setStyleSheet(QStringLiteral("color: #8a8a8a; padding: 0 8px;"));
    statusBar()->addPermanentWidget(perfLabel_);
    perfTimer_.setInterval(1000);
    connect(&perfTimer_, &QTimer::timeout, this, &MainWindow::updatePerf);
    perfTimer_.start();
    updateLabel_ = new QLabel(this);
    updateLabel_->setTextFormat(Qt::RichText);
    updateLabel_->setStyleSheet(QStringLiteral("color: #8cf; padding: 0 8px;"));
    updateLabel_->setVisible(false);
    connect(updateLabel_, &QLabel::linkActivated, this, [this](const QString&) { showUpdateDialog(); });
    statusBar()->addPermanentWidget(updateLabel_);
    onEngineConnection(false);
}

void MainWindow::buildMenus() {
    auto* file = menuBar()->addMenu(tr("&File"));
    auto* aNew = file->addAction(tr("&New"), QKeySequence::New, this, &MainWindow::newProject);
    auto* aOpen = file->addAction(tr("&Open..."), QKeySequence::Open, this, &MainWindow::openProject);
    file->addAction(tr("&Save"), QKeySequence::Save, this, [this] { saveProject(); });
    file->addAction(tr("Save &as..."), QKeySequence::SaveAs, this, [this] { saveProjectAs(); });
    file->addSeparator();
    auto* aAdd = file->addAction(tr("Add media..."), QKeySequence(Qt::CTRL | Qt::Key_I), this, &MainWindow::addMedia);
    file->addSeparator();
    file->addAction(tr("&Quit"), QKeySequence::Quit, this, &QWidget::close);
    editActions_ << aNew << aOpen << aAdd;

    auto* edit = menuBar()->addMenu(tr("&Edit"));
    undoAction_ = edit->addAction(tr("&Undo"), this, &MainWindow::undo);
    undoAction_->setShortcut(QKeySequence::Undo);
    redoAction_ = edit->addAction(tr("&Redo"), this, &MainWindow::redo);
    redoAction_->setShortcuts({QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_Z), QKeySequence(Qt::CTRL | Qt::Key_Y)});
    edit->addSeparator();
    editActions_ << edit->addAction(tr("Duplicate cue"), QKeySequence(Qt::CTRL | Qt::Key_D), this,
                                    [this] { duplicateCue(selectedCue()); })
                 << edit->addAction(tr("Thumbnail from the playing position"), QKeySequence(Qt::CTRL | Qt::Key_P), this,
                                    [this] { thumbnailFromPlayhead(); })
                 << edit->addAction(tr("Replace file..."), this, [this] { replaceFile(selectedCue()); })
                 << edit->addAction(tr("Delete cue"), this, [this] { deleteCue(selectedCue()); });

    auto* view = menuBar()->addMenu(tr("&View"));
    inspectorAction_ = view->addAction(tr("Cue settings"));
    inspectorAction_->setCheckable(true);
    inspectorAction_->setShortcut(QKeySequence(Qt::Key_F4));
    inspectorAction_->setChecked(inspectorDrawer_->isOpen());
    connect(inspectorAction_, &QAction::toggled, inspectorDrawer_, [this](bool on) { inspectorDrawer_->setOpen(on); });
    connect(inspectorDrawer_, &SideDrawer::openChanged, inspectorAction_, [this](bool on) {
        const QSignalBlocker block(inspectorAction_);
        inspectorAction_->setChecked(on);
    });

    auto* play = menuBar()->addMenu(tr("&Playback"));
    // WindowShortcut: o ESPAÇO não é roubado quando se escreve num campo de texto.
    auto* aPlay = play->addAction(tr("Play / pause"), this, &MainWindow::playPause);
    aPlay->setShortcut(Qt::Key_Space);
    play->addAction(tr("Play the selected cue"), this, [this] { playCue(selectedCue()); });
    auto* aStop = play->addAction(tr("Stop (black)"), this, &MainWindow::stopPlayback);
    aStop->setShortcut(Qt::Key_Escape);
    play->addSeparator();
    play->addAction(tr("Next cue"), QKeySequence(Qt::CTRL | Qt::Key_Right), this, &MainWindow::nextCue);
    play->addAction(tr("Previous cue"), QKeySequence(Qt::CTRL | Qt::Key_Left), this, &MainWindow::previousCue);
    play->addSeparator();
    play->addAction(tr("Panic (stop everything, black)"), this, &MainWindow::panic);
    play->addSeparator();
    loopAction_ = play->addAction(tr("Loop the playlist"), QKeySequence(Qt::CTRL | Qt::Key_R), this, &MainWindow::toggleLoopPlaylist);
    loopAction_->setCheckable(true);
    play->addSeparator();
    showModeAction_ = play->addAction(tr("Show Mode (lock editing)"));
    showModeAction_->setCheckable(true);
    showModeAction_->setShortcuts({QKeySequence(Qt::Key_F9), QKeySequence(Qt::CTRL | Qt::Key_L)});
    connect(showModeAction_, &QAction::triggered, this, &MainWindow::setShowMode);
    showToggle_ = new QToolButton(this);
    showToggle_->setText(tr("Show Mode"));
    showToggle_->setToolTip(tr("Switch between Prepare and Show Mode (F9)"));
    connect(showToggle_, &QToolButton::clicked, this, [this] { setShowMode(!showMode_); });
    menuBar()->setCornerWidget(showToggle_);

    // Saídas e motor num só menu (o motor arranca sozinho com o Studio).
    auto* outputs = menuBar()->addMenu(tr("&Outputs"));
    auto* aOutputs = outputs->addAction(tr("Outputs..."), this, &MainWindow::openOutputs);
    aOutputs->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_Semicolon));
    editActions_ << aOutputs;
    // Test card: com check enquanto estiver no ar, sem marca quando esta desligado (segue o botao e o motor).
    testCardAction_ = outputs->addAction(tr("Test card"));
    testCardAction_->setCheckable(true);
    testCardAction_->setChecked(testBtn_->isChecked());
    connect(testCardAction_, &QAction::triggered, this, [this](bool on) { testBtn_->setChecked(on); });
    connect(testBtn_, &QToolButton::toggled, testCardAction_, &QAction::setChecked);
    outputsMenu_ = outputs;
    outputsInfoAnchor_ = outputs->addSeparator(); // as linhas de ecras e saidas entram aqui, ao abrir o menu
    connect(outputs, &QMenu::aboutToShow, this, &MainWindow::rebuildOutputsInfo);
    outputs->addAction(tr("Start engine"), this, &MainWindow::startEngine);
    auto* aRestartEngine = outputs->addAction(tr("Restart engine (the show resumes)"), this, &MainWindow::restartEngine);
    auto* aStopEngine = outputs->addAction(tr("Stop engine"), this, &MainWindow::stopEngine);
    editActions_ << aStopEngine << aRestartEngine;
    outputs->addSeparator();
    outputs->addAction(tr("Open logs folder"), this, [] {
        QDesktopServices::openUrl(QUrl::fromLocalFile(QString::fromStdWString(paths::logsDir().wstring())));
    });

    // Definições (antes da Ajuda).
    auto* settings = menuBar()->addMenu(tr("&Settings"));
    settings->addAction(tr("Preferences..."), QKeySequence(Qt::CTRL | Qt::Key_Comma), this, [this] { openSettings(0); });
    settings->addSeparator();
    settings->addAction(tr("Audio..."), this, [this] { openSettings(SettingsDialog::kAudioTab); });
    settings->addAction(tr("Network..."), this, [this] { openSettings(SettingsDialog::kNetworkTab); });
    settings->addAction(tr("Time remaining..."), this, [this] { openSettings(SettingsDialog::kCountdownTab); });
    settings->addAction(tr("Shortcuts..."), this, [this] { openSettings(SettingsDialog::kShortcutsTab); });

    auto* help = menuBar()->addMenu(tr("&Help"));
    help->addAction(tr("Check for updates..."), this, [this] { checkForUpdates(true); });
    help->addAction(tr("OSC commands (Companion)..."), this, &MainWindow::showOscHelp);
    help->addSeparator();
    help->addAction(tr("About Smart Player"), this, [this] { openSettings(SettingsDialog::kAboutTab); });
}

void MainWindow::updatePerf() {
    // Rodapé: CPU e RAM do PC, VRAM e fps do motor. Fica laranja quando está perto do limite.
    QStringList parts, tip;
    bool warn = false;
    double cpu = 0.0;
    if (sysStats_.cpuPercent(cpu)) {
        parts << tr("CPU %1%").arg(qRound(cpu));
        warn |= cpu > 90.0;
    }
    double ramPct = 0.0, ramUsed = 0.0, ramTotal = 0.0;
    if (sysStats_.ram(ramPct, ramUsed, ramTotal)) {
        parts << tr("RAM %1%").arg(qRound(ramPct));
        tip << tr("RAM: %1 of %2 GB in use on this PC").arg(ramUsed, 0, 'f', 1).arg(ramTotal, 0, 'f', 1);
        warn |= ramPct > 90.0;
    }
    if (engine_->isConnected() && engine_->hasStatus()) {
        const auto& s = engine_->lastStatus();
        if (!s.gpuName.empty()) tip << tr("Graphics card: %1").arg(qs(s.gpuName));
        if (s.vramBudgetMb > 0.0) {
            const double pct = 100.0 * s.vramUsedMb / s.vramBudgetMb;
            parts << tr("VRAM %1%").arg(qRound(pct));
            tip << tr("VRAM: %1 MB used by the engine, %2 MB available to it").arg(qRound(s.vramUsedMb)).arg(qRound(s.vramBudgetMb));
            warn |= pct > 90.0;
        }
        QString fps = tr("%1 fps").arg(s.fps, 0, 'f', 0);
        if (s.renderMs > 0.05) {
            const double capacity = 1000.0 / s.renderMs;
            fps += QStringLiteral(" ") + tr("(max ≈ %1)").arg(capacity >= 1000.0 ? QStringLiteral("1000+") : QString::number(qRound(capacity)));
            tip << tr("Output: %1 fps. Each frame takes %2 ms to prepare, so the engine could render about %3 fps.")
                       .arg(s.fps, 0, 'f', 1)
                       .arg(s.renderMs, 0, 'f', 2)
                       .arg(qRound(capacity));
            warn |= s.fps > 1.0 && s.renderMs > 800.0 / s.fps; // menos de 20 % de folga
        }
        parts << fps;
    }
    if (osc_ && osc_->isListening()) parts.prepend(QStringLiteral("OSC %1").arg(osc_->config().port));
    perfLabel_->setText(parts.join(QStringLiteral("  ·  ")));
    perfLabel_->setToolTip(tip.join(QStringLiteral("\n")));
    perfLabel_->setStyleSheet(warn ? QStringLiteral("color: #e0a030; padding: 0 8px;") : QStringLiteral("color: #8a8a8a; padding: 0 8px;"));
}

// ------------------------------------------------------------------ OSC (Companion)

void MainWindow::applyOsc() {
    OscServer::Config c;
    c.enabled = prefs::oscEnabled();
    c.bindAddress = prefs::oscBindAddress();
    c.port = static_cast<quint16>(std::clamp(prefs::oscPort(), 1024, 65535));
    c.feedbackHost = prefs::oscFeedbackHost();
    c.feedbackPort = static_cast<quint16>(std::clamp(prefs::oscFeedbackPort(), 1024, 65535));
    c.onlyFromFeedbackHost = prefs::oscOnlyFromFeedbackHost();
    QString err;
    if (!osc_->configure(c, &err)) infoLabel_->setText(tr("OSC: could not open port %1 (%2)").arg(c.port).arg(err));
    if (osc_->isListening()) {
        oscPlaylistSignature_.clear();
        sendOscState(true);
        oscTimer_.start();
    } else {
        oscTimer_.stop();
    }
    updatePerf();
}

QString MainWindow::cueOscId(int index) const {
    if (index < 0 || index >= static_cast<int>(project_.cues.size())) return QStringLiteral("-");
    const Cue& q = project_.cues[static_cast<std::size_t>(index)];
    // Como o módulo do Companion: maiúsculas, no máximo 6 caracteres.
    return q.label.empty() ? QString::number(index + 1) : qs(q.label).toUpper().left(6);
}

int MainWindow::cueByOscId(const QString& raw) const {
    const QString id = raw.trimmed().toUpper();
    if (id.isEmpty()) return -1;
    for (int i = 0; i < static_cast<int>(project_.cues.size()); ++i)
        if (cueOscId(i) == id) return i;
    bool ok = false;
    const int n = id.toInt(&ok);
    return ok && n >= 1 && n <= static_cast<int>(project_.cues.size()) ? n - 1 : -1;
}

void MainWindow::onOscMessage(const osc::Message& m) {
    // Protocolo do Mitti: /mitti/<comando> [valor]. Também aceita /smartplayer/<comando>.
    QString addr = qs(m.address);
    if (addr.startsWith(QStringLiteral("/mitti/"))) addr = addr.mid(7);
    else if (addr.startsWith(QStringLiteral("/smartplayer/"))) addr = addr.mid(13);
    else return;
    const QString arg = qs(m.stringArg());
    double num = 0.0;
    const bool hasNum = m.numberArg(num);
    const bool connected = engine_->isConnected();
    auto transport = [this](protocol::TransportAction a) {
        protocol::Command c;
        c.type = protocol::CommandType::Transport;
        c.action = a;
        engine_->send(c);
    };
    const QString state = engine_->hasStatus() ? qs(engine_->lastStatus().state) : QString();
    const bool onAir = state == QStringLiteral("playing") || state == QStringLiteral("paused") ||
                       state == QStringLiteral("loading") || state == QStringLiteral("ended");

    if (addr == QStringLiteral("ping")) {
        osc_->send(QStringLiteral("/mitti/pong"), QString(), true);
    } else if (addr == QStringLiteral("resendOSCFeedback")) {
        oscPlaylistSignature_.clear();
        sendOscState(true);
    } else if (!connected) {
        return; // comandos de reprodução precisam do motor
    } else if (addr == QStringLiteral("togglePlay")) {
        playPause();
    } else if (addr == QStringLiteral("play")) {
        if (state == QStringLiteral("paused")) transport(protocol::TransportAction::Resume);
        else if (!onAir || state == QStringLiteral("ended")) playPause();
    } else if (addr == QStringLiteral("stop") || addr == QStringLiteral("pause")) {
        transport(protocol::TransportAction::Pause); // no Mitti "stop" = pausa
    } else if (addr == QStringLiteral("panic") || addr == QStringLiteral("stopAll")) {
        panic(); // vem de fora (Companion): imediato
    } else if (addr == QStringLiteral("rewind")) {
        if (playingCue_ >= 0) seekTo(project_.cues[static_cast<std::size_t>(playingCue_)].inPoint);
    } else if (addr == QStringLiteral("jumpToNextCue")) {
        nextCue();
    } else if (addr == QStringLiteral("jumpToPrevCue")) {
        previousCue();
    } else if (addr == QStringLiteral("selectNextCue") || addr == QStringLiteral("selectPrevCue")) {
        const int n = static_cast<int>(project_.cues.size());
        if (n > 0) playlist_->selectIndex(std::clamp(selectedCue() + (addr == QStringLiteral("selectNextCue") ? 1 : -1), 0, n - 1));
    } else if (addr == QStringLiteral("jumpToSelectedCue") || addr == QStringLiteral("playSelectedCue") ||
               addr == QStringLiteral("playSelectedCueForceCut")) {
        if (selectedCue() >= 0) playCue(selectedCue(), addr.endsWith(QStringLiteral("ForceCut")));
    } else if (addr == QStringLiteral("playCueWithCueID") || addr == QStringLiteral("playCueWithCueIDForceCut")) {
        const int i = cueByOscId(arg);
        if (i >= 0) playCue(i, addr.endsWith(QStringLiteral("ForceCut")));
    } else if (addr == QStringLiteral("playCueAtIndex") || addr == QStringLiteral("playCueAtIndexForceCut")) {
        if (hasNum && num >= 1 && num <= static_cast<double>(project_.cues.size()))
            playCue(static_cast<int>(num) - 1, addr.endsWith(QStringLiteral("ForceCut")));
    } else if (addr == QStringLiteral("playCueWithName") || addr == QStringLiteral("playCueWithNameForceCut") ||
               addr == QStringLiteral("jumpToCueWithName")) {
        for (int i = 0; i < static_cast<int>(project_.cues.size()); ++i)
            if (qs(project_.cues[static_cast<std::size_t>(i)].displayName()).compare(arg, Qt::CaseInsensitive) == 0) {
                playCue(i, addr.endsWith(QStringLiteral("ForceCut")));
                break;
            }
    } else if (addr == QStringLiteral("goto30") || addr == QStringLiteral("goto20") || addr == QStringLiteral("goto10")) {
        gotoRemaining(addr.mid(4).toDouble());
    } else if (addr == QStringLiteral("gotoRemaining") && hasNum) {
        gotoRemaining(std::clamp(num, 0.0, 36000.0));
    } else if (addr == QStringLiteral("mainFader") && hasNum) {
        // 0..1 como no Mitti (1 = 0 dB).
        const double db = num <= 0.001 ? -60.0 : std::clamp(20.0 * std::log10(num), -60.0, 12.0);
        master_->setValue(static_cast<int>(std::lround(db * 10.0)));
    } else if (addr == QStringLiteral("testPattern") || addr == QStringLiteral("testCard")) {
        testBtn_->setChecked(hasNum ? num != 0.0 : !testBtn_->isChecked());
    } else if (addr.endsWith(QStringLiteral("/jump")) || addr.endsWith(QStringLiteral("/play"))) {
        const int i = cueByOscId(addr.section(QLatin1Char('/'), 0, 0));
        if (i >= 0) playCue(i);
    } else if (addr.endsWith(QStringLiteral("/select"))) {
        const int i = cueByOscId(addr.section(QLatin1Char('/'), 0, 0));
        if (i >= 0) playlist_->selectIndex(i);
    }
    sendOscState(false);
}

void MainWindow::sendOscState(bool force) {
    if (!osc_ || !osc_->isListening()) return;
    auto hms = [](double s, bool up) {
        s = std::max(0.0, s);
        const qint64 t = up ? static_cast<qint64>(std::ceil(s - 1e-6)) : static_cast<qint64>(std::floor(s));
        return QStringLiteral("%1:%2:%3")
            .arg(t / 3600, 2, 10, QLatin1Char('0'))
            .arg((t / 60) % 60, 2, 10, QLatin1Char('0'))
            .arg(t % 60, 2, 10, QLatin1Char('0'));
    };
    auto name = [this](int i) {
        return i >= 0 && i < static_cast<int>(project_.cues.size()) ? qs(project_.cues[static_cast<std::size_t>(i)].displayName())
                                                                     : QStringLiteral("-");
    };
    // Lista de cues (só quando muda): dá os botões "Play Cue <ID>" do Companion com o nome.
    QString sig;
    for (int i = 0; i < static_cast<int>(project_.cues.size()); ++i) sig += cueOscId(i) + QLatin1Char('\x1f') + name(i) + QLatin1Char('\x1e');
    if (force || sig != oscPlaylistSignature_) {
        oscPlaylistSignature_ = sig;
        for (int i = 0; i < static_cast<int>(project_.cues.size()); ++i)
            osc_->send(QStringLiteral("/mitti/%1/cueName").arg(cueOscId(i)), name(i), true);
        force = true;
    }
    const auto& s = engine_->lastStatus();
    const bool hasStatus = engine_->isConnected() && engine_->hasStatus();
    const int cur = hasStatus && s.state != "stopped" ? playingCue_ : -1;
    const int base = cur >= 0 ? cur : selectedCue();
    osc_->send(QStringLiteral("/mitti/togglePlay"), hasStatus && s.state == "playing" ? 1 : 0, force);
    osc_->send(QStringLiteral("/mitti/currentCueID"), cur >= 0 ? cueOscId(cur) : QStringLiteral("-"), force);
    osc_->send(QStringLiteral("/mitti/currentCueName"), cur >= 0 ? name(cur) : QStringLiteral("-"), force);
    osc_->send(QStringLiteral("/mitti/previousCueName"), name(base - 1), force);
    osc_->send(QStringLiteral("/mitti/nextCueName"), name(cur >= 0 ? project_.nextCue(cur) : base + 1), force);
    osc_->send(QStringLiteral("/mitti/selectedCueID"), selectedCue() >= 0 ? cueOscId(selectedCue()) : QStringLiteral("-"), force);
    osc_->send(QStringLiteral("/mitti/selectedCueName"), name(selectedCue()), force);
    const Countdown c = currentCountdown();
    if (cur >= 0 && c.active) {
        osc_->send(QStringLiteral("/mitti/cueTimeLeft"), QStringLiteral("-") + hms(c.remaining, true), force);
        osc_->send(QStringLiteral("/mitti/cueTimeElapsed"), hms(c.elapsed, false), force);
        osc_->send(QStringLiteral("/mitti/currentCueTRT"), hms(c.duration, true), force);
    }
    osc_->send(QStringLiteral("/mitti/toggleVideoOutputs"), testBtn_->isChecked() ? 0 : 1, force);
}

void MainWindow::showOscHelp() {
    const QString ip = prefs::oscBindAddress().isEmpty() ? tr("the IP of this PC") : prefs::oscBindAddress();
    QMessageBox box(this);
    box.setWindowTitle(tr("OSC commands (Companion)"));
    box.setTextFormat(Qt::RichText);
    box.setText(tr("<h3>Bitfocus Companion</h3>"
                   "<ol>"
                   "<li>Here: Settings → Network → <b>Allow control by OSC</b>, choose the network card, and write the "
                   "<b>Companion IP</b> (127.0.0.1 if Companion runs on this PC).</li>"
                   "<li>In Companion: Connections → add <b>Imimot Mitti</b>. Mitti Connection: <b>Manual</b>, IP "
                   "address: <b>%1</b>. Feedback port: <b>%2</b>.</li>"
                   "<li>Use the module's presets: Play / Pause, Play Cue by ID (one button per cue, with its name), "
                   "previous / next, time remaining <code>$(mitti:cueTimeLeft)</code>...</li>"
                   "</ol>"
                   "<p>The cue ID is the number in the playlist (or the text you wrote in ID).</p>"
                   "<h3>Commands (UDP port %3)</h3>"
                   "<table cellspacing=4>"
                   "<tr><td><code>/mitti/play</code>, <code>/mitti/togglePlay</code>, <code>/mitti/stop</code> (pause)</td></tr>"
                   "<tr><td><code>/mitti/panic</code> — PANIC: stop everything now, black, start from zero</td></tr>"
                   "<tr><td><code>/mitti/playCueWithCueID \"3\"</code>, <code>/mitti/playCueAtIndex 3</code> "
                   "(add <code>ForceCut</code> for no transition)</td></tr>"
                   "<tr><td><code>/mitti/jumpToNextCue</code>, <code>/mitti/jumpToPrevCue</code>, "
                   "<code>/mitti/goto30</code> / <code>goto20</code> / <code>goto10</code></td></tr>"
                   "<tr><td><code>/mitti/mainFader 0..1</code> — master volume</td></tr>"
                   "<tr><td><code>/mitti/testPattern</code> (toggle, or 1 / 0) — test card. Not in the Mitti module: "
                   "send it with a <b>Generic OSC</b> connection.</td></tr>"
                   "</table>"
                   "<p>State sent to Companion: <code>/mitti/cueTimeLeft</code> (-HH:MM:SS), "
                   "<code>cueTimeElapsed</code>, <code>currentCueID</code>, <code>currentCueName</code>, "
                   "<code>togglePlay</code> (1 = playing)...</p>")
                    .arg(ip)
                    .arg(prefs::oscFeedbackPort())
                    .arg(prefs::oscPort()));
    box.exec();
}

// ------------------------------------------------------------------ projecto

void MainWindow::markChanged() {
    showRowsDirty_ = true;
    recordUndo();
    dirty_ = true;
    updateTitle();
    pushTimer_.start();
}

void MainWindow::pushToEngine() {
    std::string err;
    Project live = project_;
    live.normalizeTargetLufs = prefs::normalizeTarget(); // preferência desta máquina
    if (!saveProjectFile(live, ss(livePath()), &err)) {
        infoLabel_->setText(tr("Could not write live project: %1").arg(qs(err)));
        return;
    }
    if (!engine_->isConnected()) return;
    protocol::Command c;
    c.type = protocol::CommandType::LoadProject;
    c.path = ss(livePath());
    engine_->sendLatest(QStringLiteral("load"), c);
}

void MainWindow::setProject(Project p, const QString& path) {
    project_ = std::move(p);
    // IDs numéricos antigos (escritos à mão) passam a ser a posição na playlist.
    for (auto& q : project_.cues) {
        bool numeric = false;
        qs(q.label).trimmed().toInt(&numeric);
        if (numeric) q.label.clear();
    }
    projectPath_ = path;
    dirty_ = false;
    if (!path.isEmpty()) QSettings().setValue(QStringLiteral("lastProject"), path);
    syncStartupConfig();
    clearUndo();
    refreshPlaylist();
    playlist_->selectIndex(project_.cues.empty() ? -1 : 0);
    for (const auto& q : project_.cues) {
        media_->info(qs(q.path));
        media_->audio(qs(q.path));
    }
    {
        const QSignalBlocker b(master_);
        master_->setValue(static_cast<int>(std::lround(project_.masterVolumeDb * 10.0)));
    }
    masterLabel_->setText(tr("%1 dB").arg(project_.masterVolumeDb, 0, 'f', 1));
    loopBtn_->setChecked(project_.loopPlaylist);
    loopAction_->setChecked(project_.loopPlaylist);
    updateTitle();
    updateSelection();
    pushTimer_.start();
}

void MainWindow::newProject() {
    if (!confirmDiscard()) return;
    Project p = Project::makeDefault();
    p.name = ss(tr("Untitled"));
    setProject(std::move(p), {});
}

void MainWindow::closeEvent(QCloseEvent* event) {
    // "Reabrir ja" (mudanca de lingua): so a interface fecha, o motor e o show continuam.
    const bool uiRestart = qApp->property("smartplayerRestart").toBool();
    const bool stopsEngine = !uiRestart && engine_ && engine_->isConnected();
    const bool onAir = playingCue_ >= 0;
    if (!uiRestart && ((prefs::confirmQuit() && !dirty_) || (stopsEngine && onAir)) &&
        QMessageBox::question(this, tr("Quit"),
                              stopsEngine ? tr("Quit Smart Player? The engine stops and the outputs go dark.")
                                          : tr("Quit Smart Player?")) != QMessageBox::Yes) {
        event->ignore();
        return;
    }
    if (!confirmDiscard()) {
        event->ignore();
        return;
    }

    // Sair de proposito fecha tambem o motor (e, com ele, o watchdog). So um crash do Studio
    // deixa o show a tocar.
    bool keepEngine = !stopsEngine;
    if (stopsEngine && showMode_) {
        // O motor recusa parar em Show Mode: o operador escolhe.
        QMessageBox box(QMessageBox::Warning, tr("Show Mode is on"),
                        tr("Show Mode is on, so the engine will not stop on request. Leave Show Mode and stop the "
                           "engine, or close only the Studio and keep the show running?"),
                        QMessageBox::NoButton, this);
        auto* stop = box.addButton(tr("Leave Show Mode and quit"), QMessageBox::AcceptRole);
        auto* keep = box.addButton(tr("Close Studio only"), QMessageBox::DestructiveRole);
        box.addButton(QMessageBox::Cancel);
        box.exec();
        if (box.clickedButton() == keep) {
            keepEngine = true;
        } else if (box.clickedButton() == stop) {
            protocol::Command off;
            off.type = protocol::CommandType::SetShowMode;
            off.on = false;
            QString err;
            if (!sendAndWait(off, false, &err)) {
                QMessageBox::warning(this, tr("Engine"), err);
                event->ignore();
                return;
            }
            showMode_ = false;
            showModeAction_->setChecked(false);
        } else {
            event->ignore();
            return;
        }
    }
    if (!keepEngine) {
        QString err;
        if (!shutdownEngine(&err)) {
            QMessageBox::warning(this, tr("Engine"), err);
            event->ignore();
            return;
        }
    }

    QSettings st;
    st.setValue(QStringLiteral("ui/geometry"), saveGeometry());
    st.setValue(QStringLiteral("ui/playerSplit"), mainSplit_->saveState());
    st.setValue(QStringLiteral("ui/inspectorOpen"), inspectorDrawer_->isOpen());
    st.setValue(QStringLiteral("ui/inspectorWidth"), inspectorDrawer_->openWidth());
    st.setValue(QStringLiteral("ui/centerSplit"), centerSplit_->saveState());
    event->accept();
}

// ------------------------------------------------------------------ playlist

int MainWindow::selectedCue() const {
    const int i = playlist_ ? playlist_->selectedIndex() : -1;
    return i >= 0 && i < static_cast<int>(project_.cues.size()) ? i : -1;
}

void MainWindow::refreshPlaylist() {
    showRowsDirty_ = true;
    playlist_->setProject(&project_);
    playlist_->setPlaying(playingCue_, playlist_->playingProgress(), playlist_->playingState());
}

void MainWindow::updateSelection() {
    const int i = selectedCue();
    if (i < 0) {
        inspector_->setCue(nullptr, -1, &project_, {}, {}, prefs::normalizeTarget());
        waveform_->setData({}, 0.0, 0.0, false, true);
        waveform_->setGain(0.0, QString());
        return;
    }
    const Cue& q = project_.cues[static_cast<std::size_t>(i)];
    const QString path = qs(q.path);
    const MediaInfo info = media_->info(path);
    const AudioAnalysis audio = media_->audio(path);
    inspector_->setCue(&q, i, &project_, info, audio, prefs::normalizeTarget());
    fillWaveform(waveform_, q);
}

void MainWindow::fillWaveform(WaveformView* w, const Cue& q) {
    const MediaInfo info = media_->info(qs(q.path));
    const AudioAnalysis audio = media_->audio(qs(q.path));
    // Imagens sem som: a "forma de onda" mostra a duração definida.
    const double dur = info.duration > 0.0 ? info.duration : q.passSeconds(0.0) * q.speed;
    w->setData(audio.peaks, audio.blocksPerSecond, dur, !audio.ready, info.hasAudio || !info.ready);
    w->setInOut(q.inPoint, q.outPoint);
    // A onda mostra o som como vai sair (volume + normalização) e diz o que a normalização faz.
    const double target = prefs::normalizeTarget();
    QString badge;
    if (!q.normalize) {
        badge = tr("Normalization off");
    } else if (!q.loudness) {
        badge = audio.ready ? QString() : tr("Normalization: measuring...");
    } else {
        const double g = normalizationGainDb(*q.loudness, q.peakDb, target);
        const double wanted = std::clamp(target - *q.loudness, -20.0, 20.0);
        badge = tr("Normalized %1%2 dB (%3 → %4 LUFS)")
                    .arg(g >= 0.0 ? QStringLiteral("+") : QString())
                    .arg(g, 0, 'f', 1)
                    .arg(*q.loudness, 0, 'f', 1)
                    .arg(target, 0, 'f', 0);
        if (wanted - g > 0.5) badge += QStringLiteral("  ·  ") + tr("limited by the peak");
    }
    w->setGain(q.gainDb(target), badge);
}

void MainWindow::addMedia() {
    if (showMode_) return;
    const QStringList files = QFileDialog::getOpenFileNames(
        this, tr("Add media"), QSettings().value(QStringLiteral("lastMediaDir")).toString(),
        tr("Media (*.mp4 *.mov *.mkv *.avi *.webm *.m4v *.mxf *.wmv *.mpg *.mpeg *.ts *.png *.jpg *.jpeg *.bmp *.tif "
           "*.tiff *.gif *.webp *.mp3 *.wav *.aif *.aiff *.flac *.m4a *.ogg);;All files (*)"));
    if (files.isEmpty()) return;
    QSettings().setValue(QStringLiteral("lastMediaDir"), QFileInfo(files.front()).absolutePath());
    const int sel = selectedCue();
    addFiles(sel >= 0 ? sel + 1 : static_cast<int>(project_.cues.size()), files);
}

void MainWindow::addFiles(int row, const QStringList& paths) {
    if (showMode_ || paths.isEmpty()) return;
    row = std::clamp(row, 0, static_cast<int>(project_.cues.size()));
    int inserted = 0;
    for (const QString& path : paths) {
        const QFileInfo fi(path);
        if (fi.isDir() || !fi.exists()) continue;
        Cue q;
        q.id = project_.newCueId();
        q.path = ss(QDir::toNativeSeparators(fi.absoluteFilePath()).replace(QLatin1Char('\\'), QLatin1Char('/')));
        if (isImageFile(path)) q.outPoint = prefs::imageDuration(); // imagens: duração = ponto Out
        q.pauseAtEnd = prefs::newCuesPauseAtEnd();
        project_.cues.insert(project_.cues.begin() + row + inserted, q);
        media_->info(qs(q.path));
        media_->audio(qs(q.path));
        ++inserted;
    }
    if (inserted == 0) return;
    refreshPlaylist();
    playlist_->selectIndex(row);
    markChanged();
}

void MainWindow::deleteCue(int index) {
    if (showMode_ || index < 0 || index >= static_cast<int>(project_.cues.size())) return;
    const std::string id = project_.cues[static_cast<std::size_t>(index)].id;
    project_.cues.erase(project_.cues.begin() + index);
    for (auto& q : project_.cues)
        if (q.gotoCue == id) q.gotoCue.clear();
    refreshPlaylist();
    playlist_->selectIndex(std::min(index, static_cast<int>(project_.cues.size()) - 1));
    markChanged();
}

void MainWindow::duplicateCue(int index) {
    if (showMode_ || index < 0 || index >= static_cast<int>(project_.cues.size())) return;
    Cue copy = project_.cues[static_cast<std::size_t>(index)];
    copy.id = project_.newCueId();
    project_.cues.insert(project_.cues.begin() + index + 1, copy);
    refreshPlaylist();
    playlist_->selectIndex(index + 1);
    markChanged();
}

void MainWindow::moveCue(int from, int to) {
    const int n = static_cast<int>(project_.cues.size());
    if (showMode_ || from < 0 || from >= n || to < 0 || to >= n || from == to) return;
    Cue q = std::move(project_.cues[static_cast<std::size_t>(from)]);
    project_.cues.erase(project_.cues.begin() + from);
    project_.cues.insert(project_.cues.begin() + to, std::move(q));
    refreshPlaylist();
    playlist_->selectIndex(to);
    markChanged();
}

void MainWindow::replaceFile(int index) {
    if (showMode_ || index < 0 || index >= static_cast<int>(project_.cues.size())) return;
    Cue& q = project_.cues[static_cast<std::size_t>(index)];
    const QString path = QFileDialog::getOpenFileName(this, tr("Replace file"), QFileInfo(qs(q.path)).absolutePath());
    if (path.isEmpty()) return;
    q.path = ss(QDir::fromNativeSeparators(QFileInfo(path).absoluteFilePath()));
    q.loudness.reset();
    q.peakDb.reset();
    media_->info(qs(q.path));
    media_->audio(qs(q.path));
    playlist_->refresh();
    markChanged();
    updateSelection();
}

void MainWindow::onCueEdited(const Cue& cue) {
    if (showMode_) return;
    const int i = project_.cueIndex(cue.id);
    if (i < 0) return;
    Cue c = cue;
    // O ID é a posição na playlist: escrever um número move a cue para esse lugar
    // (as outras renumeram-se sozinhas). Texto (ex. "INTRO") fica como etiqueta.
    bool numeric = false;
    const int wanted = qs(c.label).trimmed().toInt(&numeric);
    if (numeric) c.label.clear();
    project_.cues[static_cast<std::size_t>(i)] = c;
    const int n = static_cast<int>(project_.cues.size());
    if (numeric && wanted >= 1 && std::clamp(wanted - 1, 0, n - 1) != i) {
        moveCue(i, std::clamp(wanted - 1, 0, n - 1));
        updateSelection();
        return;
    }
    playlist_->refresh();
    waveform_->setInOut(c.inPoint, c.outPoint);
    if (numeric) updateSelection(); // o campo ID mostra outra vez o número da posição
    markChanged();
}

void MainWindow::onIconClicked(int index, CueIcon icon, const QPoint& globalPos) {
    if (showMode_ || index < 0 || index >= static_cast<int>(project_.cues.size())) return;
    playlist_->selectIndex(index);
    Cue& q = project_.cues[static_cast<std::size_t>(index)];
    const double fade = prefs::defaultFade();
    switch (icon) {
    case CueIcon::Audio: q.muted = !q.muted; break;
    case CueIcon::PauseStart: q.pauseAtStart = !q.pauseAtStart; break;
    case CueIcon::FadeIn: q.fadeIn = q.fadeIn > 0.0 ? 0.0 : fade; break;
    case CueIcon::Loop: applyEndChoice(q, EndBehavior::Loop); break;
    case CueIcon::Crossfade: q.crossfade = q.crossfade > 0.0 ? 0.0 : fade; break;
    case CueIcon::FadeOut: q.fadeOut = q.fadeOut > 0.0 ? 0.0 : fade; break;
    case CueIcon::PauseEnd: applyEndChoice(q, EndBehavior::Hold); break;
    case CueIcon::Clear: applyEndChoice(q, EndBehavior::Clear); break;
    case CueIcon::Goto:
        if (!pickGotoTarget(index, globalPos)) return;
        break;
    case CueIcon::Count: return;
    }
    playlist_->refresh();
    markChanged();
    updateSelection();
}

bool MainWindow::pickGotoTarget(int index, const QPoint& globalPos) {
    if (index < 0 || index >= static_cast<int>(project_.cues.size())) return false;
    const auto self = static_cast<std::size_t>(index);
    QMenu menu(this);
    menu.addAction(tr("None (next cue)"), this, [this, self] {
        Cue& c = project_.cues[self];
        if (endBehaviorOf(c) == EndBehavior::GoTo) setEndBehavior(c, EndBehavior::Follow);
    });
    menu.addSeparator();
    for (int k = 0; k < static_cast<int>(project_.cues.size()); ++k) {
        const Cue& target = project_.cues[static_cast<std::size_t>(k)];
        const QString num = target.label.empty() ? QString::number(k + 1) : qs(target.label);
        QAction* a = menu.addAction(QStringLiteral("%1  %2").arg(num, qs(target.displayName())), this, [this, self, k] {
            setEndBehavior(project_.cues[self], EndBehavior::GoTo, project_.cues[static_cast<std::size_t>(k)].id);
        });
        a->setCheckable(true);
        a->setChecked(endBehaviorOf(project_.cues[self]) == EndBehavior::GoTo && project_.cues[self].gotoCue == target.id);
    }
    return menu.exec(globalPos) != nullptr;
}

void MainWindow::showCueMenu(int index, const QPoint& globalPos) {
    QMenu menu(this);
    const bool valid = index >= 0 && index < static_cast<int>(project_.cues.size());
    if (valid) {
        menu.addAction(tr("Play"), this, [this, index] { playCue(index); });
        menu.addAction(tr("Cue (ready, paused on the first frame)"), this, [this, index] {
            protocol::Command c;
            c.type = protocol::CommandType::Play;
            c.cue = index;
            c.paused = true;
            if (pushTimer_.isActive()) {
                pushTimer_.stop();
                pushToEngine();
            }
            engine_->send(c);
        });
        menu.addSeparator();
    }
    QList<QAction*> edit;
    edit << menu.addAction(tr("Add media..."), this, &MainWindow::addMedia);
    if (valid) {
        QAction* fromHead = menu.addAction(tr("Thumbnail from the playing position"), this, [this] { thumbnailFromPlayhead(); });
        fromHead->setEnabled(index == playingCue_);
        QAction* autoThumb = menu.addAction(tr("Automatic thumbnail"), this, [this, index] {
            project_.cues[static_cast<std::size_t>(index)].thumbTime.reset();
            playlist_->refresh();
            markChanged();
        });
        autoThumb->setEnabled(project_.cues[static_cast<std::size_t>(index)].thumbTime.has_value());
        edit << fromHead << autoThumb;
        menu.addSeparator();
        edit << menu.addAction(tr("Duplicate"), this, [this, index] { duplicateCue(index); })
             << menu.addAction(tr("Replace file..."), this, [this, index] { replaceFile(index); });
        menu.addAction(tr("Show in Explorer"), this, [this, index] {
            const QString path = QDir::toNativeSeparators(qs(project_.cues[static_cast<std::size_t>(index)].path));
#ifdef Q_OS_WIN
            QProcess::startDetached(QStringLiteral("explorer.exe"), {QStringLiteral("/select,"), path});
#else
            QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(path).absolutePath()));
#endif
        });
        auto* colors = menu.addMenu(tr("Color"));
        edit << colors->menuAction();
        const std::pair<const char*, QString> names[] = {{"", tr("None")},         {"red", tr("Red")},
                                                         {"yellow", tr("Yellow")}, {"green", tr("Green")},
                                                         {"purple", tr("Purple")}, {"pink", tr("Pink")}};
        for (const auto& [key, label] : names) {
            const std::string k = key;
            colors->addAction(label, this, [this, index, k] {
                project_.cues[static_cast<std::size_t>(index)].color = k;
                playlist_->refresh();
                markChanged();
                updateSelection();
            });
        }
        menu.addSeparator();
        edit << menu.addAction(tr("Delete"), this, [this, index] { deleteCue(index); });
    }
    for (QAction* a : edit) a->setEnabled(!showMode_);
    menu.exec(globalPos);
}

void MainWindow::applyAnalysis(const QString& path) {
    const AudioAnalysis a = media_->audio(path);
    bool changed = false;
    for (auto& q : project_.cues) {
        if (qs(q.path) != path) continue;
        if (q.loudness != a.loudness || q.peakDb != a.peakDb) {
            q.loudness = a.loudness;
            q.peakDb = a.peakDb;
            changed = true;
        }
    }
    if (changed) {
        // Resultado de uma medição, não uma edição: não conta como passo de desfazer.
        undoBase_ = serializeProject(project_);
        dirty_ = true;
        updateTitle();
        pushTimer_.start();
    }
    updateSelection();
    playlist_->refresh();
}

double MainWindow::playingMediaTime() const {
    if (playingCue_ < 0 || playingCue_ >= static_cast<int>(project_.cues.size()) || !countdown_.active) return -1.0;
    const Cue& q = project_.cues[static_cast<std::size_t>(playingCue_)];
    double t = statusMediaTime_;
    if (countdown_.running) t += countdownClock_.elapsed() / 1000.0 * q.speed;
    const double out = q.effectiveOut(media_->info(qs(q.path)).duration);
    if (out > 0.0 && t > out)
        t = countdown_.loops ? q.inPoint + std::fmod(t - q.inPoint, std::max(0.01, out - q.inPoint)) : out;
    return t;
}

void MainWindow::thumbnailFromPlayhead() {
    // Só a cue que está a tocar: a miniatura passa a ser o frame que está no ar agora.
    if (showMode_) return;
    const double t = playingMediaTime();
    if (t < 0.0) {
        infoLabel_->setText(tr("Play the cue first: the thumbnail is taken from the position on air."));
        return;
    }
    Cue& q = project_.cues[static_cast<std::size_t>(playingCue_)];
    q.thumbTime = t;
    media_->thumbnail(qs(q.path), t);
    playlist_->refresh();
    markChanged();
    infoLabel_->setText(tr("Thumbnail updated (%1).").arg(formatTimecode(t, media_->info(qs(q.path)).fps)));
}

// ------------------------------------------------------------------ reprodução

void MainWindow::playCue(int index, bool forceCut) {
    if (index < 0 || index >= static_cast<int>(project_.cues.size())) return;
    // Garante que o motor tem a versão mais recente antes de tocar.
    if (pushTimer_.isActive()) {
        pushTimer_.stop();
        pushToEngine();
    }
    protocol::Command c;
    c.type = protocol::CommandType::Play;
    c.cue = index;
    // SHIFT = sem transição (corte seco).
    c.cut = forceCut || (prefs::shiftSkipsTransitions() && (QApplication::keyboardModifiers() & Qt::ShiftModifier));
    engine_->send(c, [this](const protocol::ParsedResponse& r) {
        if (!r.ok) infoLabel_->setText(tr("Play failed: %1").arg(qs(r.error)));
    });
    playingCue_ = index;
    playlist_->setPlaying(index, 0.0, QStringLiteral("loading"));
}

void MainWindow::playPause() {
    if (!engine_->isConnected()) {
        infoLabel_->setText(tr("The engine is not running."));
        return;
    }
    const QString state = engine_->hasStatus() ? qs(engine_->lastStatus().state) : QString();
    const int sel = selectedCue();
    // A tocar / em pausa / a carregar: ESPAÇO = play/pausa da cue no ar.
    if (state == QStringLiteral("playing") || state == QStringLiteral("paused") || state == QStringLiteral("loading")) {
        protocol::Command c;
        c.type = protocol::CommandType::Transport;
        c.action = protocol::TransportAction::Toggle;
        engine_->send(c);
        return;
    }
    // Parada no último frame: se escolheu outra cue, toca essa; senão segue para a próxima.
    if (state == QStringLiteral("ended") && (sel < 0 || sel == playingCue_)) {
        protocol::Command c;
        c.type = protocol::CommandType::Transport;
        c.action = protocol::TransportAction::Toggle;
        engine_->send(c);
        return;
    }
    // Parado: ESPAÇO arranca a cue selecionada (ou a primeira).
    playCue(sel >= 0 ? sel : 0);
}

void MainWindow::stopPlayback() {
    protocol::Command c;
    c.type = protocol::CommandType::Transport;
    c.action = protocol::TransportAction::Stop;
    engine_->send(c);
}

void MainWindow::nextCue() {
    int next = -1;
    if (playingCue_ >= 0) next = project_.nextCue(playingCue_);
    else next = std::min(selectedCue() + 1, static_cast<int>(project_.cues.size()) - 1);
    if (next < 0) {
        infoLabel_->setText(tr("End of the playlist."));
        return;
    }
    playCue(next);
}

void MainWindow::previousCue() {
    const int base = playingCue_ >= 0 ? playingCue_ : selectedCue();
    if (project_.cues.empty()) return;
    playCue(std::max(0, base - 1));
}

// "No fim deste cue" no Espetaculo: o caminho proprio que o Show Mode permite (so o comportamento
// no fim do cue que esta no ar; o resto do cue continua bloqueado).
void MainWindow::endChoice(EndBehavior b) {
    if (playingCue_ < 0 || playingCue_ >= static_cast<int>(project_.cues.size())) return;
    applyEndChoice(project_.cues[static_cast<std::size_t>(playingCue_)], b);
    afterEndChange();
}

void MainWindow::afterEndChange() {
    showRowsDirty_ = true;
    playlist_->refresh();
    markChanged(); // grava e envia o projeto ao motor (nao passa por onCueEdited, bloqueado no Show Mode)
    updateSelection();
    refreshShowPage();
}

void MainWindow::showGo() {
    if (!engine_->isConnected() || !engine_->hasStatus()) {
        infoLabel_->setText(tr("The engine is not running."));
        return;
    }
    const auto& s = engine_->lastStatus();
    if (s.awaitingGo) { // estado seguro depois de reiniciar o PC: o GO do operador retoma o show
        protocol::Command c;
        c.type = protocol::CommandType::ResumeShow;
        engine_->send(c, [this](const protocol::ParsedResponse& r) {
            if (!r.ok) QMessageBox::warning(this, tr("Engine"), qs(r.error));
        });
        return;
    }
    const QString state = qs(s.state);
    if (state == QStringLiteral("playing") || state == QStringLiteral("paused") || state == QStringLiteral("ended") ||
        state == QStringLiteral("loading")) {
        nextCue();
        return;
    }
    playCue(selectedCue() >= 0 ? selectedCue() : 0);
}

void MainWindow::showPause() {
    // Pausa so existe com um cue no ar (parado, "Pausa" nao deve arrancar nada).
    const QString state = engine_->hasStatus() ? qs(engine_->lastStatus().state) : QString();
    if (state == QStringLiteral("playing") || state == QStringLiteral("paused") || state == QStringLiteral("loading"))
        playPause();
}

void MainWindow::sendFade(bool hold) {
    protocol::Command c;
    c.type = hold ? protocol::CommandType::FadeOutHold : protocol::CommandType::FadeOut;
    c.time = quickFadeSeconds_;
    engine_->send(c, [this](const protocol::ParsedResponse& r) {
        if (!r.ok) infoLabel_->setText(qs(r.error));
    });
}

void MainWindow::refreshShowPage() {
    if (!showView_) return;
    static const protocol::EngineStatus kNoStatus;
    const bool connected = engine_->isConnected();
    const bool have = connected && engine_->hasStatus();
    const protocol::EngineStatus& s = have ? engine_->lastStatus() : kNoStatus;
    const int n = static_cast<int>(project_.cues.size());
    const int playing = (have && playingCue_ >= 0 && playingCue_ < n) ? playingCue_ : -1;
    if (playing >= 0) startFromZero_ = false;
    // Depois do PANIC, e enquanto nada toca, o GO volta a comecar na primeira cue.
    const int next = (have && s.nextCue >= 0 && s.nextCue < n) ? s.nextCue : (have && startFromZero_ && playing < 0 && n > 0 ? 0 : -1);

    // Linhas, cartao "A seguir" e onda: so quando o projeto, o cue no ar ou o seguinte mudam.
    const bool rebuild = showRowsDirty_ || playing != showRowsPlaying_ || next != showRowsNext_;
    if (rebuild) {
        const double progress = countdown_.duration > 0.0 ? std::clamp(countdown_.elapsed / countdown_.duration, 0.0, 1.0) : 0.0;
        showView_->playlist()->setRows(showmap::makeRows(project_, playing, next, progress));
        if (playing >= 0) showView_->playlist()->ensureVisible(playing);
        if (next >= 0 && (playing < 0 || next == playing + 1)) showView_->playlist()->ensureVisible(next);
        if (next >= 0) {
            const Cue& q = project_.cues[static_cast<std::size_t>(next)];
            const double d = q.passSeconds(media_->info(qs(q.path)).duration);
            QString m, tenths;
            showmap::formatBandTime(d, m, tenths);
            showView_->setNext(cueOscId(next) + QStringLiteral("  ") + qs(q.displayName()), d > 0.0 ? m : QStringLiteral("--:--"));
        } else {
            showView_->setNext(have ? tr("End of the playlist") : QString(), QString());
        }
        if (playing >= 0) {
            fillWaveform(showView_->waveform(), project_.cues[static_cast<std::size_t>(playing)]);
        } else {
            showView_->waveform()->setData({}, 0.0, 0.0, false, true);
            showView_->waveform()->setGain(0.0, QString());
            showView_->waveform()->setInOut(0.0, 0.0);
        }
        showRowsDirty_ = false;
        showRowsPlaying_ = playing;
        showRowsNext_ = next;
    }

    // Fim do cue: o estado visual vem sempre do projeto (so muda quando o projeto muda).
    if (playing >= 0) {
        const Cue& q = project_.cues[static_cast<std::size_t>(playing)];
        const EndBehavior b = endBehaviorOf(q);
        QString target;
        if (b == EndBehavior::GoTo) {
            const int k = project_.cueIndex(q.gotoCue);
            if (k >= 0) target = cueOscId(k);
        }
        showView_->endBar()->setBehavior(b, target);
    } else {
        showView_->endBar()->setBehavior(EndBehavior::Follow);
    }
    showView_->endBar()->setEnabledForCue(playing >= 0);
    showView_->actions()->setQuickFadeSeconds(quickFadeSeconds_);
    showView_->actions()->setEnabledForPlaying(have && s.state == "playing");
    showView_->setPaused(have && s.state == "paused");
    showView_->setControlsEnabled(connected);
    if (panicBtn_) panicBtn_->setEnabled(connected);

    showView_->meter()->setLevels(s.levelL, s.levelR);
    if (!connected) showView_->meter()->reset();
    showView_->preview()->setFps(s.fps);
    showView_->preview()->setMediaFps(playing >= 0 ? media_->info(qs(project_.cues[static_cast<std::size_t>(playing)].path)).fps : 0.0);

    QString output;
    bool outputOk = true;
    for (const auto& o : s.outputs)
        if (!o.ok || !o.error.empty()) outputOk = false;
    if (!s.outputs.empty()) output = qs(s.outputs.front().detail.empty() ? s.outputs.front().id : s.outputs.front().detail);
    showView_->setHealth(connected, output, s.audioOk ? qs(s.audioDevice) : QString(), s.fps, outputOk, s.audioError.empty());
}

void MainWindow::tickShowPage(const Countdown& c) {
    if (!showView_ || pages_->currentIndex() != 1) return;
    const bool connected = engine_->isConnected();
    const bool awaiting = connected && engine_->hasStatus() && engine_->lastStatus().awaitingGo;
    showView_->timeBand()->setData(showmap::makeBandData(c, awaiting, connected, warnSeconds_, dangerSeconds_));
    showView_->timeBand()->tick(0.040);
    showView_->meter()->tick(0.040);
    showView_->waveform()->setPlayhead(c.active && playingCue_ >= 0 ? playingMediaTime() : -1.0);
    showView_->playlist()->setPlayingProgress(c.duration > 0.0 ? std::clamp(c.elapsed / c.duration, 0.0, 1.0) : 0.0);
}

// PANIC (um clique, sem confirmacao): o motor para tudo sem fade e deixa a saida preta; aqui o Studio
// volta ao principio da lista (selecao e "a seguir" na primeira cue), como se o show comecasse do zero.
void MainWindow::panic() {
    if (!engine_->isConnected()) return;
    protocol::Command c;
    c.type = protocol::CommandType::Panic;
    engine_->send(c, [this](const protocol::ParsedResponse& r) {
        if (!r.ok) QMessageBox::warning(this, tr("Engine"), qs(r.error));
    });
    startFromZero_ = true;
    if (!project_.cues.empty()) playlist_->selectIndex(0);
    showRowsDirty_ = true;
    infoLabel_->setText(tr("PANIC: everything stopped, output black."));
    refreshShowPage();
}

// Menu Saidas: um bloco com os ecras ligados (id, resolucao, placa grafica) e outro com as saidas do
// projeto. O check diz se ha uma saida ativa (motor ligado e a saida a funcionar); sem check = desligada.
// Caixa ao lado do PANIC: a duracao fixa da cue (a que esta no ar; parado, a selecionada) e so o nome do
// ficheiro. O tempo que falta fica no preview e na faixa do Espetaculo.
void MainWindow::updateCueBox() {
    if (!timecode_ || !cueLabel_) return;
    const int n = static_cast<int>(project_.cues.size());
    const int idx = playingCue_ >= 0 ? playingCue_ : selectedCue();
    QString tc = QStringLiteral("--:--:--:--");
    QString name;
    if (idx >= 0 && idx < n) {
        const Cue& q = project_.cues[static_cast<std::size_t>(idx)];
        const auto info = media_->info(qs(q.path));
        const double d = q.passSeconds(info.duration);
        if (d > 0.0) tc = formatTimecode(d, std::max(1.0, info.fps));
        name = QFileInfo(qs(q.path)).fileName();
    }
    if (timecode_->text() != tc) timecode_->setText(tc);
    const QString shown = cueLabel_->fontMetrics().elidedText(name, Qt::ElideMiddle, cueLabel_->width());
    if (cueLabel_->text() != shown) cueLabel_->setText(shown);
    cueLabel_->setToolTip(name);
}

void MainWindow::rebuildOutputsInfo() {
    for (QAction* a : outputsInfoActions_) {
        outputsMenu_->removeAction(a);
        a->deleteLater();
    }
    outputsInfoActions_.clear();

    std::vector<protocol::DisplayInfo> displays;
#ifdef Q_OS_WIN
    displays = smartplayer::enumerateDisplays();
#endif
    const bool connected = engine_ && engine_->isConnected() && engine_->hasStatus();
    std::vector<protocol::OutputStatus> status;
    if (connected) status = engine_->lastStatus().outputs;
    const OutputsOverview ov = buildOutputsOverview(displays, project_.outputs, status, connected);

    auto add = [&](const QString& text, bool checked, bool header) {
        QAction* a = new QAction(text, outputsMenu_);
        if (header) {
            a->setEnabled(false);
        } else {
            a->setCheckable(true);
            a->setChecked(checked);
            connect(a, &QAction::triggered, this, [this] { openOutputs(); });
        }
        outputsMenu_->insertAction(outputsInfoAnchor_, a);
        outputsInfoActions_.push_back(a);
    };
    auto resolution = [](const protocol::DisplayInfo& d) {
        QString s = QStringLiteral("%1\u00d7%2").arg(d.width).arg(d.height);
        if (d.refreshHz > 0.0) s += QStringLiteral(" @ %1 Hz").arg(std::lround(d.refreshHz));
        return s;
    };

    add(tr("Displays"), false, true);
    if (ov.displays.empty()) {
        add(tr("No displays detected"), false, true);
    }
    for (const auto& d : ov.displays) {
        QStringList parts{qs(d.display.id), qs(d.display.name), resolution(d.display)};
        if (!d.display.adapter.empty()) parts << qs(d.display.adapter);
        if (d.display.primary) parts << tr("operator (main screen)");
        if (d.inUse) {
            QStringList names;
            for (const auto& n : d.outputNames) names << qs(n);
            parts << tr("output: %1").arg(names.join(QStringLiteral(", ")));
        }
        add(parts.join(QStringLiteral("  \u00b7  ")), d.inUse, false);
    }
    add(tr("Outputs"), false, true);
    if (ov.outputs.empty()) add(tr("No outputs in this project"), false, true);
    for (const auto& o : ov.outputs) {
        QString type;
        switch (o.type) {
        case OutputType::Display: type = tr("Display"); break;
        case OutputType::Window: type = tr("Window"); break;
        case OutputType::Ndi: type = QStringLiteral("NDI"); break;
        default: type = QStringLiteral("DeckLink"); break;
        }
        QStringList parts{qs(o.name), type};
        if (o.display) {
            parts << qs(o.display->id) << resolution(*o.display);
            if (!o.display->adapter.empty()) parts << qs(o.display->adapter);
        }
        if (!o.enabled) parts << tr("off");
        else if (!o.error.empty()) parts << qs(o.error);
        else if (!o.detail.empty() && o.active && (!o.display || o.detail.find("Janela pequena") != std::string::npos))
            parts << qs(o.detail);
        add(parts.join(QStringLiteral("  \u00b7  ")), o.active, false);
    }
}

void MainWindow::gotoRemaining(double seconds) {
    protocol::Command c;
    c.type = protocol::CommandType::SeekRemaining;
    c.time = seconds;
    engine_->send(c);
}

void MainWindow::seekTo(double fileTime) {
    if (playingCue_ < 0 || playingCue_ >= static_cast<int>(project_.cues.size())) return;
    protocol::Command c;
    c.type = protocol::CommandType::Seek;
    c.time = std::max(0.0, fileTime - project_.cues[static_cast<std::size_t>(playingCue_)].inPoint);
    engine_->sendLatest(QStringLiteral("seek"), c);
    statusMediaTime_ = fileTime;
    countdownClock_.restart();
}

void MainWindow::toggleLoopPlaylist() {
    if (showMode_) {
        loopBtn_->setChecked(project_.loopPlaylist);
        loopAction_->setChecked(project_.loopPlaylist);
        return;
    }
    project_.loopPlaylist = !project_.loopPlaylist;
    loopBtn_->setChecked(project_.loopPlaylist);
    loopAction_->setChecked(project_.loopPlaylist);
    markChanged();
}

void MainWindow::setMasterVolume(double db) {
    project_.masterVolumeDb = std::clamp(db, -60.0, 12.0);
    masterLabel_->setText(tr("%1 dB").arg(project_.masterVolumeDb, 0, 'f', 1));
    // Volume geral é um controlo ao vivo (também em Show Mode).
    dirty_ = true;
    updateTitle();
    pushTimer_.start();
}

// ------------------------------------------------------------------ show e motor

void MainWindow::applyPreferences() {
    quickFadeSeconds_ = prefs::quickFadeSeconds();
    warnSeconds_ = prefs::countdownWarnSeconds();
    dangerSeconds_ = prefs::countdownDangerSeconds();
    showRowsDirty_ = true;
    syncStartupConfig();
    sendEngineSettings();
    sendApiReload();
    applyOsc();
    playlist_->refresh();
    updateSelection();
    pushTimer_.start(); // alvo de normalização pode ter mudado
}

void MainWindow::sendEngineSettings() {
    protocol::Command c;
    c.type = protocol::CommandType::SetSettings;
    c.settings = prefs::engineSettings();
    engine_->send(c);
}

// A configuracao da API vive no engine_config.json (o motor e quem a serve): o dialogo grava-a
// e aqui pede-se ao motor que a releia, sem o reiniciar nem interromper o video.
void MainWindow::sendApiReload() {
    if (!engine_->isConnected()) return;
    protocol::Command c;
    c.type = protocol::CommandType::ReloadApi;
    engine_->send(c);
}

#ifdef SMARTPLAYER_HAVE_MEDIA_CHECK
void MainWindow::openCheckFile() {
    if (showMode_) return;
    if (checkDialog_) { // ja aberta: traz para a frente
        checkDialog_->raise();
        checkDialog_->activateWindow();
        return;
    }
    checkDialog_ = new CheckFileDialog(project_.width, project_.height, this); // apaga-se ao fechar
    checkDialog_->show();
}

void MainWindow::openOptimize() {
    if (showMode_) return;
    QVector<OptimizeCueInput> cues;
    for (const Cue& c : project_.cues) {
        if (c.path.empty()) continue;
        cues.push_back({qs(c.id), qs(c.name), qs(c.path), qs(c.optimizedPath)});
    }
    if (cues.isEmpty()) {
        QMessageBox::information(this, tr("Optimize video"), tr("The playlist has no files to optimize."));
        return;
    }
    if (projectPath_.isEmpty()) { // as copias otimizadas ficam ao lado do projeto
        const auto b = QMessageBox::question(this, tr("Optimize video"),
                                             tr("Save the project first: the optimized copies are stored next to it. Save now?"));
        if (b != QMessageBox::Yes || !saveProject()) return;
    }
    OptimizeDialog dlg(projectPath_, project_.width, project_.height, cues, this);
    connect(&dlg, &OptimizeDialog::optimizedReady, this, [this](const QString& cueId, const QString& optimizedPath) {
        for (Cue& c : project_.cues) {
            if (qs(c.id) != cueId) continue;
            c.optimizedPath = ss(optimizedPath);
            markChanged(); // grava o projeto e envia-o ao motor
            break;
        }
    });
    dlg.exec();
}
#endif

void MainWindow::openOutputs() {
    if (showMode_) return;
    const Project backup = project_;
    OutputsDialog dlg(project_.width, project_.height, project_.outputs, engine_, this);
    // Ao vivo: o motor aplica logo (sem esperar pelo OK).
    connect(&dlg, &OutputsDialog::liveChanged, this, [this, &dlg] {
        project_.width = dlg.canvasWidth();
        project_.height = dlg.canvasHeight();
        project_.outputs = dlg.outputs();
        pushTimer_.start();
    });
    if (dlg.exec() == QDialog::Accepted) {
        project_.width = dlg.canvasWidth();
        project_.height = dlg.canvasHeight();
        project_.outputs = dlg.outputs();
        markChanged();
    } else {
        project_.width = backup.width;
        project_.height = backup.height;
        project_.outputs = backup.outputs;
        pushTimer_.start();
    }
}

void MainWindow::onEngineConnection(bool connected) {
    engineLabel_->setText(connected ? tr("Engine: connected") : tr("Engine: offline"));
    engineLabel_->setStyleSheet(connected ? QStringLiteral("color: #3c3; padding: 0 8px;")
                                          : QStringLiteral("color: #e44; padding: 0 8px;"));
    if (!connected) {
        resumeBanner_->hide();
        countdown_ = Countdown{};
        playingCue_ = -1;
        if (playlist_) playlist_->setPlaying(-1, 0.0, QString());
        if (meter_) meter_->reset();
        if (showView_) refreshShowPage(); // motor offline: faixa, medidores e acoes a cinzento
    }
    if (connected) sendEngineSettings();
    // Ao ligar, decide no primeiro status: adoptar o show que já está a correr ou enviar o nosso.
    if (connected && adoptedEngineProject_) pushTimer_.start();
}

void MainWindow::onEngineStatus() {
    const auto& s = engine_->lastStatus();
    updateResumeBanner();

    if (!adoptedEngineProject_) {
        adoptedEngineProject_ = true;
        // O Studio abriu (ou reabriu após um crash) com o motor já a tocar um show:
        // mostra esse show em vez de o substituir.
        if (!dirty_ && projectPath_.isEmpty() && !s.projectPath.empty()) {
            auto r = loadProjectFile(s.projectPath);
            if (r.project) {
                const QString last = QSettings().value(QStringLiteral("lastProject")).toString();
                setProject(std::move(*r.project), last);
                showMode_ = s.showMode;
                showModeAction_->setChecked(showMode_);
                updateEditingEnabled();
                infoLabel_->setText(tr("Connected to a running show."));
                return;
            }
        }
        pushTimer_.start();
    }

    if (s.showMode != showMode_) {
        showMode_ = s.showMode;
        showModeAction_->setChecked(showMode_);
        updateEditingEnabled();
        updateTitle();
    }
    if (s.testCard != testBtn_->isChecked()) {
        const QSignalBlocker b(testBtn_);
        testBtn_->setChecked(s.testCard);
    }

    const int previous = playingCue_;
    playingCue_ = s.state == "stopped" ? -1 : s.cue;
    statusMediaTime_ = s.mediaTime;
    countdown_ = computeCountdown(project_, s);
    countdownClock_.restart();
    if (playingCue_ != previous && playingCue_ >= 0 && prefs::selectionFollowsPlayback()) playlist_->selectIndex(playingCue_);
    playlist_->setPlaying(playingCue_, countdown_.duration > 0.0 ? countdown_.elapsed / countdown_.duration : 0.0, qs(s.state));
    playBtn_->setIcon(transportIcon(s.state == "playing" ? TIcon::Pause : TIcon::Play, kIconLight));
    meter_->setLevels(s.levelL, s.levelR);
    preview_->setFps(s.fps);
    preview_->setMediaFps(playingCue_ >= 0 && playingCue_ < static_cast<int>(project_.cues.size())
                              ? media_->info(qs(project_.cues[static_cast<std::size_t>(playingCue_)].path)).fps
                              : 0.0);

    QStringList problems;
    for (const auto& o : s.outputs)
        if (!o.ok || !o.error.empty()) problems << tr("Output %1: %2").arg(qs(o.id), qs(o.error));
    if (!s.error.empty()) problems << qs(s.error);
    if (!s.audioError.empty()) problems << tr("Audio: %1").arg(qs(s.audioError));
    for (const auto& w : s.warnings) problems << qs(w);

    QStringList info; // os fps estão no rodapé, à direita (updatePerf)
    if (s.audioOk) info << QStringLiteral("🔊 ") + qs(s.audioDevice);
    if (s.recovered) info << tr("Engine was restarted and the show resumed");
    if (!problems.isEmpty()) info << QStringLiteral("⚠ ") + problems.join(QStringLiteral("; "));
    infoLabel_->setText(info.join(QStringLiteral("  |  ")));
    refreshShowPage();
}

void MainWindow::updateEditingEnabled() {
    const bool edit = !showMode_;
    for (auto* w : editWidgets_) w->setEnabled(edit);
    for (auto* a : editActions_) a->setEnabled(edit);
    playlist_->setEditable(edit);
    inspector_->setEditable(edit);
    waveform_->setEditable(edit);
    updateUndoActions();
    // Play, pausa, GOTO, volume geral e test card continuam: são controlos ao vivo.
    if (pages_ && showView_) {
        pages_->setCurrentIndex(showMode_ ? 1 : 0);
        if (showMode_) refreshShowPage();
    }
    if (showToggle_) showToggle_->setText(showMode_ ? tr("Leave Show Mode") : tr("Show Mode"));
}

// ------------------------------------------------------------------ desfazer / refazer

void MainWindow::restoreSnapshot(const std::string& json) {
    auto r = parseProject(json);
    if (!r.project) {
        infoLabel_->setText(tr("Could not undo: %1").arg(qs(r.error)));
        updateUndoActions();
        return;
    }
    restoring_ = true;
    const int sel = selectedCue();
    project_ = std::move(*r.project);
    // Medições de som já feitas voltam a ser aplicadas (não fazem parte do desfazer).
    for (auto& q : project_.cues) {
        const AudioAnalysis a = media_->audio(qs(q.path));
        if (a.ready) {
            q.loudness = a.loudness;
            q.peakDb = a.peakDb;
        }
    }
    undoBase_ = serializeProject(project_);
    lastUndoPush_.invalidate(); // o próximo passo nunca se junta a este
    refreshPlaylist();
    playlist_->selectIndex(std::min(sel, static_cast<int>(project_.cues.size()) - 1));
    loopBtn_->setChecked(project_.loopPlaylist);
    loopAction_->setChecked(project_.loopPlaylist);
    markChanged(); // envia para o motor (sem registar: restoring_)
    restoring_ = false;
    updateSelection();
    updateUndoActions();
}

// ------------------------------------------------------------------ definições e atualizações

void MainWindow::openSettings(int tab) {
    SettingsDialog dlg(this, tab, engine_);
    connect(&dlg, &SettingsDialog::checkForUpdatesRequested, this, [this] { checkForUpdates(true); });
    connect(&dlg, &SettingsDialog::preferencesChanged, this, &MainWindow::applyPreferences);
    dlg.exec();
    // Mudança de língua com "reabrir já": fecha (pode ser cancelado, ex. projecto por gravar)
    // e o main() volta a abrir o Studio depois de esta janela desaparecer.
    if (qApp->property("smartplayerRestart").toBool() && !close()) qApp->setProperty("smartplayerRestart", false);
    // Outra placa gráfica: o motor reinicia e retoma o show (o watchdog relança-o com recuperação).
    if (qApp->property("smartplayerRestartEngine").toBool()) {
        qApp->setProperty("smartplayerRestartEngine", false);
        restartEngine();
    }
}


QString MainWindow::livePath() const {
    // O motor lê sempre esta cópia "ao vivo"; o ficheiro do utilizador só muda ao Guardar.
    return QString::fromStdWString((paths::dataDir() / "live" / "live.smartplayer").wstring());
}

bool MainWindow::confirmDiscard() {
    if (!dirty_) return true;
    const auto b = QMessageBox::question(this, tr("Unsaved changes"),
                                         tr("The project has unsaved changes. Save them?"),
                                         QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel);
    if (b == QMessageBox::Save) return saveProject();
    return b == QMessageBox::Discard;
}

void MainWindow::openProject() {
    if (!confirmDiscard()) return;
    const QString path = QFileDialog::getOpenFileName(this, tr("Open project"), QString(),
                                                      tr("Smart Player projects (*.smartplayer)"));
    if (!path.isEmpty()) loadFrom(path);
}

void MainWindow::loadFrom(const QString& path) {
    auto r = loadProjectFile(ss(path));
    if (!r.project) {
        QMessageBox::warning(this, tr("Open project"), tr("Could not open the project:\n%1").arg(qs(r.error)));
        return;
    }
    if (!r.warnings.empty()) {
        QStringList w;
        for (const auto& s : r.warnings) w << qs(s);
        QMessageBox::information(this, tr("Open project"),
                                 tr("The project was opened with corrections:\n%1").arg(w.join('\n')));
    }
    setProject(std::move(*r.project), path);
}

bool MainWindow::saveProject() {
    if (projectPath_.isEmpty()) return saveProjectAs();
    std::string err;
    if (!saveProjectFile(project_, ss(projectPath_), &err)) {
        QMessageBox::critical(this, tr("Save"), tr("Could not save:\n%1").arg(qs(err)));
        return false;
    }
    dirty_ = false;
    QSettings().setValue(QStringLiteral("lastProject"), projectPath_);
    syncStartupConfig();
    updateTitle();
    return true;
}

bool MainWindow::saveProjectAs() {
    QString path = QFileDialog::getSaveFileName(this, tr("Save project"), projectPath_,
                                                tr("Smart Player projects (*.smartplayer)"));
    if (path.isEmpty()) return false;
    if (!path.endsWith(QStringLiteral(".smartplayer"), Qt::CaseInsensitive)) path += QStringLiteral(".smartplayer");
    projectPath_ = path;
    project_.name = ss(QFileInfo(path).completeBaseName());
    return saveProject();
}

void MainWindow::setShowMode(bool on) {
    if (!on && showMode_ && prefs::confirmLeaveShowMode()) {
        const auto b = QMessageBox::question(this, tr("Show Mode"), tr("Leave Show Mode and unlock editing?"));
        if (b != QMessageBox::Yes) {
            showModeAction_->setChecked(true);
            return;
        }
    }
    showMode_ = on;
    showModeAction_->setChecked(on);
    protocol::Command c;
    c.type = protocol::CommandType::SetShowMode;
    c.on = on;
    engine_->send(c);
    updateEditingEnabled();
    updateTitle();
}

void MainWindow::startEngine() {
    smartplayer::clearStopMarker(smartplayer::paths::stopMarkerFile()); // o operador quer o motor
    pushToEngine(); // garante que a cópia ao vivo existe
    if (!engine_->startEngine(livePath()))
        QMessageBox::warning(this, tr("Engine"), tr("smartplayer-watchdog was not found next to the Studio."));
}

void MainWindow::restartEngine() {
    if (!engine_->isConnected()) {
        startEngine(); // parado: arranca já com a placa nova
        return;
    }
    protocol::Command c;
    c.type = protocol::CommandType::Restart;
    engine_->send(c, [this](const protocol::ParsedResponse& r) {
        if (!r.ok) QMessageBox::warning(this, tr("Engine"), qs(r.error));
        else infoLabel_->setText(tr("Restarting the engine..."));
    });
}

void MainWindow::stopEngine() {
    const auto b = QMessageBox::question(this, tr("Stop engine"),
                                         tr("Stop the engine? All outputs will go dark."));
    if (b != QMessageBox::Yes) return;
    QString err;
    if (!shutdownEngine(&err)) QMessageBox::warning(this, tr("Engine"), err);
}

bool MainWindow::sendAndWait(const protocol::Command& c, bool disconnectIsOk, QString* refusedError) {
    struct Result {
        bool refused = false;
        QString error;
    };
    auto result = std::make_shared<Result>();
    QEventLoop loop;
    QTimer timeout;
    timeout.setSingleShot(true);
    connect(&timeout, &QTimer::timeout, &loop, &QEventLoop::quit);
    if (disconnectIsOk)
        connect(engine_, &EngineClient::connectionChanged, &loop, [&loop](bool up) {
            if (!up) loop.quit();
        });
    QPointer<QEventLoop> guard(&loop);
    engine_->send(c, [result, guard, disconnectIsOk](const protocol::ParsedResponse& r) {
        if (!r.ok) {
            result->refused = true;
            result->error = qs(r.error);
        } else if (disconnectIsOk) {
            return; // aceitou: espera pela desligacao do motor
        }
        if (guard) guard->quit();
    });
    timeout.start(5000);
    loop.exec();
    if (result->refused && refusedError) *refusedError = result->error;
    return !result->refused;
}

bool MainWindow::shutdownEngine(QString* error) {
    // A marca impede que a tarefa "Guard" volte a levantar o motor que o operador mandou parar.
    smartplayer::writeStopMarker(smartplayer::paths::stopMarkerFile());
    protocol::Command c;
    c.type = protocol::CommandType::Shutdown;
    if (sendAndWait(c, true, error)) return true;
    smartplayer::clearStopMarker(smartplayer::paths::stopMarkerFile()); // recusado: o motor continua
    return false;
}

void MainWindow::syncStartupConfig() {
    const auto file = smartplayer::paths::startupConfigFile();
    const smartplayer::StartupConfig before = smartplayer::loadStartupConfig(file);
    smartplayer::StartupConfig cfg = before;
    cfg.policy = prefs::startupPolicy() == QLatin1String("resume") ? smartplayer::StartupPolicy::Resume
                                                                     : smartplayer::StartupPolicy::Safe;
    QString last = projectPath_;
    if (last.isEmpty()) {
        // Sem projeto aberto (ex. arranque): nao apagar o ultimo projeto valido.
        const QString saved = QSettings().value(QStringLiteral("lastProject")).toString();
        if (!saved.isEmpty() && QFileInfo::exists(saved)) last = saved;
    }
    if (!last.isEmpty()) cfg.lastProject = ss(last);
    if (cfg == before) return;
    smartplayer::saveStartupConfig(file, cfg);
}

void MainWindow::updateResumeBanner() {
    const auto& s = engine_->lastStatus();
    const bool show = engine_->isConnected() && engine_->hasStatus() && s.awaitingGo;
    resumeBanner_->setVisible(show);
    if (!show) return;
    resumeLabel_->setText(tr("The PC restarted. Outputs are black until you resume. Last position: cue %1 at %2 s.")
                              .arg(qs(s.resumeCueId))
                              .arg(s.resumeTime, 0, 'f', 1));
}

void MainWindow::checkForUpdates(bool userInitiated) {
    updateCheckIsManual_ = userInitiated;
    updater_->check();
}

void MainWindow::setUpdateLabel(const QString& html) {
    updateLabel_->setText(html);
    updateLabel_->setVisible(!html.isEmpty());
}

void MainWindow::onUpdateAvailable(const UpdateInfo& info) {
    const bool newVersion = !availableUpdate_ || availableUpdate_->version != info.version;
    availableUpdate_ = info;
    if (newVersion) readyInstaller_.clear();
    if (!downloading_ && readyInstaller_.isEmpty())
        setUpdateLabel(tr("Version %1 available — <a href=\"#\">see what's new</a>").arg(info.version));
    // A janela abre sozinha uma vez por versão, mas nunca em Show Mode nem com uma cue no ar
    // (não pode aparecer por cima do show). O aviso no rodapé fica sempre.
    const bool showBusy = showMode_ || playingCue_ >= 0;
    if (updateCheckIsManual_ || (!promptedVersions_.contains(info.version) && !showBusy)) {
        promptedVersions_.insert(info.version);
        showUpdateDialog();
    }
}

void MainWindow::showUpdateDialog() {
    if (!availableUpdate_) return;
    if (updateDialog_) {
        updateDialog_->raise();
        updateDialog_->activateWindow();
        return;
    }
    auto* dlg = new UpdateDialog(*availableUpdate_, this);
    dlg->setAttribute(Qt::WA_DeleteOnClose);
    updateDialog_ = dlg;
    if (!readyInstaller_.isEmpty()) dlg->setReady();
    connect(dlg, &UpdateDialog::updateNowRequested, this, [this] {
        if (showMode_) {
            if (updateDialog_) updateDialog_->setFailed(tr("Turn off Show Mode before updating."));
            return;
        }
        if (!readyInstaller_.isEmpty()) {
            if (updateDialog_) updateDialog_->setReady();
            return;
        }
        if (downloading_ || !availableUpdate_) return;
        downloading_ = true;
        updater_->download(*availableUpdate_);
    });
    connect(dlg, &UpdateDialog::installNowRequested, this, [this] {
        if (readyInstaller_.isEmpty()) return;
        installUpdate(readyInstaller_, false);
    });
    dlg->show();
}

void MainWindow::installUpdate(const QString& installerPath, bool ask) {
    if (showMode_) {
        QMessageBox::warning(this, tr("Update"), tr("Turn off Show Mode before updating."));
        return;
    }
    // O motor pára durante a instalação: confirma sempre se houver uma cue no ar.
    if (ask || playingCue_ >= 0) {
        const auto b = QMessageBox::question(
            this, tr("Update"),
            tr("The update is ready. The engine will stop and the outputs will go dark while it installs. Install now?"));
        if (b != QMessageBox::Yes) return;
    }
    if (!confirmDiscard()) return;
    dirty_ = false; // já tratado: não perguntar outra vez ao fechar

    // O Guard nao deve relancar o motor enquanto o instalador trabalha (o Studio novo limpa a marca).
    smartplayer::writeStopMarker(smartplayer::paths::stopMarkerFile());
    auto launch = [this, installerPath] {
        const QStringList args = {QStringLiteral("/SILENT"), QStringLiteral("/SUPPRESSMSGBOXES"),
                                  QStringLiteral("/NORESTART"), QStringLiteral("/RELAUNCH=1")};
        if (!QProcess::startDetached(installerPath, args)) {
            QMessageBox::critical(this, tr("Update"), tr("Could not start the installer."));
            smartplayer::clearStopMarker(smartplayer::paths::stopMarkerFile());
            return;
        }
        qApp->quit();
    };

    if (!engine_->isConnected()) {
        launch();
        return;
    }
    // Pára o motor de forma limpa antes de substituir os ficheiros.
    protocol::Command c;
    c.type = protocol::CommandType::Shutdown;
    auto launched = std::make_shared<bool>(false);
    auto once = [launch, launched] {
        if (*launched) return;
        *launched = true;
        launch();
    };
    engine_->send(c, [once](const protocol::ParsedResponse&) { QTimer::singleShot(500, once); });
    QTimer::singleShot(4000, this, once); // se o motor não responder, o instalador trata dele
}

void MainWindow::recordUndo() {
    if (restoring_) return;
    std::string now = serializeProject(project_);
    if (now == undoBase_) return;
    if (undoBase_.empty()) { // ainda sem estado base: este passa a sê-lo
        undoBase_ = std::move(now);
        return;
    }
    // Alterações seguidas (ex. rodar um valor, várias teclas) ficam num só passo.
    if (undoStack_.empty() || !lastUndoPush_.isValid() || lastUndoPush_.elapsed() > 400) {
        undoStack_.push_back(std::move(undoBase_));
        while (undoStack_.size() > kMaxUndo) undoStack_.pop_front();
    }
    lastUndoPush_.restart();
    undoBase_ = std::move(now);
    redoStack_.clear();
    updateUndoActions();
}

void MainWindow::clearUndo() {
    undoStack_.clear();
    redoStack_.clear();
    undoBase_ = serializeProject(project_);
    lastUndoPush_.invalidate();
    updateUndoActions();
}

void MainWindow::undo() {
    if (showMode_) return;
    recordUndo(); // inclui alterações ainda por registar
    if (undoStack_.empty()) return;
    redoStack_.push_back(undoBase_);
    std::string target = std::move(undoStack_.back());
    undoStack_.pop_back();
    restoreSnapshot(target);
}

void MainWindow::redo() {
    if (showMode_ || redoStack_.empty()) return;
    undoStack_.push_back(undoBase_);
    std::string target = std::move(redoStack_.back());
    redoStack_.pop_back();
    restoreSnapshot(target);
}

void MainWindow::updateUndoActions() {
    if (undoAction_) undoAction_->setEnabled(!showMode_ && !undoStack_.empty());
    if (redoAction_) redoAction_->setEnabled(!showMode_ && !redoStack_.empty());
}

Countdown MainWindow::currentCountdown() const {
    if (!engine_->isConnected()) return {};
    return advanceCountdown(countdown_, countdownClock_.elapsed() / 1000.0);
}

void MainWindow::updateTitle() {
    QString t = QStringLiteral("Smart Player - %1").arg(qs(project_.name));
    if (dirty_) t += QStringLiteral(" *");
    if (showMode_) t += QStringLiteral("  [") + tr("SHOW MODE") + QStringLiteral("]");
    setWindowTitle(t);
}
