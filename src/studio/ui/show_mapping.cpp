#include "ui/show_mapping.h"

#include "smartplayer/core/cue_end.h"
#include "smartplayer/core/time_state.h"

#include <QCoreApplication>

#include <algorithm>
#include <cmath>

namespace showmap {

using smartplayer::TimeState;

namespace {
QString tr(const char* text) { return QCoreApplication::translate("showmap", text); }
} // namespace

void formatBandTime(double seconds, QString& main, QString& tenths) {
    if (!std::isfinite(seconds) || seconds < 0.0) seconds = 0.0;
    // Decimas inteiras (truncadas); o pequeno epsilon evita 0.3 -> 2.9999999 -> ".2".
    const long long totalTenths = static_cast<long long>(std::floor(seconds * 10.0 + 1e-9));
    const long long total = totalTenths / 10;
    const int dec = static_cast<int>(totalTenths % 10);
    const long long h = total / 3600;
    const int m = static_cast<int>((total / 60) % 60);
    const int s = static_cast<int>(total % 60);
    main = h > 0 ? QStringLiteral("%1:%2:%3").arg(h).arg(m, 2, 10, QLatin1Char('0')).arg(s, 2, 10, QLatin1Char('0'))
                 : QStringLiteral("%1:%2").arg(m, 2, 10, QLatin1Char('0')).arg(s, 2, 10, QLatin1Char('0'));
    tenths = QStringLiteral(".%1").arg(dec);
}

TimeBandData makeBandData(const smartplayer::Countdown& c, bool awaitingGo, bool engineConnected, double warnSeconds,
                          double dangerSeconds) {
    TimeBandData d;
    if (!engineConnected) {
        d.state = TimeState::Idle;
        d.label = tr("Engine offline");
        d.time = QStringLiteral("--:--");
        return d;
    }
    d.state = smartplayer::timeStateFor(c, awaitingGo, warnSeconds, dangerSeconds);
    if (awaitingGo) d.label = tr("WAITING FOR GO");
    if (!c.active) {
        if (!awaitingGo) d.label = tr("Ready");
        d.time = QStringLiteral("--:--");
        return d;
    }
    if (!awaitingGo) {
        const QString n = QString::number(c.cueNumber);
        if (c.state == "loading") d.label = tr("LOADING \u00b7 CUE %1").arg(n);
        else if (c.state == "ended") d.label = tr("HELD \u00b7 CUE %1").arg(n);
        else if (!c.running) d.label = tr("PAUSED \u00b7 CUE %1").arg(n);
        else d.label = tr("NOW PLAYING \u00b7 CUE %1").arg(n);
    }
    d.title = QString::fromStdString(c.cueLabel.empty() ? c.cueName : c.cueLabel);
    formatBandTime(c.remaining, d.time, d.tenths);
    if (c.duration > 0.0 && std::isfinite(c.duration) && std::isfinite(c.elapsed))
        d.progress = std::clamp(c.elapsed / c.duration, 0.0, 1.0);
    return d;
}

std::vector<ShowCueRow> makeRows(const smartplayer::Project& p, int playingIndex, int nextIndex, double progress) {
    std::vector<ShowCueRow> rows;
    rows.reserve(p.cues.size());
    for (size_t i = 0; i < p.cues.size(); ++i) {
        const smartplayer::Cue& q = p.cues[i];
        ShowCueRow r;
        r.number = q.label.empty() ? QString::number(static_cast<int>(i) + 1) : QString::fromStdString(q.label);
        r.name = QString::fromStdString(q.displayName());
        switch (smartplayer::endBehaviorOf(q)) {
        case smartplayer::EndBehavior::Loop: r.badges = QStringLiteral("\u221e"); break;
        case smartplayer::EndBehavior::Hold: r.badges = QStringLiteral("\u275a\u275a"); break;
        case smartplayer::EndBehavior::Clear: r.badges = QStringLiteral("\u2715"); break;
        case smartplayer::EndBehavior::GoTo: r.badges = QStringLiteral("\u2192"); break;
        case smartplayer::EndBehavior::Follow: break;
        }
        r.playing = static_cast<int>(i) == playingIndex;
        r.next = static_cast<int>(i) == nextIndex;
        if (r.playing) r.progress = progress;
        rows.push_back(std::move(r));
    }
    return rows;
}

} // namespace showmap
