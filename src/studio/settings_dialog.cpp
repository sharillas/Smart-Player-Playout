#include "settings_dialog.h"

#include <QApplication>

#include "app_info.h"
#include "autostart.h"
#include "engine_client.h"
#include "prefs.h"
#include "smartplayer/core/engine_config.h"
#include "smartplayer/core/paths.h"

#ifdef Q_OS_WIN
#include "gpus.h"
#endif

#include <QCheckBox>
#include <QComboBox>
#include <QCoreApplication>
#include <QDir>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QKeySequence>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QMessageBox>
#include <QNetworkInterface>
#include <QPixmap>
#include <QPointer>
#include <QPushButton>
#include <QRandomGenerator>
#include <QSettings>
#include <QSpinBox>
#include <QTabWidget>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <algorithm>

namespace {
const QString kLanguageKey = QStringLiteral("language");
const char* kAutoUpdateKey = "updates/checkOnStartup";

QString currentLanguage() {
    QString lang = QSettings().value(kLanguageKey).toString();
    if (lang.isEmpty())
        lang = QLocale::system().language() == QLocale::Portuguese ? QStringLiteral("pt_PT") : QStringLiteral("en");
    return lang;
}

QString link(const QString& url, const QString& text) {
    return QStringLiteral("<a href=\"%1\">%2</a>").arg(url, text.toHtmlEscaped());
}

QLabel* note(const QString& text, QWidget* parent) {
    auto* l = new QLabel(text, parent);
    l->setWordWrap(true);
    l->setStyleSheet(QStringLiteral("color: gray;"));
    return l;
}
} // namespace

bool SettingsDialog::checkUpdatesOnStartup() { return prefs::get(kAutoUpdateKey, true); }

SettingsDialog::SettingsDialog(QWidget* parent, int initialTab, EngineClient* engine) : QDialog(parent) {
    setWindowTitle(tr("Preferences"));
    setMinimumSize(620, 460);
    auto* tabs = new QTabWidget(this);

    // Ajudantes: cria o controlo, carrega o valor e regista como o gravar.
    auto check = [this](QWidget* parent, const QString& text, const char* key, bool def) {
        auto* c = new QCheckBox(text, parent);
        c->setChecked(prefs::get(key, def));
        savers_.push_back([c, key] { prefs::set(key, c->isChecked()); });
        return c;
    };
    auto dspin = [this](QWidget* parent, const char* key, double def, double min, double max, const QString& suffix) {
        auto* s = new QDoubleSpinBox(parent);
        s->setRange(min, max);
        s->setDecimals(2);
        s->setSuffix(suffix);
        s->setValue(prefs::get(key, def));
        savers_.push_back([s, key] { prefs::set(key, s->value()); });
        return s;
    };
    auto combo = [this](QWidget* parent, const char* key, const QVariant& def,
                        const std::vector<std::pair<QString, QVariant>>& items) {
        auto* c = new QComboBox(parent);
        for (const auto& [label, value] : items) c->addItem(label, value);
        // Compara como texto: no Windows o QSettings (registo) devolve "true"/"30" como strings.
        const QString cur = QSettings().value(QString::fromLatin1(key), def).toString();
        int idx = 0;
        for (int i = 0; i < c->count(); ++i)
            if (c->itemData(i).toString() == cur) idx = i;
        c->setCurrentIndex(idx);
        savers_.push_back([c, key] { QSettings().setValue(QString::fromLatin1(key), c->currentData()); });
        return c;
    };

    // ---- Geral
    {
        auto* page = new QWidget(tabs);
        auto* f = new QFormLayout(page);
        language_ = new QComboBox(page);
        language_->addItem(QStringLiteral("Português"), QStringLiteral("pt_PT"));
        language_->addItem(QStringLiteral("English"), QStringLiteral("en"));
        initialLanguage_ = currentLanguage();
        language_->setCurrentIndex(std::max(0, language_->findData(initialLanguage_)));
        f->addRow(tr("Language:"), language_);
        f->addRow(tr("After a PC restart:"),
                  combo(page, "startup/policy", QStringLiteral("safe"),
                        {{tr("Wait for my go (black output until I resume)"), QStringLiteral("safe")},
                         {tr("Resume the show automatically"), QStringLiteral("resume")}}));
        f->addRow(QString(), check(page, tr("Open the last project at startup"), "general/openLastProject", true));
        f->addRow(QString(), check(page, tr("Start the engine when Smart Player opens"), "general/autoStartEngine", true));
        f->addRow(QString(), check(page, tr("Ask before quitting"), "general/confirmQuit", true));
        autostart_ = new QCheckBox(tr("Start with Windows"), page);
#ifdef Q_OS_WIN
        autostartInitial_ = isAutostartTaskInstalled();
#else
        autostart_->setEnabled(false);
#endif
        autostart_->setChecked(autostartInitial_);
        f->addRow(QString(), autostart_);
        f->addRow(QString(), note(tr("Starts the engine when you sign in to Windows and brings it back if it disappears. "
                                     "After a PC restart the outputs follow the choice above."),
                                  page));
        f->addRow(QString(), note(tr("Quitting Smart Player on purpose also stops the engine. If the Studio crashes, the show keeps running."), page));
        tabs->addTab(page, tr("General"));
    }

    // ---- Playlist
    {
        auto* page = new QWidget(tabs);
        auto* f = new QFormLayout(page);
        f->addRow(QString(), check(page, tr("Select the cue on air automatically"), "playlist/selectionFollows", true));
        f->addRow(QString(), check(page, tr("Hold SHIFT to play without transition (cut)"), "playlist/shiftCut", true));
        f->addRow(QString(), check(page, tr("New cues pause at the end (hold the last frame)"), "playlist/newPauseAtEnd", false));
        f->addRow(tr("Duration of images added to the playlist:"),
                  dspin(page, "playlist/imageDuration", 10.0, 0.1, 3600.0, tr(" s")));
        f->addRow(tr("Fade time when clicking a fade icon:"), dspin(page, "playlist/defaultFade", 1.0, 0.1, 60.0, tr(" s")));
        f->addRow(QString(), note(tr("SPACE plays/pauses. ENTER or double-click plays the selected cue. Without \"pause at "
                                     "end\", the playlist continues to the next cue (or to the \"Goto\" cue)."),
                                  page));
        tabs->addTab(page, tr("Playlist"));
    }

    // ---- Áudio
    {
        auto* page = new QWidget(tabs);
        auto* f = new QFormLayout(page);
        auto* device = new QComboBox(page);
        device->addItem(tr("Windows default sound card"), QString());
        const QString current = prefs::audioDevice();
        if (!current.isEmpty()) device->addItem(tr("Saved device"), current);
        device->setCurrentIndex(device->count() - 1);
        savers_.push_back([device] { prefs::set("audio/device", device->currentData().toString()); });
        if (engine && engine->isConnected()) {
            smartplayer::protocol::Command c;
            c.type = smartplayer::protocol::CommandType::ListAudioDevices;
            QPointer<QComboBox> box(device);
            engine->send(c, [box, current](const smartplayer::protocol::ParsedResponse& r) {
                if (!box || !r.ok || !r.audioDevices) return;
                box->clear();
                box->addItem(SettingsDialog::tr("Windows default sound card"), QString());
                for (const auto& d : *r.audioDevices)
                    box->addItem(QString::fromStdString(d.name) + (d.isDefault ? SettingsDialog::tr("  (default)") : QString()),
                                   QString::fromStdString(d.id));
                box->setCurrentIndex(std::max(0, box->findData(current)));
            });
        }
        f->addRow(tr("Sound card:"), device);
        f->addRow(tr("Normalization target:"), dspin(page, "audio/normalizeTarget", -16.0, -40.0, -5.0, tr(" LUFS")));
        f->addRow(QString(), note(tr("Each cue is analysed when added (loudness in LUFS, EBU R128). With \"Normalize "
                                     "loudness\" on, quieter and louder videos are brought to the same level, without "
                                     "letting peaks go above -1 dBFS. -16 LUFS suits most events; -23 LUFS is the "
                                     "broadcast standard."),
                                  page));
        tabs->addTab(page, tr("Audio"));
    }

    // ---- Motor e saídas
    {
        auto* page = new QWidget(tabs);
        auto* f = new QFormLayout(page);
        // Placa gráfica do motor (lida quando o motor arranca).
        gpu_ = new QComboBox(page);
        gpu_->addItem(tr("Automatic: high performance (dedicated card)"), QString());
        initialGpu_ = QString::fromStdString(smartplayer::loadEngineConfig(smartplayer::paths::engineConfigFile()).gpu);
#ifdef Q_OS_WIN
        for (const auto& g : smartplayer::enumerateGpus()) {
            QString label = QString::fromStdString(g.name);
            if (g.dedicatedMb >= 256) label += QStringLiteral(" — %1 GB").arg(g.dedicatedMb / 1024.0, 0, 'f', 1);
            if (g.highPerformance) label += QStringLiteral("  ") + tr("(high performance)");
            gpu_->addItem(label, QString::fromStdString(g.name));
        }
#endif
        if (!initialGpu_.isEmpty() && gpu_->findData(initialGpu_) < 0)
            gpu_->addItem(tr("%1 (not found)").arg(initialGpu_), initialGpu_);
        gpu_->setCurrentIndex(std::max(0, gpu_->findData(initialGpu_)));
        f->addRow(tr("Graphics card:"), gpu_);
        QString inUse = tr("Engine not running.");
        if (engine && engine->isConnected() && engine->hasStatus() && !engine->lastStatus().gpuName.empty())
            inUse = tr("In use now: %1").arg(QString::fromStdString(engine->lastStatus().gpuName));
        f->addRow(QString(), note(inUse + QStringLiteral(" ") +
                                      tr("Changing the card restarts the engine (the outputs go black for a few "
                                         "seconds). Use the dedicated card whenever there is one."),
                                  page));
        f->addRow(QString(), check(page, tr("Synchronize with the screen refresh (V-Sync)"), "engine/vsync", true));
        f->addRow(tr("Workspace preview frame rate:"),
                  combo(page, "engine/previewFps", 30,
                        {{tr("15 fps (lighter)"), 15}, {tr("30 fps"), 30}, {tr("60 fps"), 60}, {tr("Off"), 0}}));
        f->addRow(tr("Engine priority:"),
                  combo(page, "engine/priority", QStringLiteral("high"),
                        {{tr("Normal"), QStringLiteral("normal")},
                         {tr("Above normal"), QStringLiteral("above_normal")},
                         {tr("High (recommended)"), QStringLiteral("high")}}));
        f->addRow(QString(), note(tr("The mouse cursor is always hidden on fullscreen outputs, and Windows sleep and "
                                     "screensaver are blocked while the engine runs."),
                                  page));
        tabs->addTab(page, tr("Engine && outputs"));
    }

    // ---- Show Mode
    {
        auto* page = new QWidget(tabs);
        auto* f = new QFormLayout(page);
        f->addRow(QString(), check(page, tr("Ask for confirmation before leaving Show Mode"), "show/confirmLeave", true));
        f->addRow(tr("Quick fade out time:"), dspin(page, "show/quickFadeSeconds", 3.0, 0.5, 60.0, tr(" s")));
        f->addRow(QString(), note(tr("In Show Mode editing is locked, the engine cannot be stopped and updates are not "
                                     "installed. Playback controls (play, pause, next, PANIC) keep working."),
                                  page));
        tabs->addTab(page, tr("Show Mode"));
    }

    // ---- Atualizações
    {
        auto* page = new QWidget(tabs);
        auto* f = new QFormLayout(page);
        f->addRow(QString(), check(page, tr("Check for updates automatically (at startup and every 30 minutes)"), kAutoUpdateKey, true));
        auto* checkNow = new QPushButton(tr("Check for updates now"), page);
        connect(checkNow, &QPushButton::clicked, this, &SettingsDialog::checkForUpdatesRequested);
        f->addRow(QString(), checkNow);
        f->addRow(QString(), note(tr("Updates are never installed while Show Mode is on."), page));
        tabs->addTab(page, tr("Updates"));
    }

    // ---- Tempo restante (cores do preview e da lista)
    {
        auto* page = new QWidget(tabs);
        auto* f = new QFormLayout(page);
        f->addRow(tr("Orange when less than:"), dspin(page, "countdown/warnSeconds", 30.0, 0.0, 3600.0, tr(" s")));
        f->addRow(tr("Red when less than:"), dspin(page, "countdown/dangerSeconds", 10.0, 0.0, 3600.0, tr(" s")));
        f->addRow(QString(), note(tr("The time remaining is the time left of the cue on air (all repetitions). It "
                                     "appears on the preview and in the playlist. Other programs get it from the "
                                     "engine API (Preferences  Network)."),
                                  page));
        tabs->addTab(page, tr("Time remaining"));
    }

    // ---- Rede: API do motor (Companion, janela externa) e OSC
    {
        auto* page = new QWidget(tabs);
        auto* f = new QFormLayout(page);
        // Placa de rede: os serviços só ficam acessíveis na rede dessa placa (ex. a rede do
        // público/técnicos), nunca nas outras redes do PC (sistemas de controlo, etc.).
        auto nicCombo = [this, page](const QString& savedNic) {
            auto* nic = new QComboBox(page);
            nic->addItem(tr("All network cards"), QString());
            bool found = savedNic.isEmpty();
            for (const QNetworkInterface& ni : QNetworkInterface::allInterfaces()) {
                if (!(ni.flags() & QNetworkInterface::IsUp) || (ni.flags() & QNetworkInterface::IsLoopBack)) continue;
                for (const QNetworkAddressEntry& e : ni.addressEntries()) {
                    const QHostAddress a = e.ip();
                    if (a.protocol() != QAbstractSocket::IPv4Protocol || a.isLinkLocal()) continue;
                    nic->addItem(QStringLiteral("%1 — %2").arg(ni.humanReadableName(), a.toString()), a.toString());
                    found = found || a.toString() == savedNic;
                }
            }
            if (!found) nic->addItem(tr("%1 (not connected now)").arg(savedNic), savedNic);
            nic->setCurrentIndex(std::max(0, nic->findData(savedNic)));
            return nic;
        };
        // API do motor: corre no motor (nao no Studio), por isso continua a servir o Companion e a
        // janela externa mesmo que o Studio feche. A configuracao vive no engine_config.json.
        const smartplayer::ApiConfig api =
            smartplayer::loadEngineConfig(smartplayer::paths::engineConfigFile()).api;
        initialApi_ = api;
        f->addRow(new QLabel(QStringLiteral("<b>%1</b>").arg(tr("Engine API (Companion, external window)")), page));
        apiEnabled_ = new QCheckBox(tr("Turn the engine API on"), page);
        apiEnabled_->setChecked(api.enabled);
        f->addRow(QString(), apiEnabled_);
        apiBind_ = new QComboBox(page);
        apiBind_->addItem(tr("This PC only (127.0.0.1)"), QStringLiteral("127.0.0.1"));
        apiBind_->addItem(tr("All network cards"), QStringLiteral("0.0.0.0"));
        {
            const QString saved = QString::fromStdString(api.bind);
            bool found = saved == QStringLiteral("127.0.0.1") || saved == QStringLiteral("0.0.0.0");
            for (const QNetworkInterface& ni : QNetworkInterface::allInterfaces()) {
                if (!(ni.flags() & QNetworkInterface::IsUp) || (ni.flags() & QNetworkInterface::IsLoopBack)) continue;
                for (const QNetworkAddressEntry& e : ni.addressEntries()) {
                    const QHostAddress a = e.ip();
                    if (a.protocol() != QAbstractSocket::IPv4Protocol || a.isLinkLocal()) continue;
                    apiBind_->addItem(QStringLiteral("%1 - %2").arg(ni.humanReadableName(), a.toString()), a.toString());
                    found = found || a.toString() == saved;
                }
            }
            if (!found) apiBind_->addItem(tr("%1 (not connected now)").arg(saved), saved);
            apiBind_->setCurrentIndex(std::max(0, apiBind_->findData(saved)));
        }
        f->addRow(tr("Network card (API):"), apiBind_);
        apiPort_ = new QSpinBox(page);
        apiPort_->setRange(1024, 65535);
        apiPort_->setValue(api.port);
        f->addRow(tr("Port (API):"), apiPort_);
        apiToken_ = new QLineEdit(QString::fromStdString(api.token), page);
        apiToken_->setMaxLength(128);
        apiToken_->setPlaceholderText(tr("empty = no token"));
        auto* gen = new QPushButton(tr("Generate"), page);
        connect(gen, &QPushButton::clicked, apiToken_, [this] {
            QString t;
            for (int i = 0; i < 24; ++i)
                t += QStringLiteral("%1").arg(QRandomGenerator::system()->bounded(16), 0, 16);
            apiToken_->setText(t);
        });
        auto* tokenRow = new QHBoxLayout;
        tokenRow->addWidget(apiToken_, 1);
        tokenRow->addWidget(gen);
        f->addRow(tr("Token:"), tokenRow);
        f->addRow(QString(), note(tr("Programs read the time remaining and control the show at "
                                     "http://PC-address:port/api/v1/state and ws://PC-address:port/api/v1/ws. "
                                     "Anyone who knows the token (or, with no token, anyone on the chosen network) "
                                     "can control the show: use a token whenever you choose a network card. "
                                     "The change applies at once, without stopping the video."),
                                  page));

        // OSC para o Bitfocus Companion (protocolo do Mitti: o módulo "Imimot Mitti" funciona).
        f->addRow(new QLabel(QStringLiteral("<b>%1</b>").arg(tr("Bitfocus Companion (OSC)")), page));
        f->addRow(QString(), check(page, tr("Allow control by OSC (Companion, Stream Deck...)"), "osc/enabled", false));
        auto* oscNic = nicCombo(prefs::oscBindAddress());
        savers_.push_back([oscNic] { prefs::set("osc/bindAddress", oscNic->currentData().toString()); });
        f->addRow(tr("Network card (OSC):"), oscNic);
        auto* oscPort = new QSpinBox(page);
        oscPort->setRange(1024, 65535);
        oscPort->setValue(prefs::oscPort());
        savers_.push_back([oscPort] { prefs::set("osc/port", oscPort->value()); });
        f->addRow(tr("Receive on port:"), oscPort);
        auto* fbHost = new QLineEdit(prefs::oscFeedbackHost(), page);
        fbHost->setPlaceholderText(tr("e.g. 192.168.1.50 (127.0.0.1 if Companion runs on this PC)"));
        savers_.push_back([fbHost] { prefs::set("osc/feedbackHost", fbHost->text().trimmed()); });
        f->addRow(tr("Companion IP:"), fbHost);
        auto* fbPort = new QSpinBox(page);
        fbPort->setRange(1024, 65535);
        fbPort->setValue(prefs::oscFeedbackPort());
        savers_.push_back([fbPort] { prefs::set("osc/feedbackPort", fbPort->value()); });
        f->addRow(tr("Send state to port:"), fbPort);
        f->addRow(QString(), check(page, tr("Accept commands only from the Companion IP"), "osc/onlyFromFeedbackHost", true));
        f->addRow(QString(), note(tr("In Companion add the connection \"Imimot Mitti\" with the IP of this PC (Manual) "
                                     "and feedback port 51001. Keep the receive port at 51000: the Mitti module always sends there. "
                                     "Its presets work: play, pause, play cue by ID, GOTO, time remaining... "
                                     "Help → OSC commands lists everything."),
                                  page));
        tabs->addTab(page, tr("Network"));
    }

    // ---- Atalhos (só leitura): todos os atalhos do Smart Player.
    {
        auto* page = new QWidget(tabs);
        auto* vl = new QVBoxLayout(page);
        auto* tree = new QTreeWidget(page);
        tree->setColumnCount(2);
        tree->setHeaderLabels({tr("Action"), tr("Shortcut")});
        tree->setRootIsDecorated(true);
        tree->setSelectionMode(QAbstractItemView::NoSelection);
        tree->setFocusPolicy(Qt::NoFocus);
        auto keys = [](const QKeySequence& k) { return k.toString(QKeySequence::NativeText); };
        auto group = [tree](const QString& name) {
            auto* g = new QTreeWidgetItem(tree, {name});
            QFont f = g->font(0);
            f.setBold(true);
            g->setFont(0, f);
            g->setFirstColumnSpanned(true);
            g->setExpanded(true);
            return g;
        };
        auto row = [](QTreeWidgetItem* g, const QString& action, const QString& shortcut) {
            new QTreeWidgetItem(g, {action, shortcut});
        };
        const QString shift = QStringLiteral("Shift");

        auto* gShow = group(tr("Playback"));
        row(gShow, tr("Play / pause (stopped: starts the selected cue)"), keys(QKeySequence(Qt::Key_Space)));
        row(gShow, tr("Play the selected cue"), tr("Enter / double-click"));
        row(gShow, tr("Play without transition (cut)"), tr("%1 + Enter / double-click").arg(shift));
        row(gShow, tr("Stop (black)"), keys(QKeySequence(Qt::Key_Escape)));
        row(gShow, tr("Next cue"), keys(QKeySequence(Qt::CTRL | Qt::Key_Right)));
        row(gShow, tr("Previous cue"), keys(QKeySequence(Qt::CTRL | Qt::Key_Left)));
        row(gShow, tr("Loop the playlist"), keys(QKeySequence(Qt::CTRL | Qt::Key_R)));
        row(gShow, tr("Show Mode (lock editing)"), keys(QKeySequence(Qt::CTRL | Qt::Key_L)));

        auto* gFile = group(tr("File"));
        row(gFile, tr("New project"), keys(QKeySequence(QKeySequence::New)));
        row(gFile, tr("Open project"), keys(QKeySequence(QKeySequence::Open)));
        row(gFile, tr("Save"), keys(QKeySequence(QKeySequence::Save)));
        row(gFile, tr("Save as"), keys(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_S)));
        row(gFile, tr("Add media"), keys(QKeySequence(Qt::CTRL | Qt::Key_I)));
        row(gFile, tr("Preferences"), keys(QKeySequence(Qt::CTRL | Qt::Key_Comma)));
        row(gFile, tr("Quit"), keys(QKeySequence(Qt::CTRL | Qt::Key_Q)));

        auto* gEdit = group(tr("Edit"));
        row(gEdit, tr("Undo"), keys(QKeySequence(QKeySequence::Undo)));
        row(gEdit, tr("Redo"), keys(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_Z)) + QStringLiteral("  /  ") +
                                   keys(QKeySequence(Qt::CTRL | Qt::Key_Y)));
        row(gEdit, tr("Delete the selected cue"), keys(QKeySequence(Qt::Key_Delete)));
        row(gEdit, tr("Duplicate the selected cue"), keys(QKeySequence(Qt::CTRL | Qt::Key_D)));
        row(gEdit, tr("Outputs"), keys(QKeySequence(Qt::CTRL | Qt::Key_Semicolon)));
        row(gEdit, tr("Reorder cues"), tr("Drag in the playlist"));
        row(gEdit, tr("Add files"), tr("Drag from Windows Explorer into the playlist"));
        row(gEdit, tr("Set In / Out"), tr("Drag the white markers on the waveform"));

        tree->header()->setSectionResizeMode(0, QHeaderView::Stretch);
        tree->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
        vl->addWidget(tree);
        tabs->addTab(page, tr("Shortcuts"));
    }

    // ---- Sobre (última secção)
    {
        auto* about = new QWidget(tabs);
        auto* al = new QVBoxLayout(about);
        auto* title = new QLabel(about);
        title->setPixmap(QPixmap(QStringLiteral(":/branding/smartplayer-logo.png")).scaledToWidth(160, Qt::SmoothTransformation));
        auto* appName = new QLabel(appinfo::kName, about);
        appName->setStyleSheet(QStringLiteral("font-size: 20px; font-weight: bold; letter-spacing: 2px;"));
        auto* version = new QLabel(tr("Version %1").arg(appinfo::kVersion), about);
        auto* desc = new QLabel(tr("Media server and video player for live shows."), about);
        auto* copyright = new QLabel(appinfo::kCopyright, about);
        auto* thirdParty = new QLabel(
            tr("Uses %1 (LGPL), %2 (LGPL) and %3 (MIT).")
                .arg(link(QStringLiteral("https://ffmpeg.org"), QStringLiteral("FFmpeg")),
                     link(QStringLiteral("https://www.qt.io"), QStringLiteral("Qt")),
                     link(QStringLiteral("https://github.com/nlohmann/json"), QStringLiteral("nlohmann/json"))),
            about);
        thirdParty->setOpenExternalLinks(true);
        thirdParty->setWordWrap(true);
        thirdParty->setStyleSheet(QStringLiteral("color: gray;"));
        for (QLabel* l : {title, version, desc, copyright, thirdParty}) l->setAlignment(Qt::AlignHCenter);
        al->addStretch();
        al->addWidget(title);
        al->addWidget(appName);
        al->addWidget(version);
        al->addSpacing(6);
        al->addWidget(desc);
        al->addSpacing(12);
        al->addSpacing(12);
        al->addWidget(copyright);
        al->addWidget(thirdParty);
        al->addStretch();
        tabs->addTab(about, tr("About"));
    }

    tabs->setCurrentIndex(initialTab < 0 ? tabs->count() - 1 : std::min(initialTab, tabs->count() - 1));

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    connect(buttons, &QDialogButtonBox::accepted, this, [this] {
        apply();
        accept();
    });
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);

    auto* layout = new QVBoxLayout(this);
    layout->addWidget(tabs);
    layout->addWidget(buttons);
}

void SettingsDialog::apply() {
    for (const auto& save : savers_) save();
    if (autostart_->isChecked() != autostartInitial_) {
        QString err;
        const QString watchdog =
            QDir(QCoreApplication::applicationDirPath()).filePath(QStringLiteral("smartplayer-watchdog.exe"));
        const bool want = autostart_->isChecked();
        if (want ? installAutostartTask(watchdog, &err) : removeAutostartTask(&err)) {
            autostartInitial_ = want;
        } else {
            QMessageBox::warning(this, tr("Start with Windows"), tr("Could not change it: %1").arg(err));
            autostart_->setChecked(autostartInitial_);
        }
    }
    {
        smartplayer::ApiConfig now;
        now.enabled = apiEnabled_->isChecked();
        now.port = apiPort_->value();
        now.bind = apiBind_->currentData().toString().toStdString();
        now.token = apiToken_->text().trimmed().toStdString();
        if (now.enabled != initialApi_.enabled || now.port != initialApi_.port || now.bind != initialApi_.bind ||
            now.token != initialApi_.token) {
            smartplayer::EngineConfig cfg = smartplayer::loadEngineConfig(smartplayer::paths::engineConfigFile());
            cfg.api = now;
            std::string err;
            if (smartplayer::saveEngineConfig(smartplayer::paths::engineConfigFile(), cfg, &err))
                initialApi_ = now; // o MainWindow pede ao motor que a releia (preferencesChanged)
            else
                QMessageBox::warning(this, tr("Engine API"),
                                     tr("Could not save the choice: %1").arg(QString::fromStdString(err)));
        }
    }
    const QString gpu = gpu_->currentData().toString();
    if (gpu != initialGpu_) {
        smartplayer::EngineConfig cfg = smartplayer::loadEngineConfig(smartplayer::paths::engineConfigFile());
        cfg.gpu = gpu.toStdString();
        std::string err;
        if (!smartplayer::saveEngineConfig(smartplayer::paths::engineConfigFile(), cfg, &err)) {
            QMessageBox::warning(this, tr("Graphics card"), tr("Could not save the choice: %1").arg(QString::fromStdString(err)));
        } else {
            initialGpu_ = gpu;
            // O motor só escolhe a placa ao arrancar: oferece reiniciá-lo já.
            if (QMessageBox::question(this, tr("Graphics card"),
                                      tr("The engine uses the new graphics card after a restart. Restart the engine now? "
                                         "The outputs go black for a few seconds and the show resumes where it was."),
                                      QMessageBox::Yes | QMessageBox::No, QMessageBox::No) == QMessageBox::Yes)
                qApp->setProperty("smartplayerRestartEngine", true);
        }
    }
    const QString lang = language_->currentData().toString();
    if (lang != initialLanguage_) {
        QSettings().setValue(kLanguageKey, lang);
        // A interface só muda de língua ao reabrir: oferece reabrir já (o motor e o show continuam).
        if (QMessageBox::question(this, tr("Language"),
                                  tr("The language changes when Smart Player opens again. Restart it now? "
                                     "The engine and the show keep running."),
                                  QMessageBox::Yes | QMessageBox::No, QMessageBox::Yes) == QMessageBox::Yes)
            qApp->setProperty("smartplayerRestart", true);
    }
    emit preferencesChanged();
}
