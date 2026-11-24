#include "ui/time_band.h"

#include "ui/theme.h"

#include <QFontMetrics>
#include <QPainter>

#include <algorithm>
#include <cmath>
#include <numbers>

using smartplayer::TimeState;

namespace {
constexpr double kPulsePeriod = 1.0; // segundos
constexpr double kPulseLighten = 0.15;

QColor mix(const QColor& a, const QColor& b, double t) {
    return QColor(static_cast<int>(std::lround(a.red() + (b.red() - a.red()) * t)),
                  static_cast<int>(std::lround(a.green() + (b.green() - a.green()) * t)),
                  static_cast<int>(std::lround(a.blue() + (b.blue() - a.blue()) * t)));
}
} // namespace

TimeBand::TimeBand(QWidget* parent) : QWidget(parent) {
    setAttribute(Qt::WA_OpaquePaintEvent);
    setMinimumHeight(84);
}

void TimeBand::setData(const TimeBandData& d) {
    if (d.state != data_.state) phase_ = 0.0;
    data_ = d;
    if (!std::isfinite(data_.progress)) data_.progress = 0.0;
    data_.progress = std::clamp(data_.progress, 0.0, 1.0);
    update();
}

void TimeBand::tick(double dtSeconds) {
    if (data_.state != TimeState::Danger) return;
    if (std::isfinite(dtSeconds) && dtSeconds > 0.0) phase_ = std::fmod(phase_ + dtSeconds, kPulsePeriod);
    update();
}

double TimeBand::pulse() const {
    if (data_.state != TimeState::Danger) return 0.0;
    return 0.5 - 0.5 * std::cos(2.0 * std::numbers::pi * phase_ / kPulsePeriod);
}

void TimeBand::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.fillRect(rect(), theme::stateBand(data_.state));

    const int filled = static_cast<int>(std::lround(width() * data_.progress));
    if (filled > 0) {
        const QColor fill = mix(theme::stateFill(data_.state), QColor(Qt::white), kPulseLighten * pulse());
        p.fillRect(QRect(0, 0, filled, height()), fill);
    }
    p.fillRect(QRect(0, height() - 1, width(), 1), theme::line());

    // Direita: tempo restante grande, decimas mais pequenas.
    const int timePx = width() < 480 ? 44 : 64;
    const int tenthsPx = timePx * 30 / 64;
    const QFont timeFont = theme::font(timePx, true);
    const QFont tenthsFont = theme::font(tenthsPx, true);
    const int tenthsW = QFontMetrics(tenthsFont).horizontalAdvance(data_.tenths);
    const int timeW = QFontMetrics(timeFont).horizontalAdvance(data_.time);
    const int right = width() - 20;
    p.setPen(theme::stateText(data_.state));
    p.setFont(tenthsFont);
    p.drawText(QRect(right - tenthsW, 0, tenthsW, height() - 12), Qt::AlignRight | Qt::AlignBottom, data_.tenths);
    p.setFont(timeFont);
    p.drawText(QRect(right - tenthsW - timeW, 0, timeW, height()), Qt::AlignRight | Qt::AlignVCenter, data_.time);

    // Esquerda: rotulo pequeno e nome do cue, cortado para nao tapar o tempo.
    const int left = 20;
    const int textW = std::max(0, right - tenthsW - timeW - 16 - left);
    p.setFont(theme::font(12, true));
    p.setPen(theme::stateText(data_.state));
    p.drawText(QRect(left, 12, textW, 16), Qt::AlignLeft | Qt::AlignVCenter, data_.label);
    const QFont titleFont = theme::font(22, true);
    p.setFont(titleFont);
    p.setPen(theme::text());
    p.drawText(QRect(left, 34, textW, 34), Qt::AlignLeft | Qt::AlignVCenter,
               QFontMetrics(titleFont).elidedText(data_.title, Qt::ElideRight, textW));
}
