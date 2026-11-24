#include "ui/stage_actions_bar.h"

#include "ui/stage_button.h"
#include "ui/theme.h"

#include <QHBoxLayout>
#include <QLabel>

StageActionsBar::StageActionsBar(QWidget* parent) : QWidget(parent) {
    auto* row = new QHBoxLayout(this);
    row->setContentsMargins(0, 0, 0, 0);
    row->setSpacing(8);

    caption_ = new QLabel(tr("Now"), this);
    caption_->setFont(theme::font(12, true));
    caption_->setFixedWidth(150);
    caption_->setStyleSheet(QStringLiteral("color: %1;").arg(theme::textDim().name()));
    row->addWidget(caption_);

    fadeOut_ = new StageButton(QString(), StageButton::Role::Plain, this);
    fadeOut_->setObjectName(QStringLiteral("fadeOut"));
    fadeOutHold_ = new StageButton(tr("Fade out and hold"), StageButton::Role::Plain, this);
    fadeOutHold_->setObjectName(QStringLiteral("fadeOutHold"));
    row->addWidget(fadeOut_);
    row->addWidget(fadeOutHold_);

    row->addStretch(1);

    connect(fadeOut_, &QPushButton::clicked, this, [this] { emit fadeOutRequested(); });
    connect(fadeOutHold_, &QPushButton::clicked, this, [this] { emit fadeOutHoldRequested(); });

    setQuickFadeSeconds(3.0);
    setEnabledForPlaying(false);
}

void StageActionsBar::setQuickFadeSeconds(double seconds) {
    // QString::number: sempre com ponto decimal, igual em qualquer idioma do sistema.
    fadeOut_->setText(tr("Fade out %1 s").arg(QString::number(seconds, 'g', 3)));
}

void StageActionsBar::setEnabledForPlaying(bool enabled) {
    fadeOut_->setEnabled(enabled);
    fadeOutHold_->setEnabled(enabled);
}
