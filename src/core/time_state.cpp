#include "smartplayer/core/time_state.h"

namespace smartplayer {

TimeState timeStateFor(const Countdown& c, bool awaitingGo, double warnSeconds, double dangerSeconds) {
    if (awaitingGo) return TimeState::AwaitingGo;
    if (!c.active) return TimeState::Idle;
    if (c.state == "loading") return TimeState::Loading;
    if (!c.running) return TimeState::Paused; // pausa, "ended" (parada no fim) ou parado
    if (c.loops) return TimeState::Playing;
    if (c.remaining <= dangerSeconds) return TimeState::Danger;
    if (c.remaining <= warnSeconds) return TimeState::Warn;
    return TimeState::Playing;
}

const char* timeStateName(TimeState s) {
    switch (s) {
    case TimeState::Idle: return "idle";
    case TimeState::Playing: return "playing";
    case TimeState::Warn: return "warn";
    case TimeState::Danger: return "danger";
    case TimeState::Paused: return "paused";
    case TimeState::Loading: return "loading";
    case TimeState::AwaitingGo: return "awaiting_go";
    }
    return "idle";
}

} // namespace smartplayer
