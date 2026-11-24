#include "ui/check_report.h"

#include <QStringList>

#include <algorithm>
#include <set>

using namespace smartplayer;

namespace {
QString esc(const std::string& s) { return QString::fromStdString(s).toHtmlEscaped(); }

QString times() { return QString(QChar(0x00D7)); }

QString chromaText(const std::string& c) {
    if (c == "444") return QStringLiteral("4:4:4");
    if (c == "422") return QStringLiteral("4:2:2");
    if (c == "420") return QStringLiteral("4:2:0");
    return QString::fromStdString(c);
}

QString durationText(double sec) {
    const int total = static_cast<int>(sec + 0.5);
    const int h = total / 3600, m = (total / 60) % 60, s = total % 60;
    if (h > 0)
        return QStringLiteral("%1:%2:%3").arg(h).arg(m, 2, 10, QLatin1Char('0')).arg(s, 2, 10, QLatin1Char('0'));
    return QStringLiteral("%1:%2").arg(m).arg(s, 2, 10, QLatin1Char('0'));
}

QString codecLabel(const std::string& c) {
    if (c == "h264") return QStringLiteral("H.264");
    if (c == "hevc") return QStringLiteral("HEVC");
    if (c == "av1") return QStringLiteral("AV1");
    if (c == "vp9") return QStringLiteral("VP9");
    if (c == "prores") return QStringLiteral("ProRes");
    if (c == "dnxhd") return QStringLiteral("DNxHD / DNxHR");
    if (c == "mjpeg") return QStringLiteral("Motion JPEG");
    if (c == "notchlc") return QStringLiteral("NotchLC");
    return QString::fromStdString(c);
}

QString mbpsText(double v) { return QString::number(v, 'f', v >= 10 ? 0 : 1); }
} // namespace

QString CheckReport::headline(Level level) {
    switch (level) {
    case Level::Green: return tr("Ready to play");
    case Level::Yellow: return tr("It will play, but check it first");
    case Level::Red: return tr("Not safe to use as it is");
    }
    return {};
}

QString CheckReport::levelColor(Level level) {
    switch (level) {
    case Level::Green: return QStringLiteral("#3fb950");
    case Level::Yellow: return QStringLiteral("#d29922");
    case Level::Red: return QStringLiteral("#f85149");
    }
    return {};
}

QString CheckReport::reasonLine(const Reason& reason, const MachineProfile& machine) {
    const QString d = QString::fromStdString(reason.detail);
    switch (reason.code) {
    case ReasonCode::CannotOpen:
        return d.isEmpty() ? tr("This file cannot be opened or decoded.")
                           : tr("This file cannot be opened or decoded (%1).").arg(d);
    case ReasonCode::NotTested: return tr("No real decoding test was run on this computer, so it cannot be called safe.");
    case ReasonCode::SlowDecode: return tr("Decoding is too slow for this computer (%1 real time).").arg(d);
    case ReasonCode::VariableFps: return tr("Variable frame rate (common in web videos): timing may be uneven.");
    case ReasonCode::Interlaced: return tr("Interlaced video.");
    case ReasonCode::Hdr: return tr("HDR video: the colours may not match the original.");
    case ReasonCode::TooLarge: return tr("The resolution is above what the graphics card can show (%1).").arg(d);
    case ReasonCode::DiskTooSlow:
        return tr("The disk cannot keep up with this file (it reads about %1 MB/s).").arg(qRound(machine.diskReadMBps));
    case ReasonCode::DiskUnknown: return tr("The bitrate is high and the disk speed was not measured.");
    case ReasonCode::HwProbeFailed: return tr("Hardware decoding could not be confirmed on this computer.");
    case ReasonCode::UnsupportedVariant: return tr("This HAP variant is not supported by Smart Player (%1).").arg(d);
    }
    return {};
}

QString CheckReport::targetName(OptTarget target) {
    switch (target) {
    case OptTarget::None: return {};
    case OptTarget::Hap: return tr("HAP (decoded by the graphics card)");
    case OptTarget::HapAlpha: return tr("HAP Alpha (with transparency)");
    case OptTarget::HapQ: return tr("HAP Q (higher quality)");
    case OptTarget::HapQAlpha: return tr("HAP Q Alpha (higher quality, with transparency)");
    case OptTarget::H264Intra: return tr("H.264, every frame independent (lighter on the disk)");
    }
    return {};
}

QString CheckReport::warningText(OptWarning warning) {
    switch (warning) {
    case OptWarning::AlphaLost: return tr("The transparency (alpha) would be lost.");
    case OptWarning::BitDepthReduced: return tr("The colour depth would be reduced.");
    case OptWarning::ChromaReduced: return tr("Some colour detail (chroma) would be reduced.");
    case OptWarning::VfrToCfr: return tr("The variable frame rate would become constant.");
    case OptWarning::DiskMayBeSlow: return tr("The converted file may still be heavy for this disk.");
    case OptWarning::NoSolution: return tr("No safe format was found for this file on this computer.");
    }
    return {};
}

QString CheckReport::codecName(const MediaFileInfo& info) {
    if (info.codec == "hap") {
        const std::string& v = info.hapVariant;
        if (v == "hap_alpha") return QStringLiteral("HAP Alpha");
        if (v == "hap_q") return QStringLiteral("HAP Q");
        if (v == "hap_q_alpha") return QStringLiteral("HAP Q Alpha");
        if (v == "hap_r") return QStringLiteral("HAP R");
        if (v == "hap_hdr") return QStringLiteral("HAP HDR");
        if (v == "hap_alpha_only") return QStringLiteral("HAP Alpha-only");
        return QStringLiteral("HAP");
    }
    QString name = codecLabel(info.codec);
    if (!info.profile.empty()) name += QStringLiteral(" (%1)").arg(QString::fromStdString(info.profile));
    return name;
}

QString CheckReport::html(const MediaFileInfo& info, const MachineProfile& machine, const DecodeTest& test,
                          const Verdict& verdict, const OptimizeProposal& proposal) {
    QString h;
    h += QStringLiteral("<h2 style=\"color:%1\">&#9679; %2</h2>")
             .arg(levelColor(verdict.level), headline(verdict.level).toHtmlEscaped());

    // O ficheiro.
    h += QStringLiteral("<h3>%1</h3><p>").arg(tr("This file").toHtmlEscaped());
    if (!info.ok) {
        h += esc(info.error);
    } else if (!info.hasVideo) {
        QStringList parts{tr("Audio only")};
        if (!info.audioCodec.empty()) parts << QString::fromStdString(info.audioCodec);
        if (info.durationSec > 0) parts << durationText(info.durationSec);
        h += parts.join(QStringLiteral(" \u00b7 ")).toHtmlEscaped();
    } else if (info.isStill) {
        h += tr("Still image, %1").arg(QStringLiteral("%1%2%3").arg(info.width).arg(times()).arg(info.height)).toHtmlEscaped();
    } else {
        QStringList parts{codecName(info)};
        if (info.width > 0) parts << QStringLiteral("%1%2%3").arg(info.width).arg(times()).arg(info.height);
        if (info.bitDepth > 0 && !info.chroma.empty())
            parts << QStringLiteral("%1 %2").arg(tr("%1-bit").arg(info.bitDepth), chromaText(info.chroma));
        if (info.hasAlpha) parts << tr("with transparency (alpha)");
        if (info.fpsAverage > 0) parts << tr("%1 fps").arg(QString::number(info.fpsAverage, 'g', 5));
        const double mbps = std::max(info.bitrateAvgMbps, info.bitratePeakMbps);
        if (mbps > 0) parts << tr("%1 Mbps").arg(mbpsText(mbps));
        if (info.durationSec > 0) parts << durationText(info.durationSec);
        h += parts.join(QStringLiteral(" \u00b7 ")).toHtmlEscaped();
        if (info.audioStreams > 0 && !info.audioCodec.empty())
            h += QStringLiteral("<br>") + tr("Audio: %1").arg(QString::fromStdString(info.audioCodec)).toHtmlEscaped();
    }
    h += QStringLiteral("</p>");

    // Esta maquina.
    h += QStringLiteral("<h3>%1</h3><p>").arg(tr("This computer").toHtmlEscaped());
    QStringList lines;
    const auto gpu = std::find_if(machine.gpus.begin(), machine.gpus.end(), [](const GpuProfile& g) { return g.inUse; });
    if (gpu != machine.gpus.end())
        lines << tr("Graphics card: %1 (%2 GB)")
                     .arg(QString::fromStdString(gpu->name), QString::number(gpu->vramMb / 1024.0, 'g', 3));
    else
        lines << tr("Graphics card: unknown");
    if (!machine.cpuName.empty())
        lines << tr("Processor: %1, %2 threads").arg(QString::fromStdString(machine.cpuName)).arg(machine.cpuThreads);
    if (machine.ramMb > 0) lines << tr("Memory: %1 GB").arg(QString::number(machine.ramMb / 1024.0, 'g', 3));
    if (machine.diskReadMBps > 0) lines << tr("Disk read speed: %1 MB/s").arg(qRound(machine.diskReadMBps));
    if (machine.hwProbeOk && !machine.hwDecode.empty()) {
        QStringList names;
        std::set<std::string> seen;
        for (const auto& c : machine.hwDecode)
            if (seen.insert(c.codec).second) names << codecLabel(c.codec);
        QString line = tr("Hardware video decoders: %1").arg(names.join(QStringLiteral(", ")));
        if (!currentEngineTiers().hardware) line += QLatin1Char(' ') + tr("(not used by the player yet)");
        lines << line;
    } else if (!machine.hwProbeOk) {
        lines << tr("Hardware video decoders: could not be checked");
    }
    QStringList escaped;
    for (const QString& l : lines) escaped << l.toHtmlEscaped();
    h += escaped.join(QStringLiteral("<br>")) + QStringLiteral("</p>");

    // O teste.
    if (test.done && test.ok && test.speed > 0) {
        h += QStringLiteral("<h3>%1</h3><p>").arg(tr("Playback test").toHtmlEscaped());
        h += tr("Decoding speed: %1 real time (the slowest of the samples). %2 or more is safe.")
                 .arg(QString::number(test.speed, 'f', 2) + times(), QString::number(kGreenSpeed, 'f', 1) + times())
                 .toHtmlEscaped();
        QString path;
        switch (verdict.tier) {
        case Tier::Software: path = tr("software decoding on the processor"); break;
        case Tier::Hardware: path = tr("the video decoder of the graphics card"); break;
        case Tier::Gpu: path = tr("HAP decoded on the graphics card"); break;
        case Tier::None: break;
        }
        if (!path.isEmpty()) h += QStringLiteral("<br>") + tr("Playback path: %1").arg(path).toHtmlEscaped();
        h += QStringLiteral("</p>");
    }

    // O veredito.
    h += QStringLiteral("<h3>%1</h3>").arg(tr("Result").toHtmlEscaped());
    if (verdict.reasons.empty()) {
        h += QStringLiteral("<p>%1</p>").arg(tr("No problems found.").toHtmlEscaped());
    } else {
        h += QStringLiteral("<ul>");
        for (const Reason& r : verdict.reasons)
            h += QStringLiteral("<li>%1</li>").arg(reasonLine(r, machine).toHtmlEscaped());
        h += QStringLiteral("</ul>");
    }

    // A proposta de otimizacao.
    if (proposal.target != OptTarget::None || !proposal.warnings.empty()) {
        if (proposal.target != OptTarget::None) {
            h += QStringLiteral("<h3>%1</h3><p><b>%2</b>").arg(tr("Suggested optimized format").toHtmlEscaped(),
                                                               targetName(proposal.target).toHtmlEscaped());
            if (proposal.outWidth > 0)
                h += QStringLiteral("<br>") +
                     tr("%1, %2 fps")
                         .arg(QStringLiteral("%1%2%3").arg(proposal.outWidth).arg(times()).arg(proposal.outHeight),
                              QString::number(proposal.outFps, 'g', 5))
                         .toHtmlEscaped();
            h += QStringLiteral("</p>");
        }
        if (!proposal.warnings.empty()) {
            h += QStringLiteral("<ul>");
            for (const OptWarning w : proposal.warnings)
                h += QStringLiteral("<li>%1</li>").arg(warningText(w).toHtmlEscaped());
            h += QStringLiteral("</ul>");
        }
        if (proposal.target != OptTarget::None)
            h += QStringLiteral("<p><i>%1</i></p>")
                     .arg(tr("Converting files arrives in a future version; for now this is only a recommendation.")
                              .toHtmlEscaped());
    }
    return h;
}
