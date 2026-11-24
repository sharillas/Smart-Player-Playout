#pragma once
// Texto do relatorio de "Check file": o que a janela mostra depois de verificar um ficheiro. So
// compoe texto (HTML) a partir do que o nucleo calculou; nao abre ficheiros nem faz testes.
#include "smartplayer/core/media_model.h"
#include "smartplayer/core/optimize_plan.h"
#include "smartplayer/core/verdict.h"

#include <QCoreApplication>
#include <QString>

class CheckReport {
    Q_DECLARE_TR_FUNCTIONS(CheckReport)
public:
    static QString headline(smartplayer::Level level);
    static QString levelColor(smartplayer::Level level);
    static QString reasonLine(const smartplayer::Reason& reason, const smartplayer::MachineProfile& machine);
    static QString targetName(smartplayer::OptTarget target);
    static QString warningText(smartplayer::OptWarning warning);
    static QString codecName(const smartplayer::MediaFileInfo& info);

    // Relatorio completo em HTML (todo o texto vindo de fora e escapado).
    static QString html(const smartplayer::MediaFileInfo& info, const smartplayer::MachineProfile& machine,
                        const smartplayer::DecodeTest& test, const smartplayer::Verdict& verdict,
                        const smartplayer::OptimizeProposal& proposal);
};
