#include "smartplayer/media/check_service.h"

#include "smartplayer/core/atomic_file.h"
#include "smartplayer/core/paths.h"
#include "smartplayer/media/analyze.h"

#ifdef _WIN32
#include "machine_probe.h"
#endif

extern "C" {
#include <libavcodec/avcodec.h>
}

#include <algorithm>
#include <chrono>
#include <format>
#include <optional>
#include <sstream>
#include <thread>
#include <vector>

namespace smartplayer {
namespace {
constexpr double kMaxProfileAgeDays = 30.0;
constexpr double kDiskTestMinMbps = 25.0; // abaixo deste debito o disco nao e o problema: nao gasta tempo a medir

bool ageInDays(const std::string& iso, double& days) {
    std::chrono::sys_seconds tp;
    std::istringstream in(iso);
    in >> std::chrono::parse("%Y-%m-%dT%H:%M:%SZ", tp);
    if (in.fail()) return false;
    days = std::chrono::duration<double, std::ratio<86400>>(std::chrono::system_clock::now() - tp).count();
    return true;
}

// F50: um perfil velho, de outra versao do FFmpeg ou ilegivel nunca e usado.
bool profileUsable(const MachineProfile& p, const std::string& ffmpegVersion) {
    if (p.capturedAt.empty() || p.cpuThreads <= 0 || p.ffmpegVersion != ffmpegVersion) return false;
    double days = 0;
    if (!ageInDays(p.capturedAt, days)) return false;
    return days > -1.0 && days <= kMaxProfileAgeDays;
}

// Um codificador por hardware so conta se abre de verdade com uma imagem pequena.
bool canOpenEncoder(const char* name) {
    const AVCodec* codec = avcodec_find_encoder_by_name(name);
    if (!codec) return false;
    for (const AVPixelFormat fmt : {AV_PIX_FMT_NV12, AV_PIX_FMT_YUV420P}) {
        AVCodecContext* ctx = avcodec_alloc_context3(codec);
        if (!ctx) return false;
        ctx->width = 256;
        ctx->height = 256;
        ctx->pix_fmt = fmt;
        ctx->time_base = AVRational{1, 25};
        ctx->framerate = AVRational{25, 1};
        ctx->bit_rate = 4000000;
        const int rc = avcodec_open2(ctx, codec, nullptr);
        avcodec_free_context(&ctx);
        if (rc >= 0) return true;
    }
    return false;
}

std::vector<std::string> probeHwEncoders() {
    std::vector<std::string> out;
    for (const char* name : {"h264_amf", "h264_nvenc", "h264_qsv", "hevc_amf", "hevc_nvenc", "hevc_qsv"})
        if (canOpenEncoder(name)) out.emplace_back(name);
    return out;
}

MachineProfile probeNow(const std::string& ffmpegVersion) {
    MachineProfile p;
#ifdef _WIN32
    ProbeOptions po;
    po.testDisk = false; // o disco mede-se por ficheiro, na pasta dele
    p = probeMachine(po);
#else
    p.cpuThreads = static_cast<int>(std::max(1u, std::thread::hardware_concurrency()));
    p.capturedAt = std::format("{:%Y-%m-%dT%H:%M:%SZ}",
                               std::chrono::floor<std::chrono::seconds>(std::chrono::system_clock::now()));
#endif
    p.ffmpegVersion = ffmpegVersion;
    p.hwEncoders = probeHwEncoders();
    return p;
}

double measureDisk(const std::filesystem::path& dir) {
#ifdef _WIN32
    return probeDiskReadMBps(dir);
#else
    (void)dir;
    return 0.0;
#endif
}
} // namespace

MachineProfile loadOrProbeMachine(const std::filesystem::path& profilePath, bool forceReprobe) {
    const std::string ffv = ffmpegVersionString();
    if (!forceReprobe) {
        if (const auto text = readFileLimited(profilePath, 1024u * 1024u)) {
            MachineProfile cached = machineProfileFromJson(*text);
            if (profileUsable(cached, ffv)) return cached;
        }
    }
    MachineProfile p = probeNow(ffv);
    writeFileAtomic(profilePath, machineProfileToJson(p), false); // falhar a gravar nao impede a verificacao
    return p;
}

CheckResult checkFile(const std::string& utf8Path, const CheckOptions& options,
                      const std::function<void(CheckStage)>& progress) {
    CheckResult r;
    const auto stage = [&](CheckStage s) {
        if (progress) progress(s);
    };
    try {
        stage(CheckStage::Machine);
        const std::filesystem::path profile =
            options.profilePath.empty() ? paths::machineProfileFile() : options.profilePath;
        r.machine = loadOrProbeMachine(profile, options.forceReprobe);

        stage(CheckStage::Analyze);
        r.info = analyzeFile(utf8Path);

        VerdictContext vc;
        vc.canvasWidth = options.canvasWidth;
        vc.canvasHeight = options.canvasHeight;
        vc.simultaneousDecoders = options.simultaneousDecoders;
        if (r.info.ok && r.info.hasVideo && !r.info.isStill) {
            stage(CheckStage::DecodeTest);
            if (options.measureDisk && std::max(r.info.bitrateAvgMbps, r.info.bitratePeakMbps) >= kDiskTestMinMbps)
                r.machine.diskReadMBps = measureDisk(pathFromUtf8(utf8Path).parent_path());
            r.test = runDecodeTest(utf8Path);
            vc.test = r.test;
        }
        r.verdict = computeVerdict(r.machine, r.info, vc);

        OptimizeContext oc;
        oc.canvasWidth = options.canvasWidth;
        oc.canvasHeight = options.canvasHeight;
        oc.simultaneousDecoders = options.simultaneousDecoders;
        oc.quality = options.quality;
        oc.hapQAlphaAvailable = false; // o codificador HAP desta build so tem hap, hap_alpha e hap_q
        r.proposal = chooseOptimizeTarget(r.machine, r.info, r.verdict, oc);
    } catch (...) {
        r = CheckResult{};
        r.info.error = "erro inesperado na verificacao";
        r.verdict = computeVerdict(r.machine, r.info, VerdictContext{});
    }
    stage(CheckStage::Done);
    return r;
}

} // namespace smartplayer
