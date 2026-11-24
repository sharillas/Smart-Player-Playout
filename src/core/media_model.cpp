#include "smartplayer/core/media_model.h"

#include <nlohmann/json.hpp>

#include <cmath>
#include <utility>

namespace smartplayer {
namespace {
using nlohmann::json;

constexpr std::size_t kMaxText = 256;
constexpr std::size_t kMaxList = 64;

void getStr(const json& j, const char* key, std::string& out) {
    const auto it = j.find(key);
    if (it != j.end() && it->is_string()) out = it->get<std::string>().substr(0, kMaxText);
}
void getBool(const json& j, const char* key, bool& out) {
    const auto it = j.find(key);
    if (it != j.end() && it->is_boolean()) out = it->get<bool>();
}
void getInt(const json& j, const char* key, int& out) {
    const auto it = j.find(key);
    if (it != j.end() && it->is_number_integer()) {
        const long long v = it->get<long long>();
        if (v >= -1000000000LL && v <= 1000000000LL) out = static_cast<int>(v);
    }
}
void getNum(const json& j, const char* key, double& out) {
    const auto it = j.find(key);
    if (it != j.end() && it->is_number()) {
        const double v = it->get<double>();
        if (std::isfinite(v) && v > -1e15 && v < 1e15) out = v; // exclui NaN e valores absurdos
    }
}

const char* fieldOrderName(FieldOrder f) {
    switch (f) {
    case FieldOrder::Progressive: return "progressive";
    case FieldOrder::Interlaced: return "interlaced";
    default: return "unknown";
    }
}
FieldOrder fieldOrderFrom(const std::string& s) {
    if (s == "progressive") return FieldOrder::Progressive;
    if (s == "interlaced") return FieldOrder::Interlaced;
    return FieldOrder::Unknown;
}
} // namespace

std::string mediaFileInfoToJson(const MediaFileInfo& m) {
    const json j = {{"ok", m.ok},
                    {"error", m.error},
                    {"container", m.container},
                    {"hasVideo", m.hasVideo},
                    {"isStill", m.isStill},
                    {"codec", m.codec},
                    {"profile", m.profile},
                    {"fourcc", m.fourcc},
                    {"hapVariant", m.hapVariant},
                    {"width", m.width},
                    {"height", m.height},
                    {"bitDepth", m.bitDepth},
                    {"chroma", m.chroma},
                    {"hasAlpha", m.hasAlpha},
                    {"fpsNominal", m.fpsNominal},
                    {"fpsAverage", m.fpsAverage},
                    {"variableFps", m.variableFps},
                    {"fieldOrder", fieldOrderName(m.fieldOrder)},
                    {"bitrateAvgMbps", m.bitrateAvgMbps},
                    {"bitratePeakMbps", m.bitratePeakMbps},
                    {"intraOnly", m.intraOnly},
                    {"colorSpace", m.colorSpace},
                    {"colorTransfer", m.colorTransfer},
                    {"colorRange", m.colorRange},
                    {"hdr", m.hdr},
                    {"durationSec", m.durationSec},
                    {"audioStreams", m.audioStreams},
                    {"audioCodec", m.audioCodec},
                    {"rotation", m.rotation}};
    return j.dump(2);
}

MediaFileInfo mediaFileInfoFromJson(const std::string& text) {
    MediaFileInfo m;
    try {
        const json j = json::parse(text);
        if (!j.is_object()) return m;
        getBool(j, "ok", m.ok);
        getStr(j, "error", m.error);
        getStr(j, "container", m.container);
        getBool(j, "hasVideo", m.hasVideo);
        getBool(j, "isStill", m.isStill);
        getStr(j, "codec", m.codec);
        getStr(j, "profile", m.profile);
        getStr(j, "fourcc", m.fourcc);
        getStr(j, "hapVariant", m.hapVariant);
        getInt(j, "width", m.width);
        getInt(j, "height", m.height);
        getInt(j, "bitDepth", m.bitDepth);
        getStr(j, "chroma", m.chroma);
        getBool(j, "hasAlpha", m.hasAlpha);
        getNum(j, "fpsNominal", m.fpsNominal);
        getNum(j, "fpsAverage", m.fpsAverage);
        getBool(j, "variableFps", m.variableFps);
        std::string fo;
        getStr(j, "fieldOrder", fo);
        m.fieldOrder = fieldOrderFrom(fo);
        getNum(j, "bitrateAvgMbps", m.bitrateAvgMbps);
        getNum(j, "bitratePeakMbps", m.bitratePeakMbps);
        getBool(j, "intraOnly", m.intraOnly);
        getStr(j, "colorSpace", m.colorSpace);
        getStr(j, "colorTransfer", m.colorTransfer);
        getStr(j, "colorRange", m.colorRange);
        getBool(j, "hdr", m.hdr);
        getNum(j, "durationSec", m.durationSec);
        getInt(j, "audioStreams", m.audioStreams);
        getStr(j, "audioCodec", m.audioCodec);
        getInt(j, "rotation", m.rotation);
    } catch (...) {
        return MediaFileInfo{};
    }
    return m;
}

std::string machineProfileToJson(const MachineProfile& p) {
    json gpus = json::array();
    for (const auto& g : p.gpus)
        gpus.push_back({{"name", g.name}, {"vendor", g.vendor}, {"vramMb", g.vramMb}, {"inUse", g.inUse}});
    json dec = json::array();
    for (const auto& d : p.hwDecode)
        dec.push_back({{"codec", d.codec},
                       {"bitDepth", d.bitDepth},
                       {"chroma", d.chroma},
                       {"maxWidth", d.maxWidth},
                       {"maxHeight", d.maxHeight}});
    const json j = {{"version", p.version},
                    {"gpus", gpus},
                    {"hwProbeOk", p.hwProbeOk},
                    {"hwDecode", dec},
                    {"hwEncoders", p.hwEncoders},
                    {"cpuName", p.cpuName},
                    {"cpuThreads", p.cpuThreads},
                    {"ramMb", p.ramMb},
                    {"diskReadMBps", p.diskReadMBps},
                    {"driver", p.driver},
                    {"ffmpegVersion", p.ffmpegVersion},
                    {"capturedAt", p.capturedAt}};
    return j.dump(2);
}

MachineProfile machineProfileFromJson(const std::string& text) {
    MachineProfile p;
    try {
        const json j = json::parse(text);
        if (!j.is_object()) return p;
        getInt(j, "version", p.version);
        getBool(j, "hwProbeOk", p.hwProbeOk);
        const auto gi = j.find("gpus");
        if (gi != j.end() && gi->is_array()) {
            for (const auto& e : *gi) {
                if (!e.is_object() || p.gpus.size() >= kMaxList) continue;
                GpuProfile g;
                getStr(e, "name", g.name);
                getStr(e, "vendor", g.vendor);
                getInt(e, "vramMb", g.vramMb);
                getBool(e, "inUse", g.inUse);
                p.gpus.push_back(std::move(g));
            }
        }
        const auto di = j.find("hwDecode");
        if (di != j.end() && di->is_array()) {
            for (const auto& e : *di) {
                if (!e.is_object() || p.hwDecode.size() >= kMaxList) continue;
                HwDecodeCap d;
                getStr(e, "codec", d.codec);
                getInt(e, "bitDepth", d.bitDepth);
                getStr(e, "chroma", d.chroma);
                getInt(e, "maxWidth", d.maxWidth);
                getInt(e, "maxHeight", d.maxHeight);
                p.hwDecode.push_back(std::move(d));
            }
        }
        const auto ei = j.find("hwEncoders");
        if (ei != j.end() && ei->is_array()) {
            for (const auto& e : *ei)
                if (e.is_string() && p.hwEncoders.size() < kMaxList)
                    p.hwEncoders.push_back(e.get<std::string>().substr(0, kMaxText));
        }
        getStr(j, "cpuName", p.cpuName);
        getInt(j, "cpuThreads", p.cpuThreads);
        getInt(j, "ramMb", p.ramMb);
        getNum(j, "diskReadMBps", p.diskReadMBps);
        getStr(j, "driver", p.driver);
        getStr(j, "ffmpegVersion", p.ffmpegVersion);
        getStr(j, "capturedAt", p.capturedAt);
    } catch (...) {
        return MachineProfile{};
    }
    return p;
}

} // namespace smartplayer
