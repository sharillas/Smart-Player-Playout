#include "smartplayer/core/verdict.h"

#include "smartplayer/core/playback_policy.h"

#include <algorithm>
#include <cstdio>

namespace smartplayer {
namespace {
Level worse(Level a, Level b) { return static_cast<int>(a) > static_cast<int>(b) ? a : b; }

Level levelOf(ReasonCode c) {
    switch (c) {
    case ReasonCode::NotTested:
    case ReasonCode::VariableFps:
    case ReasonCode::Interlaced:
    case ReasonCode::Hdr:
    case ReasonCode::DiskUnknown:
    case ReasonCode::HwProbeFailed:
        return Level::Yellow;
    default:
        return Level::Red; // SlowDecode e ajustado por quem o cria (amarelo entre 1,2x e 2,0x)
    }
}

std::string speedText(double s) {
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%.1fx", s);
    return buf;
}

} // namespace

EngineTiers currentEngineTiers() { // software, hardware (D3D11VA) e GPU direta (HAP, fase C)
    EngineTiers t;
    t.hardware = true;
    t.gpu = true;
    return t;
}

Verdict computeVerdict(const MachineProfile& m, const MediaFileInfo& info, const VerdictContext& ctx) {
    Verdict v;
    Level level = Level::Green;
    auto add = [&](ReasonCode c, std::string detail = {}, std::optional<Level> forced = std::nullopt) {
        v.reasons.push_back({c, std::move(detail)});
        level = worse(level, forced ? *forced : levelOf(c));
    };
    auto finish = [&]() {
        v.level = level;
        return v;
    };

    if (!info.ok) {
        add(ReasonCode::CannotOpen, info.error);
        return finish();
    }
    // Um teste que correu e falhou vale para qualquer ficheiro, ate para audio.
    if (ctx.test && ctx.test->done && !ctx.test->ok) {
        add(ReasonCode::CannotOpen, ctx.test->error);
        return finish();
    }
    if (info.hasVideo && (info.width > kMaxTextureSize || info.height > kMaxTextureSize)) {
        add(ReasonCode::TooLarge, std::to_string(std::max(info.width, info.height)) + " px");
        return finish();
    }
    if (!info.hasVideo || info.isStill) {
        v.tier = ctx.tiers.software ? Tier::Software : Tier::None;
        return finish();
    }
    if (info.hapVariant == "hap_r" || info.hapVariant == "hap_hdr" || info.hapVariant == "hap_alpha_only") {
        add(ReasonCode::UnsupportedVariant, info.hapVariant);
        return finish();
    }

    // Caminho de reproducao: o melhor que o motor TEM e a maquina suporta de certeza.
    if (hapDirectVariant(info.hapVariant) && ctx.tiers.gpu) {
        v.tier = Tier::Gpu;
    } else {
        if (ctx.tiers.hardware && hwCandidate(info.codec)) {
            if (!m.hwProbeOk)
                add(ReasonCode::HwProbeFailed);
            else if (hwCovers(m, info))
                v.tier = Tier::Hardware;
        }
        if (v.tier == Tier::None && ctx.tiers.software) v.tier = Tier::Software;
    }
    if (v.tier == Tier::None) {
        add(ReasonCode::CannotOpen, "sem caminho de reproducao");
        return finish();
    }

    // Teste real: sem ele nunca ha verde.
    if (!ctx.test || !ctx.test->done || ctx.test->speed <= 0) {
        add(ReasonCode::NotTested);
    } else if (ctx.test->speed < kRedSpeed) {
        add(ReasonCode::SlowDecode, speedText(ctx.test->speed), Level::Red);
    } else if (ctx.test->speed < kGreenSpeed) {
        add(ReasonCode::SlowDecode, speedText(ctx.test->speed), Level::Yellow);
    }

    if (info.variableFps) add(ReasonCode::VariableFps);
    if (info.fieldOrder == FieldOrder::Interlaced) add(ReasonCode::Interlaced);
    if (info.hdr) add(ReasonCode::Hdr);

    const double mbps = std::max(info.bitratePeakMbps, info.bitrateAvgMbps);
    if (m.diskReadMBps > 0) {
        const double needMBps = mbps / 8.0 * std::max(1, ctx.simultaneousDecoders);
        if (needMBps > kDiskRedFraction * m.diskReadMBps) {
            char buf[48];
            std::snprintf(buf, sizeof(buf), "%.0f de %.0f MB/s", needMBps, m.diskReadMBps);
            add(ReasonCode::DiskTooSlow, buf, Level::Red);
        }
    } else if (mbps >= kDiskUnknownMbps) {
        add(ReasonCode::DiskUnknown);
    }
    return finish();
}

std::string reasonText(const Reason& r) {
    const std::string d = r.detail.empty() ? std::string() : " (" + r.detail + ")";
    switch (r.code) {
    case ReasonCode::CannotOpen: return "Nao foi possivel abrir ou descodificar o ficheiro" + d;
    case ReasonCode::NotTested: return "Ainda nao foi feito um teste real de descodificacao nesta maquina";
    case ReasonCode::SlowDecode: return "A descodificacao e lenta para esta maquina" + d;
    case ReasonCode::VariableFps: return "Fotogramas por segundo variaveis (tipico de videos da web)";
    case ReasonCode::Interlaced: return "Video entrelacado";
    case ReasonCode::Hdr: return "Video HDR: a cor pode nao ficar igual ao original";
    case ReasonCode::TooLarge: return "Resolucao acima do limite da placa grafica" + d;
    case ReasonCode::DiskTooSlow: return "O disco nao aguenta o debito deste ficheiro" + d;
    case ReasonCode::DiskUnknown: return "Debito alto e a velocidade do disco ainda nao foi medida";
    case ReasonCode::HwProbeFailed: return "Nao foi possivel confirmar a descodificacao por hardware nesta maquina";
    case ReasonCode::UnsupportedVariant: return "Variante de HAP que o Smart Player nao suporta" + d;
    }
    return {};
}

} // namespace smartplayer
