#pragma once
// "Agora": acoes de palco sempre a vista (fade out, fade out e manter).
// So emite sinais; quem a usa liga ao motor.

#include <QWidget>

class QLabel;
class StageButton;

class StageActionsBar : public QWidget {
    Q_OBJECT
public:
    explicit StageActionsBar(QWidget* parent = nullptr);

    void setQuickFadeSeconds(double seconds);
    void setEnabledForPlaying(bool enabled);

signals:
    void fadeOutRequested();
    void fadeOutHoldRequested();

private:
    QLabel* caption_ = nullptr;
    StageButton* fadeOut_ = nullptr;
    StageButton* fadeOutHold_ = nullptr;
};
