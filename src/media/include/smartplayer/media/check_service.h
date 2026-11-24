#pragma once
// Servico de verificacao de um ficheiro (spec codecs, seccao 6): e o que o botao do Studio chama.
// Junta o perfil da maquina, a analise, o teste de descodificacao real, o veredito e a proposta de
// otimizacao. Sem janela, sem linha de comandos, sem Qt. Nunca lanca; nunca altera o ficheiro.
#include "smartplayer/core/media_model.h"
#include "smartplayer/core/optimize_plan.h"
#include "smartplayer/core/verdict.h"
#include "smartplayer/media/decode_test.h"

#include <filesystem>
#include <functional>
#include <string>

namespace smartplayer {

enum class CheckStage { Machine, Analyze, DecodeTest, Done };

struct CheckOptions {
    int canvasWidth = 1920, canvasHeight = 1080;
    int simultaneousDecoders = 2;
    OptQuality quality = OptQuality::Balanced;
    bool measureDisk = true;          // mede a leitura do disco da pasta do ficheiro (ficheiros pesados)
    bool forceReprobe = false;        // ignora o perfil da maquina guardado
    std::filesystem::path profilePath; // vazio = paths::machineProfileFile()
};

struct CheckResult {
    MediaFileInfo info;
    MachineProfile machine;           // com a velocidade de disco medida nesta verificacao (se medida)
    DecodeTest test;                  // done=false se nao houve teste (nao abre, imagem fixa, so audio)
    Verdict verdict;
    OptimizeProposal proposal;
};

// Perfil da maquina: usa o guardado se for valido (mesma versao do FFmpeg, menos de 30 dias, legivel);
// senao sonda de novo e grava (atomico). O perfil guardado e so de hardware (sem velocidade de disco).
MachineProfile loadOrProbeMachine(const std::filesystem::path& profilePath, bool forceReprobe = false);

CheckResult checkFile(const std::string& utf8Path, const CheckOptions& options = {},
                      const std::function<void(CheckStage)>& progress = {});

} // namespace smartplayer
