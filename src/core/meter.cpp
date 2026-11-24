#include "smartplayer/core/meter.h"

#include <algorithm>
#include <cmath>

namespace smartplayer {

double levelToDb(double linear) {
    if (!std::isfinite(linear) || linear <= 0.0) return kMeterFloorDb;
    const double db = 20.0 * std::log10(linear);
    return std::clamp(db, kMeterFloorDb, 0.0);
}

int litSegments(double db) {
    if (!std::isfinite(db)) return 0;
    const double n = std::floor((db - kMeterFloorDb) / 2.0);
    return static_cast<int>(std::clamp(n, 0.0, static_cast<double>(kMeterSegments)));
}

MeterZone zoneForSegment(int index) {
    if (index >= 27) return MeterZone::Red;
    if (index >= 21) return MeterZone::Amber;
    return MeterZone::Green;
}

void MeterModel::update(double linear, double dtSeconds) {
    const double dt = (std::isfinite(dtSeconds) && dtSeconds > 0.0) ? dtSeconds : 0.0;
    const double target = levelToDb(linear);
    levelDb = std::max(target, levelDb - releaseDbPerSecond * dt);
    if (levelDb >= peakDb) {
        peakDb = levelDb;
        sincePeak = 0.0;
    } else {
        sincePeak += dt;
        if (sincePeak > holdSeconds) peakDb = std::max(levelDb, peakDb - peakFallDbPerSecond * dt);
    }
}

void MeterModel::reset() {
    levelDb = kMeterFloorDb;
    peakDb = kMeterFloorDb;
    sincePeak = 0.0;
}

int MeterModel::lit() const { return litSegments(levelDb); }

int MeterModel::peakSegment() const { return litSegments(peakDb) - 1; }

} // namespace smartplayer
