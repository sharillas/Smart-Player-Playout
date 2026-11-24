#pragma once
#include <filesystem>

namespace smartplayer::paths {

// Pasta de dados do utilizador: %LOCALAPPDATA%\SmartPlayer (Windows) ou ~/.local/share/SmartPlayer.
std::filesystem::path dataDir();
std::filesystem::path logsDir();
std::filesystem::path crashDir();
// Estado do show para recuperação após crash do motor.
std::filesystem::path showStateFile();
std::filesystem::path engineConfigFile(); // placa gráfica escolhida (lido pelo motor ao arrancar)
std::filesystem::path startupConfigFile(); // política de arranque (escrita pelo Studio, lida pelo watchdog)
std::filesystem::path machineProfileFile(); // perfil da maquina (ver media_model.h)
std::filesystem::path stopMarkerFile();    // marca "saí de propósito" (ver startup.h)

// Nomes partilhados entre processos.
inline constexpr const char* kPipeName = "smartplayer-engine";              // \\.\pipe\smartplayer-engine
inline constexpr const wchar_t* kHeartbeatName = L"Local\\SMARTPLAYER_Heartbeat";
inline constexpr const wchar_t* kEngineMutex = L"Local\\SMARTPLAYER_Engine";
inline constexpr const wchar_t* kWatchdogMutex = L"Local\\SMARTPLAYER_Watchdog";
inline constexpr const wchar_t* kOptimizerMutex = L"Local\\SMARTPLAYER_Optimizer"; // so uma conversao de cada vez

} // namespace smartplayer::paths
