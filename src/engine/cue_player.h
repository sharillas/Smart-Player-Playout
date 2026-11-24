#pragma once
// Reprodução da playlist: a cue no ar e, durante um crossfade ou um fade para
// preto, a anterior. Imagem (VideoDecoder -> textura) e som (AudioDecoder ->
// AudioOutput) partilham o MediaClock de cada cue.
//
// Tudo corre no render loop e nunca bloqueia: abrir/fechar ficheiros acontece
// nas threads dos descodificadores e no reaper.

#include "audio_decoder.h"
#include "audio_output.h"
#include "decode_range.h"
#include "media_clock.h"
#include "renderer.h"
#include "video_decoder.h"
#include "smartplayer/core/hold_fade.h"
#include "smartplayer/core/optimized_media.h"
#include "smartplayer/core/playback_policy.h"
#include "smartplayer/core/project.h"
#include "smartplayer/core/protocol.h"

#include <chrono>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace smartplayer {

class CuePlayer {
public:
    using Clock = std::chrono::steady_clock;

    // Medições da cue no ar (lidas por fillStatus).
    struct PlaybackStats {
        std::string path;        // "software" | "hardware" | "gpu" (HAP direto) | "" (nada no ar)
        std::string pixelFormat; // formato do ficheiro, ex. "yuv420p"
        long long framesLate = 0, framesDropped = 0;
        double decodeMsAvg = 0, decodeMsWorst = 0; // pior das últimas 100 amostras
        bool fellBack = false; // o hardware falhou (ou a vigilância mandou) e tocou em software
        bool stalled = false;  // o descodificador bloqueou (nesta cue)
        std::string optimized; // "" | "used" | "stale" (ver protocol::EngineStatus::optimized)
    };

    struct StartOptions {
        double startTime = -1.0; // tempo de cue acumulado (<0 = ponto In)
        bool paused = false;     // fica pronta no 1.º frame
        bool cut = false;        // sem crossfade nem fade in
    };

    CuePlayer(Renderer& renderer, AudioOutput& audio) : renderer_(renderer), audio_(audio) {}
    ~CuePlayer();
    CuePlayer(const CuePlayer&) = delete;
    CuePlayer& operator=(const CuePlayer&) = delete;

    void start(const Cue& cue, int index, const StartOptions& opts);
    void stop(double fadeSeconds); // para preto (e silêncio)
    void setPaused(bool paused);
    void fadeOutAndHold(double seconds); // som a zero em `seconds`, imagem parada no frame actual
    void holdAtEnd();              // "pausa no fim": fica no último frame
    void seekCueTime(double cueTime);
    void seekInPass(double secondsFromIn); // salto dentro da passagem actual (waveform)
    void seekRemaining(double seconds);    // GOTO 30/20/10

    // Parâmetros ao vivo (volume, fades, geometria, comportamento no fim...).
    // Trim, velocidade e repetições só mudam na próxima vez que a cue começar.
    void updateCue(const Cue& cue, int index);

    // Pré-carregamento: as cues que vêm a seguir (índice + cue), por ordem. Mantém-nas abertas e paradas
    // no 1.º frame; o GO adota-as em vez de abrir a frio. Uma cue alterada ou removida descarta-se.
    void setPreloadOrder(const std::vector<std::pair<int, Cue>>& next);
    int preloadedCount() const { return static_cast<int>(ready_.size()); }
    PlaybackStats stats() const;

    void update(const Project& project); // por frame: frames novos, áudio, transições
    void draw();                         // no canvas actual

    bool active() const { return cur_.active; }
    int index() const { return cur_.index; }
    const std::string& cueId() const { return cur_.cue.id; }
    const Cue& cue() const { return cur_.cue; }
    bool paused() const { return cur_.active && (cur_.clock.paused || cur_.pendingPause); }
    bool holding() const { return cur_.active && cur_.holding; }
    bool reachedEnd() const;
    bool endHandled() const { return cur_.endHandled; }
    void setEndHandled() { cur_.endHandled = true; }
    double secondsSinceStart() const;
    double cueTime() const; // para o estado do show (recuperação)

    void fillStatus(protocol::EngineStatus& s) const;

private:
    enum class Trans { None, In, Out };
    struct Slot {
        bool active = false;
        Cue cue;
        int index = -1;
        DecodeRange range;
        double startTime = 0.0;
        std::unique_ptr<VideoDecoder> video;
        std::shared_ptr<AudioDecoder> audio;
        int audioHandle = 0;
        GpuTexture tex;
        bool hasFrame = false;
        MediaClock clock;
        bool pendingPause = false;
        bool fadeInEnabled = true;
        bool holding = false;
        bool endHandled = false;
        HoldFade holdFade;     // "fade out e manter" em curso (ganho do som)
        bool freezeVideo = false; // durante o fade a imagem nao avanca
        Clock::time_point holdTick{};
        Trans trans = Trans::None;
        Clock::time_point transStart{};
        double transSeconds = 0.0;
        Clock::time_point startedAt{};
        // Vigilância: sem frame novo durante demasiado tempo = bloqueado.
        StallWatch stall;
        bool stalled = false;     // já bloqueou nesta cue
        bool reopened = false;    // já foi reaberto em software por causa disso (só uma vez)
        bool swByStall = false;   // o software de agora é consequência de um bloqueio
        long long carryDropped = 0, carryLate = 0; // contadores dos descodificadores anteriores desta cue
        std::string playFile;                      // o ficheiro que se toca: a versao otimizada se a identidade bater certo
        OptimizedUse optUse = OptimizedUse::None;  // porque se escolheu esse ficheiro
    };

    void openDecoders(Slot& s, double startTime, bool attachAudio = true);
    void openReady(int index, const Cue& cue);
    void reopenInSoftware(Slot& s);
    int hardwareSessions() const;
    void retire(Slot& s);
    void updateSlot(Slot& s, const Project& project);
    double passLength(const Slot& s) const;  // tempo de media de uma passagem (0 = desconhecido / infinito)
    double endTime(const Slot& s) const;     // tempo de cue em que acaba (0 = nunca)
    float opacity(const Slot& s) const;

    Renderer& renderer_;
    AudioOutput& audio_;
    Slot cur_;
    Slot prev_;
    std::vector<Slot> ready_; // pré-carregadas: abertas, paradas no 1.º frame, sem som no AudioOutput
};

} // namespace smartplayer
