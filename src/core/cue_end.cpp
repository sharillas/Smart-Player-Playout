#include "smartplayer/core/cue_end.h"

namespace smartplayer {

EndBehavior endBehaviorOf(const Cue& c) {
    if (c.playCount == 0) return EndBehavior::Loop;
    if (c.pauseAtEnd) return EndBehavior::Hold;
    if (c.clearAtEnd) return EndBehavior::Clear;
    if (!c.gotoCue.empty()) return EndBehavior::GoTo;
    return EndBehavior::Follow;
}

void setEndBehavior(Cue& c, EndBehavior b, const std::string& gotoCue) {
    c.playCount = 1;
    c.pauseAtEnd = false;
    c.clearAtEnd = false;
    c.gotoCue.clear();
    switch (b) {
    case EndBehavior::Follow: break;
    case EndBehavior::Loop: c.playCount = 0; break;
    case EndBehavior::Hold: c.pauseAtEnd = true; break;
    case EndBehavior::Clear: c.clearAtEnd = true; break;
    case EndBehavior::GoTo: c.gotoCue = gotoCue; break;
    }
}

void applyEndChoice(Cue& c, EndBehavior clicked, const std::string& gotoCue) {
    const EndBehavior current = endBehaviorOf(c);
    if (clicked == EndBehavior::Follow && current == EndBehavior::Follow) return;
    if (clicked == current) {
        setEndBehavior(c, EndBehavior::Follow);
        return;
    }
    setEndBehavior(c, clicked, gotoCue);
}

} // namespace smartplayer
