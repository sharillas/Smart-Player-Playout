#pragma once
// Resumo para o menu "Saídas": que ecrãs há, que saídas o projeto tem e quais estão ativas.
// Lógica pura (sem Qt); o Studio só escreve os textos (traduzidos) e põe o check.

#include "smartplayer/core/project.h"
#include "smartplayer/core/protocol.h"

#include <optional>
#include <string>
#include <vector>

namespace smartplayer {

struct OverviewDisplay {
    protocol::DisplayInfo display;
    bool inUse = false;                    // há uma saída ativa neste ecrã
    std::vector<std::string> outputNames;  // nomes das saídas ativas neste ecrã
};

struct OverviewOutput {
    std::string id;
    std::string name;
    OutputType type = OutputType::Display;
    bool enabled = true;
    bool active = false;                       // ligada e o motor diz que está ok
    std::optional<protocol::DisplayInfo> display; // só nas saídas de ecrã cujo ecrã existe
    std::string detail;                        // texto do motor (ex. "Janela pequena ...")
    std::string error;                         // erro do motor, se falhou
};

struct OutputsOverview {
    std::vector<OverviewDisplay> displays;
    std::vector<OverviewOutput> outputs;
};

// `engineConnected == false`: nada é "ativo" (não há estado), mas tudo se lista na mesma.
// Um ecrã escolhido por id que já não existe fica sem ecrã (nunca salta para outro); sem id usa o índice.
OutputsOverview buildOutputsOverview(const std::vector<protocol::DisplayInfo>& displays,
                                     const std::vector<Output>& outputs,
                                     const std::vector<protocol::OutputStatus>& status, bool engineConnected);

} // namespace smartplayer
