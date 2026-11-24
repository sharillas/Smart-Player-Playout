#include "smartplayer/core/engine_config.h"

#include "smartplayer/core/atomic_file.h"

#include <nlohmann/json.hpp>

namespace smartplayer {

std::string engineConfigToJson(const EngineConfig& c) {
    nlohmann::json j = {{"gpu", c.gpu},
                        {"api",
                         {{"enabled", c.api.enabled}, {"port", c.api.port}, {"bind", c.api.bind}, {"token", c.api.token}}}};
    return j.dump(2);
}

EngineConfig engineConfigFromJson(const std::string& text) {
    EngineConfig c;
    try {
        const auto j = nlohmann::json::parse(text);
        if (j.is_object()) {
            auto it = j.find("gpu");
            if (it != j.end() && it->is_string()) c.gpu = it->get<std::string>().substr(0, 256);
            const auto ap = j.find("api");
            if (ap != j.end() && ap->is_object()) {
                const auto en = ap->find("enabled");
                if (en != ap->end() && en->is_boolean()) c.api.enabled = en->get<bool>();
                const auto po = ap->find("port");
                if (po != ap->end() && po->is_number_integer()) {
                    const long long v = po->get<long long>();
                    if (v >= 1024 && v <= 65535) c.api.port = static_cast<int>(v);
                }
                const auto bi = ap->find("bind");
                if (bi != ap->end() && bi->is_string() && !bi->get<std::string>().empty())
                    c.api.bind = bi->get<std::string>().substr(0, 64);
                const auto tk = ap->find("token");
                if (tk != ap->end() && tk->is_string()) c.api.token = tk->get<std::string>().substr(0, 128);
            }
        }
    } catch (...) {
    }
    return c;
}

EngineConfig loadEngineConfig(const std::filesystem::path& file) {
    const auto text = readFileLimited(file, 64 * 1024);
    return text ? engineConfigFromJson(*text) : EngineConfig{};
}

bool saveEngineConfig(const std::filesystem::path& file, const EngineConfig& c, std::string* error) {
    return writeFileAtomic(file, engineConfigToJson(c), false, error);
}

} // namespace smartplayer
