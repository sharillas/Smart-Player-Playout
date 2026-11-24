#include "ui/show_playlist.h"

#include "ui/theme.h"

#include <QFontMetrics>
#include <QMouseEvent>
#include <QPainter>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>

namespace {
constexpr int kRowH = 44;
constexpr int kNumberW = 40;
} // namespace

ShowPlaylist::ShowPlaylist(QWidget* parent) : QWidget(parent) {
    setAttribute(Qt::WA_OpaquePaintEvent);
    setMinimumWidth(170);
}

int ShowPlaylist::maxScroll() const {
    return std::max(0, static_cast<int>(rows_.size()) * kRowH - height());
}

void ShowPlaylist::clampScroll() { scroll_ = std::clamp(scroll_, 0, maxScroll()); }

void ShowPlaylist::setRows(const std::vector<ShowCueRow>& rows) {
    rows_ = rows;
    clampScroll();
    update();
}

void ShowPlaylist::setPlayingProgress(double progress) {
    const double v = std::isfinite(progress) ? std::clamp(progress, 0.0, 1.0) : 0.0;
    for (ShowCueRow& r : rows_) {
        if (!r.playing) continue;
        if (r.progress != v) {
            r.progress = v;
            update();
        }
        return;
    }
}

void ShowPlaylist::ensureVisible(int index) {
    if (index < 0 || index >= static_cast<int>(rows_.size())) return;
    const int top = index * kRowH;
    if (top < scroll_) scroll_ = top;
    else if (top + kRowH > scroll_ + height()) scroll_ = top + kRowH - height();
    clampScroll();
    update();
}

QRect ShowPlaylist::rowRect(int index) const { return QRect(0, index * kRowH - scroll_, width(), kRowH); }

int ShowPlaylist::rowAt(const QPoint& p) const {
    if (p.x() < 0 || p.x() >= width() || p.y() < 0 || p.y() >= height()) return -1;
    const int i = (p.y() + scroll_) / kRowH;
    return i >= 0 && i < static_cast<int>(rows_.size()) ? i : -1;
}

void ShowPlaylist::resizeEvent(QResizeEvent*) { clampScroll(); }

void ShowPlaylist::wheelEvent(QWheelEvent* e) {
    const int dy = e->angleDelta().y();
    if (dy != 0) {
        scroll_ -= dy * kRowH / 120; // uma linha por "dente" da roda
        clampScroll();
        update();
    }
    e->accept();
}

void ShowPlaylist::mouseDoubleClickEvent(QMouseEvent* e) {
    if (e->button() != Qt::LeftButton) return;
    const int i = rowAt(e->position().toPoint());
    if (i >= 0) emit playRequested(i);
}

void ShowPlaylist::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.fillRect(rect(), theme::panel());
    const int n = static_cast<int>(rows_.size());
    const int first = std::max(0, scroll_ / kRowH);
    const int last = std::min(n - 1, (scroll_ + height()) / kRowH);
    for (int i = first; i <= last; ++i) {
        const ShowCueRow& r = rows_[static_cast<size_t>(i)];
        const QRect rc = rowRect(i);
        if (r.playing) p.fillRect(rc, theme::accentDim());
        p.fillRect(QRect(rc.left(), rc.bottom(), rc.width(), 1), theme::line());
        if (r.playing) {
            p.fillRect(QRect(rc.left(), rc.top(), 4, rc.height()), theme::accent());
            const double pr = std::isfinite(r.progress) ? std::clamp(r.progress, 0.0, 1.0) : 0.0;
            p.fillRect(QRect(rc.left() + 4, rc.bottom() - 2, static_cast<int>(std::lround((rc.width() - 4) * pr)), 3),
                       theme::accent());
        }

        p.setFont(theme::font(13, true));
        p.setPen(r.playing ? theme::accent() : theme::textMuted());
        p.drawText(QRect(rc.left() + 12, rc.top(), kNumberW - 12, rc.height()), Qt::AlignLeft | Qt::AlignVCenter,
                   r.number);

        // Direita: marca "seguinte" e etiquetas; o nome ocupa o que sobra, cortado com reticencias.
        int right = rc.right() - 10;
        if (r.next) {
            const QFont tagFont = theme::font(10, true);
            const QString tag = tr("next");
            const int w = QFontMetrics(tagFont).horizontalAdvance(tag) + 12;
            const QRect tr_(right - w, rc.center().y() - 9, w, 18);
            p.setPen(QPen(theme::accent(), 1));
            p.setBrush(Qt::NoBrush);
            p.drawRoundedRect(tr_.adjusted(0, 0, -1, -1), 4, 4);
            p.setFont(tagFont);
            p.drawText(tr_, Qt::AlignCenter, tag);
            right -= w + 8;
        }
        if (!r.badges.isEmpty()) {
            const QFont bf = theme::font(11);
            const int w = QFontMetrics(bf).horizontalAdvance(r.badges);
            p.setFont(bf);
            p.setPen(theme::textDim());
            p.drawText(QRect(right - w, rc.top(), w, rc.height()), Qt::AlignRight | Qt::AlignVCenter, r.badges);
            right -= w + 8;
        }
        const QFont nf = theme::font(15, r.playing);
        const int nameW = std::max(0, right - (rc.left() + kNumberW));
        p.setFont(nf);
        p.setPen(r.playing ? theme::text() : theme::textDim());
        p.drawText(QRect(rc.left() + kNumberW, rc.top(), nameW, rc.height()), Qt::AlignLeft | Qt::AlignVCenter,
                   QFontMetrics(nf).elidedText(r.name, Qt::ElideRight, nameW));
    }
}
