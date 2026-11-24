// Testes da analise de media (FFmpeg). Usam so clips minusculos de tests/fixtures (gerados por
// scripts/make-codec-fixtures.ps1). Ficheiros de clientes (tests/NotchLC, tests/fixtures/client) sao
// analisados so se existirem e so de forma informativa: nunca se descodificam por inteiro.

#include "smartplayer/core/media_model.h"
#include "smartplayer/core/atomic_file.h"
#include "smartplayer/core/paths.h"
#include "smartplayer/core/show_state.h"
#include "smartplayer/media/analyze.h"
#include "smartplayer/media/check_service.h"
#include "smartplayer/media/decode_test.h"
#include "smartplayer/media/optimize_run.h"
#ifdef SMARTPLAYER_HAVE_WINUTIL
#include "machine_probe.h"
#endif
#include <nlohmann/json.hpp>
#ifdef SMARTPLAYER_OPTIMIZER_EXE
#include <windows.h>
#endif

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

namespace {
int g_failures = 0;
int g_checks = 0;
} // namespace

#define CHECK(cond)                                                                 \
    do {                                                                            \
        ++g_checks;                                                                 \
        if (!(cond)) {                                                              \
            ++g_failures;                                                           \
            std::fprintf(stderr, "FALHOU %s:%d: %s\n", __FILE__, __LINE__, #cond); \
        }                                                                           \
    } while (0)

using namespace smartplayer;
namespace fs = std::filesystem;

namespace {
std::string utf8(const fs::path& p) {
    const auto u = p.u8string();
    return std::string(reinterpret_cast<const char*>(u.data()), u.size());
}

fs::path fixturePath(const char* name) { return fs::path(SMARTPLAYER_FIXTURES_DIR) / name; }
std::string fx(const char* name) { return utf8(fixturePath(name)); }

// Existe a amostra? Senao imprime "sem amostra" e o teste salta esse ficheiro.
bool have(const char* name) {
    std::error_code ec;
    if (fs::exists(fixturePath(name), ec)) return true;
    std::printf("sem amostra: %s\n", name);
    return false;
}

double secondsSince(std::chrono::steady_clock::time_point t0) {
    return std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
}

void writeBytes(const fs::path& p, const std::vector<char>& bytes) {
    std::ofstream f(p, std::ios::binary | std::ios::trunc);
    f.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
}

// Um ficheiro que nao abre: ok=false, com mensagem, e depressa (nunca bloqueia).
void checkFails(const std::string& path) {
    const auto t0 = std::chrono::steady_clock::now();
    const MediaFileInfo i = analyzeFile(path);
    CHECK(!i.ok);
    CHECK(!i.error.empty());
    CHECK(secondsSince(t0) < 15.0);
}

void describe(const char* label, const MediaFileInfo& i) {
    std::printf("%s: ok=%d %s %dx%d %s %dbit %s alpha=%d fps=%.2f/%.2f vfr=%d %.0f Mbps dur=%.1fs\n", label, i.ok ? 1 : 0,
                i.codec.c_str(), i.width, i.height, i.chroma.c_str(), i.bitDepth,
                i.hapVariant.empty() ? i.profile.c_str() : i.hapVariant.c_str(), i.hasAlpha ? 1 : 0, i.fpsNominal,
                i.fpsAverage, i.variableFps ? 1 : 0, i.bitrateAvgMbps, i.durationSec);
}
} // namespace

void testAnalyzeFixtures() {
    CHECK(have("h264.mp4")); // sem este nada se testa: correr scripts\make-codec-fixtures.ps1
    const MediaFileInfo h = analyzeFile(fx("h264.mp4"));
    CHECK(h.ok && h.hasVideo && !h.isStill && h.error.empty());
    CHECK(h.codec == "h264" && h.width == 64 && h.height == 64);
    CHECK(!h.hasAlpha && h.chroma == "420" && h.bitDepth == 8);
    CHECK(h.durationSec > 1.5 && h.durationSec < 2.5);
    CHECK(h.fpsAverage > 24.5 && h.fpsAverage < 25.5);
    CHECK(!h.variableFps);
    CHECK(h.container.find("mp4") != std::string::npos);
    CHECK(mediaFileInfoFromJson(mediaFileInfoToJson(h)).codec == "h264");

    if (have("hevc.mp4")) CHECK(analyzeFile(fx("hevc.mp4")).codec == "hevc");
    if (have("av1.mp4")) CHECK(analyzeFile(fx("av1.mp4")).codec == "av1");
    if (have("vp9.webm")) CHECK(analyzeFile(fx("vp9.webm")).codec == "vp9");

    if (have("prores4444_alpha.mov")) {
        const MediaFileInfo i = analyzeFile(fx("prores4444_alpha.mov"));
        CHECK(i.ok && i.codec == "prores" && i.hasAlpha && i.chroma == "444" && i.bitDepth >= 10);
        CHECK(i.intraOnly);
    }
    if (have("prores422.mov")) {
        const MediaFileInfo i = analyzeFile(fx("prores422.mov"));
        CHECK(i.ok && i.codec == "prores" && i.chroma == "422" && !i.hasAlpha && i.intraOnly);
    }
    if (have("mjpeg.mov")) {
        const MediaFileInfo i = analyzeFile(fx("mjpeg.mov"));
        CHECK(i.ok && i.codec == "mjpeg" && i.intraOnly);
    }
    if (have("dnxhr.mov")) {
        const MediaFileInfo i = analyzeFile(fx("dnxhr.mov"));
        CHECK(i.ok && i.codec == "dnxhd" && i.intraOnly);
    }
    if (have("hap.mov")) {
        const MediaFileInfo i = analyzeFile(fx("hap.mov"));
        CHECK(i.ok && i.codec == "hap" && i.hapVariant == "hap" && !i.hasAlpha && i.intraOnly);
    }
    if (have("hap_alpha.mov")) {
        const MediaFileInfo i = analyzeFile(fx("hap_alpha.mov"));
        CHECK(i.ok && i.hapVariant == "hap_alpha" && i.hasAlpha);
    }
    if (have("hap_q.mov")) {
        const MediaFileInfo i = analyzeFile(fx("hap_q.mov"));
        CHECK(i.ok && i.hapVariant == "hap_q" && !i.hasAlpha);
    }
    if (have("vfr.mp4")) CHECK(analyzeFile(fx("vfr.mp4")).variableFps);

    // So audio e imagens fixas.
    if (have("tone.wav")) {
        const MediaFileInfo i = analyzeFile(fx("tone.wav"));
        CHECK(i.ok && !i.hasVideo && i.audioStreams == 1 && i.audioCodec == "pcm_s16le");
    }
    if (have("tone.mp3")) {
        const MediaFileInfo i = analyzeFile(fx("tone.mp3"));
        CHECK(i.ok && !i.hasVideo && i.audioStreams == 1 && i.audioCodec == "mp3");
    }
    if (have("still.png")) {
        const MediaFileInfo i = analyzeFile(fx("still.png"));
        CHECK(i.ok && i.isStill && i.width == 64 && i.height == 64);
    }

    // Caminho com acentos e espacos.
    const fs::path accented = fs::path(SMARTPLAYER_FIXTURES_DIR) / fs::path(u8"Jingle Ação 01.mp4");
    std::error_code ec;
    if (fs::exists(accented, ec)) {
        const MediaFileInfo i = analyzeFile(utf8(accented));
        CHECK(i.ok && i.codec == "h264");
    } else {
        std::printf("sem amostra: Jingle A\xc3\xa7\xc3\xa3o 01.mp4\n");
    }
}

void testAnalyzeBrokenFiles() {
    const fs::path tmp = fs::temp_directory_path() / "smartplayer_media_tests";
    std::error_code ec;
    fs::create_directories(tmp, ec);

    checkFails(utf8(tmp / "nao_existe.mp4"));

    writeBytes(tmp / "vazio.mp4", {});
    checkFails(utf8(tmp / "vazio.mp4"));

    const std::string text = "isto nao e um ficheiro de video, e so texto\n";
    writeBytes(tmp / "texto.mp4", std::vector<char>(text.begin(), text.end()));
    checkFails(utf8(tmp / "texto.mp4"));

    // Metade de um mp4 (a "moov" fica no fim): nao abre.
    std::ifstream in(fixturePath("h264.mp4"), std::ios::binary);
    const std::vector<char> whole((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    CHECK(whole.size() > 1000);
    writeBytes(tmp / "metade.mp4", std::vector<char>(whole.begin(), whole.begin() + whole.size() / 2));
    checkFails(utf8(tmp / "metade.mp4"));

    checkFails(std::string()); // caminho vazio
    fs::remove_all(tmp, ec);
}

// Ficheiros de clientes (so informativo): tem de abrir depressa, mesmo com dezenas de GB.
void testAnalyzeClientFiles() {
    const char* dirs[] = {SMARTPLAYER_NOTCH_DIR, SMARTPLAYER_CLIENT_DIR};
    for (const char* d : dirs) {
        std::error_code ec;
        if (!fs::is_directory(d, ec)) continue;
        for (const auto& e : fs::directory_iterator(d, ec)) {
            if (!e.is_regular_file(ec)) continue;
            const auto t0 = std::chrono::steady_clock::now();
            const MediaFileInfo i = analyzeFile(utf8(e.path()));
            const double dt = secondsSince(t0);
            describe(utf8(e.path().filename()).c_str(), i);
            std::printf("  analisado em %.2f s\n", dt);
            CHECK(dt < 15.0);
        }
    }
}

bool envFlag(const char* name) {
#ifdef _WIN32
    char* v = nullptr;
    std::size_t n = 0;
    const bool set = _dupenv_s(&v, &n, name) == 0 && v && v[0] == '1';
    std::free(v);
    return set;
#else
    const char* v = std::getenv(name);
    return v && v[0] == '1';
#endif
}

// Teste de descodificacao real, sempre com clips minusculos e tempo limitado.
void testDecodeTest() {
    for (const char* name : {"h264.mp4", "hap.mov", "prores422.mov", "mjpeg.mov", "vp9.webm"}) {
        if (!have(name)) continue;
        const DecodeTest t = runDecodeTest(fx(name));
        std::printf("descodificacao %s: ok=%d speed=%.1fx %s\n", name, t.ok ? 1 : 0, t.speed, t.error.c_str());
        CHECK(t.done && t.ok && t.speed > 1.0);
    }
    if (have("tone.wav")) {
        const DecodeTest t = runDecodeTest(fx("tone.wav"));
        CHECK(t.done && t.ok); // so audio: a velocidade nao interessa
    }
    if (have("still.png")) {
        const DecodeTest t = runDecodeTest(fx("still.png"));
        CHECK(t.done && t.ok);
    }

    // Falhas: nao abre, e acaba sempre dentro do limite.
    DecodeTest t = runDecodeTest(utf8(fs::temp_directory_path() / "smartplayer_nao_existe.mp4"));
    CHECK(t.done && !t.ok && !t.error.empty());
    t = runDecodeTest(std::string());
    CHECK(t.done && !t.ok);

    const fs::path tmp = fs::temp_directory_path() / "smartplayer_media_tests";
    std::error_code ec;
    fs::create_directories(tmp, ec);
    std::ifstream in(fixturePath("h264.mp4"), std::ios::binary);
    const std::vector<char> whole((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    writeBytes(tmp / "metade.mp4", std::vector<char>(whole.begin(), whole.begin() + whole.size() / 2));
    auto t0 = std::chrono::steady_clock::now();
    t = runDecodeTest(utf8(tmp / "metade.mp4"));
    CHECK(t.done && !t.ok && secondsSince(t0) < 15.0);
    fs::remove_all(tmp, ec);

    // O limite de tempo e respeitado mesmo num ficheiro bom.
    DecodeTestOptions tiny;
    tiny.maxWallSeconds = 0.01;
    t0 = std::chrono::steady_clock::now();
    t = runDecodeTest(fx("h264.mp4"), tiny);
    CHECK(t.done && secondsSince(t0) < 2.0);

#ifdef _WIN32
    // Hardware (D3D11VA): so informativo, porque 64x64 pode ficar abaixo do minimo da placa.
    DecodeTestOptions hw;
    hw.mode = DecodeMode::D3d11va;
    hw.convertToBgra = false;
    t = runDecodeTest(fx("h264.mp4"), hw);
    std::printf("descodificacao D3D11VA h264.mp4: ok=%d speed=%.1fx %s\n", t.ok ? 1 : 0, t.speed, t.error.c_str());
    CHECK(t.done);
#endif

    // Ficheiros de clientes: so a pedido (SMARTPLAYER_TEST_CLIENT_DECODE=1), 1 amostra curta e tempo limitado.
    if (envFlag("SMARTPLAYER_TEST_CLIENT_DECODE")) {
        const char* dirs[] = {SMARTPLAYER_NOTCH_DIR, SMARTPLAYER_CLIENT_DIR};
        for (const char* d : dirs) {
            if (!fs::is_directory(d, ec)) continue;
            for (const auto& e : fs::directory_iterator(d, ec)) {
                if (!e.is_regular_file(ec)) continue;
                DecodeTestOptions o;
                o.samples = 1;
                o.secondsPerSample = 1.0;
                o.maxWallSeconds = 15.0;
                t0 = std::chrono::steady_clock::now();
                const DecodeTest r = runDecodeTest(utf8(e.path()), o);
                std::printf("descodificacao %s: ok=%d speed=%.2fx em %.1f s %s\n", utf8(e.path().filename()).c_str(),
                            r.ok ? 1 : 0, r.speed, secondsSince(t0), r.error.c_str());
                CHECK(r.done && secondsSince(t0) < 20.0);
            }
        }
    }
}

void writeText(const fs::path& p, const std::string& s) {
    std::ofstream f(p, std::ios::binary | std::ios::trunc);
    f << s;
}

bool hasReason(const Verdict& v, ReasonCode c) {
    for (const auto& r : v.reasons)
        if (r.code == c) return true;
    return false;
}

// Servico de verificacao: e o que o botao do Studio chama. Nunca toca no perfil real do utilizador.
void testCheckService() {
    const fs::path fx = SMARTPLAYER_FIXTURES_DIR;
    std::error_code ec;
    const fs::path tmp = fs::temp_directory_path() /
                         ("sp_check_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    fs::create_directories(tmp, ec);
    const fs::path prof = tmp / "machine_profile.json";

    // Perfil da maquina: a 1.a vez sonda e grava; a 2.a usa o guardado.
    const MachineProfile a = loadOrProbeMachine(prof);
    CHECK(!a.capturedAt.empty());
    CHECK(!a.ffmpegVersion.empty());
    CHECK(a.cpuThreads >= 1);
    CHECK(fs::exists(prof));
    for (const auto& enc : a.hwEncoders) CHECK(enc.find('_') != std::string::npos); // ex.: h264_amf
    std::printf("codificadores por hardware:");
    for (const auto& enc : a.hwEncoders) std::printf(" %s", enc.c_str());
    std::printf("\n");

    MachineProfile marked = a;
    marked.cpuName = "CACHE-MARK";
    writeText(prof, machineProfileToJson(marked));
    CHECK(loadOrProbeMachine(prof).cpuName == "CACHE-MARK"); // valido: nao sonda de novo

    MachineProfile old = marked; // F50: perfil velho
    old.capturedAt = "2000-01-01T00:00:00Z";
    writeText(prof, machineProfileToJson(old));
    CHECK(loadOrProbeMachine(prof).cpuName != "CACHE-MARK");

    MachineProfile otherFfmpeg = marked; // outra versao do FFmpeg
    otherFfmpeg.ffmpegVersion = "0.0.0-outra";
    writeText(prof, machineProfileToJson(otherFfmpeg));
    CHECK(loadOrProbeMachine(prof).cpuName != "CACHE-MARK");

    writeText(prof, "isto nao e json"); // lixo: sonda de novo, nunca rebenta
    CHECK(loadOrProbeMachine(prof).cpuThreads >= 1);

    writeText(prof, machineProfileToJson(marked)); // forcar
    CHECK(loadOrProbeMachine(prof, true).cpuName != "CACHE-MARK");

    // Verificar um ficheiro de ponta a ponta.
    CheckOptions o;
    o.profilePath = prof;
    o.measureDisk = false;
    std::vector<CheckStage> stages;
    CheckResult r = checkFile(pathToUtf8(fx / "h264.mp4"), o, [&](CheckStage s) { stages.push_back(s); });
    CHECK(r.info.ok);
    CHECK(r.test.done && r.test.ok);
    CHECK(r.verdict.level != Level::Red);
    CHECK(!stages.empty() && stages.back() == CheckStage::Done);
    CHECK(r.machine.diskReadMBps == 0); // nao medido a pedido

    // Nome com acentos (UTF-8) tem de funcionar.
    r = checkFile(pathToUtf8(fx / fs::path(u8"Jingle A\u00e7\u00e3o 01.mp4")), o);
    CHECK(r.info.ok);

    // Ficheiro que nao existe: vermelho com motivo, sem excecao.
    r = checkFile(pathToUtf8(fx / "nao_existe.mp4"), o);
    CHECK(!r.info.ok);
    CHECK(r.verdict.level == Level::Red);
    CHECK(hasReason(r.verdict, ReasonCode::CannotOpen));
    CHECK(!r.test.done);
    CHECK(r.proposal.target == OptTarget::None);

    // Frame rate variavel aparece como motivo.
    r = checkFile(pathToUtf8(fx / "vfr.mp4"), o);
    CHECK(r.info.ok && r.info.variableFps);
    CHECK(hasReason(r.verdict, ReasonCode::VariableFps));

    // Imagem fixa: sem teste de descodificacao e sem vermelho.
    r = checkFile(pathToUtf8(fx / "still.png"), o);
    CHECK(r.info.ok && r.info.isStill);
    CHECK(r.verdict.level == Level::Green);

    fs::remove_all(tmp, ec);
}

#ifdef SMARTPLAYER_HAVE_WINUTIL
// Sondagem da maquina (Windows): GPUs, descodificacao por hardware, CPU, RAM e disco.
void testProbeMachine() {
    const MachineProfile p = probeMachine({});
    CHECK(p.version == 1);
    CHECK(!p.gpus.empty());
    int inUse = 0;
    for (const auto& g : p.gpus) {
        CHECK(!g.name.empty());
        CHECK(g.vendor == "amd" || g.vendor == "nvidia" || g.vendor == "intel" || g.vendor == "other");
        if (g.inUse) ++inUse;
    }
    CHECK(inUse == 1);
    CHECK(p.cpuThreads >= 1 && p.ramMb > 0 && !p.cpuName.empty());
    CHECK(!p.capturedAt.empty() && p.capturedAt.back() == 'Z');
    CHECK(p.diskReadMBps == 0); // sem pasta de media nao se mede o disco
    if (p.hwProbeOk) {
        bool h264 = false;
        for (const auto& c : p.hwDecode) {
            CHECK(c.maxWidth > 0 && c.maxHeight > 0);
            if (c.codec == "h264") h264 = true;
        }
        CHECK(h264); // qualquer placa de hoje descodifica H.264
    } else {
        CHECK(p.hwDecode.empty()); // sondagem falhou: nada e dado como suportado
    }
    std::printf("maquina: %s | %s, %d threads, %d MB RAM | driver %s\n", p.gpus.empty() ? "?" : p.gpus[0].name.c_str(),
                p.cpuName.c_str(), p.cpuThreads, p.ramMb, p.driver.c_str());
    for (const auto& c : p.hwDecode)
        std::printf("  hardware: %s %dbit %s ate %dx%d\n", c.codec.c_str(), c.bitDepth, c.chroma.c_str(), c.maxWidth,
                    c.maxHeight);

    // Ida e volta em JSON.
    const MachineProfile q = machineProfileFromJson(machineProfileToJson(p));
    CHECK(q.gpus.size() == p.gpus.size() && q.hwDecode.size() == p.hwDecode.size());
    CHECK(q.cpuName == p.cpuName && q.ramMb == p.ramMb && q.hwProbeOk == p.hwProbeOk);

    // Disco: mede numa pasta e nao deixa o ficheiro de teste para tras.
    const fs::path dir = fs::temp_directory_path() / "smartplayer_probe_disk";
    std::error_code ec;
    fs::create_directories(dir, ec);
    ProbeOptions o;
    o.mediaDir = dir;
    const auto t0 = std::chrono::steady_clock::now();
    const MachineProfile d = probeMachine(o);
    CHECK(d.diskReadMBps > 0);
    CHECK(secondsSince(t0) < 25.0);
    std::size_t left = 0;
    for (const auto& e : fs::directory_iterator(dir, ec)) {
        (void)e;
        ++left;
    }
    CHECK(left == 0);
    std::printf("disco (temp): %.0f MB/s em %.1f s\n", d.diskReadMBps, secondsSince(t0));

    // Pasta que nao existe: nao rebenta, so fica "nao medido".
    ProbeOptions bad;
    bad.mediaDir = dir / "nao" / "existe";
    CHECK(probeMachine(bad).diskReadMBps == 0);
    fs::remove_all(dir, ec);
}
#endif

// ---------------------------------------------------------------- Otimizar video (fase D)
namespace {
fs::path optTemp(const char* name) {
    const fs::path d = fs::temp_directory_path() / (std::string("smartplayer_opt_") + name);
    std::error_code ec;
    fs::remove_all(d, ec);
    fs::create_directories(d, ec);
    return d;
}
std::size_t filesIn(const fs::path& d) {
    std::error_code ec;
    std::size_t n = 0;
    if (!fs::exists(d, ec)) return 0;
    for (const auto& e : fs::directory_iterator(d, ec)) {
        (void)e;
        ++n;
    }
    return n;
}
OptimizeJob makeJob(const std::string& src, const fs::path& out, OptTarget t) {
    OptimizeJob j;
    j.sourcePath = src;
    j.outDir = out;
    j.target = t;
    j.threads = 2;
    j.toolVersion = "test";
    j.machineKey = "test|4";
    return j;
}
OptimizeResult runJob(const OptimizeJob& j, std::vector<double>* prog = nullptr) {
    std::atomic<bool> cancel(false);
    return runOptimize(j, [prog](double f) { if (prog) prog->push_back(f); }, cancel);
}
// Erro medio absoluto por canal na zona comum (RGB; com alfa se pedido).
double meanError(const RgbaImage& a, const RgbaImage& b, bool alpha) {
    const int w = std::min(a.width, b.width), h = std::min(a.height, b.height);
    if (w <= 0 || h <= 0) return 1e9;
    double sum = 0;
    long n = 0;
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x)
            for (int c = 0; c < (alpha ? 4 : 3); ++c) {
                const int va = a.rgba[(static_cast<std::size_t>(y) * a.width + x) * 4 + c];
                const int vb = b.rgba[(static_cast<std::size_t>(y) * b.width + x) * 4 + c];
                sum += std::abs(va - vb);
                ++n;
            }
    return sum / static_cast<double>(n);
}
std::string lower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}
} // namespace

void testOptimizeRun() {
    std::error_code ec;
    // --- H.264 -> HAP
    if (have("h264_hd.mp4")) {
        const fs::path dir = optTemp("hap");
        const std::string src = fx("h264_hd.mp4");
        std::vector<double> prog;
        OptimizeResult r = runJob(makeJob(src, dir, OptTarget::Hap), &prog);
        if (!r.ok) std::printf("  erro: %s\n", r.error.c_str());
        CHECK(r.ok && !r.cancelled && !r.reused);
        CHECK(r.outputFile.extension() == ".mov" && fs::exists(r.outputFile, ec));
        CHECK(r.outWidth == 640 && r.outHeight == 360);
        const std::string o = utf8(r.outputFile);
        const MediaFileInfo in = analyzeFile(src);
        const MediaFileInfo out = analyzeFile(o);
        CHECK(out.ok && out.codec == "hap" && out.hapVariant == "hap" && out.width == 640 && out.height == 360);
        CHECK(std::abs(out.durationSec - in.durationSec) < 0.15);
        CHECK(!out.variableFps && std::abs(out.fpsAverage - in.fpsAverage) < 0.5);
        CHECK(r.identity.target == "hap" && r.identity.machineKey == "test|4" && r.identity.toolVersion == "test");
        CHECK(r.identity.outputSize == fs::file_size(r.outputFile, ec));
        CHECK(resolveOptimized(src, o) == OptimizedUse::Use);
        CHECK(filesIn(dir) == 2); // o ficheiro e a identidade; nada de .part
        CHECK(!prog.empty() && prog.back() == 1.0);
        bool mono = true;
        for (std::size_t i = 1; i < prog.size(); ++i) mono = mono && prog[i] >= prog[i - 1];
        CHECK(mono);
        RgbaImage a, b;
        CHECK(decodeFrameRgba(src, 5, a) && decodeFrameRgba(o, 5, b));
        CHECK(a.width == b.width && a.height == b.height);
        const double err = meanError(a, b, false);
        std::printf("erro medio HAP vs H.264: %.2f/255\n", err);
        CHECK(err < 12.0);
        // Segunda chamada: o resultado valido e reutilizado, nada se reescreve.
        const auto t1 = fs::last_write_time(r.outputFile, ec);
        const OptimizeResult r2 = runJob(makeJob(src, dir, OptTarget::Hap));
        CHECK(r2.ok && r2.reused && r2.outputFile == r.outputFile && fs::last_write_time(r.outputFile, ec) == t1);
        // Frame fora do ficheiro e lixo: falha sem lancar.
        RgbaImage none;
        CHECK(!decodeFrameRgba(o, 5000, none));
        CHECK(!decodeFrameRgba(utf8(dir / "nao_existe.mov"), 0, none));
        fs::remove_all(dir, ec);

        // --- sem espaco: erro claro e nada criado
        const fs::path dir2 = optTemp("space");
        std::atomic<bool> noCancel(false);
        const OptimizeResult sp = runOptimize(makeJob(src, dir2, OptTarget::Hap), [](double) {}, noCancel, 1024);
        CHECK(!sp.ok && !sp.cancelled && lower(sp.error).find("space") != std::string::npos);
        CHECK(filesIn(dir2) == 0);

        // --- cancelar antes de comecar e a meio: nada fica para tras
        const fs::path dir3 = optTemp("cancel");
        std::atomic<bool> pre(true);
        const OptimizeResult c0 = runOptimize(makeJob(src, dir3, OptTarget::Hap), [](double) {}, pre);
        CHECK(!c0.ok && c0.cancelled && filesIn(dir3) == 0);
        std::atomic<bool> mid(false);
        const OptimizeResult c1 = runOptimize(makeJob(src, dir3, OptTarget::Hap), [&mid](double f) { if (f > 0.0) mid = true; }, mid);
        CHECK(!c1.ok && c1.cancelled && filesIn(dir3) == 0);

        // --- HAP Q
        const fs::path dir4 = optTemp("hapq");
        const OptimizeResult q = runJob(makeJob(src, dir4, OptTarget::HapQ));
        if (!q.ok) std::printf("  erro: %s\n", q.error.c_str());
        CHECK(q.ok && analyzeFile(utf8(q.outputFile)).hapVariant == "hap_q");

        // --- H.264 so com frames chave
        const fs::path dir5 = optTemp("intra");
        const OptimizeResult h = runJob(makeJob(src, dir5, OptTarget::H264Intra));
        if (!h.ok && lower(h.error).find("encoder") != std::string::npos) {
            std::printf("sem codificador H.264 utilizavel: %s\n", h.error.c_str());
            CHECK(filesIn(dir5) == 0);
        } else {
            if (!h.ok) std::printf("  erro: %s\n", h.error.c_str());
            CHECK(h.ok);
            const MediaFileInfo hi = analyzeFile(utf8(h.outputFile));
            CHECK(hi.ok && hi.codec == "h264" && hi.intraOnly && hi.width == 640 && hi.height == 360);
            CHECK(hi.bitDepth == 8 && hi.chroma == "420");
            RgbaImage c;
            CHECK(decodeFrameRgba(utf8(h.outputFile), 5, c));
            const double he = meanError(a, c, false);
            std::printf("erro medio H.264 intra vs H.264: %.2f/255\n", he);
            CHECK(he < 16.0);
        }
        fs::remove_all(dir2, ec);
        fs::remove_all(dir3, ec);
        fs::remove_all(dir4, ec);
        fs::remove_all(dir5, ec);
    }

    // --- alfa: HAP Alpha mantem a transparencia; os alvos sem alfa recusam em vez de a perder
    if (have("prores4444_halfalpha.mov")) {
        const std::string src = fx("prores4444_halfalpha.mov");
        const MediaFileInfo in = analyzeFile(src);
        CHECK(in.ok && in.hasAlpha);
        RgbaImage s;
        CHECK(decodeFrameRgba(src, 3, s));
        CHECK(s.width == 64 && s.rgba[(32 * 64 + 8) * 4 + 3] < 8 && s.rgba[(32 * 64 + 56) * 4 + 3] > 247);
        const fs::path dir = optTemp("alpha");
        const OptimizeResult r = runJob(makeJob(src, dir, OptTarget::HapAlpha));
        if (!r.ok) std::printf("  erro: %s\n", r.error.c_str());
        CHECK(r.ok && analyzeFile(utf8(r.outputFile)).hapVariant == "hap_alpha");
        RgbaImage d;
        CHECK(decodeFrameRgba(utf8(r.outputFile), 3, d));
        CHECK(d.width == 64 && d.height == 64);
        CHECK(d.rgba[(32 * 64 + 8) * 4 + 3] < 32 && d.rgba[(32 * 64 + 56) * 4 + 3] > 223);
        for (const OptTarget t : {OptTarget::Hap, OptTarget::HapQ, OptTarget::H264Intra}) {
            const fs::path bad = optTemp("alphalost");
            const OptimizeResult n = runJob(makeJob(src, bad, t));
            CHECK(!n.ok && !n.cancelled && lower(n.error).find("alpha") != std::string::npos);
            CHECK(filesIn(bad) == 0);
            fs::remove_all(bad, ec);
        }
        fs::remove_all(dir, ec);
    }

    // --- fps variavel passa a constante (o medio)
    if (have("vfr.mp4")) {
        const std::string src = fx("vfr.mp4");
        const MediaFileInfo in = analyzeFile(src);
        const fs::path dir = optTemp("vfr");
        const OptimizeResult r = runJob(makeJob(src, dir, OptTarget::Hap));
        if (!r.ok) std::printf("  erro: %s\n", r.error.c_str());
        const MediaFileInfo out = analyzeFile(utf8(r.outputFile));
        CHECK(in.variableFps && r.ok && out.ok && !out.variableFps);
        CHECK(std::abs(out.fpsAverage - in.fpsAverage) < 0.5 && std::abs(out.durationSec - in.durationSec) < 0.1);
        fs::remove_all(dir, ec);
    }

    // --- dimensoes que o HAP nao aceita (62x34): preenche por replicacao ate 64x36, sem deformar
    if (have("odd_62x34.mp4")) {
        const std::string src = fx("odd_62x34.mp4");
        const fs::path dir = optTemp("odd");
        const OptimizeResult r = runJob(makeJob(src, dir, OptTarget::Hap));
        if (!r.ok) std::printf("  erro: %s\n", r.error.c_str());
        CHECK(r.ok && r.outWidth == 64 && r.outHeight == 36);
        const MediaFileInfo out = analyzeFile(utf8(r.outputFile));
        CHECK(out.width == 64 && out.height == 36);
        RgbaImage a, b;
        CHECK(decodeFrameRgba(src, 2, a) && decodeFrameRgba(utf8(r.outputFile), 2, b));
        CHECK(a.width == 62 && a.height == 34 && b.width == 64 && b.height == 36);
        const double err = meanError(a, b, false); // so a zona comum 62x34: nada esticado nem deslocado
        std::printf("erro medio 62x34 -> 64x36: %.2f/255\n", err);
        CHECK(err < 12.0);
        fs::remove_all(dir, ec);
    }

    // --- audio: AAC copia-se; o que o .mov nao aceita (Opus) passa a PCM 16 bit; sem audio fica sem audio
    if (have("av_aac.mp4") && have("av_opus.mkv")) {
        const fs::path dir = optTemp("audio");
        const std::string aac = fx("av_aac.mp4");
        const OptimizeResult r = runJob(makeJob(aac, dir, OptTarget::Hap));
        if (!r.ok) std::printf("  erro: %s\n", r.error.c_str());
        const MediaFileInfo ia = analyzeFile(aac);
        const MediaFileInfo oa = analyzeFile(utf8(r.outputFile));
        CHECK(r.ok && oa.audioStreams == 1 && oa.audioCodec == "aac" && std::abs(oa.durationSec - ia.durationSec) < 0.15);
        const std::string opus = fx("av_opus.mkv");
        const OptimizeResult p = runJob(makeJob(opus, dir, OptTarget::Hap));
        if (!p.ok) std::printf("  erro: %s\n", p.error.c_str());
        const MediaFileInfo io = analyzeFile(opus);
        const MediaFileInfo op = analyzeFile(utf8(p.outputFile));
        CHECK(p.ok && io.audioCodec == "opus" && op.audioStreams == 1 && op.audioCodec == "pcm_s16le");
        CHECK(std::abs(op.durationSec - io.durationSec) < 0.15);
        fs::remove_all(dir, ec);
    }

    // --- fontes impossiveis: erro claro, sem excecoes e sem ficheiros
    {
        const fs::path dir = optTemp("bad");
        const fs::path junk = dir / "lixo.mp4";
        {
            std::ofstream f(junk, std::ios::binary);
            for (int i = 0; i < 5000; ++i) f.put(static_cast<char>((i * 31 + 7) & 0xFF));
        }
        const fs::path out = dir / "out";
        const OptimizeResult g = runJob(makeJob(utf8(junk), out, OptTarget::Hap));
        CHECK(!g.ok && !g.cancelled && !g.error.empty() && filesIn(out) == 0);
        const OptimizeResult m = runJob(makeJob(utf8(dir / "nao_existe.mp4"), out, OptTarget::Hap));
        CHECK(!m.ok && !m.error.empty() && filesIn(out) == 0);
        if (have("still.png")) {
            const OptimizeResult s = runJob(makeJob(fx("still.png"), out, OptTarget::Hap));
            CHECK(!s.ok && !s.error.empty() && filesIn(out) == 0);
        }
        if (have("h264.mp4")) {
            const OptimizeResult n = runJob(makeJob(fx("h264.mp4"), out, OptTarget::None));
            CHECK(!n.ok && !n.error.empty() && filesIn(out) == 0);
        }
        fs::remove_all(dir, ec);
    }
}

#ifdef SMARTPLAYER_OPTIMIZER_EXE
// ---------------------------------------------------------------- Processo smartplayer-optimizer (fase D)
namespace {
struct ProcOut {
    int code = -1;
    bool timedOut = false;
    std::vector<nlohmann::json> events; // uma linha JSON por evento
};

ProcOut runOptimizerExe(const std::vector<std::string>& args) {
    ProcOut r;
    std::wstring cmd = L"\"" + fs::path(SMARTPLAYER_OPTIMIZER_EXE).wstring() + L"\"";
    for (const auto& a : args) cmd += L" \"" + fs::path(std::u8string(a.begin(), a.end())).wstring() + L"\"";
    SECURITY_ATTRIBUTES sa{};
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;
    HANDLE rd = nullptr, wr = nullptr;
    if (!CreatePipe(&rd, &wr, &sa, 1 << 20)) return r;
    SetHandleInformation(rd, HANDLE_FLAG_INHERIT, 0);
    HANDLE nul = CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa, OPEN_EXISTING, 0, nullptr);
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdInput = nul;
    si.hStdOutput = wr;
    si.hStdError = wr;
    PROCESS_INFORMATION pi{};
    const BOOL ok = CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi);
    CloseHandle(wr);
    if (nul != INVALID_HANDLE_VALUE) CloseHandle(nul);
    if (!ok) {
        CloseHandle(rd);
        return r;
    }
    if (WaitForSingleObject(pi.hProcess, 90000) != WAIT_OBJECT_0) {
        r.timedOut = true;
        TerminateProcess(pi.hProcess, 99);
        WaitForSingleObject(pi.hProcess, 5000);
    }
    DWORD code = 0;
    GetExitCodeProcess(pi.hProcess, &code);
    r.code = static_cast<int>(code);
    std::string text;
    char buf[4096];
    DWORD got = 0;
    while (ReadFile(rd, buf, sizeof(buf), &got, nullptr) && got > 0) text.append(buf, got);
    CloseHandle(rd);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    std::size_t start = 0;
    while (start < text.size()) {
        std::size_t end = text.find('\n', start);
        if (end == std::string::npos) end = text.size();
        std::string line = text.substr(start, end - start);
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
        if (!line.empty()) {
            const nlohmann::json j = nlohmann::json::parse(line, nullptr, false);
            if (!j.is_discarded()) r.events.push_back(j);
        }
        start = end + 1;
    }
    return r;
}

std::string evName(const nlohmann::json& j) { return j.is_object() && j.contains("event") && j["event"].is_string() ? j["event"].get<std::string>() : ""; }
std::string lastEvent(const ProcOut& p) { return p.events.empty() ? "" : evName(p.events.back()); }

// Aponta o %LOCALAPPDATA% deste processo (e dos filhos) para uma pasta de teste e repoe no fim.
struct DataDirGuard {
    std::wstring old;
    bool had = false;
    explicit DataDirGuard(const fs::path& dir) {
        wchar_t* v = nullptr;
        std::size_t n = 0;
        if (_wdupenv_s(&v, &n, L"LOCALAPPDATA") == 0 && v) {
            old = v;
            had = true;
            std::free(v);
        }
        _wputenv_s(L"LOCALAPPDATA", dir.wstring().c_str());
    }
    ~DataDirGuard() { _wputenv_s(L"LOCALAPPDATA", had ? old.c_str() : L""); }
};
} // namespace

void testOptimizerExe() {
    if (!have("h264_hd.mp4")) return;
    std::error_code ec;
    const fs::path data = optTemp("exe_data");
    DataDirGuard guard(data);
    const std::string src = fx("h264_hd.mp4");

    // Conversao normal: started ... progress ... done; o ficheiro existe e abre.
    const fs::path out1 = optTemp("exe_out1");
    ProcOut a = runOptimizerExe({"--source", src, "--out-dir", utf8(out1), "--target", "hap"});
    CHECK(!a.timedOut && a.code == 0);
    CHECK(a.events.size() >= 2 && evName(a.events.front()) == "started" && lastEvent(a) == "done");
    if (!a.events.empty() && lastEvent(a) == "done") {
        const nlohmann::json& d = a.events.back();
        const std::string o = d.value("output", "");
        CHECK(!o.empty() && fs::exists(fs::path(std::u8string(o.begin(), o.end())), ec));
        CHECK(analyzeFile(o).codec == "hap" && d.value("reused", true) == false);
        double last = 0;
        bool mono = true;
        for (const auto& e : a.events)
            if (evName(e) == "progress") {
                const double f = e.value("fraction", -1.0);
                mono = mono && f >= last && f <= 1.0;
                last = f;
            }
        CHECK(mono);
    }
    // A segunda vez reutiliza o resultado.
    ProcOut b = runOptimizerExe({"--source", src, "--out-dir", utf8(out1), "--target", "hap"});
    CHECK(b.code == 0 && lastEvent(b) == "done" && b.events.back().value("reused", false) == true);

    // Argumentos errados: sai 3 com um evento "error" legivel; nada fica escrito.
    const fs::path out2 = optTemp("exe_out2");
    ProcOut c = runOptimizerExe({"--source", src, "--out-dir", utf8(out2), "--target", "banana"});
    CHECK(c.code == 3 && lastEvent(c) == "error" && filesIn(out2) == 0);
    ProcOut d = runOptimizerExe({});
    CHECK(d.code == 3 && lastEvent(d) == "error");
    ProcOut e = runOptimizerExe({"--source", utf8(data / "nao_existe.mp4"), "--out-dir", utf8(out2), "--target", "hap"});
    CHECK(e.code == 3 && lastEvent(e) == "error" && filesIn(out2) == 0);

    // Show Mode com o motor vivo (estado escrito agora): recusa, sai 2, nada escrito. Com --force ou com
    // o estado velho (motor parado) converte.
    ShowState st;
    st.showMode = true;
    CHECK(saveShowState(st));
    const fs::path out3 = optTemp("exe_out3");
    ProcOut f = runOptimizerExe({"--source", src, "--out-dir", utf8(out3), "--target", "hap"});
    CHECK(f.code == 2 && lastEvent(f) == "error" && f.events.back().value("code", "") == "show_mode" && filesIn(out3) == 0);
    ProcOut g = runOptimizerExe({"--source", src, "--out-dir", utf8(out3), "--target", "hap", "--force"});
    CHECK(g.code == 0 && lastEvent(g) == "done");
    const fs::path out4 = optTemp("exe_out4");
    fs::last_write_time(paths::showStateFile(), fs::file_time_type::clock::now() - std::chrono::seconds(60), ec);
    ProcOut h = runOptimizerExe({"--source", src, "--out-dir", utf8(out4), "--target", "hap"});
    CHECK(h.code == 0 && lastEvent(h) == "done");
    clearShowState();

    // Restos de uma conversao anterior (.part) apagam-se ao arrancar; caminhos com acentos funcionam.
    const fs::path out5 = optTemp("exe_out5");
    {
        std::ofstream orphan(out5 / "velho.hap.mov.part", std::ios::binary);
        orphan << "meio escrito";
    }
    const fs::path accented = fs::path(SMARTPLAYER_FIXTURES_DIR) / fs::path(u8"Jingle A\u00e7\u00e3o 01.mp4");
    if (fs::exists(accented, ec)) {
        ProcOut i = runOptimizerExe({"--source", utf8(accented), "--out-dir", utf8(out5), "--target", "hap"});
        CHECK(i.code == 0 && lastEvent(i) == "done");
        CHECK(!fs::exists(out5 / "velho.hap.mov.part", ec));
    }
    for (const fs::path& d2 : {data, out1, out2, out3, out4, out5}) fs::remove_all(d2, ec);
}
#endif

int main() {
    testAnalyzeFixtures();
    testAnalyzeBrokenFiles();
    testAnalyzeClientFiles();
    testDecodeTest();
    testCheckService();
    testOptimizeRun();
#ifdef SMARTPLAYER_OPTIMIZER_EXE
    testOptimizerExe();
#endif
#ifdef SMARTPLAYER_HAVE_WINUTIL
    testProbeMachine();
#endif
    std::printf("%d verificacoes, %d falhas\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
