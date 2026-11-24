#include "smartplayer/core/playback_policy.h"

#include <algorithm>
#include <cmath>

namespace smartplayer {

bool hwCovers(const MachineProfile& m, const MediaFileInfo& info) {
    const int bits = info.bitDepth > 0 ? info.bitDepth : 8;
    const std::string chroma = info.chroma.empty() ? "420" : info.chroma;
    for (const auto& c : m.hwDecode)
        if (c.codec == info.codec && c.bitDepth == bits && c.chroma == chroma && info.width <= c.maxWidth &&
            info.height <= c.maxHeight)
            return true;
    return false;
}

bool hwCandidate(const std::string& codec) {
    return codec == "h264" || codec == "hevc" || codec == "av1" || codec == "vp9";
}

bool hapDirectVariant(const std::string& v) { return v == "hap" || v == "hap_alpha" || v == "hap_q"; }

PathChoice choosePlaybackPath(const MachineProfile& profile, bool haveProfile, const MediaFileInfo& info,
                              bool softwareRenderer, bool deviceLost, int hwSessionsInUse) {
    PathChoice c;
    auto software = [&](const char* why) {
        c.tier = Tier::Software;
        c.tryHardware = false;
        c.why = why;
        return c;
    };
    if (!info.hasVideo || info.isStill) return software("sem vídeo em movimento");
    if (deviceLost) return software("dispositivo gráfico perdido");
    if (softwareRenderer) return software("renderizador por software (WARP)");
    if (info.codec == "hap" && hapDirectVariant(info.hapVariant)) {
        c.tier = Tier::Gpu; // blocos BC para a placa: nao usa sessoes de hardware de video
        c.tryHardware = false;
        c.why = "HAP descodificado na GPU (blocos BC)";
        return c;
    }
    if (!hwCandidate(info.codec)) return software("codec sem descodificação por hardware");
    const int bits = info.bitDepth > 0 ? info.bitDepth : 8;
    if (bits != 8 && bits != 10) return software("profundidade de bits sem hardware");
    if (!info.chroma.empty() && info.chroma != "420") return software("croma sem hardware (só 4:2:0)");
    if (hwSessionsInUse >= kHwSessionLimit) return software("sessões de hardware esgotadas");
    if (haveProfile && !profile.hwProbeOk) return software("sondagem de hardware falhou");
    if (haveProfile && !hwCovers(profile, info)) return software("a placa não cobre este perfil ou tamanho");
    c.tier = Tier::Hardware;
    c.tryHardware = true;
    c.why = haveProfile ? "o perfil da máquina cobre este ficheiro" : "sem perfil da máquina: tenta o hardware";
    return c;
}

bool StallWatch::update(double nowSec, bool shouldBePlaying, bool gotNewFrame, double frameDurSec) {
    if (!shouldBePlaying) {
        armed_ = false; // a pausa não conta como bloqueio
        return false;
    }
    if (!armed_ || gotNewFrame) {
        armed_ = true;
        lastProgress_ = nowSec;
        return false;
    }
    if (fired_) return false;
    const double dur = (std::isfinite(frameDurSec) && frameDurSec > 0.0) ? frameDurSec : 1.0 / 30.0;
    const double limit = std::max(kStallSeconds, kStallFrames * dur);
    if (nowSec - lastProgress_ < limit) return false;
    fired_ = true;
    return true;
}

void StallWatch::reset() {
    armed_ = false;
    fired_ = false;
}

PreloadPlan planPreload(const std::vector<int>& order, const std::vector<int>& readyNow, int slotsInUse) {
    PreloadPlan plan;
    // Os kMaxPreloadAhead primeiros índices distintos e válidos.
    std::vector<int> want;
    for (const int idx : order) {
        if (static_cast<int>(want.size()) >= kMaxPreloadAhead) break;
        if (idx < 0 || std::find(want.begin(), want.end(), idx) != want.end()) continue;
        want.push_back(idx);
    }
    // Prontos: ficam os que ainda interessam; os outros (e os duplicados são ignorados) são descartados.
    std::vector<int> seen, kept;
    for (const int idx : readyNow) {
        if (std::find(seen.begin(), seen.end(), idx) != seen.end()) continue;
        seen.push_back(idx);
        if (std::find(want.begin(), want.end(), idx) != want.end()) kept.push_back(idx);
        else plan.drop.push_back(idx);
    }
    int used = std::max(0, slotsInUse) + static_cast<int>(kept.size());
    for (const int idx : want) {
        if (std::find(kept.begin(), kept.end(), idx) != kept.end()) continue;
        if (used >= kMaxOpenDecoders) break; // o orçamento só diminui: as seguintes também não cabem
        plan.open.push_back(idx);
        ++used;
    }
    return plan;
}

bool adoptDecision(const Cue& ready, const Cue& wanted, double readyStart, double wantedStart) {
    auto close = [](double a, double b) { return std::fabs(a - b) < 1e-6; };
    return ready.id == wanted.id && ready.path == wanted.path && close(ready.inPoint, wanted.inPoint) &&
           close(ready.outPoint, wanted.outPoint) && ready.playCount == wanted.playCount &&
           close(ready.speed, wanted.speed) && close(readyStart, wantedStart);
}

} // namespace smartplayer
