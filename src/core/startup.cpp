#include "smartplayer/core/startup.h"

#include "smartplayer/core/atomic_file.h"

#include <system_error>

#include <nlohmann/json.hpp>

namespace smartplayer {

std::string startupConfigToJson(const StartupConfig& c) {
    nlohmann::json j = {{"format", "smartplayer-startup"},
                        {"policy", c.policy == StartupPolicy::Resume ? "resume" : "safe"},
                        {"lastProject", c.lastProject}};
    return j.dump(2, ' ', false, nlohmann::json::error_handler_t::replace);
}

StartupConfig startupConfigFromJson(const std::string& text) {
    StartupConfig c; // predefinição: Safe, nunca retoma automática por engano
    try {
        const auto j = nlohmann::json::parse(text, nullptr, false);
        if (j.is_discarded() || !j.is_object()) return c;
        auto p = j.find("policy");
        if (p != j.end() && p->is_string() && p->get<std::string>() == "resume") c.policy = StartupPolicy::Resume;
        auto lp = j.find("lastProject");
        if (lp != j.end() && lp->is_string()) c.lastProject = lp->get<std::string>().substr(0, 4096);
    } catch (...) {
    }
    return c;
}

StartupConfig loadStartupConfig(const std::filesystem::path& file) {
    const auto text = readFileLimited(file, 64 * 1024);
    return text ? startupConfigFromJson(*text) : StartupConfig{};
}

bool saveStartupConfig(const std::filesystem::path& file, const StartupConfig& c, std::string* error) {
    return writeFileAtomic(file, startupConfigToJson(c), false, error);
}

bool isRecoverable(const ShowState& s) { return !s.projectPath.empty(); }

StartupAction decideStartup(bool hasRecoverableState, bool engineAlive, StartupPolicy policy,
                            StartupTrigger trigger, bool stopMarkerPresent) {
    if (engineAlive) return StartupAction::Adopt;
    if (trigger == StartupTrigger::Guard && stopMarkerPresent) return StartupAction::StayStopped;
    if (!hasRecoverableState) return StartupAction::Normal;
    return policy == StartupPolicy::Resume ? StartupAction::ResumeAuto : StartupAction::SafeHold;
}

bool writeStopMarker(const std::filesystem::path& file) { return writeFileAtomic(file, "1", false); }

bool clearStopMarker(const std::filesystem::path& file) {
    std::error_code ec;
    std::filesystem::remove(file, ec);
    return !std::filesystem::exists(file, ec);
}

bool stopMarkerPresent(const std::filesystem::path& file) {
    std::error_code ec;
    return std::filesystem::exists(file, ec);
}

} // namespace smartplayer
