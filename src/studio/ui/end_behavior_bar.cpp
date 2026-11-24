#include "ui/end_behavior_bar.h"

#include "ui/stage_button.h"
#include "ui/theme.h"

#include <QHBoxLayout>
#include <QLabel>

using smartplayer::EndBehavior;

namespace {
constexpr EndBehavior kOrder[5] = {EndBehavior::Follow, EndBehavior::Loop, EndBehavior::Hold, EndBehavior::Clear,
                                   EndBehavior::GoTo};
}

EndBehaviorBar::EndBehaviorBar(QWidget* parent) : QWidget(parent) {
    auto* row = new QHBoxLayout(this);
    row->setContentsMargins(0, 0, 0, 0);
    row->setSpacing(8);

    caption_ = new QLabel(tr("At the end of this cue"), this);
    caption_->setFont(theme::font(12, true));
    caption_->setFixedWidth(150);
    caption_->setStyleSheet(QStringLiteral("color: %1;").arg(theme::textDim().name()));
    row->addWidget(caption_);

    const QString texts[5] = {tr("Follow"), tr("Loop \u221e"), tr("Hold last frame"), tr("Clear to black"),
                              tr("Go to\u2026")};
    const char* names[5] = {"endFollow", "endLoop", "endHold", "endClear", "endGoto"};
    for (int i = 0; i < 5; ++i) {
        auto* b = new StageButton(texts[i], StageButton::Role::Chip, this);
        b->setObjectName(QString::fromLatin1(names[i]));
        buttons_[i] = b;
        row->addWidget(b);
        const EndBehavior e = kOrder[i];
        connect(b, &QPushButton::clicked, this, [this, b, e] {
            syncChecked(); // o clique nao muda o aspeto; so o motor (setBehavior) muda
            if (e == EndBehavior::GoTo) emit gotoRequested(b->mapToGlobal(QPoint(0, b->height())));
            else emit chosen(e);
        });
    }
    row->addStretch(1);
    setBehavior(EndBehavior::Follow);
}

void EndBehaviorBar::syncChecked() {
    for (int i = 0; i < 5; ++i) buttons_[i]->setChecked(kOrder[i] == current_);
}

void EndBehaviorBar::setBehavior(EndBehavior b, const QString& gotoTarget) {
    current_ = b;
    buttons_[4]->setText(b == EndBehavior::GoTo && !gotoTarget.isEmpty() ? tr("Go to %1").arg(gotoTarget)
                                                                           : tr("Go to\u2026"));
    syncChecked();
}

void EndBehaviorBar::setEnabledForCue(bool enabled) {
    for (StageButton* b : buttons_) b->setEnabled(enabled);
}
