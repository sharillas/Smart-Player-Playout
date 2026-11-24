#include "smartplayer/core/output_placement.h"

#include <algorithm>
#include <cmath>

namespace smartplayer {

PlacementKind decideOutputPlacement(OutputType type, int displayCount, bool targetFound, bool targetIsPrimary) {
    if (type != OutputType::Display) return PlacementKind::Window;
    // Um unico ecra e sempre o do operador, mesmo que seja o "ecra configurado".
    if (displayCount <= 1) return PlacementKind::SmallWindow;
    if (!targetFound) return PlacementKind::MissingScreen;
    // O ecra principal do Windows e o do operador, mesmo havendo mais ecras.
    return targetIsPrimary ? PlacementKind::SmallWindow : PlacementKind::Fullscreen;
}

SmallOutputSize smallOutputSize(int canvasWidth, int canvasHeight) {
    SmallOutputSize out;
    if (canvasWidth <= 0 || canvasHeight <= 0) return out;
    const double scale = std::min(640.0 / canvasWidth, 360.0 / canvasHeight);
    out.width = std::max(160, static_cast<int>(std::lround(canvasWidth * scale)));
    out.height = std::max(90, static_cast<int>(std::lround(canvasHeight * scale)));
    return out;
}

} // namespace smartplayer
