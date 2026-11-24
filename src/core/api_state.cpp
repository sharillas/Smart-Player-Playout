#include "smartplayer/core/api_state.h"

#include "smartplayer/core/countdown.h"

#include <algorithm>
#include <cmath>

#include <nlohmann/json.hpp>

namespace smartplayer {
namespace {

using nlohmann::json;

double fin(double v) { return std::isfinite(v) ? v : 0.0; }

std::string dumpSafe(const json& j) { return j.dump(-1, ' ', false, json::error_handler_t::replace); }

bool inRange(int i, std::size_t n) { return i >= 0 && static_cast<std::size_t>(i) < n; }

json cueRef(const Project& p, int index) {
    const Cue& q = p.cues[static_cast<std::size_t>(index)];
    return {{"index", index}, {"id", q.id}, {"label", q.label}, {"name", q.displayName()}};
}

} // namespace

std::string apiStateJson(const protocol::EngineStatus& s, const Project& p, long long serverTimeMs) {
    const bool valid = inRange(s.cue, p.cues.size());
    json cue = {{"index", valid ? s.cue : -1},
                {"id", s.cueId},
                {"label", valid ? p.cues[static_cast<std::size_t>(s.cue)].label : std::string()},
                {"name", valid ? p.cues[static_cast<std::size_t>(s.cue)].displayName() : std::string()},
                {"state", s.state},
                {"error", s.error},
                {"elapsed", fin(s.elapsed)},
                {"remaining", fin(s.remaining)},
                {"duration", fin(s.passDuration)},
                {"pass", s.pass},
                {"infinite", s.infinite},
                {"next", inRange(s.nextCue, p.cues.size()) ? cueRef(p, s.nextCue) : json(nullptr)}};

    // Só com cue no ar: como está a ser descodificada (aditivo da fase B; clientes antigos ignoram-no).
    if (s.state != "stopped" && !s.cueId.empty())
        cue["playback"] = {{"path", s.playPath},
                           {"pixelFormat", s.pixelFormat},
                           {"framesLate", s.framesLate},
                           {"framesDropped", s.framesDropped},
                           {"decodeMsAvg", fin(s.decodeMsAvg)},
                           {"decodeMsWorst", fin(s.decodeMsWorst)},
                           {"fellBack", s.fellBack},
                           {"stalled", s.stalled},
                           {"optimized", s.optimized}};

    json outputs = json::array();
    for (const auto& o : s.outputs)
        outputs.push_back({{"id", o.id}, {"ok", o.ok}, {"type", o.type}, {"detail", o.detail}, {"error", o.error}});

    json j = {{"type", "state"},
              {"serverTimeMs", serverTimeMs},
              {"engine",
               {{"version", s.version},
                {"uptime", fin(s.uptimeSeconds)},
                {"fps", fin(s.fps)},
                {"showMode", s.showMode},
                {"testCard", s.testCard},
                {"awaitingGo", s.awaitingGo},
                {"resumeCueId", s.resumeCueId},
                {"resumeTime", fin(s.resumeTime)},
                {"recovered", s.recovered}}},
              {"project", p.name},
              {"cue", cue},
              {"countdown", json::parse(countdownJson(computeCountdown(p, s), p.name))},
              {"outputs", outputs}};
    return dumpSafe(j);
}

std::string apiPlaylistJson(const Project& p) {
    json cues = json::array();
    for (std::size_t i = 0; i < p.cues.size(); ++i) {
        const Cue& q = p.cues[i];
        const double dur = q.outPoint > q.inPoint ? (q.outPoint - q.inPoint) / std::max(0.01, q.speed) : 0.0;
        cues.push_back({{"index", static_cast<int>(i)},
                        {"id", q.id},
                        {"label", q.label},
                        {"name", q.displayName()},
                        {"duration", fin(dur)},
                        {"loops", q.playCount == 0}});
    }
    return dumpSafe({{"type", "playlist"}, {"project", p.name}, {"cues", cues}});
}

std::string apiCommandName(const std::string& jsonLine) {
    try {
        const json j = json::parse(jsonLine);
        if (j.is_object()) {
            const auto it = j.find("cmd");
            if (it != j.end() && it->is_string()) return it->get<std::string>();
        }
    } catch (...) {
    }
    return {};
}

bool apiCommandAllowed(const std::string& name) {
    static const char* const allowed[] = {"ping",          "get_status",    "play",        "transport",    "seek",
                                          "seek_remaining", "set_show_mode", "set_test_card", "resume_show", "discard_resume",
                                          "fade_out",       "fade_out_hold", "panic"};
    return std::any_of(std::begin(allowed), std::end(allowed), [&](const char* a) { return name == a; });
}

std::string apiReply(const std::string& requestLine, const std::string& engineResponseLine) {
    json reply = json::object();
    try {
        const json resp = json::parse(engineResponseLine);
        if (resp.is_object()) reply = resp;
        else reply = {{"ok", false}, {"error", "resposta invalida do motor"}};
    } catch (...) {
        reply = {{"ok", false}, {"error", "resposta invalida do motor"}};
    }
    reply["type"] = "reply";
    reply.erase("id");
    try {
        const json req = json::parse(requestLine);
        if (req.is_object()) {
            const auto it = req.find("id");
            if (it != req.end() && (it->is_number() || (it->is_string() && it->get<std::string>().size() <= 64))) reply["id"] = *it;
        }
    } catch (...) {
    }
    return dumpSafe(reply);
}

} // namespace smartplayer
