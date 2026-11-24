// smartplayer-optimizer: converte UM ficheiro de video para um formato que a maquina toque bem (fase D).
//
//   smartplayer-optimizer --source <ficheiro> --out-dir <pasta> --target hap|hap_alpha|hap_q|h264_intra
//                         [--chunks N] [--target-threads N] [--encoder nome] [--machine-key texto]
//                         [--force] [--stdin-control]
//
// - Nunca altera a fonte. Escreve num .part e so no fim passa ao nome final (e grava a identidade).
// - Corre com prioridade abaixo do normal e so uma conversao de cada vez (mutex).
// - Recusa-se a correr em Show Mode com o motor vivo (show_state escrito ha menos de 5 s), a menos de --force.
// - stdout: uma linha JSON por evento: started, progress, done, error, cancelled.
// - Com --stdin-control, a linha "cancel" ou o fecho do stdin cancelam a conversao.
// - Codigos de saida: 0 ok, 2 recusado (Show Mode), 3 erro ou argumentos errados, 4 cancelado, 5 ja ha uma conversao.

#include "crash_handler.h"
#include "process_tuning.h"
#include "smartplayer/core/atomic_file.h"
#include "smartplayer/core/log.h"
#include "smartplayer/core/media_model.h"
#include "smartplayer/core/optimize_rules.h"
#include "smartplayer/core/optimized_media.h"
#include "smartplayer/core/paths.h"
#include "smartplayer/core/show_state.h"
#include "smartplayer/media/optimize_run.h"

#include <nlohmann/json.hpp>

#include <windows.h>

#include <fcntl.h>
#include <io.h>
#include <process.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <iostream>
#include <string>
#include <thread>

namespace {
using namespace smartplayer;
namespace fs = std::filesystem;
using nlohmann::json;

constexpr int kExitOk = 0;
constexpr int kExitRefused = 2;
constexpr int kExitError = 3;
constexpr int kExitCancelled = 4;
constexpr int kExitBusy = 5;

std::atomic<bool> g_cancel{false};

std::string toUtf8(const wchar_t* w) {
    if (!w || !*w) return {};
    const int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, nullptr, 0, nullptr, nullptr);
    if (n <= 1) return {};
    std::string s(static_cast<std::size_t>(n - 1), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w, -1, s.data(), n, nullptr, nullptr);
    return s;
}

void emit(const json& j) {
    const std::string line = j.dump(-1, ' ', false, json::error_handler_t::replace) + "\n";
    std::fwrite(line.data(), 1, line.size(), stdout);
    std::fflush(stdout);
}

int fail(int exitCode, const std::string& code, const std::string& message) {
    log::error("optimizer: " + code + ": " + message);
    emit({{"event", "error"}, {"code", code}, {"message", message}});
    return exitCode;
}

struct Args {
    std::string source, outDir, target, encoder, machineKey;
    int chunks = 0, targetThreads = 0;
    bool force = false, stdinControl = false;
};

bool parseInt(const std::string& s, int& out) {
    if (s.empty() || s.size() > 6) return false;
    int v = 0;
    for (const char c : s) {
        if (c < '0' || c > '9') return false;
        v = v * 10 + (c - '0');
    }
    out = v;
    return true;
}

bool parseArgs(int argc, wchar_t** argv, Args& a, std::string& err) {
    for (int i = 1; i < argc; ++i) {
        const std::string k = toUtf8(argv[i]);
        auto value = [&](std::string& dst) {
            if (i + 1 >= argc) {
                err = "missing value after " + k;
                return false;
            }
            dst = toUtf8(argv[++i]);
            return true;
        };
        std::string v;
        if (k == "--source") {
            if (!value(a.source)) return false;
        } else if (k == "--out-dir") {
            if (!value(a.outDir)) return false;
        } else if (k == "--target") {
            if (!value(a.target)) return false;
        } else if (k == "--encoder") {
            if (!value(a.encoder)) return false;
        } else if (k == "--machine-key") {
            if (!value(a.machineKey)) return false;
        } else if (k == "--chunks") {
            if (!value(v) || !parseInt(v, a.chunks)) {
                if (err.empty()) err = "invalid --chunks";
                return false;
            }
        } else if (k == "--target-threads") {
            if (!value(v) || !parseInt(v, a.targetThreads)) {
                if (err.empty()) err = "invalid --target-threads";
                return false;
            }
        } else if (k == "--force") {
            a.force = true;
        } else if (k == "--stdin-control") {
            a.stdinControl = true;
        } else {
            err = "unknown option " + k;
            return false;
        }
    }
    if (a.source.empty()) err = "missing --source";
    else if (a.outDir.empty()) err = "missing --out-dir";
    else if (a.target.empty()) err = "missing --target";
    return err.empty();
}

MachineProfile loadProfile() {
    if (const auto text = readFileLimited(paths::machineProfileFile(), 4u * 1024u * 1024u)) return machineProfileFromJson(*text);
    return MachineProfile{};
}

// Segundos desde que o motor escreveu o estado do show (ficheiro inexistente: muito tempo).
double showStateAgeSec() {
    std::error_code ec;
    const auto t = fs::last_write_time(paths::showStateFile(), ec);
    if (ec) return 1e9;
    return std::chrono::duration<double>(fs::file_time_type::clock::now() - t).count();
}

int run(int argc, wchar_t** argv) {
    Args args;
    std::string perr;
    if (!parseArgs(argc, argv, args, perr)) return fail(kExitError, "usage", perr);
    const OptTarget target = optTargetFromName(args.target);
    if (target == OptTarget::None || target == OptTarget::HapQAlpha)
        return fail(kExitError, "usage", "unknown or unsupported target: " + args.target);

    log::init(paths::logsDir() / "optimizer.log");
    installCrashHandler(paths::crashDir(), L"optimizer");
    winutil::applyProcessTuning(BELOW_NORMAL_PRIORITY_CLASS);
    log::info(std::string("=== smartplayer-optimizer ") + SMARTPLAYER_VERSION + " ===");

    HANDLE mutex = CreateMutexW(nullptr, FALSE, paths::kOptimizerMutex);
    if (mutex && GetLastError() == ERROR_ALREADY_EXISTS) return fail(kExitBusy, "busy", "another conversion is already running");

    ShowState st;
    loadShowState(st);
    if (!optimizerMayRun(st, showStateAgeSec(), args.force))
        return fail(kExitRefused, "show_mode", "Show Mode is on and the engine is running: not converting during a show");

    const fs::path outDir = fs::absolute(pathFromUtf8(args.outDir));
    std::error_code ec;
    fs::create_directories(outDir, ec);
    // Restos de uma conversao interrompida (so ha uma conversao de cada vez: nenhum .part e de outra viva).
    if (!ec)
        for (const auto& e : fs::directory_iterator(outDir, ec))
            if (e.is_regular_file() && e.path().extension() == ".part") fs::remove(e.path(), ec);

    const MachineProfile prof = loadProfile();
    OptimizeJob job;
    job.sourcePath = args.source;
    job.outDir = outDir;
    job.target = target;
    job.chunks = args.chunks;
    job.targetThreads = args.targetThreads > 0 ? args.targetThreads
                        : prof.cpuThreads > 0  ? prof.cpuThreads
                                               : static_cast<int>(std::max(1u, std::thread::hardware_concurrency()));
    job.threads = static_cast<int>(std::max(1u, std::thread::hardware_concurrency() / 2));
    job.h264Encoder = args.encoder.empty() ? pickH264Encoder(prof) : args.encoder;
    job.machineKey = args.machineKey.empty() ? machineKey(prof) : args.machineKey;
    job.toolVersion = SMARTPLAYER_VERSION;

    if (args.stdinControl) {
        std::thread([] {
            std::string line;
            while (std::getline(std::cin, line)) {
                if (line == "cancel" || line == "cancel\r") break;
            }
            g_cancel = true; // "cancel" ou o Studio fechou o stdin (morreu)
        }).detach();
    }

    log::info("optimizer: " + args.source + " -> " + args.target);
    emit({{"event", "started"}, {"source", args.source}, {"target", args.target}, {"outDir", pathToUtf8(outDir)}});
    double lastFraction = -1;
    auto lastTime = std::chrono::steady_clock::now() - std::chrono::seconds(1);
    const OptimizeResult res = runOptimize(
        job,
        [&](double f) {
            const auto now = std::chrono::steady_clock::now();
            if (f < 1.0 && (f - lastFraction < 0.01 || now - lastTime < std::chrono::milliseconds(150))) return;
            lastFraction = f;
            lastTime = now;
            emit({{"event", "progress"}, {"fraction", f}});
        },
        g_cancel);

    if (res.ok) {
        std::error_code sec;
        const auto size = fs::file_size(res.outputFile, sec);
        emit({{"event", "done"},
              {"output", pathToUtf8(res.outputFile)},
              {"identity", pathToUtf8(identityFileFor(res.outputFile))},
              {"reused", res.reused},
              {"outWidth", res.outWidth},
              {"outHeight", res.outHeight},
              {"outputSize", sec ? 0 : static_cast<std::uint64_t>(size)},
              {"options", res.identity.options}});
        log::info("optimizer: done " + pathToUtf8(res.outputFile) + (res.reused ? " (reused)" : ""));
        return kExitOk;
    }
    if (res.cancelled) {
        log::info("optimizer: cancelled");
        emit({{"event", "cancelled"}});
        return kExitCancelled;
    }
    return fail(kExitError, "failed", res.error);
}
} // namespace

int wmain(int argc, wchar_t** argv) {
    _setmode(_fileno(stdout), _O_BINARY); // "\n" sem "\r": uma linha JSON por evento
    int code = kExitError;
    try {
        code = run(argc, argv);
    } catch (const std::exception& e) {
        code = fail(kExitError, "exception", e.what());
    } catch (...) {
        code = fail(kExitError, "exception", "unexpected error");
    }
    log::shutdown();
    std::fflush(stdout);
    _exit(code); // o fio do stdin pode estar bloqueado a ler: nao esperar por ele
}
