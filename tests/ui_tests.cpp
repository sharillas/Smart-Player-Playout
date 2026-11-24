// Testes da biblioteca de interface (smartplayer_ui) sem ecra: QT_QPA_PLATFORM=offscreen.
#include "ui/check_report.h"
#include "ui/end_behavior_bar.h"
#include "ui/hardware_meter.h"
#include "ui/panic_button.h"
#include "ui/show_mapping.h"
#include "ui/show_playlist.h"
#include "ui/side_drawer.h"
#include "ui/stage_actions_bar.h"
#include "ui/stage_button.h"
#include "ui/theme.h"
#include "ui/time_band.h"

#include "smartplayer/core/countdown.h"
#include "smartplayer/core/cue_end.h"
#include "smartplayer/core/media_model.h"
#include "smartplayer/core/optimize_plan.h"
#include "smartplayer/core/verdict.h"
#include "smartplayer/core/project.h"

#include <QAbstractButton>
#include <QApplication>
#include <QColor>
#include <QElapsedTimer>
#include <QLabel>
#include <QMouseEvent>
#include <QPushButton>
#include <QtGlobal>

#include <cmath>
#include <cstdio>
#include <vector>

namespace {
int g_failures = 0;
int g_checks = 0;
} // namespace

#define CHECK(cond)                                                                    \
    do {                                                                               \
        ++g_checks;                                                                    \
        if (!(cond)) {                                                                 \
            ++g_failures;                                                              \
            std::printf("FALHOU %s:%d: %s\n", __FILE__, __LINE__, #cond);              \
        }                                                                              \
    } while (0)

static int g_styleWarnings = 0;
static void countWarnings(QtMsgType, const QMessageLogContext&, const QString& msg) {
    if (msg.contains("stylesheet", Qt::CaseInsensitive) || msg.contains("Could not parse")) ++g_styleWarnings;
}

void testTheme(QApplication& app) {
    using smartplayer::TimeState;
    CHECK(theme::bg() == QColor(0x0b0e14) && theme::accent() == QColor(0x38bdf8));
    CHECK(theme::stateFill(TimeState::Danger) == QColor(0x6b231f));
    CHECK(theme::stateBand(TimeState::Playing) == QColor(0x10261b));
    CHECK(theme::stateText(TimeState::AwaitingGo) == QColor(0x7fd3fb));
    qInstallMessageHandler(countWarnings);
    theme::apply(app);
    qInstallMessageHandler(nullptr);
    CHECK(g_styleWarnings == 0);
    CHECK(!theme::styleSheet().isEmpty());

    StageButton chip("Loop", StageButton::Role::Chip), go("GO", StageButton::Role::Go);
    CHECK(chip.property("role").toString() == "chip" && chip.isCheckable());
    CHECK(go.property("role").toString() == "go" && !go.isCheckable());
    CHECK(chip.minimumHeight() >= 34 && go.minimumHeight() >= 50);
}

static QColor pixelAt(QWidget& w, QPoint p) { return QColor(w.grab().toImage().pixel(p)); }
static QPoint centerOf(const QRect& r) { return r.center(); }

void testHardwareMeter() {
    HardwareMeter m;
    m.resize(92, 200);
    m.setLevels(1.0, 0.0);
    m.tick(0.04);
    CHECK(pixelAt(m, centerOf(m.segmentRect(0, 0))) == theme::ok());
    CHECK(pixelAt(m, centerOf(m.segmentRect(0, 29))) == theme::danger());
    CHECK(pixelAt(m, centerOf(m.segmentRect(0, 23))) == theme::warn());
    CHECK(pixelAt(m, centerOf(m.segmentRect(1, 0))) == theme::meterOff());
    m.setLevels(0.0, 0.0);
    m.tick(0.5); // o nivel desce 20 dB; o marcador de pico fica
    CHECK(pixelAt(m, centerOf(m.segmentRect(0, 28))) == theme::meterOff());
    CHECK(pixelAt(m, centerOf(m.segmentRect(0, 29))) == theme::danger());
    m.setLevels(std::nan(""), -4.0); // lixo: nada de crash nem de valores estranhos
    m.tick(0.04);
    CHECK(std::isfinite(m.model(0).levelDb) && std::isfinite(m.model(1).levelDb));
    m.reset();
    CHECK(m.model(0).lit() == 0 && m.model(1).lit() == 0);
}

void testTimeBand() {
    using smartplayer::TimeState;
    TimeBand b;
    b.resize(400, 84);
    for (TimeState s : {TimeState::Idle, TimeState::Playing, TimeState::Warn, TimeState::Danger, TimeState::Paused,
                        TimeState::Loading, TimeState::AwaitingGo}) {
        TimeBandData d;
        d.state = s;
        d.progress = 0.5;
        d.label = "NOW";
        d.title = "Opening";
        d.time = "00:42";
        d.tenths = ".3";
        b.setData(d);
        CHECK(pixelAt(b, QPoint(60, 6)) == theme::stateFill(s));  // zona ja decorrida (metade esquerda)
        CHECK(pixelAt(b, QPoint(380, 6)) == theme::stateBand(s)); // zona por decorrer
    }
    TimeBandData z;
    z.state = TimeState::Idle;
    z.progress = 0.0;
    b.setData(z); // sem textos: nao rebenta
    CHECK(pixelAt(b, QPoint(60, 6)) == theme::stateBand(TimeState::Idle));
    TimeBandData d2;
    d2.state = TimeState::Danger;
    d2.progress = 1.0;
    b.setData(d2);
    CHECK(b.pulse() == 0.0);
    b.tick(0.25);
    CHECK(b.pulse() > 0.0 && b.pulse() <= 1.0);
    d2.state = TimeState::Playing;
    b.setData(d2);
    b.tick(0.25);
    CHECK(b.pulse() == 0.0);
}

void testEndBehaviorBar() {
    using smartplayer::EndBehavior;
    EndBehaviorBar bar;
    std::vector<EndBehavior> chosen;
    int gotoAsked = 0;
    QObject::connect(&bar, &EndBehaviorBar::chosen, [&](EndBehavior e) { chosen.push_back(e); });
    QObject::connect(&bar, &EndBehaviorBar::gotoRequested, [&](const QPoint&) { ++gotoAsked; });
    auto btn = [&](const char* n) { return bar.findChild<QPushButton*>(n); };
    bar.setBehavior(EndBehavior::Loop);
    CHECK(btn("endLoop")->isChecked() && !btn("endHold")->isChecked() && !btn("endFollow")->isChecked());
    btn("endHold")->click();
    CHECK(chosen.size() == 1 && chosen[0] == EndBehavior::Hold);
    CHECK(btn("endLoop")->isChecked() && !btn("endHold")->isChecked()); // o estado so muda por setBehavior
    btn("endLoop")->click();
    CHECK(chosen.size() == 2 && chosen[1] == EndBehavior::Loop);
    CHECK(btn("endLoop")->isChecked());
    btn("endGoto")->click();
    CHECK(gotoAsked == 1 && chosen.size() == 2);
    CHECK(!btn("endGoto")->isChecked());
    bar.setBehavior(EndBehavior::GoTo, "Q7");
    CHECK(btn("endGoto")->isChecked() && btn("endGoto")->text().contains("Q7"));
    bar.setEnabledForCue(false);
    CHECK(!btn("endLoop")->isEnabled());
}

void testStageActionsBar() {
    StageActionsBar bar;
    int out = 0, hold = 0;
    QObject::connect(&bar, &StageActionsBar::fadeOutRequested, [&] { ++out; });
    QObject::connect(&bar, &StageActionsBar::fadeOutHoldRequested, [&] { ++hold; });
    bar.setEnabledForPlaying(true);
    bar.setQuickFadeSeconds(2.5);
    CHECK(bar.findChild<QPushButton*>("fadeOut")->text().contains("2.5"));
    bar.findChild<QPushButton*>("fadeOut")->click();
    bar.findChild<QPushButton*>("fadeOutHold")->click();
    CHECK(out == 1 && hold == 1);
    // Os GOTO 30/20/10 sairam da interface (ficam so no OSC/API).
    CHECK(!bar.findChild<QPushButton*>("goto30") && !bar.findChild<QPushButton*>("goto20") &&
          !bar.findChild<QPushButton*>("goto10"));
    bar.setEnabledForPlaying(false);
    bar.findChild<QPushButton*>("fadeOut")->click();
    CHECK(out == 1);
}

void testShowPlaylist() {
    ShowPlaylist pl;
    pl.resize(170, 200);
    std::vector<ShowCueRow> rows;
    for (int i = 0; i < 200; ++i) {
        ShowCueRow r;
        r.number = QString::number(i + 1);
        r.name = (i == 3) ? QString(300, 'x') : QString("Cue %1").arg(i + 1);
        r.playing = (i == 1);
        r.next = (i == 2);
        r.progress = 0.4;
        rows.push_back(r);
    }
    pl.setRows(rows);
    CHECK(!pl.grab().toImage().isNull()); // nome de 300 caracteres: corta, nao rebenta
    pl.ensureVisible(150);
    CHECK(pl.rect().intersects(pl.rowRect(150)));
    int played = -1;
    QObject::connect(&pl, &ShowPlaylist::playRequested, [&](int i) { played = i; });
    const QPoint inRow = pl.rowRect(150).center();
    QMouseEvent dbl(QEvent::MouseButtonDblClick, QPointF(inRow), QPointF(pl.mapToGlobal(inRow)), Qt::LeftButton,
                    Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(&pl, &dbl);
    CHECK(played == 150);
    pl.setRows({}); // lista vazia
    CHECK(!pl.grab().toImage().isNull());
}

void testShowMapping() {
    QString m, t;
    showmap::formatBandTime(42.34, m, t);
    CHECK(m == "00:42" && t == ".3");
    showmap::formatBandTime(0.0, m, t);
    CHECK(m == "00:00" && t == ".0");
    showmap::formatBandTime(3599.95, m, t);
    CHECK(m == "59:59" && t == ".9");
    showmap::formatBandTime(3600.0, m, t);
    CHECK(m == "1:00:00" && t == ".0");
    showmap::formatBandTime(-5.0, m, t);
    CHECK(m == "00:00" && t == ".0");
    showmap::formatBandTime(std::nan(""), m, t);
    CHECK(m == "00:00" && t == ".0");
    showmap::formatBandTime(0.3, m, t);
    CHECK(m == "00:00" && t == ".3");

    smartplayer::Countdown c;
    auto off = showmap::makeBandData(c, false, false, 30, 10);
    CHECK(off.state == smartplayer::TimeState::Idle && off.time == "--:--" && !off.label.isEmpty());
    auto idle = showmap::makeBandData(c, false, true, 30, 10);
    CHECK(idle.state == smartplayer::TimeState::Idle && idle.time == "--:--");
    c.active = true;
    c.running = true;
    c.remaining = 8.0;
    c.elapsed = 52.0;
    c.duration = 60.0;
    c.cueNumber = 2;
    c.cueName = "Opening";
    c.state = "playing";
    auto d = showmap::makeBandData(c, false, true, 30, 10);
    CHECK(d.state == smartplayer::TimeState::Danger && d.time == "00:08" && d.title == "Opening");
    CHECK(d.label.contains("2"));
    CHECK(std::fabs(d.progress - 52.0 / 60.0) < 1e-9);
    c.duration = 0.0;
    CHECK(showmap::makeBandData(c, false, true, 30, 10).progress == 0.0);
    c.loops = true;
    CHECK(showmap::makeBandData(c, false, true, 30, 10).state == smartplayer::TimeState::Playing);
    c.cueLabel = "INTRO";
    CHECK(showmap::makeBandData(c, false, true, 30, 10).title == "INTRO");
    CHECK(showmap::makeBandData(c, true, true, 30, 10).state == smartplayer::TimeState::AwaitingGo);

    smartplayer::Project p;
    for (int i = 0; i < 3; ++i) {
        smartplayer::Cue q;
        q.id = "Q" + std::to_string(i + 1);
        q.name = "Cue" + std::to_string(i + 1);
        p.cues.push_back(q);
    }
    smartplayer::setEndBehavior(p.cues[0], smartplayer::EndBehavior::Loop);
    smartplayer::setEndBehavior(p.cues[2], smartplayer::EndBehavior::Hold);
    auto rows = showmap::makeRows(p, 1, 2, 0.25);
    CHECK(rows.size() == 3 && rows[0].badges == "\u221e" && rows[2].badges == "\u275a\u275a" && rows[1].badges.isEmpty());
    CHECK(rows[1].playing && rows[1].progress == 0.25 && !rows[0].playing && rows[2].next && !rows[1].next);
    CHECK(rows[0].number == "1" && rows[2].name == "Cue3");
    p.cues[1].label = "INTRO";
    CHECK(showmap::makeRows(p, -1, -1, 0.0)[1].number == "INTRO");
    smartplayer::setEndBehavior(p.cues[1], smartplayer::EndBehavior::Clear);
    CHECK(showmap::makeRows(p, -1, -1, 0.0)[1].badges == "\u2715");
    smartplayer::setEndBehavior(p.cues[1], smartplayer::EndBehavior::GoTo, "Q1");
    CHECK(showmap::makeRows(p, -1, -1, 0.0)[1].badges == "\u2192");
    CHECK(showmap::makeRows(p, -1, -1, 0.0).size() == 3);
    CHECK(showmap::makeRows(smartplayer::Project{}, -1, -1, 0.0).empty());
}

// Deixa o ciclo de eventos correr (ate 1,5 s) enquanto a condicao nao se cumpre: as animacoes precisam dele.
template <class F>
void waitFor(F done) {
    QElapsedTimer t;
    t.start();
    while (!done() && t.elapsed() < 1500) QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
}

// PANIC: um so clique dispara (sem confirmacao) e o botao desligado nao dispara.
void testPanicButton() {
    PanicButton b;
    int fired = 0;
    QObject::connect(&b, &PanicButton::panicRequested, [&] { ++fired; });
    CHECK(b.text() == QStringLiteral("PANIC"));
    b.click();
    CHECK(fired == 1);
    b.click();
    CHECK(fired == 2);
    b.setEnabled(false);
    b.click();
    CHECK(fired == 2);
}

void testSideDrawer() {
    auto* content = new QLabel("conteudo");
    SideDrawer d("Cue settings", content);
    d.resize(SideDrawer::kTabWidth, 400);
    auto* tab = d.findChild<QAbstractButton*>("drawerTab");
    CHECK(tab != nullptr && tab->isCheckable());

    // Fechado: so a aba, largura fixa; o conteudo escondido.
    d.setOpen(false, false);
    CHECK(!d.isOpen());
    CHECK(d.minimumWidth() == SideDrawer::kTabWidth && d.maximumWidth() == SideDrawer::kTabWidth);
    CHECK(content->isHidden() && tab && !tab->isChecked());

    // Aberto sem animacao: o splitter pode redimensionar (maximo livre) mas nunca abaixo do minimo.
    int toggles = 0;
    bool last = false;
    QObject::connect(&d, &SideDrawer::openChanged, [&](bool o) { ++toggles; last = o; });
    d.setOpen(true, false);
    CHECK(d.isOpen() && toggles == 1 && last);
    CHECK(d.minimumWidth() == SideDrawer::kTabWidth + SideDrawer::kMinOpenWidth);
    CHECK(d.maximumWidth() > 4000);
    CHECK(!content->isHidden() && tab->isChecked());
    d.setOpen(true, false); // repetir nao volta a emitir
    CHECK(toggles == 1);

    // Clicar na aba fecha e volta a abrir (o estado muda logo; a largura chega a seguir).
    tab->click();
    CHECK(!d.isOpen() && toggles == 2 && !last);
    waitFor([&] { return d.maximumWidth() == SideDrawer::kTabWidth && content->isHidden(); });
    CHECK(d.maximumWidth() == SideDrawer::kTabWidth && content->isHidden());
    tab->click();
    CHECK(d.isOpen() && toggles == 3);
    waitFor([&] { return d.maximumWidth() > 4000; });
    CHECK(d.maximumWidth() > 4000);

    // A largura de abertura nunca fica abaixo do minimo e e a que a animacao procura.
    d.setOpenWidth(100);
    CHECK(d.openWidth() == SideDrawer::kMinOpenWidth);
    d.setOpenWidth(420);
    CHECK(d.openWidth() == 420);
    d.setOpen(false, false);
    d.setOpen(true, true); // com animacao: o estado e imediato, a largura chega la
    CHECK(d.isOpen());
    waitFor([&] { return d.maximumWidth() > 4000; });
    CHECK(d.maximumWidth() > 4000 && d.minimumWidth() == SideDrawer::kTabWidth + SideDrawer::kMinOpenWidth);
    d.setOpen(false, true);
    waitFor([&] { return d.maximumWidth() == SideDrawer::kTabWidth && content->isHidden(); });
    CHECK(d.maximumWidth() == SideDrawer::kTabWidth && content->isHidden());

    // A aba pinta o fundo do tema.
    d.setOpen(false, false);
    d.resize(SideDrawer::kTabWidth, 400);
    d.show();
    const QImage img = d.grab().toImage();
    CHECK(img.width() >= SideDrawer::kTabWidth && QColor(img.pixel(img.width() - 3, img.height() - 8)) == theme::panel());
}

// Relatorio da verificacao de um ficheiro (o texto que o botao "Check file" mostra).
void testCheckReport() {
    using namespace smartplayer;

    MachineProfile m;
    m.gpus.push_back({"AMD Radeon PRO W6800", "amd", 32768, true});
    m.cpuName = "Intel(R) Core(TM) i7-3770";
    m.cpuThreads = 8;
    m.ramMb = 32710;
    m.hwProbeOk = true;
    m.hwDecode.push_back({"h264", 8, "420", 4096, 2304});
    m.diskReadMBps = 380;

    MediaFileInfo notch;
    notch.ok = true;
    notch.hasVideo = true;
    notch.codec = "notchlc";
    notch.width = 5184;
    notch.height = 1344;
    notch.bitDepth = 12;
    notch.chroma = "444";
    notch.hasAlpha = true;
    notch.fpsAverage = notch.fpsNominal = 50;
    notch.bitrateAvgMbps = notch.bitratePeakMbps = 1573;
    notch.durationSec = 89.2;
    DecodeTest slow;
    slow.done = slow.ok = true;
    slow.speed = 0.47;
    VerdictContext vc;
    vc.test = slow;
    const Verdict red = computeVerdict(m, notch, vc);
    OptimizeContext oc;
    const OptimizeProposal prop = chooseOptimizeTarget(m, notch, red, oc);
    const QString h = CheckReport::html(notch, m, slow, red, prop);
    CHECK(red.level == Level::Red);
    CHECK(h.contains(CheckReport::headline(Level::Red)));
    CHECK(h.contains(QStringLiteral("NotchLC")));
    CHECK(h.contains(QStringLiteral("5184")) && h.contains(QStringLiteral("1344")));
    CHECK(h.contains(QStringLiteral("0.47")));                      // a velocidade medida
    CHECK(h.contains(QStringLiteral("Hardware video decoders")));   // o que a placa descodifica...
    CHECK(!h.contains(QStringLiteral("not used by the player yet"))); // ...e o leitor já usa
    CHECK(h.contains(QStringLiteral("AMD Radeon PRO W6800")));       // a placa desta maquina
    CHECK(h.contains(CheckReport::reasonLine(red.reasons.front(), m)));
    if (prop.target != OptTarget::None) CHECK(h.contains(CheckReport::targetName(prop.target)));

    // Verde: sem sugestao de conversao.
    MediaFileInfo ok;
    ok.ok = ok.hasVideo = true;
    ok.codec = "h264";
    ok.width = 1920;
    ok.height = 1080;
    ok.bitDepth = 8;
    ok.chroma = "420";
    ok.fpsAverage = ok.fpsNominal = 25;
    ok.bitrateAvgMbps = ok.bitratePeakMbps = 8;
    DecodeTest fast;
    fast.done = fast.ok = true;
    fast.speed = 12.5;
    VerdictContext vg;
    vg.test = fast;
    const Verdict green = computeVerdict(m, ok, vg);
    const QString g = CheckReport::html(ok, m, fast, green, chooseOptimizeTarget(m, ok, green, oc));
    CHECK(green.level == Level::Green);
    CHECK(g.contains(CheckReport::headline(Level::Green)));
    CHECK(g.contains(QStringLiteral("H.264")));
    CHECK(!g.contains(QStringLiteral("Suggested")));

    // Ficheiro que nao abre: o texto do erro aparece, sem HTML solto.
    MediaFileInfo bad;
    bad.error = "x<y>&z";
    const Verdict vbad = computeVerdict(m, bad, VerdictContext{});
    const QString b = CheckReport::html(bad, m, DecodeTest{}, vbad, OptimizeProposal{});
    CHECK(vbad.level == Level::Red);
    CHECK(b.contains(QStringLiteral("x&lt;y&gt;&amp;z")));
    CHECK(!b.contains(QStringLiteral("x<y>")));

    // Cada nivel, motivo, formato e aviso tem texto proprio.
    CHECK(CheckReport::headline(Level::Green) != CheckReport::headline(Level::Yellow));
    CHECK(CheckReport::headline(Level::Yellow) != CheckReport::headline(Level::Red));
    CHECK(CheckReport::levelColor(Level::Green) != CheckReport::levelColor(Level::Red));
    for (int c = static_cast<int>(ReasonCode::CannotOpen); c <= static_cast<int>(ReasonCode::UnsupportedVariant); ++c)
        CHECK(!CheckReport::reasonLine({static_cast<ReasonCode>(c), "1.5x"}, m).isEmpty());
    for (OptTarget t : {OptTarget::Hap, OptTarget::HapAlpha, OptTarget::HapQ, OptTarget::HapQAlpha, OptTarget::H264Intra})
        CHECK(!CheckReport::targetName(t).isEmpty());
    for (OptWarning w : {OptWarning::AlphaLost, OptWarning::BitDepthReduced, OptWarning::ChromaReduced,
                         OptWarning::VfrToCfr, OptWarning::DiskMayBeSlow, OptWarning::NoSolution})
        CHECK(!CheckReport::warningText(w).isEmpty());
}

int main(int argc, char* argv[]) {
    if (qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM")) qputenv("QT_QPA_PLATFORM", "offscreen");
    QApplication app(argc, argv);
    testTheme(app);
    testHardwareMeter();
    testTimeBand();
    testEndBehaviorBar();
    testStageActionsBar();
    testShowPlaylist();
    testShowMapping();
    testSideDrawer();
    testPanicButton();
    testCheckReport();
    std::printf("%d verifica\u00e7\u00f5es, %d falhas\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
