#pragma once
// Modelo de dados da analise de media e do perfil da maquina (spec codecs, seccoes 1 e 2).
// Portatil: sem Windows, sem Qt. O Studio tem o seu proprio ::MediaInfo (miniaturas), por isso
// aqui o nome e MediaFileInfo.
#include <string>
#include <vector>

namespace smartplayer {

enum class FieldOrder { Unknown, Progressive, Interlaced };

struct MediaFileInfo {
    bool ok = false;
    std::string error;                 // ok=false: o resto nao vale
    std::string container;             // "mov,mp4,m4a,3gp,3g2,mj2", ...
    bool hasVideo = false, isStill = false;
    std::string codec;                 // nome FFmpeg: "h264","hevc","prores","hap","notchlc","dnxhd",...
    std::string profile;               // "High","HQ","4444"...; "" se desconhecido
    std::string fourcc;                // etiqueta do contentor ("Hap1","Hap5","HapY","HapM","Hap7"...)
    std::string hapVariant;            // "", "hap","hap_alpha","hap_q","hap_q_alpha","hap_alpha_only","hap_r","hap_hdr"
    int width = 0, height = 0, bitDepth = 0;
    std::string chroma;                // "420","422","444","" se desconhecido
    bool hasAlpha = false;
    double fpsNominal = 0, fpsAverage = 0;
    bool variableFps = false;
    FieldOrder fieldOrder = FieldOrder::Unknown;
    double bitrateAvgMbps = 0, bitratePeakMbps = 0;
    bool intraOnly = false;
    std::string colorSpace, colorTransfer, colorRange;
    bool hdr = false;
    double durationSec = 0;
    int audioStreams = 0;
    std::string audioCodec;
    int rotation = 0;
};

struct HwDecodeCap {
    std::string codec;
    int bitDepth = 8;
    std::string chroma;
    int maxWidth = 0, maxHeight = 0;
};

struct GpuProfile {
    std::string name, vendor;          // vendor: "amd","nvidia","intel","other"
    int vramMb = 0;
    bool inUse = false;
};

struct MachineProfile {
    int version = 1;
    std::vector<GpuProfile> gpus;
    bool hwProbeOk = false;            // false = a sondagem falhou: tudo "desconhecido"
    std::vector<HwDecodeCap> hwDecode;
    std::vector<std::string> hwEncoders; // "h264_amf","h264_nvenc","h264_qsv",...
    std::string cpuName;
    int cpuThreads = 0, ramMb = 0;
    double diskReadMBps = 0;           // 0 = nao medido
    std::string driver, ffmpegVersion, capturedAt; // capturedAt em ISO 8601
};

// JSON tolerante: lixo, vazio ou campos de tipo errado nunca lancam; dao MediaFileInfo{} (ok=false)
// e MachineProfile{} (hwProbeOk=false). Campos a mais sao ignorados.
std::string mediaFileInfoToJson(const MediaFileInfo&);
MediaFileInfo mediaFileInfoFromJson(const std::string&);
std::string machineProfileToJson(const MachineProfile&);
MachineProfile machineProfileFromJson(const std::string&);

} // namespace smartplayer
