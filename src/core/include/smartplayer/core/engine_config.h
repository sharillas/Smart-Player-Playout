#pragma once
// Configuração lida pelo motor ao arrancar (antes de criar o dispositivo gráfico),
// escrita pelo Studio em %LOCALAPPDATA%\SmartPlayer\engine_config.json.
// Mudar a placa gráfica só tem efeito quando o motor volta a arrancar.

#include <filesystem>
#include <string>

namespace smartplayer {

// API de rede do motor (estado, tempo restante e controlo). Omissoes seguras: so esta maquina, sem token.
struct ApiConfig {
    bool enabled = true;
    int port = 8088;                  // 1024..65535
    std::string bind = "127.0.0.1";   // IP de uma placa; "0.0.0.0" = todas as placas
    std::string token;                // vazio = sem token (so deve ficar assim com bind em loopback)
    bool operator==(const ApiConfig&) const = default;
};

struct EngineConfig {
    // Placa gráfica: "" = automático (a de alto desempenho, normalmente a dedicada);
    // senão o nome da placa tal como o DXGI a descreve (ex. "NVIDIA GeForce RTX 4060 Laptop GPU").
    std::string gpu;
    ApiConfig api;
    bool operator==(const EngineConfig&) const = default;
};

std::string engineConfigToJson(const EngineConfig& c);
EngineConfig engineConfigFromJson(const std::string& json); // tolerante: lixo -> omissões

EngineConfig loadEngineConfig(const std::filesystem::path& file);
bool saveEngineConfig(const std::filesystem::path& file, const EngineConfig& c, std::string* error = nullptr);

} // namespace smartplayer
