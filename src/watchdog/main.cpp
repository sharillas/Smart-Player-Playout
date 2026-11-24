// smartplayer-watchdog: mantém o motor vivo.
//
//   smartplayer-watchdog.exe [--project <ficheiro.smartplayer>]
//
// - Lança o smartplayer-engine.exe (que está na mesma pasta).
// - Se o motor sair com erro ou crashar, relança-o com --recover (o show
//   retoma no mesmo cue e posição).
// - Se o motor ficar bloqueado (o heartbeat deixa de mexer), mata-o e relança.
// - Se o motor sair a pedido (shutdown), o watchdog também termina.
// - Se o motor falhar muitas vezes seguidas, espera um pouco entre tentativas,
//   mas nunca desiste: num show, tentar sempre é melhor que ficar preto.

#include "crash_handler.h"
#include "smartplayer/core/heartbeat.h"
#include "smartplayer/core/log.h"
#include "smartplayer/core/paths.h"
#include "smartplayer/core/startup.h"
#include "process_tuning.h"

#include <windows.h>

#include <shellapi.h>

#include <chrono>
#include <cstdio>
#include <iterator>
#include <deque>
#include <string>

namespace {

using namespace smartplayer;
using Clock = std::chrono::steady_clock;
using namespace std::chrono_literals;

constexpr auto kStartupGrace = 20s; // abrir projecto/media pode demorar
constexpr auto kHangTimeout = 4s;   // sem heartbeat durante isto = bloqueado
constexpr int kExitRequested = 0;
constexpr int kExitAlreadyRunning = 10;
constexpr int kExitRestart = 6; // reinício pedido pelo Studio (ex. outra placa gráfica)

std::wstring exeDir() {
    wchar_t buf[MAX_PATH * 2];
    const DWORD n = GetModuleFileNameW(nullptr, buf, static_cast<DWORD>(std::size(buf)));
    std::wstring p(buf, n);
    const auto slash = p.find_last_of(L"\\/");
    return slash == std::wstring::npos ? L"." : p.substr(0, slash);
}

std::string narrow(const std::wstring& w) {
    if (w.empty()) return {};
    const int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    std::string s(static_cast<std::size_t>(n), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), s.data(), n, nullptr, nullptr);
    return s;
}

std::wstring quote(const std::wstring& s) {
    std::wstring q = L"\"";
    for (wchar_t c : s) {
        if (c == L'"') q += L'\\';
        q += c;
    }
    q += L'"';
    return q;
}

std::wstring widen(const std::string& s) {
    if (s.empty()) return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    std::wstring w(static_cast<std::size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), w.data(), n);
    return w;
}

// O PID do heartbeat pode ter sido reutilizado por outro programa: confirma o nome do executável.
bool isEngineProcess(HANDLE h) {
    wchar_t buf[MAX_PATH * 2];
    DWORD n = static_cast<DWORD>(std::size(buf));
    if (!QueryFullProcessImageNameW(h, 0, buf, &n)) return false;
    const std::wstring p(buf, n);
    const std::wstring tail = L"smartplayer-engine.exe";
    return p.size() >= tail.size() && _wcsicmp(p.c_str() + (p.size() - tail.size()), tail.c_str()) == 0;
}

struct Heartbeat {
    HANDLE mapping = nullptr;
    HeartbeatBlock* block = nullptr;

    bool open() {
        mapping = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, sizeof(HeartbeatBlock),
                                     paths::kHeartbeatName);
        if (!mapping) return false;
        block = static_cast<HeartbeatBlock*>(MapViewOfFile(mapping, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(HeartbeatBlock)));
        return block != nullptr;
    }
    std::uint64_t counter() const {
        return block ? static_cast<std::uint64_t>(
                           InterlockedCompareExchange64(reinterpret_cast<volatile LONG64*>(&block->counter), 0, 0))
                     : 0;
    }
    EngineRunState state() const {
        return block ? static_cast<EngineRunState>(
                           InterlockedCompareExchange(reinterpret_cast<volatile LONG*>(&block->state), 0, 0))
                     : EngineRunState::Starting;
    }
    void reset(std::uint32_t restarts) {
        if (!block) return;
        block->magic = kHeartbeatMagic;
        block->enginePid = 0;
        block->counter = 0;
        block->state = static_cast<std::uint32_t>(EngineRunState::Starting);
        block->restarts = restarts;
    }
    ~Heartbeat() {
        if (block) UnmapViewOfFile(block);
        if (mapping) CloseHandle(mapping);
    }
};

// Motor que já está a tocar (o watchdog anterior morreu): devolve um handle para o vigiar, ou nullptr.
HANDLE openRunningEngine(const Heartbeat& hb) {
    if (!hb.block || hb.block->magic != kHeartbeatMagic || hb.block->enginePid == 0) return nullptr;
    HANDLE h = OpenProcess(SYNCHRONIZE | PROCESS_TERMINATE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE,
                           hb.block->enginePid);
    if (!h) return nullptr;
    if (WaitForSingleObject(h, 0) != WAIT_TIMEOUT || !isEngineProcess(h)) {
        CloseHandle(h);
        return nullptr;
    }
    return h;
}

} // namespace

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int) {
    log::init(paths::logsDir() / "watchdog.log");
    installCrashHandler(paths::crashDir(), L"watchdog");
    winutil::applyProcessTuning(ABOVE_NORMAL_PRIORITY_CLASS);
    log::info(std::string("=== smartplayer-watchdog ") + SMARTPLAYER_VERSION + " ===");

    HANDLE mutex = CreateMutexW(nullptr, TRUE, paths::kWatchdogMutex);
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        log::info("watchdog já está a correr");
        return 0;
    }

    std::wstring project;
    bool startup = false; // arranque automático (tarefas agendadas)
    bool logon = false;   // início de sessão: arranca sempre e apaga a marca de saída intencional
    int argc = 0;
    if (wchar_t** argv = CommandLineToArgvW(GetCommandLineW(), &argc)) {
        for (int i = 1; i < argc; ++i) {
            const std::wstring a = argv[i];
            if (a == L"--project" && i + 1 < argc) project = argv[++i];
            else if (a == L"--startup") startup = true;
            else if (a == L"--logon") logon = true;
        }
        LocalFree(argv);
    }

    Heartbeat hb;
    if (!hb.open()) log::error("não foi possível criar o heartbeat: só detecto crashes, não bloqueios");

    const std::wstring enginePath = exeDir() + L"\\smartplayer-engine.exe";
    std::uint32_t restarts = 0;
    bool recover = false;
    bool holdNext = false;        // primeiro arranque do motor em estado seguro (--recover --hold)
    HANDLE adoptHandle = nullptr; // motor já vivo a adotar (o watchdog anterior morreu)
    std::deque<Clock::time_point> recentStarts;

    // Saída intencional: só a tarefa de guarda respeita a marca. Arranque manual ou
    // início de sessão apagam-na.
    const bool markerPresent = stopMarkerPresent(paths::stopMarkerFile());
    if (!startup || logon) clearStopMarker(paths::stopMarkerFile());

    if (startup) {
        adoptHandle = openRunningEngine(hb);
        ShowState saved;
        const bool hasState = loadShowState(saved) && isRecoverable(saved);
        const StartupConfig cfg = loadStartupConfig(paths::startupConfigFile());
        const StartupTrigger trigger = logon ? StartupTrigger::Logon : StartupTrigger::Guard;
        switch (decideStartup(hasState, adoptHandle != nullptr, cfg.policy, trigger, markerPresent)) {
        case StartupAction::Normal:
            log::info("arranque: normal");
            if (project.empty() && !cfg.lastProject.empty()) project = widen(cfg.lastProject);
            break;
        case StartupAction::Adopt:
            log::info("arranque: adotar o motor que já está a tocar");
            break;
        case StartupAction::ResumeAuto:
            log::info("arranque: retoma automática (política escolhida pelo utilizador)");
            recover = true;
            break;
        case StartupAction::SafeHold:
            log::info("arranque: estado seguro (saída preta até o operador dar go)");
            recover = true;
            holdNext = true;
            break;
        case StartupAction::StayStopped:
            log::info("arranque: saída intencional, a terminar");
            log::shutdown();
            if (mutex) {
                ReleaseMutex(mutex);
                CloseHandle(mutex);
            }
            return 0;
        }
    }

    for (;;) {
        // Backoff: mais de 5 arranques no último minuto => espera antes de tentar outra vez.
        const auto now = Clock::now();
        while (!recentStarts.empty() && now - recentStarts.front() > 60s) recentStarts.pop_front();
        if (recentStarts.size() >= 5) {
            log::warn("motor a falhar repetidamente: a aguardar 5 s antes de nova tentativa");
            Sleep(5000);
        }
        recentStarts.push_back(Clock::now());

        PROCESS_INFORMATION pi{};
        const bool adopted = adoptHandle != nullptr;
        if (adopted) {
            pi.hProcess = adoptHandle; // o heartbeat é do motor vivo: não o reiniciar
            adoptHandle = nullptr;
        } else {
            hb.reset(restarts);
        }
        std::wstring cmd = quote(enginePath);
        if (holdNext) cmd += L" --recover --hold";
        else if (recover) cmd += L" --recover";
        else if (!project.empty()) cmd += L" --project " + quote(project);
        holdNext = false;

        STARTUPINFOW si{sizeof(si)};
        std::wstring mutableCmd = cmd;
        if (!adopted && !CreateProcessW(enginePath.c_str(), mutableCmd.data(), nullptr, nullptr, FALSE, 0, nullptr,
                                        exeDir().c_str(), &si, &pi)) {
            log::error("não foi possível lançar o motor (" + std::to_string(GetLastError()) + "): " +
                       narrow(enginePath));
            Sleep(2000);
            continue;
        }
        if (adopted) {
            log::info("motor adotado, pid " + std::to_string(GetProcessId(pi.hProcess)) + ": a vigiar");
        } else {
            CloseHandle(pi.hThread);
            log::info(std::string("motor lançado, pid ") + std::to_string(pi.dwProcessId) +
                      (recover ? " (recuperação)" : ""));
        }

        const auto launched = Clock::now();
        std::uint64_t lastCounter = hb.counter();
        auto lastProgress = Clock::now();
        bool hung = false;

        for (;;) {
            if (WaitForSingleObject(pi.hProcess, 250) == WAIT_OBJECT_0) break;
            const std::uint64_t c = hb.counter();
            const auto t = Clock::now();
            if (c != lastCounter) {
                lastCounter = c;
                lastProgress = t;
                continue;
            }
            const bool inGrace = (t - launched) < kStartupGrace && c == 0;
            if (!inGrace && hb.state() == EngineRunState::Running && t - lastProgress > kHangTimeout) {
                log::error("motor bloqueado (sem heartbeat há " +
                           std::to_string(std::chrono::duration_cast<std::chrono::seconds>(t - lastProgress).count()) +
                           " s): a terminar e relançar");
                TerminateProcess(pi.hProcess, 0xDEAD);
                WaitForSingleObject(pi.hProcess, 5000);
                hung = true;
                break;
            }
        }

        DWORD code = 0;
        GetExitCodeProcess(pi.hProcess, &code);
        CloseHandle(pi.hProcess);

        if (!hung && code == kExitRequested && hb.state() == EngineRunState::StoppingOnPurpose) {
            log::info("motor parado a pedido: watchdog termina");
            break;
        }
        if (!hung && code == kExitRestart) {
            log::info("reinício do motor pedido: a relançar e retomar o show");
            recover = true;
            recentStarts.clear(); // não conta para o backoff
            continue;
        }
        if (!hung && code == kExitAlreadyRunning) {
            log::warn("outro motor já está a correr: nova tentativa em 3 s");
            Sleep(3000);
            continue;
        }
        char hex[16];
        std::snprintf(hex, sizeof(hex), "0x%08lX", code);
        log::error(std::string("motor terminou inesperadamente (código ") + hex + "): a recuperar");
        recover = true;
        ++restarts;
    }

    log::shutdown();
    if (mutex) {
        ReleaseMutex(mutex);
        CloseHandle(mutex);
    }
    return 0;
}
