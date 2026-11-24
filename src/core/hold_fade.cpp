#include "smartplayer/core/hold_fade.h"

#include <algorithm>
#include <cmath>

namespace smartplayer {

void HoldFade::begin(double fadeSeconds) {
    active = true;
    elapsed = 0.0;
    seconds = (std::isfinite(fadeSeconds) && fadeSeconds > 0.0) ? fadeSeconds : 0.0;
}

void HoldFade::advance(double dtSeconds) {
    if (!active) return;
    if (std::isfinite(dtSeconds) && dtSeconds > 0.0) elapsed += dtSeconds;
}

void HoldFade::cancel() {
    active = false;
    seconds = 0.0;
    elapsed = 0.0;
}

double HoldFade::gain() const {
    if (!active) return 1.0;
    if (seconds <= 0.0) return 0.0;
    return std::clamp(1.0 - elapsed / seconds, 0.0, 1.0);
}

bool HoldFade::finished() const { return active && elapsed >= seconds; }

} // namespace smartplayer
