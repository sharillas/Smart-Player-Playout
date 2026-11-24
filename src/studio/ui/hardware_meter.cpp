#include "ui/hardware_meter.h"

#include "ui/theme.h"

#include <QPainter>

#include <algorithm>

using namespace smartplayer;

namespace {
constexpr int kScaleW = 30;
constexpr int kMargin = 8;
constexpr int kColGap = 4;

QColor zoneColor(MeterZone z) {
    switch (z) {
    case MeterZone::Green: return theme::ok();
    case MeterZone::Amber: return theme::warn();
    case MeterZone::Red: break;
    }
    return theme::danger();
}
} // namespace

HardwareMeter::HardwareMeter(QWidget* parent) : QWidget(parent) {
    setAttribute(Qt::WA_OpaquePaintEvent);
    model_[0].reset();
    model_[1].reset();
}

void HardwareMeter::setLevels(double left, double right) {
    level_[0] = left;
    level_[1] = right;
}

void HardwareMeter::tick(double dtSeconds) {
    model_[0].update(level_[0], dtSeconds);
    model_[1].update(level_[1], dtSeconds);
    update();
}

void HardwareMeter::reset() {
    model_[0].reset();
    model_[1].reset();
    level_[0] = level_[1] = 0.0;
    update();
}

HardwareMeter::Geometry HardwareMeter::geometry() const {
    Geometry g;
    const int plotH = std::max(30 * 3, height() - 2 * kMargin);
    g.step = std::max(3, plotH / kMeterSegments);
    g.gap = g.step >= 5 ? 2 : 1;
    g.plotBottom = height() - kMargin - (plotH - g.step * kMeterSegments) / 2;
    const int avail = std::max(8, width() - kScaleW - kMargin);
    g.colW = std::max(3, (avail - kColGap) / 2);
    g.x[0] = kScaleW;
    g.x[1] = kScaleW + g.colW + kColGap;
    return g;
}

QRect HardwareMeter::segmentRect(int channel, int index) const {
    const Geometry g = geometry();
    const int ch = channel == 0 ? 0 : 1;
    const int i = std::clamp(index, 0, kMeterSegments - 1);
    const int top = g.plotBottom - (i + 1) * g.step;
    return QRect(g.x[ch], top + g.gap, g.colW, g.step - g.gap);
}

void HardwareMeter::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.fillRect(rect(), theme::panel());

    for (int ch = 0; ch < 2; ++ch) {
        const int lit = model_[ch].lit();
        const int peak = model_[ch].peakSegment();
        for (int i = 0; i < kMeterSegments; ++i) {
            const bool on = i < lit || i == peak;
            p.fillRect(segmentRect(ch, i), on ? zoneColor(zoneForSegment(i)) : theme::meterOff());
        }
    }

    // Escala em dB (0, -6, -12, -18, -30, -60) a esquerda, alinhada ao segmento com esse nivel.
    p.setFont(theme::font(9));
    p.setPen(theme::textMuted());
    const struct {
        int db;
        const char* text;
    } marks[] = {{0, "0"}, {-6, "-6"}, {-12, "-12"}, {-18, "-18"}, {-30, "-30"}, {-60, "-60"}};
    for (const auto& m : marks) {
        const int seg = std::clamp((m.db + 60) / 2 - 1, 0, kMeterSegments - 1); // segmento cujo topo e esse nivel
        const QRect r = segmentRect(0, seg);
        p.drawText(QRect(0, r.center().y() - 7, kScaleW - 5, 14), Qt::AlignRight | Qt::AlignVCenter,
                   QString::fromLatin1(m.text));
    }
}
