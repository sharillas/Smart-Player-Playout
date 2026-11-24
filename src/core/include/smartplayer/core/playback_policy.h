#pragma once
// Política de reprodução do motor (spec codecs, secções 3 e 6): que caminho usar para cada ficheiro,
// quando um descodificador está bloqueado e que cues pré-carregar. Lógica pura e portátil, testada em
// tabelas; o que usa D3D11 e FFmpeg está em src/engine.
#include "smartplayer/core/media_model.h"
#include "smartplayer/core/project.h"
#include "smartplayer/core/verdict.h"

#include <string>
#include <vector>

namespace smartplayer {

// Todos "a validar com medições" (calibrar na W6800 e noutras máquinas).
inline constexpr int kMaxOpenDecoders = 4; // descodificadores de vídeo abertos ao mesmo tempo (no ar + anterior + pré-carregados)
inline constexpr int kMaxPreloadAhead = 2; // cues à frente a pré-carregar
inline constexpr int kHwSessionLimit = 4;  // sessões de descodificação por hardware em simultâneo
inline constexpr int kStallFrames = 20;    // bloqueio = este número de frames sem frame novo...
inline constexpr double kStallSeconds = 1.0; // ...e pelo menos estes segundos

// O perfil da máquina diz que a placa descodifica este ficheiro (codec, profundidade, croma e tamanho)?
// Partilhada com o veredito.
bool hwCovers(const MachineProfile& profile, const MediaFileInfo& info);
// Codecs que o D3D11VA descodifica: h264, hevc, vp9, av1.
bool hwCandidate(const std::string& codec);
// Variantes HAP que o caminho G (GPU direta) toca: hap, hap_alpha e hap_q. HAP Q Alpha, HAP R, HDR e so-alpha
// ficam de fora. Partilhada com o veredito.
bool hapDirectVariant(const std::string& hapVariant);

struct PathChoice {
    Tier tier = Tier::Software;
    bool tryHardware = false; // abrir com D3D11VA (o plano B para software é automático)
    std::string why;          // para o log
};
// `profile` pode ser vazio e `haveProfile=false`: sem perfil tenta-se o hardware na mesma.
// HAP (hap, hap_alpha, hap_q) vai pelo caminho G (Tier::Gpu, sem hardware de video) quando ha GPU a sério.
// Hardware só para h264|hevc|vp9|av1 em 8 ou 10 bit 4:2:0 (croma vazio conta como 4:2:0), nunca com o
// renderizador por software (WARP), com o dispositivo perdido ou com as sessões de hardware esgotadas.
PathChoice choosePlaybackPath(const MachineProfile& profile, bool haveProfile, const MediaFileInfo& info,
                              bool softwareRenderer, bool deviceLost, int hwSessionsInUse);

// Descodificador bloqueado: `update` devolve true UMA vez por bloqueio (até `reset`). Só conta enquanto
// `shouldBePlaying`; dispara quando passou max(kStallSeconds, kStallFrames * frameDur) sem frame novo.
class StallWatch {
public:
    bool update(double nowSec, bool shouldBePlaying, bool gotNewFrame, double frameDurSec);
    void reset();

private:
    bool armed_ = false;
    bool fired_ = false;
    double lastProgress_ = 0.0;
};

// `order`: o que vem a seguir, por ordem (já resolvido com gotoCue e lista em loop; índices repetidos
// ou negativos são ignorados). `readyNow`: cues já pré-carregadas. `slotsInUse`: descodificadores
// abertos pelo slot atual e pelo anterior. Devolve os índices a abrir e os prontos a descartar.
struct PreloadPlan {
    std::vector<int> open;
    std::vector<int> drop;
};
PreloadPlan planPreload(const std::vector<int>& order, const std::vector<int>& readyNow, int slotsInUse);

// Uma cue pré-carregada (descodificadores abertos no seu 1.º frame) só se adota no GO se for exatamente a
// que vai tocar: mesma cue e mesmo ficheiro, mesmos In, Out, passagens e velocidade, e o mesmo ponto de
// arranque (`readyStart` = onde foi aberta, `wantedStart` = onde o GO a quer). Os parâmetros "suaves"
// (volume, fades, nome...) não contam: a cue adotada recebe sempre a versão atual.
bool adoptDecision(const Cue& ready, const Cue& wanted, double readyStart, double wantedStart);

} // namespace smartplayer
