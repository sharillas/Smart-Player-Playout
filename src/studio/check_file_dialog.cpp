#include "check_file_dialog.h"

#include "ui/check_report.h"

#include <QDir>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QLabel>
#include <QMimeData>
#include <QProgressBar>
#include <QPushButton>
#include <QRunnable>
#include <QSettings>
#include <QTextBrowser>
#include <QThread>
#include <QThreadPool>
#include <QUrl>
#include <QVBoxLayout>

namespace {
quint64 g_nextJob = 0; // so na thread da janela

// Uma so tarefa de cada vez, com a prioridade mais baixa: verificar um ficheiro nunca rouba CPU ao resto.
QThreadPool& pool() {
    static QThreadPool* p = [] {
        auto* q = new QThreadPool;
        q->setMaxThreadCount(1);
        q->setThreadPriority(QThread::LowestPriority);
        return q; // nunca destruido de proposito: ao fechar o Studio nao se espera por um teste a meio
    }();
    return *p;
}

class CheckJob : public QRunnable {
public:
    CheckJob(quint64 job, std::string path, smartplayer::CheckOptions options)
        : job_(job), path_(std::move(path)), options_(std::move(options)) {}
    void run() override {
        CheckBridge* bridge = &CheckBridge::instance();
        const quint64 job = job_;
        smartplayer::CheckResult result = smartplayer::checkFile(path_, options_, [bridge, job](smartplayer::CheckStage s) {
            QMetaObject::invokeMethod(bridge, [bridge, job, s] { emit bridge->stage(job, static_cast<int>(s)); },
                                      Qt::QueuedConnection);
        });
        QMetaObject::invokeMethod(bridge, [bridge, job, r = std::move(result)] { emit bridge->finished(job, r); },
                                  Qt::QueuedConnection);
    }

private:
    quint64 job_;
    std::string path_;
    smartplayer::CheckOptions options_;
};

QString localFileOf(const QMimeData* mime) {
    if (!mime || !mime->hasUrls() || mime->urls().isEmpty()) return {};
    const QUrl url = mime->urls().front();
    return url.isLocalFile() ? url.toLocalFile() : QString();
}
} // namespace

CheckBridge& CheckBridge::instance() {
    static CheckBridge* bridge = new CheckBridge; // criado na thread da janela, vive ate ao fim
    return *bridge;
}

CheckFileDialog::CheckFileDialog(int canvasWidth, int canvasHeight, QWidget* parent)
    : QDialog(parent), canvasWidth_(canvasWidth), canvasHeight_(canvasHeight) {
    setWindowTitle(tr("Check file"));
    setAttribute(Qt::WA_DeleteOnClose);
    setAcceptDrops(true);
    resize(700, 620);

    auto* root = new QVBoxLayout(this);
    hint_ = new QLabel(tr("Drop a video, image or audio file here, or choose one. Smart Player tests whether it "
                          "will play well on this computer. Nothing is changed or converted."),
                       this);
    hint_->setWordWrap(true);
    hint_->setAlignment(Qt::AlignCenter);
    hint_->setMinimumHeight(90);
    hint_->setStyleSheet(QStringLiteral("QLabel { border: 2px dashed #777; border-radius: 8px; padding: 16px; }"));
    root->addWidget(hint_);

    choose_ = new QPushButton(tr("Choose file..."), this);
    connect(choose_, &QPushButton::clicked, this, &CheckFileDialog::chooseFile);
    root->addWidget(choose_, 0, Qt::AlignHCenter);

    fileName_ = new QLabel(this);
    fileName_->setStyleSheet(QStringLiteral("font-weight: bold;"));
    fileName_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    fileName_->hide();
    root->addWidget(fileName_);

    status_ = new QLabel(this);
    status_->hide();
    root->addWidget(status_);
    bar_ = new QProgressBar(this);
    bar_->setRange(0, 0); // indeterminada
    bar_->setTextVisible(false);
    bar_->hide();
    root->addWidget(bar_);

    report_ = new QTextBrowser(this);
    report_->setOpenLinks(false);
    root->addWidget(report_, 1);

    auto* row = new QHBoxLayout;
    row->addStretch(1);
    auto* close = new QPushButton(tr("Close"), this);
    connect(close, &QPushButton::clicked, this, &QDialog::close);
    row->addWidget(close);
    root->addLayout(row);

    connect(&CheckBridge::instance(), &CheckBridge::stage, this, &CheckFileDialog::onStage);
    connect(&CheckBridge::instance(), &CheckBridge::finished, this, &CheckFileDialog::onFinished);
}

void CheckFileDialog::chooseFile() {
    if (busy()) return;
    const QString path = QFileDialog::getOpenFileName(this, tr("Check file"),
                                                      QSettings().value(QStringLiteral("lastMediaDir")).toString(),
                                                      tr("All files (*)"));
    if (!path.isEmpty()) checkPath(path);
}

void CheckFileDialog::dragEnterEvent(QDragEnterEvent* event) {
    if (!busy() && !localFileOf(event->mimeData()).isEmpty()) event->acceptProposedAction();
}

void CheckFileDialog::dropEvent(QDropEvent* event) {
    const QString path = localFileOf(event->mimeData());
    if (path.isEmpty() || busy()) return;
    event->acceptProposedAction();
    checkPath(path);
}

void CheckFileDialog::checkPath(const QString& path) {
    if (busy()) return;
    const QFileInfo fi(path);
    if (!fi.isFile()) {
        report_->setHtml(QStringLiteral("<p>%1</p>").arg(tr("This is not a file.").toHtmlEscaped()));
        return;
    }
    QSettings().setValue(QStringLiteral("lastMediaDir"), fi.absolutePath());
    job_ = ++g_nextJob;
    hint_->hide();
    fileName_->setText(fi.fileName());
    fileName_->show();
    report_->clear();
    status_->setText(tr("Starting..."));
    status_->show();
    bar_->show();
    choose_->setEnabled(false);
    smartplayer::CheckOptions options;
    options.canvasWidth = canvasWidth_;
    options.canvasHeight = canvasHeight_;
    pool().start(new CheckJob(job_, QDir::toNativeSeparators(fi.absoluteFilePath()).toUtf8().toStdString(), options));
}

void CheckFileDialog::onStage(quint64 job, int stage) {
    if (job != job_) return;
    switch (static_cast<smartplayer::CheckStage>(stage)) {
    case smartplayer::CheckStage::Machine: status_->setText(tr("Reading this computer...")); break;
    case smartplayer::CheckStage::Analyze: status_->setText(tr("Analysing the file...")); break;
    case smartplayer::CheckStage::DecodeTest:
        status_->setText(tr("Testing the playback speed (this can take a few seconds)..."));
        break;
    case smartplayer::CheckStage::Done: break;
    }
}

void CheckFileDialog::onFinished(quint64 job, const smartplayer::CheckResult& result) {
    if (job != job_) return;
    job_ = 0;
    bar_->hide();
    status_->hide();
    choose_->setEnabled(true);
    choose_->setText(tr("Check another file..."));
    report_->setHtml(CheckReport::html(result.info, result.machine, result.test, result.verdict, result.proposal));
}
