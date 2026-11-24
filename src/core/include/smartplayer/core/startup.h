#pragma once
// Arranque seguro (F30) e saída intencional.
//
// Depois de um reinício do PC ou de um corte de energia o show_state.json ainda
// existe (só uma paragem intencional o apaga). O watchdog usa decideStartup() para
// escolher entre arrancar normal, adotar um motor vivo, retomar sozinho ou ficar em
// estado seguro (saída preta à espera de "go"). A política é escolhida no Studio e
// guardada em startup.json, porque o watchdog e o motor não usam Qt.

#include "smartplayer/core/show_state.h"

#include <filesystem>
#include <string>

namespace smartplayer {

enum class StartupPolicy { Safe, Resume };

struct StartupConfig {
    StartupPolicy policy = StartupPolicy::Safe;
    std::string lastProject; // UTF-8; "" = nenhum
    bool operator==(const StartupConfig&) const = default;
};

std::string startupConfigToJson(const StartupConfig&);
StartupConfig startupConfigFromJson(const std::string&); // tolerante: lixo -> predefinições (Safe)
StartupConfig loadStartupConfig(const std::filesystem::path& file);
bool saveStartupConfig(const std::filesystem::path& file, const StartupConfig&, std::string* error = nullptr);

enum class StartupAction { Normal, Adopt, ResumeAuto, SafeHold, StayStopped };
enum class StartupTrigger { Manual, Logon, Guard };

// Há alguma coisa para recuperar? (um estado sem projeto não serve de nada)
bool isRecoverable(const ShowState&);

// engineAlive -> Adopt; Guard com marca de saída intencional -> StayStopped;
// sem estado recuperável -> Normal; com estado: Resume -> ResumeAuto, Safe -> SafeHold.
// A marca é ignorada com Logon e Manual.
StartupAction decideStartup(bool hasRecoverableState, bool engineAlive, StartupPolicy policy,
                            StartupTrigger trigger, bool stopMarkerPresent);

// Marca "saí de propósito": impede a tarefa de guarda de ressuscitar o programa.
bool writeStopMarker(const std::filesystem::path& file);
bool clearStopMarker(const std::filesystem::path& file); // true também se já não existia
bool stopMarkerPresent(const std::filesystem::path& file);

} // namespace smartplayer
