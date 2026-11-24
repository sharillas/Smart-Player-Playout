#pragma once
// Lista de cues do modo Espetaculo: grande, so de leitura, com a cue a tocar destacada
// (barra de acento + progresso) e a proxima marcada. Duplo clique pede para tocar.

#include <QString>
#include <QWidget>

#include <vector>

struct ShowCueRow {
    QString number;
    QString name;
    QString badges; // texto curto a direita ("loop", "fade", ...)
    bool playing = false;
    bool next = false;
    double progress = 0.0; // 0..1, so a linha a tocar
};

class ShowPlaylist : public QWidget {
    Q_OBJECT
public:
    explicit ShowPlaylist(QWidget* parent = nullptr);

    void setRows(const std::vector<ShowCueRow>& rows);
    void ensureVisible(int index);
    void setPlayingProgress(double progress); // so a linha a tocar; nao refaz as linhas
    QRect rowRect(int index) const; // coordenadas do widget (pode estar fora da vista)
    int rowAt(const QPoint& p) const; // -1 se nao ha linha

    QSize sizeHint() const override { return {260, 400}; }

signals:
    void playRequested(int index);

protected:
    void paintEvent(QPaintEvent*) override;
    void wheelEvent(QWheelEvent*) override;
    void mouseDoubleClickEvent(QMouseEvent*) override;
    void resizeEvent(QResizeEvent*) override;

private:
    int maxScroll() const;
    void clampScroll();

    std::vector<ShowCueRow> rows_;
    int scroll_ = 0;
};
