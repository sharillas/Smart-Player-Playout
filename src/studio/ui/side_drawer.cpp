#include "ui/side_drawer.h"

#include "ui/theme.h"

#include <QAbstractButton>
#include <QEasingCurve>
#include <QHBoxLayout>
#include <QPainter>
#include <QPropertyAnimation>
#include <QResizeEvent>
#include <QSignalBlocker>

#include <algorithm>

namespace {

// A tira vertical: texto rodado a ler de cima para baixo e uma seta a indicar para onde abre.
class DrawerTab : public QAbstractButton {
public:
    explicit DrawerTab(const QString& text, QWidget* parent) : QAbstractButton(parent) {
        setObjectName(QStringLiteral("drawerTab"));
        setText(text);
        setCheckable(true);
        setCursor(Qt::PointingHandCursor);
        // Como o StageButton: clicar nao rouba o foco, o Espaco continua a ser o do teclado de palco.
        setFocusPolicy(Qt::TabFocus);
        setFixedWidth(SideDrawer::kTabWidth);
        setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Expanding);
    }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::TextAntialiasing);
        p.fillRect(rect(), theme::panel());
        if (underMouse() || hasFocus()) p.fillRect(rect(), QColor(255, 255, 255, 12));
        p.fillRect(QRect(0, 0, 1, height()), theme::line()); // filete do lado do conteudo
        const QColor ink = isChecked() ? theme::accent() : theme::textDim();
        p.setPen(ink);
        p.setFont(theme::font(14, true));
        // A seta aponta para onde a aba vai: fechada abre para a esquerda, aberta fecha para a direita.
        p.drawText(QRect(0, 6, width(), 22), Qt::AlignCenter, isChecked() ? QStringLiteral("›") : QStringLiteral("‹"));
        p.save();
        p.translate(width(), 0);
        p.rotate(90);
        p.setFont(theme::font(12, true));
        p.drawText(QRect(36, 0, std::max(0, height() - 36), width()), Qt::AlignVCenter | Qt::AlignLeft, text());
        p.restore();
    }
};

} // namespace

SideDrawer::SideDrawer(const QString& tabText, QWidget* content, QWidget* parent) : QWidget(parent), content_(content) {
    auto* l = new QHBoxLayout(this);
    l->setContentsMargins(0, 0, 0, 0);
    l->setSpacing(0);
    tab_ = new DrawerTab(tabText, this);
    content_->setParent(this);
    content_->setMinimumWidth(kMinOpenWidth); // a animacao revela o painel, nao o espreme
    l->addWidget(tab_);
    l->addWidget(content_, 1);
    connect(tab_, &QAbstractButton::clicked, this, [this] { setOpen(!open_); });

    anim_ = new QPropertyAnimation(this, "drawerWidth", this);
    anim_->setDuration(160);
    anim_->setEasingCurve(QEasingCurve::OutCubic);
    connect(anim_, &QPropertyAnimation::finished, this, [this] { settle(); });

    // Comeca fechada.
    content_->hide();
    setDrawerWidth(kTabWidth);
}

void SideDrawer::setOpenWidth(int width) {
    openWidth_ = std::max(kMinOpenWidth, width);
}

void SideDrawer::setTabText(const QString& text) {
    tab_->setText(text);
    tab_->update();
}

void SideDrawer::setTabToolTip(const QString& text) {
    tab_->setToolTip(text);
}

void SideDrawer::setDrawerWidth(int width) {
    setMinimumWidth(width);
    setMaximumWidth(width);
}

void SideDrawer::setOpen(bool open, bool animate) {
    if (open == open_) return;
    open_ = open;
    tab_->setChecked(open);
    {
        // Parar uma animacao a meio nao e "acabar": sem isto o finished() assenta a largura a meio do movimento.
        const QSignalBlocker block(anim_);
        anim_->stop();
    }
    if (open) content_->show();
    const int target = open ? kTabWidth + openWidth_ : kTabWidth;
    if (animate) {
        anim_->setStartValue(std::clamp(width(), kTabWidth, kTabWidth + std::max(openWidth_, width())));
        anim_->setEndValue(target);
        anim_->start();
    } else {
        setDrawerWidth(target);
        settle();
    }
    emit openChanged(open);
}

void SideDrawer::settle() {
    if (open_) {
        // Aberta: o splitter pode mexer na largura, mas o painel nunca fica espremido.
        setMinimumWidth(kTabWidth + kMinOpenWidth);
        setMaximumWidth(QWIDGETSIZE_MAX);
    } else {
        setDrawerWidth(kTabWidth);
        content_->hide();
    }
}

void SideDrawer::resizeEvent(QResizeEvent* e) {
    QWidget::resizeEvent(e);
    // Guarda a largura que o utilizador deu ao painel (so quando assentou, nao durante a animacao).
    if (open_ && anim_->state() != QAbstractAnimation::Running && maximumWidth() > kTabWidth + openWidth_ + 1)
        openWidth_ = std::max(kMinOpenWidth, e->size().width() - kTabWidth);
}
