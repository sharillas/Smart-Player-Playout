#include "machine_probe.h"

#include "gpus.h"
#include "smartplayer/core/engine_config.h"
#include "smartplayer/core/paths.h"

#include <windows.h>

#include <d3d11.h>
#include <dxgi1_6.h>
#include <wrl/client.h>

#include <chrono>
#include <cstdint>
#include <cstdio>
#include <ctime>
#include <string>
#include <vector>

using Microsoft::WRL::ComPtr;

namespace smartplayer {
namespace {
using Clock = std::chrono::steady_clock;

std::string utf8(const wchar_t* w) {
    const int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, nullptr, 0, nullptr, nullptr);
    if (n <= 1) return {};
    std::string s(static_cast<std::size_t>(n - 1), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w, -1, s.data(), n, nullptr, nullptr);
    return s;
}

std::string vendorName(unsigned id) {
    if (id == 0x1002 || id == 0x1022) return "amd";
    if (id == 0x10DE) return "nvidia";
    if (id == 0x8086 || id == 0x163C || id == 0x8087) return "intel";
    return "other";
}

std::string nowIso8601() {
    const std::time_t t = std::time(nullptr);
    std::tm tm{};
    gmtime_s(&tm, &t);
    char buf[32] = {};
    std::strftime(buf, sizeof(buf), "%Y-%m-%dT%H:%M:%SZ", &tm);
    return buf;
}

std::string cpuName() {
    wchar_t buf[256] = {};
    DWORD size = sizeof(buf);
    if (RegGetValueW(HKEY_LOCAL_MACHINE, L"HARDWARE\\DESCRIPTION\\System\\CentralProcessor\\0", L"ProcessorNameString",
                     RRF_RT_REG_SZ, nullptr, buf, &size) != ERROR_SUCCESS)
        return "CPU";
    std::string s = utf8(buf);
    const auto b = s.find_first_not_of(' ');
    const auto e = s.find_last_not_of(' ');
    return b == std::string::npos ? std::string("CPU") : s.substr(b, e - b + 1);
}

std::string driverVersion(IDXGIAdapter1* adapter) {
    if (!adapter) return {};
    LARGE_INTEGER li{};
    if (FAILED(adapter->CheckInterfaceSupport(__uuidof(IDXGIDevice), &li))) return {};
    char buf[48] = {};
    std::snprintf(buf, sizeof(buf), "%u.%u.%u.%u", HIWORD(li.HighPart), LOWORD(li.HighPart), HIWORD(li.LowPart),
                  LOWORD(li.LowPart));
    return buf;
}

struct DecodeTarget {
    const char* codec;
    int bitDepth;
    const GUID* profile;
    DXGI_FORMAT format;
};

struct SizeStep {
    int w, h;
};
// Do pequeno para o grande: para no primeiro que a placa recusa (evita reservar memoria a mais).
constexpr SizeStep kSizes[] = {{1920, 1088}, {3840, 2176}, {4096, 2304}, {7680, 4352}, {8192, 4352}, {16384, 8192}};

// Descodificacao por hardware (D3D11 Video): perfis suportados e o maior tamanho que a placa cria de verdade.
bool probeHwDecode(IDXGIAdapter1* adapter, std::vector<HwDecodeCap>& out) {
    ComPtr<ID3D11Device> dev;
    ComPtr<ID3D11DeviceContext> ctx;
    D3D_FEATURE_LEVEL fl{};
    const HRESULT hr = D3D11CreateDevice(adapter, adapter ? D3D_DRIVER_TYPE_UNKNOWN : D3D_DRIVER_TYPE_HARDWARE, nullptr,
                                         D3D11_CREATE_DEVICE_VIDEO_SUPPORT, nullptr, 0, D3D11_SDK_VERSION, &dev, &fl,
                                         &ctx);
    if (FAILED(hr)) return false;
    ComPtr<ID3D11VideoDevice> vd;
    if (FAILED(dev.As(&vd))) return false;

    std::vector<GUID> have;
    const UINT count = vd->GetVideoDecoderProfileCount();
    for (UINT i = 0; i < count; ++i) {
        GUID g{};
        if (FAILED(vd->GetVideoDecoderProfile(i, &g))) return false;
        have.push_back(g);
    }

    const DecodeTarget targets[] = {
        {"h264", 8, &D3D11_DECODER_PROFILE_H264_VLD_NOFGT, DXGI_FORMAT_NV12},
        {"hevc", 8, &D3D11_DECODER_PROFILE_HEVC_VLD_MAIN, DXGI_FORMAT_NV12},
        {"hevc", 10, &D3D11_DECODER_PROFILE_HEVC_VLD_MAIN10, DXGI_FORMAT_P010},
        {"vp9", 8, &D3D11_DECODER_PROFILE_VP9_VLD_PROFILE0, DXGI_FORMAT_NV12},
        {"vp9", 10, &D3D11_DECODER_PROFILE_VP9_VLD_10BIT_PROFILE2, DXGI_FORMAT_P010},
        {"av1", 8, &D3D11_DECODER_PROFILE_AV1_VLD_PROFILE0, DXGI_FORMAT_NV12},
        {"av1", 10, &D3D11_DECODER_PROFILE_AV1_VLD_PROFILE0, DXGI_FORMAT_P010},
    };
    for (const auto& t : targets) {
        bool listed = false;
        for (const GUID& g : have)
            if (IsEqualGUID(g, *t.profile)) listed = true;
        BOOL formatOk = FALSE;
        if (!listed || FAILED(vd->CheckVideoDecoderFormat(t.profile, t.format, &formatOk)) || !formatOk) continue;

        int maxW = 0, maxH = 0;
        for (const auto& s : kSizes) {
            D3D11_VIDEO_DECODER_DESC desc{};
            desc.Guid = *t.profile;
            desc.SampleWidth = static_cast<UINT>(s.w);
            desc.SampleHeight = static_cast<UINT>(s.h);
            desc.OutputFormat = t.format;
            UINT configs = 0;
            if (FAILED(vd->GetVideoDecoderConfigCount(&desc, &configs)) || configs == 0) break;
            D3D11_VIDEO_DECODER_CONFIG cfg{};
            if (FAILED(vd->GetVideoDecoderConfig(&desc, 0, &cfg))) break;
            ComPtr<ID3D11VideoDecoder> decoder;
            if (FAILED(vd->CreateVideoDecoder(&desc, &cfg, &decoder))) break;
            maxW = s.w;
            maxH = s.h;
        }
        if (maxW > 0) out.push_back({t.codec, t.bitDepth, "420", maxW, maxH});
    }
    return true;
}

// Leitura sequencial sem cache do Windows. Escreve e le de volta um temporario de ate 256 MB (apagado ao fechar).
double measureDiskReadMBps(const std::filesystem::path& dir) {
    std::error_code ec;
    if (dir.empty() || !std::filesystem::is_directory(dir, ec)) return 0.0;
    constexpr std::size_t kChunk = 4u * 1024u * 1024u;
    constexpr int kMaxChunks = 64; // 256 MB
    constexpr double kPhaseSeconds = 6.0;
    const std::wstring file =
        (dir / (L".smartplayer_disktest_" + std::to_wstring(GetCurrentProcessId()) + L".tmp")).wstring();
    HANDLE h = CreateFileW(file.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                           FILE_FLAG_NO_BUFFERING | FILE_FLAG_WRITE_THROUGH | FILE_FLAG_DELETE_ON_CLOSE, nullptr);
    if (h == INVALID_HANDLE_VALUE) return 0.0;
    void* buf = VirtualAlloc(nullptr, kChunk, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE); // alinhado a pagina
    double result = 0.0;
    if (buf) {
        std::uint64_t x = 0x9E3779B97F4A7C15ull;
        auto* p = static_cast<std::uint64_t*>(buf);
        for (std::size_t i = 0; i < kChunk / sizeof(std::uint64_t); ++i) { // dados que nao comprimem
            x ^= x << 13;
            x ^= x >> 7;
            x ^= x << 17;
            p[i] = x;
        }
        int written = 0;
        const auto w0 = Clock::now();
        for (; written < kMaxChunks; ++written) {
            DWORD n = 0;
            if (!WriteFile(h, buf, static_cast<DWORD>(kChunk), &n, nullptr) || n != kChunk) break;
            if (std::chrono::duration<double>(Clock::now() - w0).count() > kPhaseSeconds) {
                ++written;
                break;
            }
        }
        LARGE_INTEGER zero{};
        if (written >= 2 && SetFilePointerEx(h, zero, nullptr, FILE_BEGIN)) {
            std::uint64_t bytes = 0;
            const auto r0 = Clock::now();
            for (int i = 0; i < written; ++i) {
                DWORD n = 0;
                if (!ReadFile(h, buf, static_cast<DWORD>(kChunk), &n, nullptr) || n != kChunk) break;
                bytes += n;
                if (std::chrono::duration<double>(Clock::now() - r0).count() > kPhaseSeconds) break;
            }
            const double sec = std::chrono::duration<double>(Clock::now() - r0).count();
            if (bytes >= 2 * kChunk && sec > 0) result = static_cast<double>(bytes) / 1.0e6 / sec;
        }
        VirtualFree(buf, 0, MEM_RELEASE);
    }
    CloseHandle(h); // FILE_FLAG_DELETE_ON_CLOSE apaga o temporario
    return result;
}
} // namespace

double probeDiskReadMBps(const std::filesystem::path& dir) {
    try {
        return measureDiskReadMBps(dir);
    } catch (...) {
        return 0.0;
    }
}

MachineProfile probeMachine(const ProbeOptions& options) {
    MachineProfile p;
    try {
        p.capturedAt = nowIso8601();
        p.cpuName = cpuName();
        const DWORD threads = GetActiveProcessorCount(ALL_PROCESSOR_GROUPS);
        p.cpuThreads = threads > 0 ? static_cast<int>(threads) : 1;
        MEMORYSTATUSEX mem{};
        mem.dwLength = sizeof(mem);
        if (GlobalMemoryStatusEx(&mem)) p.ramMb = static_cast<int>(mem.ullTotalPhys / (1024ull * 1024ull));

        // A placa que o motor usa: a do engine_config.json, ou a de alto desempenho.
        const EngineConfig cfg = loadEngineConfig(paths::engineConfigFile());
        std::string chosen;
        bool fellBack = false;
        ComPtr<IDXGIAdapter1> adapter = pickGpu(cfg.gpu, chosen, fellBack);
        for (const auto& g : enumerateGpus()) {
            GpuProfile gp;
            gp.name = g.name;
            gp.vendor = vendorName(g.vendorId);
            gp.vramMb = static_cast<int>(g.dedicatedMb);
            gp.inUse = !chosen.empty() && g.name == chosen;
            p.gpus.push_back(std::move(gp));
        }
        if (!p.gpus.empty()) {
            bool any = false;
            for (const auto& g : p.gpus) any = any || g.inUse;
            if (!any) p.gpus.front().inUse = true; // a primeira (alto desempenho) e a que se usa por omissao
        }
        p.driver = driverVersion(adapter.Get());

        std::vector<HwDecodeCap> caps;
        if (probeHwDecode(adapter.Get(), caps)) {
            p.hwProbeOk = true;
            p.hwDecode = std::move(caps);
        }

        if (options.testDisk && !options.mediaDir.empty()) p.diskReadMBps = measureDiskReadMBps(options.mediaDir);
    } catch (...) {
        p.hwProbeOk = false;
        p.hwDecode.clear();
    }
    return p;
}

} // namespace smartplayer
