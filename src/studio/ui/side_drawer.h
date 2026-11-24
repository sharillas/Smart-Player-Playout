#pragma once
// Aba lateral que desliza: uma tira vertical sempre visivel (a aba) e, ao lado, um painel
// que abre e fecha com uma animacao curta. Fechada ocupa so a tira; aberta, o splitter
// pode alargar ou estreitar o painel e a largura fica guardada em openWidth().

#include <QString>
#include <QWidget>

class QAbstractButton;
class QPropertyAnimation;
class QResizeEvent;

class SideDrawer : public QWidget {
    Q_OBJECT
    Q_PROPERTY(int drawerWidth READ drawerWidth WRITE setDrawerWidth)
public:
    static constexpr int kTabWidth = 30;
    static constexpr int kMinOpenWidth = 300;

    // O SideDrawer fica dono de `content`.
    SideDrawer(const QString& tabText, QWidget* content, QWidget* parent = nullptr);

    bool isOpen() const { return open_; }
    int openWidth() const { return openWidth_; } // largura do painel (sem a aba)
    void setOpenWidth(int width);
    void setTabText(const QString& text);
    void setTabToolTip(const QString& text);

    int drawerWidth() const { return width(); }
    void setDrawerWidth(int width); // usado pela animacao

public slots:
    void setOpen(bool open, bool animate = true);
    void toggle() { setOpen(!open_); }

signals:
    void openChanged(bool open);

protected:
    void resizeEvent(QResizeEvent* e) override;

private:
    void settle(); // fixa os limites de largura quando a animacao acaba

    QWidget* content_ = nullptr;
    QAbstractButton* tab_ = nullptr;
    QPropertyAnimation* anim_ = nullptr;
    bool open_ = false;
    int openWidth_ = 340;
};
