#include "optimize_dialog.h"

#include "smartplayer/core/atomic_file.h"
#include "smartplayer/core/optimize_rules.h"
#include "smartplayer/core/optimized_media.h"

#include <QAbstractItemView>
#include <QComboBox>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QMessageBox>
#include <QPointer>
#include <QProcess>
#include <QProgressBar>
#include <QPushButton>
#include <QRunnable>
#include <QSaveFile>
#include <QStorageInfo>
#include <QTableWidget>
#include <QThread>
#include <QThreadPool>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <utility>

using namespace smartplayer;

namespace {
quint64 g_nextGeneration = 0; // so na thread da janela

// Uma so analise de cada vez, com a prioridade mais baixa (como em "Check file").
QThreadPool& pool() {
    static QThreadPool* p = [] {
        auto* q = new QThreadPool;
        q->setMaxThreadCount(1);
        q->setThreadPriority(QThread::LowestPriority);
        return q; // nunca destruido de proposito: ao fechar o Studio nao se espera por uma analise a meio
    }();
    return *p;
}

class RowCheckJob : public QRunnable {
public:
    RowCheckJob(quint64 generation, int row, std::string path, CheckOptions options)
        : generation_(generation), row_(row), path_(std::move(path)), options_(std::move(options)) {}
    void run() override {
        OptimizeBridge* bridge = &OptimizeBridge::instance();
        const quint64 generation = generation_;
        const int row = row_;
        CheckResult result = checkFile(path_, options_);
        QMetaObject::invokeMethod(
            bridge, [bridge, generation, row, r = std::move(result)] { emit bridge->checked(generation, row, r); },
            Qt::QueuedConnection);
    }

private:
    quint64 generation_;
    int row_;
    std::string path_;
    CheckOptions options_;
};

constexpr int kColCheck = 0, kColFile = 1, kColNow = 2, kColTarget = 3, kColSize = 4, kColTime = 5, kColNotes = 6;

std::filesystem::path fsPath(const QString& s) { return std::filesystem::path(s.toStdWString()); }
QString qPath(const std::filesystem::path& p) { return QDir::toNativeSeparators(QString::fromStdWString(p.wstring())); }
} // namespace

OptimizeBridge& OptimizeBridge::instance() {
    static OptimizeBridge* bridge = new OptimizeBridge; // criado na thread da janela, vive ate ao fim
    return *bridge;
}

OptimizeDialog::OptimizeDialog(const QString& projectFile, int canvasWidth, int canvasHeight,
                               const QVector<OptimizeCueInput>& cues, QWidget* parent)
    : QDialog(parent), projectFile_(projectFile), canvasWidth_(canvasWidth), canvasHeight_(canvasHeight) {
    for (const OptimizeCueInput& c : cues) {
        Row r;
        r.in = c;
        rows_.push_back(std::move(r));
    }
    buildUi();
    generation_ = ++g_nextGeneration;
    connect(&OptimizeBridge::instance(), &OptimizeBridge::checked, this, &OptimizeDialog::onChecked);
    refreshAll();
    startNextCheck();
}

OptimizeDialog::~OptimizeDialog() {
    if (proc_ && proc_->state() != QProcess::NotRunning) {
        disconnect(proc_, nullptr, this, nullptr);
        proc_->closeWriteChannel(); // o otimizador cancela quando o stdin fecha
        if (!proc_->waitForFinished(3000)) {
            proc_->kill();
            proc_->waitForFinished(2000);
        }
    }
}

QString OptimizeDialog::outDir() const {
    return qPath(optimizedDir(fsPath(projectFile_)));
}

// ---------------------------------------------------------------- interface

void OptimizeDialog::buildUi() {
    setWindowTitle(tr("Optimize video"));
    setModal(true);
    resize(1020, 560);

    auto* root = new QVBoxLayout(this);
    auto* hint = new QLabel(tr("Converts the videos that this computer cannot play smoothly into a format it can. "
                               "The original files are never changed: the converted copies go to the \"optimized\" "
                               "folder next to the project, and the show plays them only while they match the original."),
                            this);
    hint->setWordWrap(true);
    root->addWidget(hint);

    auto* machineRow = new QHBoxLayout;
    machineRow->addWidget(new QLabel(tr("Optimize for:"), this));
    machineCombo_ = new QComboBox(this);
    machineCombo_->addItem(tr("This computer"));
    machineCombo_->addItem(tr("Another computer (import its profile)..."));
    connect(machineCombo_, &QComboBox::activated, this, &OptimizeDialog::onMachineChoice);
    machineRow->addWidget(machineCombo_);
    exportBtn_ = new QPushButton(tr("Export this computer's profile..."), this);
    exportBtn_->setToolTip(tr("Save a small file describing this computer, so another computer can prepare videos for it"));
    connect(exportBtn_, &QPushButton::clicked, this, &OptimizeDialog::exportProfile);
    machineRow->addWidget(exportBtn_);
    machineRow->addStretch(1);
    root->addLayout(machineRow);

    table_ = new QTableWidget(static_cast<int>(rows_.size()), 7, this);
    table_->setHorizontalHeaderLabels({QString(), tr("File"), tr("Now"), tr("Convert to"), tr("Size"), tr("Time"), tr("Notes")});
    table_->verticalHeader()->hide();
    table_->setSelectionMode(QAbstractItemView::NoSelection);
    table_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table_->setWordWrap(true);
    auto* header = table_->horizontalHeader();
    header->setSectionResizeMode(kColCheck, QHeaderView::ResizeToContents);
    header->setSectionResizeMode(kColFile, QHeaderView::Interactive);
    header->setSectionResizeMode(kColNow, QHeaderView::ResizeToContents);
    header->setSectionResizeMode(kColTarget, QHeaderView::ResizeToContents);
    header->setSectionResizeMode(kColSize, QHeaderView::ResizeToContents);
    header->setSectionResizeMode(kColTime, QHeaderView::ResizeToContents);
    header->setSectionResizeMode(kColNotes, QHeaderView::Stretch);
    table_->setColumnWidth(kColFile, 220);
    for (int i = 0; i < static_cast<int>(rows_.size()); ++i) {
        for (int c = 0; c < 7; ++c) table_->setItem(i, c, new QTableWidgetItem);
        table_->item(i, kColCheck)->setFlags(Qt::ItemIsUserCheckable | Qt::ItemIsEnabled);
        table_->item(i, kColCheck)->setCheckState(Qt::Unchecked);
        for (int c = 1; c < 7; ++c) table_->item(i, c)->setFlags(Qt::ItemIsEnabled);
        const Row& r = rows_[static_cast<std::size_t>(i)];
        const QString shown = r.in.name.isEmpty() ? QFileInfo(r.in.path).fileName() : r.in.name;
        table_->item(i, kColFile)->setText(shown);
        table_->item(i, kColFile)->setToolTip(QDir::toNativeSeparators(r.in.path));
        auto* combo = new QComboBox(table_);
        for (const OptTarget t : {OptTarget::None, OptTarget::Hap, OptTarget::HapAlpha, OptTarget::HapQ, OptTarget::H264Intra})
            combo->addItem(targetLabel(t), static_cast<int>(t));
        connect(combo, &QComboBox::activated, this, [this, i](int ci) { onTargetChosen(i, ci); });
        table_->setCellWidget(i, kColTarget, combo);
    }
    connect(table_, &QTableWidget::itemChanged, this, [this](QTableWidgetItem* item) {
        if (!updating_ && item && item->column() == kColCheck) onItemChanged(item->row());
    });
    root->addWidget(table_, 1);

    totals_ = new QLabel(this);
    totals_->setWordWrap(true);
    root->addWidget(totals_);
    status_ = new QLabel(this);
    root->addWidget(status_);
    bar_ = new QProgressBar(this);
    bar_->setRange(0, 1000);
    bar_->setTextVisible(false);
    bar_->hide();
    root->addWidget(bar_);

    auto* buttons = new QHBoxLayout;
    buttons->addStretch(1);
    convertBtn_ = new QPushButton(tr("Optimize selected"), this);
    convertBtn_->setDefault(true);
    connect(convertBtn_, &QPushButton::clicked, this, &OptimizeDialog::startConversion);
    buttons->addWidget(convertBtn_);
    cancelBtn_ = new QPushButton(tr("Cancel conversion"), this);
    cancelBtn_->hide();
    connect(cancelBtn_, &QPushButton::clicked, this, &OptimizeDialog::requestCancel);
    buttons->addWidget(cancelBtn_);
    closeBtn_ = new QPushButton(tr("Close"), this);
    connect(closeBtn_, &QPushButton::clicked, this, &OptimizeDialog::reject);
    buttons->addWidget(closeBtn_);
    root->addLayout(buttons);
}

QString OptimizeDialog::targetLabel(OptTarget target) const {
    switch (target) {
    case OptTarget::None: return tr("Leave as is");
    case OptTarget::Hap: return tr("HAP");
    case OptTarget::HapAlpha: return tr("HAP with alpha");
    case OptTarget::HapQ: return tr("HAP Q (higher quality)");
    case OptTarget::HapQAlpha: return tr("HAP Q with alpha");
    case OptTarget::H264Intra: return tr("H.264 (key frames only)");
    }
    return {};
}

QString OptimizeDialog::formatNow(const MediaFileInfo& info) const {
    if (!info.ok) return {};
    const double fps = info.fpsAverage > 0 ? info.fpsAverage : info.fpsNominal;
    QString codec = QString::fromStdString(info.hapVariant.empty() ? info.codec : std::string("hap")).toUpper();
    if (!info.profile.empty() && info.hapVariant.empty()) codec += QStringLiteral(" ") + QString::fromStdString(info.profile);
    QString text = QStringLiteral("%1 %2x%3").arg(codec).arg(info.width).arg(info.height);
    if (fps > 0) text += QStringLiteral(" %1 fps").arg(fps, 0, 'g', 4);
    return text;
}

QString OptimizeDialog::lossText(const MediaFileInfo& info, OptTarget target) const {
    if (target == OptTarget::None) return {};
    QStringList lost;
    const bool keepsAlpha = target == OptTarget::HapAlpha || target == OptTarget::HapQAlpha;
    if (info.hasAlpha && !keepsAlpha) lost << tr("loses the alpha channel");
    if (info.bitDepth > 8) lost << tr("%1-bit colour becomes 8-bit").arg(info.bitDepth);
    if (info.chroma == "422" || info.chroma == "444") lost << tr("colour resolution is reduced");
    if (info.variableFps) lost << tr("variable frame rate becomes constant");
    return lost.join(QStringLiteral("; "));
}

QString OptimizeDialog::bytesText(double bytes) const {
    constexpr double kMb = 1024.0 * 1024.0;
    if (bytes < kMb) return tr("%1 KB").arg(bytes / 1024.0, 0, 'f', 0);
    if (bytes < 1024.0 * kMb) return tr("%1 MB").arg(bytes / kMb, 0, 'f', 0);
    return tr("%1 GB").arg(bytes / (1024.0 * kMb), 0, 'f', 1);
}

QString OptimizeDialog::secondsText(double seconds) const {
    if (seconds < 90) return tr("%1 s").arg(seconds, 0, 'f', 0);
    const int minutes = static_cast<int>(seconds / 60.0 + 0.5);
    if (minutes < 90) return tr("%1 min").arg(minutes);
    return tr("%1 h %2 min").arg(minutes / 60).arg(minutes % 60);
}

const MachineProfile* OptimizeDialog::targetMachine() const {
    if (useImported_) return &imported_;
    return thisMachineKnown_ ? &thisMachine_ : nullptr;
}

OptimizeDialog::Existing OptimizeDialog::existingOf(const Row& row) const {
    if (row.in.optimizedPath.isEmpty()) return Existing::None;
    const std::string src = row.in.path.toUtf8().toStdString();
    const std::string opt = row.in.optimizedPath.toUtf8().toStdString();
    if (resolveOptimized(src, opt) != OptimizedUse::Use) return Existing::Stale;
    const MachineProfile* m = targetMachine();
    if (!m) return Existing::Valid;
    const auto text = readFileLimited(identityFileFor(fsPath(row.in.optimizedPath)), 1024u * 1024u);
    if (!text) return Existing::Stale;
    return optimizedIdentityFromJson(*text).machineKey == machineKey(*m) ? Existing::Valid : Existing::OtherMachine;
}

QString OptimizeDialog::statusText(const Row& row) const {
    switch (row.state) {
    case State::Pending: return tr("Waiting to be analysed...");
    case State::Checking: return tr("Analysing...");
    case State::CannotOpen: return tr("Cannot open this file: %1").arg(QString::fromStdString(row.info.error));
    case State::NothingToDo: return tr("Nothing to optimize (image or audio only).");
    case State::Converting: return tr("Converting...");
    case State::Done: return tr("Optimized.");
    case State::Failed: return tr("Failed: %1").arg(row.message);
    case State::Ready: break;
    }
    QStringList parts;
    switch (existingOf(row)) {
    case Existing::Valid: parts << tr("Already optimized."); break;
    case Existing::OtherMachine: parts << tr("Optimized for another computer."); break;
    case Existing::Stale: parts << tr("The optimized copy is out of date or missing."); break;
    case Existing::None: break;
    }
    if (row.target == OptTarget::None && existingOf(row) == Existing::None)
        parts << (useImported_ ? tr("Should play fine on that computer.") : tr("Plays well as it is."));
    const QString loss = lossText(row.info, row.target);
    if (!loss.isEmpty()) parts << tr("Note: %1.").arg(loss);
    return parts.join(QStringLiteral(" "));
}

// ---------------------------------------------------------------- analise

void OptimizeDialog::startNextCheck() {
    int pending = 0;
    for (const Row& r : rows_)
        if (r.state == State::Pending || r.state == State::Checking) ++pending;
    for (int i = 0; i < static_cast<int>(rows_.size()); ++i) {
        Row& r = rows_[static_cast<std::size_t>(i)];
        if (r.state != State::Pending) continue;
        r.state = State::Checking;
        refreshRow(i);
        status_->setText(tr("Analysing the files (%1 left)...").arg(pending));
        CheckOptions options;
        options.canvasWidth = canvasWidth_;
        options.canvasHeight = canvasHeight_;
        options.measureDisk = false;
        pool().start(new RowCheckJob(generation_, i, r.in.path.toUtf8().toStdString(), options));
        setBusy(false);
        return;
    }
    checksDone_ = true;
    status_->setText(rows_.isEmpty() ? tr("There are no video files in the playlist.") : tr("Choose what to optimize."));
    setBusy(false);
    updateTotals();
}

void OptimizeDialog::onChecked(quint64 generation, int rowIndex, const CheckResult& result) {
    if (generation != generation_ || rowIndex < 0 || rowIndex >= static_cast<int>(rows_.size())) return;
    Row& r = rows_[static_cast<std::size_t>(rowIndex)];
    r.info = result.info;
    r.verdict = result.verdict;
    r.proposal = result.proposal;
    r.speed = result.test.done && result.test.ok ? result.test.speed : 0.0;
    if (!thisMachineKnown_) {
        thisMachine_ = result.machine;
        thisMachineKnown_ = true;
    }
    if (!r.info.ok) r.state = State::CannotOpen;
    else if (!r.info.hasVideo || r.info.isStill) r.state = State::NothingToDo;
    else r.state = State::Ready;
    chooseDefaults(r);
    refreshAll(); // a chave da maquina ja se sabe: o estado "otimizado" das outras linhas pode mudar
    startNextCheck();
}

// O que propor e se vem marcado: por defeito so o que precisa e ainda nao esta otimizado para este destino.
void OptimizeDialog::chooseDefaults(Row& row) const {
    row.target = OptTarget::None;
    row.checked = false;
    if (row.state != State::Ready) return;
    if (!useImported_) {
        row.target = row.proposal.target;
    } else {
        VerdictContext vc;
        vc.canvasWidth = canvasWidth_;
        vc.canvasHeight = canvasHeight_;
        const Verdict verdict = computeVerdict(imported_, row.info, vc);
        OptimizeContext ctx;
        ctx.canvasWidth = canvasWidth_;
        ctx.canvasHeight = canvasHeight_;
        const OptimizeProposal p = chooseOptimizeTarget(imported_, row.info, verdict, ctx);
        if (needsOptimizeForProfile(imported_, row.info))
            row.target = p.target != OptTarget::None ? p.target : (row.info.hasAlpha ? OptTarget::HapAlpha : OptTarget::Hap);
    }
    const Existing e = existingOf(row);
    row.checked = row.target != OptTarget::None && (e == Existing::None || e == Existing::Stale);
}

void OptimizeDialog::refreshRow(int index) {
    if (index < 0 || index >= static_cast<int>(rows_.size())) return;
    const Row& r = rows_[static_cast<std::size_t>(index)];
    const bool selectable = !converting_ && r.state == State::Ready && r.target != OptTarget::None;
    updating_ = true;
    QTableWidgetItem* check = table_->item(index, kColCheck);
    check->setCheckState(r.checked && selectable ? Qt::Checked : Qt::Unchecked);
    check->setFlags(selectable ? (Qt::ItemIsUserCheckable | Qt::ItemIsEnabled) : Qt::ItemIsEnabled);
    table_->item(index, kColNow)->setText(formatNow(r.info));
    if (auto* combo = qobject_cast<QComboBox*>(table_->cellWidget(index, kColTarget))) {
        const int at = combo->findData(static_cast<int>(r.target));
        combo->setCurrentIndex(at < 0 ? 0 : at);
        combo->setEnabled(!converting_ && r.state == State::Ready);
    }
    QString size, time;
    if (r.state == State::Ready && r.target != OptTarget::None) {
        const OptimizeEstimate e = estimateOptimize(r.info, r.target, r.speed);
        size = bytesText(e.bytes);
        time = secondsText(e.seconds);
    }
    table_->item(index, kColSize)->setText(size);
    table_->item(index, kColTime)->setText(time);
    table_->item(index, kColNotes)->setText(statusText(r));
    updating_ = false;
    table_->resizeRowToContents(index);
}

void OptimizeDialog::refreshAll() {
    for (int i = 0; i < static_cast<int>(rows_.size()); ++i) refreshRow(i);
    exportBtn_->setEnabled(!converting_);
    updateTotals();
}

void OptimizeDialog::updateTotals() {
    double bytes = 0, seconds = 0;
    int count = 0;
    for (const Row& r : rows_) {
        if (r.state != State::Ready || !r.checked || r.target == OptTarget::None) continue;
        const OptimizeEstimate e = estimateOptimize(r.info, r.target, r.speed);
        bytes += e.bytes;
        seconds += e.seconds;
        ++count;
    }
    bool enough = true;
    QString text;
    if (count == 0) {
        text = tr("Nothing selected.");
    } else {
        QString dir = QFileInfo(projectFile_).absolutePath();
        const std::uint64_t freeBytes = static_cast<std::uint64_t>(std::max<qint64>(0, QStorageInfo(dir).bytesAvailable()));
        enough = hasEnoughSpace(freeBytes, bytes);
        text = tr("%n file(s) selected: up to %1 of disk space and about %2. Free space on the project drive: %3.", nullptr, count)
                   .arg(bytesText(bytes), secondsText(seconds), bytesText(static_cast<double>(freeBytes)));
        if (!enough) text += QStringLiteral(" ") + tr("There is not enough free space: free some disk space or deselect files.");
    }
    totals_->setText(text);
    totals_->setStyleSheet(enough ? QString() : QStringLiteral("color: #c0392b;"));
    convertBtn_->setEnabled(!converting_ && checksDone_ && count > 0 && enough);
}

void OptimizeDialog::onTargetChosen(int index, int comboIndex) {
    if (index < 0 || index >= static_cast<int>(rows_.size())) return;
    Row& r = rows_[static_cast<std::size_t>(index)];
    auto* combo = qobject_cast<QComboBox*>(table_->cellWidget(index, kColTarget));
    if (!combo || comboIndex < 0) return;
    r.target = static_cast<OptTarget>(combo->itemData(comboIndex).toInt());
    r.checked = r.target != OptTarget::None; // quem escolhe um formato quer converter
    refreshRow(index);
    updateTotals();
}

void OptimizeDialog::onItemChanged(int index) {
    if (index < 0 || index >= static_cast<int>(rows_.size())) return;
    rows_[static_cast<std::size_t>(index)].checked = table_->item(index, kColCheck)->checkState() == Qt::Checked;
    updateTotals();
}

void OptimizeDialog::setBusy(bool converting) {
    converting_ = converting;
    machineCombo_->setEnabled(!converting);
    exportBtn_->setEnabled(!converting);
    convertBtn_->setVisible(!converting);
    cancelBtn_->setVisible(converting);
    cancelBtn_->setEnabled(converting && !cancelRequested_);
    bar_->setVisible(converting);
    if (!converting) updateTotals();
}

// ---------------------------------------------------------------- perfis

void OptimizeDialog::onMachineChoice(int comboIndex) {
    if (comboIndex == 0) {
        if (!useImported_) return;
        useImported_ = false;
    } else {
        importProfile();
        return;
    }
    for (Row& r : rows_) chooseDefaults(r);
    refreshAll();
}

void OptimizeDialog::importProfile() {
    const QString path = QFileDialog::getOpenFileName(this, tr("Import computer profile"), QString(),
                                                      tr("Computer profile (*.json);;All files (*)"));
    if (path.isEmpty()) {
        machineCombo_->setCurrentIndex(useImported_ ? 1 : 0);
        return;
    }
    QFile f(path);
    QByteArray bytes;
    if (f.open(QIODevice::ReadOnly)) bytes = f.read(4 * 1024 * 1024);
    const MachineProfile profile = machineProfileFromJson(bytes.toStdString());
    if (!profile.hwProbeOk && profile.cpuThreads <= 0) {
        QMessageBox::warning(this, tr("Import computer profile"), tr("This file is not a computer profile."));
        machineCombo_->setCurrentIndex(useImported_ ? 1 : 0);
        return;
    }
    imported_ = profile;
    useImported_ = true;
    importedName_ = QFileInfo(path).completeBaseName();
    machineCombo_->setItemText(1, tr("Another computer: %1 (import another...)").arg(importedName_));
    machineCombo_->setCurrentIndex(1);
    for (Row& r : rows_) chooseDefaults(r);
    refreshAll();
}

void OptimizeDialog::exportProfile() {
    MachineProfile profile = thisMachine_;
    if (!thisMachineKnown_) profile = loadOrProbeMachine({}); // so se nenhuma analise acabou ainda
    const QString path = QFileDialog::getSaveFileName(this, tr("Export this computer's profile"),
                                                      QStringLiteral("smartplayer-computer-profile.json"),
                                                      tr("Computer profile (*.json)"));
    if (path.isEmpty()) return;
    QSaveFile out(path);
    const std::string json = machineProfileToJson(profile);
    if (!out.open(QIODevice::WriteOnly) || out.write(json.data(), static_cast<qint64>(json.size())) < 0 || !out.commit())
        QMessageBox::critical(this, tr("Export this computer's profile"), tr("Could not save the file."));
}

// ---------------------------------------------------------------- conversao

void OptimizeDialog::startConversion() {
    if (converting_ || !checksDone_) return;
    const QString exe = QCoreApplication::applicationDirPath() + QStringLiteral("/smartplayer-optimizer.exe");
    if (!QFileInfo::exists(exe)) {
        QMessageBox::critical(this, tr("Optimize video"),
                              tr("The converter (smartplayer-optimizer.exe) was not found next to the Studio. Reinstall Smart Player."));
        return;
    }
    queue_.clear();
    for (int i = 0; i < static_cast<int>(rows_.size()); ++i) {
        const Row& r = rows_[static_cast<std::size_t>(i)];
        if (r.state == State::Ready && r.checked && r.target != OptTarget::None) queue_.push_back(i);
    }
    if (queue_.isEmpty()) return;
    queuePos_ = -1;
    doneCount_ = failedCount_ = 0;
    cancelRequested_ = false;
    stopQueue_ = false;
    lastError_.clear();
    setBusy(true);
    refreshAll();
    startNextConversion();
}

void OptimizeDialog::startNextConversion() {
    ++queuePos_;
    if (cancelRequested_ || stopQueue_ || queuePos_ >= queue_.size()) {
        finishConversion();
        return;
    }
    const int index = queue_[queuePos_];
    Row& r = rows_[static_cast<std::size_t>(index)];
    r.state = State::Converting;
    r.message.clear();
    refreshRow(index);

    const MachineProfile* m = targetMachine();
    int threads = m && m->cpuThreads > 0 ? m->cpuThreads : QThread::idealThreadCount();
    if (threads < 1) threads = 1;
    QStringList args;
    args << QStringLiteral("--source") << QDir::toNativeSeparators(r.in.path) << QStringLiteral("--out-dir") << outDir()
         << QStringLiteral("--target") << QString::fromStdString(optTargetName(r.target)) << QStringLiteral("--target-threads")
         << QString::number(threads) << QStringLiteral("--stdin-control");
    if (r.target == OptTarget::Hap || r.target == OptTarget::HapAlpha || r.target == OptTarget::HapQ)
        args << QStringLiteral("--chunks") << QString::number(hapChunksFor(threads, r.info.height));
    if (m) {
        args << QStringLiteral("--machine-key") << QString::fromStdString(machineKey(*m));
        const std::string enc = pickH264Encoder(*m);
        if (!enc.empty()) args << QStringLiteral("--encoder") << QString::fromStdString(enc);
    }

    delete proc_;
    proc_ = new QProcess(this);
    proc_->setProcessChannelMode(QProcess::SeparateChannels);
    outBuf_.clear();
    gotTerminalEvent_ = false;
    lastOutput_.clear();
    fraction_ = 0;
    connect(proc_, &QProcess::readyReadStandardOutput, this, &OptimizeDialog::onProcessOutput);
    connect(proc_, &QProcess::finished, this, [this](int code, QProcess::ExitStatus) { onProcessFinished(code); });
    connect(proc_, &QProcess::errorOccurred, this, [this](QProcess::ProcessError e) {
        if (e == QProcess::FailedToStart) onProcessFinished(-1);
    });
    status_->setText(tr("Converting %1 of %2: %3").arg(queuePos_ + 1).arg(queue_.size()).arg(QFileInfo(r.in.path).fileName()));
    bar_->setValue(static_cast<int>(1000.0 * queuePos_ / queue_.size()));
    proc_->start(QCoreApplication::applicationDirPath() + QStringLiteral("/smartplayer-optimizer.exe"), args);
}

void OptimizeDialog::onProcessOutput() {
    if (!proc_) return;
    outBuf_ += proc_->readAllStandardOutput();
    int nl;
    while ((nl = outBuf_.indexOf('\n')) >= 0) {
        const QByteArray line = outBuf_.left(nl).trimmed();
        outBuf_.remove(0, nl + 1);
        if (!line.isEmpty()) handleEvent(line);
    }
}

void OptimizeDialog::handleEvent(const QByteArray& line) {
    const QJsonObject o = QJsonDocument::fromJson(line).object();
    const QString event = o.value(QStringLiteral("event")).toString();
    if (event == QStringLiteral("progress")) {
        fraction_ = std::clamp(o.value(QStringLiteral("fraction")).toDouble(), 0.0, 1.0);
        bar_->setValue(static_cast<int>(1000.0 * (queuePos_ + fraction_) / std::max<qsizetype>(1, queue_.size())));
    } else if (event == QStringLiteral("done")) {
        gotTerminalEvent_ = true;
        lastOutput_ = o.value(QStringLiteral("output")).toString();
    } else if (event == QStringLiteral("error")) {
        gotTerminalEvent_ = true;
        const QString code = o.value(QStringLiteral("code")).toString();
        if (code == QStringLiteral("show_mode")) {
            lastError_ = tr("Show Mode is on and the engine is running: conversions are blocked during a show. Try again afterwards.");
            stopQueue_ = true;
        } else if (code == QStringLiteral("busy")) {
            lastError_ = tr("Another conversion is already running.");
            stopQueue_ = true;
        } else {
            lastError_ = o.value(QStringLiteral("message")).toString();
        }
    } else if (event == QStringLiteral("cancelled")) {
        gotTerminalEvent_ = true;
    }
}

void OptimizeDialog::onProcessFinished(int exitCode) {
    if (!converting_ || queuePos_ < 0 || queuePos_ >= queue_.size()) return;
    onProcessOutput(); // o que ficou por ler
    const int index = queue_[queuePos_];
    Row& r = rows_[static_cast<std::size_t>(index)];
    if (exitCode == 0 && !lastOutput_.isEmpty()) {
        r.state = State::Done;
        r.in.optimizedPath = QDir::toNativeSeparators(lastOutput_);
        r.checked = false;
        ++doneCount_;
        emit optimizedReady(r.in.cueId, r.in.optimizedPath);
    } else if (cancelRequested_ || exitCode == 4) {
        r.state = State::Ready;
    } else {
        r.state = State::Failed;
        if (lastError_.isEmpty()) lastError_ = tr("The converter stopped unexpectedly (code %1).").arg(exitCode);
        r.message = lastError_;
        ++failedCount_;
    }
    lastError_.clear();
    refreshRow(index);
    if (proc_) {
        proc_->deleteLater();
        proc_ = nullptr;
    }
    QTimer::singleShot(0, this, &OptimizeDialog::startNextConversion);
}

void OptimizeDialog::finishConversion() {
    cancelRequested_ = cancelRequested_ && !stopQueue_;
    for (int i = 0; i < static_cast<int>(rows_.size()); ++i)
        if (rows_[static_cast<std::size_t>(i)].state == State::Converting) rows_[static_cast<std::size_t>(i)].state = State::Ready;
    const bool wasCancelled = cancelRequested_;
    cancelRequested_ = false;
    setBusy(false);
    for (Row& r : rows_)
        if (r.state == State::Ready) chooseDefaults(r); // as que ja estao otimizadas deixam de vir marcadas
    refreshAll();
    QString text = tr("%n file(s) optimized.", nullptr, doneCount_);
    if (failedCount_ > 0) text += QStringLiteral(" ") + tr("%n failed.", nullptr, failedCount_);
    if (wasCancelled) text += QStringLiteral(" ") + tr("Cancelled.");
    status_->setText(text);
    if (closeWhenIdle_) QDialog::reject();
}

void OptimizeDialog::requestCancel() {
    if (!converting_ || cancelRequested_) return;
    cancelRequested_ = true;
    cancelBtn_->setEnabled(false);
    status_->setText(tr("Cancelling..."));
    if (proc_ && proc_->state() != QProcess::NotRunning) {
        proc_->write("cancel\n");
        QPointer<QProcess> p = proc_;
        QTimer::singleShot(8000, this, [p] {
            if (p && p->state() != QProcess::NotRunning) p->kill(); // o otimizador nao respondeu
        });
    }
}

void OptimizeDialog::reject() {
    if (converting_) {
        closeWhenIdle_ = true;
        requestCancel();
        return;
    }
    QDialog::reject();
}
