#include "show_view.h"

#include "preview_widget.h"
#include "waveform_view.h"
#include "ui/end_behavior_bar.h"
#include "ui/hardware_meter.h"
#include "ui/panic_button.h"
#include "ui/show_playlist.h"
#include "ui/stage_actions_bar.h"
#include "ui/stage_button.h"
#include "ui/theme.h"
#include "ui/time_band.h"

#include <QFontMetrics>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QPainter>
#include <QStringList>
#include <QVBoxLayout>

namespace {

// Texto que se corta com reticencias em vez de empurrar o resto do ecra.
class ElidedLabel : public QLabel {
public:
    ElidedLabel(const QColor& color, int pixelSize, bool medium, QWidget* parent) : QLabel(parent), color_(color) {
        setFont(theme::font(pixelSize, medium));
    }
    void setFullText(const QString& t) {
        full_ = t;
        setToolTip(t);
        update();
    }
    QSize minimumSizeHint() const override { return {24, fontMetrics().height() + 2}; }
    QSize sizeHint() const override { return {160, fontMetrics().height() + 2}; }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setFont(font());
        p.setPen(color_);
        p.drawText(rect(), Qt::AlignLeft | Qt::AlignVCenter, fontMetrics().elidedText(full_, Qt::ElideRight, width()));
    }

private:
    QColor color_;
    QString full_;
};

QLabel* smallCaption(const QString& text, QWidget* parent) {
    auto* l = new QLabel(text, parent);
    l->setFont(theme::font(11, true));
    l->setStyleSheet(QStringLiteral("color: %1;").arg(theme::textMuted().name()));
    return l;
}

} // namespace

ShowView::ShowView(MediaCache* media, QWidget* parent) : QWidget(parent), media_(media) {
    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(16, 16, 16, 12);
    root->setSpacing(12);

    timeBand_ = new TimeBand(this);
    root->addWidget(timeBand_);

    // --- playlist | PROGRAMA | medidores
    auto* mid = new QHBoxLayout();
    mid->setSpacing(12);
    playlist_ = new ShowPlaylist(this);
    playlist_->setFixedWidth(230);
    mid->addWidget(playlist_);

    auto* programBox = new QVBoxLayout();
    programBox->setSpacing(4);
    auto* tag = new QLabel(tr("PROGRAM"), this);
    tag->setFont(theme::font(11, true));
    tag->setStyleSheet(QStringLiteral("background: %1; color: white; border-radius: 4px; padding: 2px 8px;")
                           .arg(theme::programTag().name()));
    auto* tagRow = new QHBoxLayout();
    tagRow->setContentsMargins(0, 0, 0, 0);
    tagRow->addWidget(tag);
    tagRow->addStretch(1);
    programBox->addLayout(tagRow);
    preview_ = new PreviewWidget(this);
    programBox->addWidget(preview_, 1);
    mid->addLayout(programBox, 1);

    meter_ = new HardwareMeter(this);
    meter_->setFixedWidth(92);
    meter_->setToolTip(tr("Audio level (L / R)"));
    mid->addWidget(meter_);
    root->addLayout(mid, 1);

    // --- forma de onda do cue a tocar (so leitura; saltar exige duplo clique)
    waveform_ = new WaveformView(this);
    waveform_->setEditable(false);
    waveform_->setSeekRequiresDoubleClick(true);
    waveform_->setFixedHeight(112);
    root->addWidget(waveform_);

    // --- acoes (esquerda) | A seguir + GO / Pausa / Stop (direita)
    auto* bottom = new QHBoxLayout();
    bottom->setSpacing(16);
    auto* left = new QVBoxLayout();
    left->setSpacing(8);
    actions_ = new StageActionsBar(this);
    endBar_ = new EndBehaviorBar(this);
    left->addWidget(actions_);
    left->addWidget(endBar_);
    left->addStretch(1);
    bottom->addLayout(left, 1);

    auto* right = new QVBoxLayout();
    right->setSpacing(8);
    auto* card = new QFrame(this);
    card->setObjectName(QStringLiteral("nextCard"));
    card->setStyleSheet(QStringLiteral("#nextCard { background: %1; border: 1px solid %2; border-radius: %3px; }")
                            .arg(theme::panel().name(), theme::line().name())
                            .arg(theme::kRadius));
    auto* cl = new QHBoxLayout(card);
    cl->setContentsMargins(12, 8, 12, 8);
    cl->setSpacing(12);
    auto* cv = new QVBoxLayout();
    cv->setSpacing(0);
    cv->addWidget(smallCaption(tr("NEXT"), card));
    auto* title = new ElidedLabel(theme::text(), 14, true, card);
    nextTitle_ = title;
    cv->addWidget(title);
    cl->addLayout(cv, 1);
    nextDuration_ = new QLabel(card);
    nextDuration_->setFont(theme::font(16, true));
    nextDuration_->setStyleSheet(QStringLiteral("color: %1;").arg(theme::textDim().name()));
    cl->addWidget(nextDuration_);
    right->addWidget(card);

    auto* buttons = new QHBoxLayout();
    buttons->setSpacing(8);
    go_ = new StageButton(tr("GO"), StageButton::Role::Go, this);
    go_->setMinimumWidth(120);
    pause_ = new StageButton(tr("Pause"), StageButton::Role::Plain, this);
    stop_ = new StageButton(tr("Stop"), StageButton::Role::Stop, this);
    buttons->addWidget(go_, 2);
    buttons->addWidget(pause_, 1);
    buttons->addWidget(stop_, 1);
    right->addLayout(buttons);
    panic_ = new PanicButton(this);
    panic_->setObjectName(QStringLiteral("panic"));
    right->addWidget(panic_);
    auto* rightHolder = new QWidget(this);
    rightHolder->setLayout(right);
    rightHolder->setFixedWidth(360);
    bottom->addWidget(rightHolder);
    root->addLayout(bottom);

    // --- linha de estado
    auto* statusRow = new QHBoxLayout();
    health_ = new QLabel(this);
    health_->setTextFormat(Qt::RichText);
    health_->setFont(theme::font(12));
    statusRow->addWidget(health_, 1);
    auto* leave = new StageButton(tr("Leave Show Mode"), StageButton::Role::Plain, this);
    leave->setMinimumHeight(28);
    statusRow->addWidget(leave);
    root->addLayout(statusRow);

    connect(go_, &QPushButton::clicked, this, &ShowView::goRequested);
    connect(pause_, &QPushButton::clicked, this, &ShowView::pauseRequested);
    connect(stop_, &QPushButton::clicked, this, &ShowView::stopRequested);
    connect(leave, &QPushButton::clicked, this, &ShowView::leaveRequested);
    connect(panic_, &PanicButton::panicRequested, this, &ShowView::panicRequested);

    setNext(QString(), QString());
    setControlsEnabled(false);
    setHealth(false, QString(), QString(), 0.0);
}

void ShowView::setNext(const QString& title, const QString& duration) {
    static_cast<ElidedLabel*>(nextTitle_)->setFullText(title.isEmpty() ? QStringLiteral("\u2014") : title);
    nextDuration_->setText(duration);
}

void ShowView::setPaused(bool paused) { pause_->setText(paused ? tr("Resume") : tr("Pause")); }

void ShowView::setControlsEnabled(bool enabled) {
    go_->setEnabled(enabled);
    pause_->setEnabled(enabled);
    stop_->setEnabled(enabled);
    panic_->setEnabled(enabled);
}

void ShowView::setHealth(bool engineOk, const QString& output, const QString& audio, double fps, bool outputOk,
                         bool audioOk) {
    auto dot = [](const QColor& c) { return QStringLiteral("<span style=\"color:%1\">\u25CF</span>").arg(c.name()); };
    auto item = [&](const QColor& c, const QString& label, const QString& value) {
        QString s = dot(c) + QStringLiteral("&nbsp;") + label.toHtmlEscaped();
        if (!value.isEmpty()) s += QStringLiteral("&nbsp;<span style=\"color:%1\">%2</span>").arg(theme::textMuted().name(), value.toHtmlEscaped());
        return s;
    };
    QStringList parts;
    if (!engineOk) {
        parts << item(theme::danger(), tr("Engine offline"), QString());
    } else {
        parts << item(theme::ok(), tr("Engine"), QString());
        parts << item(output.isEmpty() ? theme::warn() : (outputOk ? theme::ok() : theme::danger()), tr("Output"), output);
        parts << item(audio.isEmpty() ? theme::warn() : (audioOk ? theme::ok() : theme::danger()), tr("Audio"), audio);
        if (fps > 0.0) parts << QStringLiteral("<span style=\"color:%1\">%2 fps</span>").arg(theme::textMuted().name(), QString::number(fps, 'f', 0));
    }
    health_->setText(QStringLiteral("<span style=\"color:%1\">").arg(theme::textDim().name()) +
                     parts.join(QStringLiteral("&nbsp;&nbsp;&nbsp;&nbsp;")) + QStringLiteral("</span>"));
}
