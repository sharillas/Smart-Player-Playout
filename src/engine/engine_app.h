#pragma once

#include "audio_output.h"
#include "cue_player.h"
#include "api_server.h"
#include "ipc_server.h"
#include "ndi_output.h"
#include "output_window.h"
#include "renderer.h"
#include "smartplayer/core/heartbeat.h"
#include "smartplayer/core/project.h"
#include "smartplayer/core/protocol.h"
#include "smartplayer/core/show_state.h"

#include <chrono>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace smartplayer {

// Códigos de saída do motor (o watchdog usa-os para decidir o que fazer).
enum EngineExit : int {
    kExitRequested = 0,     // shutdown pedido: não relançar
    kExitTooManyErrors = 3, // falhas seguidas no render loop
    kExitDeviceLost = 4,    // GPU/driver perdido: relançar recria o dispositivo
    kExitInitFailed = 5,
    kExitRestart = 6,       // reinício pedido (ex. outra placa gráfica): relançar já e retomar o show
    kExitAlreadyRunning = 10,
};

class EngineApp {
public:
    struct Options {
        std::string projectPath;
        bool recover = false;
        bool hold = false; // com recover: estado seguro (saída preta à espera de go)
    };

    ~EngineApp();
    int run(const Options& options);

private:
    using Clock = std::chrono::steady_clock;

    bool initHeartbeat();
    void beat();
    void setRunState(EngineRunState s);

    std::string handle(const std::string& line);
    bool loadProject(const std::string& path, std::string* error);
    bool play(int index, const CuePlayer::StartOptions& opts, std::string* error);
    void applySettings(const protocol::EngineSettings& s);
    void updatePreload();     // pré-carrega as 2 cues seguintes (só recalcula quando a cue no ar ou o projeto mudam)
    void handleCueEnd();      // fim da cue: pausa, apaga, "ir para" ou a seguinte

    // Preview partilhado com o Studio
    bool initPreview();
    void writePreview(const std::uint8_t* data, int rowPitch, int width, int height);
    void syncCanvas();
    void syncOutputs();
    void recover();
    void holdRecover();   // --recover --hold: carrega o projecto mas não toca nada
    void retryHoldLoad(); // projecto ainda indisponível (disco a montar): tenta de novo
    void renderFrame();
    void saveStateIfDue(bool force = false);
    protocol::EngineStatus buildStatus() const;
    void publishApi();    // copia do estado para a API de rede (10 Hz a tocar, 2 Hz parado, logo apos comandos)

    Renderer renderer_;
    CommandQueue commands_; // antes de ipc_ (este guarda uma referencia)
    IpcServer ipc_{commands_};
    ApiServer api_{commands_}; // API de rede (thread propria; ver api_server.h)
    AudioOutput audio_;
    std::unique_ptr<CuePlayer> player_; // criado depois do renderer
    Project project_;
    std::string projectPath_;
    std::vector<std::unique_ptr<OutputWindow>> outputs_; // Display / Window
    std::vector<std::unique_ptr<NdiOutput>> ndi_;
    std::vector<Output> outputConfig_;                   // configuração aplicada
    std::vector<std::string> warnings_;
    bool showMode_ = false;
    protocol::EngineSettings settings_;
    bool testCard_ = false;
    Clock::time_point lastPreview_{};
    bool running_ = true;
    int exitCode_ = kExitRequested;
    bool recovered_ = false;

    // API de rede
    std::uint64_t projectGen_ = 1;       // sobe sempre que o projecto muda (a API reenvia a playlist)
    std::uint64_t apiPlaylistGen_ = 0;
    std::uint64_t preloadGen_ = 0;       // geração do projeto e cue no ar para que o pré-carregamento foi calculado
    int preloadCur_ = -2;
    bool apiDirty_ = true;
    Clock::time_point lastApiPublish_{};

    // Estado seguro (--recover --hold): saída preta até o operador dar "go".
    bool awaitingGo_ = false;
    bool holdProjectLoaded_ = false;
    ShowState pending_; // o que ficou a tocar antes da interrupção
    Clock::time_point lastHoldRetry_{};
    Clock::time_point lastHoldWarn_{};

    HANDLE previewMapping_ = nullptr;
    std::uint8_t* previewBlock_ = nullptr;
    std::uint64_t previewFrames_ = 0;

    HANDLE heartbeatMapping_ = nullptr;
    HeartbeatBlock* heartbeat_ = nullptr;

    Clock::time_point startTime_ = Clock::now();
    Clock::time_point lastStateSave_{};
    Clock::time_point lastMonitorCheck_{};
    Clock::time_point fpsWindowStart_ = Clock::now();
    int fpsFrames_ = 0;
    double fps_ = 0.0;
    double renderMs_ = 0.0; // média do tempo de trabalho por frame (sem a espera pelo ecrã)
};

} // namespace smartplayer
