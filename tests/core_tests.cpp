// Testes do núcleo. Sem framework: cada CHECK que falha é contado e o programa
// sai com código != 0 (o CTest/CI marca a build como falhada).

#include "smartplayer/core/api_codec.h"
#include "smartplayer/core/api_state.h"
#include "smartplayer/core/atomic_file.h"
#include "smartplayer/core/countdown.h"
#include "smartplayer/core/engine_config.h"
#include "smartplayer/core/loudness.h"
#include "smartplayer/core/media_model.h"
#include "smartplayer/core/mapping.h"
#include "smartplayer/core/cue_end.h"
#include "smartplayer/core/hap_format.h"
#include "smartplayer/core/hold_fade.h"
#include "smartplayer/core/meter.h"
#include "smartplayer/core/output_placement.h"
#include "smartplayer/core/outputs_overview.h"
#include "smartplayer/core/time_state.h"
#include "smartplayer/core/optimize_plan.h"
#include "smartplayer/core/optimize_rules.h"
#include "smartplayer/core/optimized_media.h"
#include "smartplayer/core/osc.h"
#include "smartplayer/core/pixel_format.h"
#include "smartplayer/core/playback_policy.h"
#include "smartplayer/core/paths.h"
#include "smartplayer/core/preview.h"
#include "smartplayer/core/project.h"
#include "smartplayer/core/protocol.h"
#include "smartplayer/core/show_state.h"
#include "smartplayer/core/snappy.h"
#include "smartplayer/core/autostart_task.h"
#include "smartplayer/core/startup.h"
#include "smartplayer/core/verdict.h"
#include "smartplayer/core/version.h"

#include <nlohmann/json.hpp>

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <random>
#include <set>
#include <string>
#include <vector>

namespace {
int g_failures = 0;
int g_checks = 0;
} // namespace

#define CHECK(cond)                                                                    \
    do {                                                                               \
        ++g_checks;                                                                    \
        if (!(cond)) {                                                                 \
            ++g_failures;                                                              \
            std::fprintf(stderr, "FALHOU %s:%d: %s\n", __FILE__, __LINE__, #cond);    \
        }                                                                              \
    } while (0)

using namespace smartplayer;

static void testFuzzNeverThrows() {
    // Lixo aleatório e projectos truncados: nunca podem rebentar.
    std::mt19937 rng(1234);
    const std::string valid = serializeProject(Project::makeDefault());
    for (int i = 0; i < 2000; ++i) {
        std::string s = valid.substr(0, rng() % (valid.size() + 1));
        for (int k = 0; k < 3 && !s.empty(); ++k) s[rng() % s.size()] = static_cast<char>(rng() % 256);
        (void)parseProject(s);
        (void)protocol::parseCommand(s);
        (void)protocol::parseResponse(s);
        ShowState st;
        (void)parseShowState(s, st);
    }
    CHECK(true);
}

static void testAtomicWrite() {
    namespace fs = std::filesystem;
    const fs::path dir = fs::temp_directory_path() / "smartplayer_test_atomic";
    fs::remove_all(dir);
    const fs::path f = dir / "projecto.smartplayer";
    CHECK(writeFileAtomic(f, "v1"));
    CHECK(writeFileAtomic(f, "v2"));
    auto r = readFileLimited(f);
    CHECK(r && *r == "v2");
    auto bak = readFileLimited(fs::path(f) += ".bak");
    CHECK(bak && *bak == "v1");
    CHECK(!fs::exists(fs::path(f) += ".tmp"));
    CHECK(!readFileLimited(f, 1)); // limite de tamanho respeitado
    fs::remove_all(dir);
}

static void testVersion() {
    auto v = parseVersion("v1.2.3");
    CHECK(v && v->major == 1 && v->minor == 2 && v->patch == 3);
    CHECK(parseVersion("0.1")->toString() == "0.1.0");
    CHECK(parseVersion("2.0.0-beta.1") && parseVersion("2.0.0-beta.1")->major == 2);
    CHECK(!parseVersion(""));
    CHECK(!parseVersion("v"));
    CHECK(!parseVersion("1.2.3.4"));
    CHECK(!parseVersion("1..2"));
    CHECK(!parseVersion("1.2."));
    CHECK(!parseVersion("abc"));
    CHECK(!parseVersion("99999999999"));
    CHECK(isNewerVersion("v0.2.0", "0.1.9"));
    CHECK(isNewerVersion("0.10.0", "0.9.0")); // numérico, não alfabético
    CHECK(isNewerVersion("1.0.0", "0.99.99"));
    CHECK(!isNewerVersion("0.1.0", "0.1.0"));
    CHECK(!isNewerVersion("0.0.9", "0.1.0"));
    CHECK(!isNewerVersion("lixo", "0.1.0"));
}

static bool near(double a, double b, double eps = 1e-6) { return std::abs(a - b) < eps; }

static void testMapping() {
    OutputMapping m;
    m.resetMesh();
    // Sem warp: identidade.
    auto p = warpPoint(m, 0.25, 0.75);
    CHECK(near(p.x, 0.25) && near(p.y, 0.75));
    // Perspetiva: os cantos vão exatamente para onde foram arrastados.
    m.mode = WarpMode::Perspective;
    m.corners = {{{0.1, 0.05}, {0.95, 0.0}, {0.9, 1.0}, {0.0, 0.92}}};
    const double us[4] = {0, 1, 1, 0}, vs[4] = {0, 0, 1, 1};
    for (int k = 0; k < 4; ++k) {
        auto c = warpPoint(m, us[k], vs[k]);
        CHECK(near(c.x, m.corners[static_cast<std::size_t>(k)].x) && near(c.y, m.corners[static_cast<std::size_t>(k)].y));
    }
    // Inverso da perspetiva.
    auto mid = warpPoint(m, 0.3, 0.6);
    WarpPoint back;
    CHECK(unwarpPerspective(m, mid, back) && near(back.x, 0.3, 1e-9) && near(back.y, 0.6, 1e-9));
    // Malha regular = identidade (com Catmull-Rom e pontos-fantasma).
    OutputMapping g;
    g.mode = WarpMode::Mesh;
    g.meshCols = 4;
    g.meshRows = 3;
    g.resetMesh();
    for (double u : {0.0, 0.13, 0.5, 0.77, 1.0})
        for (double v : {0.0, 0.31, 0.5, 1.0}) {
            auto q = warpPoint(g, u, v);
            CHECK(near(q.x, u, 1e-9) && near(q.y, v, 1e-9));
        }
    // Mover um ponto da malha desloca a imagem perto dele (e passa exatamente nele).
    g.mesh[static_cast<std::size_t>(1 * 5 + 2)] = {0.55, 0.40};
    auto moved = warpPoint(g, 2.0 / 4.0, 1.0 / 3.0);
    CHECK(near(moved.x, 0.55, 1e-9) && near(moved.y, 0.40, 1e-9));
    // Soft-edge: 1 fora da zona, 0 na borda, sobreposição soma ~1 em linear.
    OutputMapping b;
    b.blendRight = 100;
    CHECK(near(softEdgeFactor(b, 0.5, 0.5, 1000, 500), 1.0));
    CHECK(near(softEdgeFactor(b, 1.0, 0.5, 1000, 500), 0.0));
    const double a1 = std::pow(softEdgeFactor(b, 0.95, 0.5, 1000, 500), b.blendGamma);
    OutputMapping b2;
    b2.blendLeft = 100;
    const double a2 = std::pow(softEdgeFactor(b2, 0.05, 0.5, 1000, 500), b2.blendGamma);
    CHECK(near(a1 + a2, 1.0, 1e-6));
    // Malha de triângulos.
    CHECK(buildWarpGrid(g, 8).size() == 8u * 8u * 6u);
    // Layout 3x1 de 1920x1080 com 200 px de sobreposição.
    int cw = 0, ch = 0;
    auto cells = computeLayout(3, 1, 1920, 1080, 200, 0, cw, ch);
    CHECK(cw == 3 * 1920 - 2 * 200 && ch == 1080 && cells.size() == 3);
    if (cells.size() == 3) {
        CHECK(cells[1].mapping.srcX == 1720 && cells[1].mapping.blendLeft == 200 && cells[1].mapping.blendRight == 200);
        CHECK(cells[0].mapping.blendLeft == 0 && cells[2].mapping.blendRight == 0);
    }
    // Valores absurdos são corrigidos.
    OutputMapping bad;
    bad.meshCols = 99;
    bad.brightness = 50;
    bad.blendGamma = 0;
    bad.mesh = {{1, 2}};
    bad.sanitize();
    CHECK(bad.meshCols == kMaxMeshDivisions && bad.brightness == 2.0 && bad.blendGamma == 1.0 && bad.meshIsValid());

}

static void testLayerProps() {
    LayerProps p;
    p.fit = FitMode::Fill;
    p.flipH = true;
    p.cornerPin[2] = {12.5, -4};
    p.brightness = 0.2;
    p.contrast = 1.4;
    p.saturation = 0;
    p.gamma = 1.8;
    p.hue = 90;
    p.invert = true;
    p.cropLeft = 0.1;
    p.cropBottom = 0.25;
    p.feather = 0.05;
    // Valores absurdos
    LayerProps bad;
    bad.contrast = 99;
    bad.cropLeft = -1;
    bad.feather = 3;
    bad.clamp();
    CHECK(bad.contrast == 3.0 && bad.cropLeft == 0.0 && bad.feather == 0.5);

    // Ajustes: media 4:3 em canvas 16:9.
    LayerProps f;
    auto q = computeLayerQuad(f, 1440, 1080, 1920, 1080);
    CHECK(q.halfW == 720 && q.halfH == 540);
    f.fit = FitMode::Fill;
    q = computeLayerQuad(f, 1440, 1080, 1920, 1080);
    CHECK(q.halfW == 960 && q.halfH == 720);
    f.fit = FitMode::Stretch;
    q = computeLayerQuad(f, 1440, 1080, 1920, 1080);
    CHECK(q.halfW == 960 && q.halfH == 540);
    f.fit = FitMode::Native;
    q = computeLayerQuad(f, 640, 360, 1920, 1080);
    CHECK(q.halfW == 320 && q.halfH == 180);
    // Cantos com corner pin.
    LayerProps g;
    g.fit = FitMode::Stretch;
    g.cornerPin[1] = {10, 20};
    auto cs = computeLayerCorners(g, 100, 100, 1920, 1080);
    CHECK(near(cs[0].x, 0) && near(cs[0].y, 0) && near(cs[1].x, 1930) && near(cs[1].y, 20) && near(cs[2].x, 1920) &&
          near(cs[3].y, 1080));
}

static void testQuadAndPreview() {
    // Media 4:3 num canvas 16:9 => encaixa pela altura.
    LayerProps p;
    auto q = computeLayerQuad(p, 1440, 1080, 1920, 1080);
    CHECK(q.cx == 960.0 && q.cy == 540.0 && q.halfW == 720.0 && q.halfH == 540.0);
    p.scale = 0.5;
    p.posX = 100;
    q = computeLayerQuad(p, 1440, 1080, 1920, 1080);
    CHECK(q.cx == 1060.0 && q.halfW == 360.0);
    int w = 0, h = 0;
    previewSizeFor(1920, 1080, w, h);
    CHECK(w == 960 && h == 540);
    previewSizeFor(1080, 1920, w, h);
    CHECK(h == 540 && w < 960);
    previewSizeFor(640, 360, w, h);
    CHECK(w == 640 && h == 360);
}

static Cue makeCue(const std::string& path) {
    Cue q;
    q.path = path;
    return q;
}

static void testProject() {
    Project p = Project::makeDefault();
    p.name = "Gala ação";
    p.loopPlaylist = true;
    Cue a = makeCue("C:/v/Abertura.mp4");
    a.id = p.newCueId();
    a.label = "INTRO";
    a.color = "red";
    a.notes = "entrada do apresentador";
    a.thumbTime = 12.25;
    a.inPoint = 1.5;
    a.outPoint = 21.5;
    a.speed = 2.0;
    a.playCount = 3;
    a.pauseAtStart = true;
    a.fadeIn = 0.5;
    a.fadeOut = 1.0;
    a.crossfade = 2.0;
    a.volumeDb = -3.0;
    a.loudness = -20.0;
    a.peakDb = -6.0;
    a.fit = FitMode::Fill;
    a.scale = 1.2;
    a.posX = 10;
    p.cues.push_back(a);
    Cue b = makeCue("C:/v/Break.mov");
    b.id = p.newCueId();
    b.playCount = 0;
    b.pauseAtEnd = true;
    b.muted = true;
    b.gotoCue = a.id;
    p.cues.push_back(b);
    CHECK(a.id == "Q1" && b.id == "Q2");

    auto r = parseProject(serializeProject(p));
    CHECK(r.project && r.warnings.empty());
    if (!r.project) return;
    const Project& q = *r.project;
    CHECK(q.name == p.name && q.loopPlaylist && q.cues.size() == 2 && q.outputs.size() == 1);
    const Cue& x = q.cues[0];
    CHECK(x.id == "Q1" && x.label == "INTRO" && x.color == "red" && x.notes == a.notes);
    CHECK(x.thumbTime && *x.thumbTime == 12.25 && !q.cues[1].thumbTime);
    CHECK(x.inPoint == 1.5 && x.outPoint == 21.5 && x.speed == 2.0 && x.playCount == 3);
    CHECK(x.pauseAtStart && !x.pauseAtEnd && x.fadeIn == 0.5 && x.fadeOut == 1.0 && x.crossfade == 2.0);
    CHECK(x.volumeDb == -3.0 && x.loudness && *x.loudness == -20.0 && x.peakDb && *x.peakDb == -6.0);
    CHECK(x.fit == FitMode::Fill && x.scale == 1.2 && x.posX == 10);
    CHECK(q.cues[1].playCount == 0 && q.cues[1].pauseAtEnd && q.cues[1].muted && q.cues[1].gotoCue == "Q1");
    CHECK(x.displayName() == "Abertura.mp4");

    // Tempos: trim + velocidade + repetições.
    CHECK(x.effectiveOut(30.0) == 21.5);
    CHECK(x.passSeconds(30.0) == 10.0);
    CHECK(x.totalSeconds(30.0) == 30.0);
    CHECK(q.cues[1].totalSeconds(10.0) == 0.0); // infinito
    Cue t = makeCue("x");
    t.outPoint = 50.0;
    CHECK(t.effectiveOut(30.0) == 30.0); // out depois do fim do ficheiro: até ao fim
    CHECK(t.passSeconds(0.0) == 50.0);    // duração desconhecida: usa o out

    // Sequência e "ir para".
    CHECK(q.nextCue(-1) == 0 && q.nextCue(0) == 1 && q.nextCue(1) == 0);
    Project s = q;
    s.cues[1].gotoCue.clear();
    s.loopPlaylist = false;
    CHECK(s.nextCue(1) == -1);
    s.loopPlaylist = true;
    CHECK(s.nextCue(1) == 0);
    CHECK(Project().nextCue(0) == -1);

    // Normalização: -20 LUFS para alvo -16 = +4 dB, mas o pico (-6) só deixa +5.
    CHECK(std::abs(x.gainDb(-16.0) - (-3.0 + 4.0)) < 1e-9);
    CHECK(std::abs(normalizationGainDb(-30.0, -3.0, -16.0) - 2.0) < 1e-9); // limitado pelo pico
    CHECK(normalizationGainDb(-80.0, std::nullopt, -16.0) == 0.0);         // silêncio
    CHECK(normalizationGainDb(-60.0, std::nullopt, -16.0) == 20.0);        // máximo +20
    Cue off = x;
    off.normalize = false;
    CHECK(off.gainDb(-16.0) == -3.0);
}

static void testProjectTolerance() {
    const std::string bad = R"({
      "format":"smartplayer-project","version":2,"width":999999,"height":"x",
      "cues":[{"id":"Q1","path":"a.mp4","in":-5,"out":3,"speed":99,"playCount":-2,"fadeIn":1e9,
               "volumeDb":80,"color":"azul","goto":"QX","loudness":"alto","scale":0,"thumb":-3},
              {"id":"Q1","path":"b.mp4"},{"path":""},5,
              {"path":"c.mp4","out":0.01}],
      "outputs":[{"id":"O1","monitor":-5},{"id":"O1"}]
    })";
    const auto r = parseProject(bad);
    CHECK(r.project.has_value());
    if (!r.project) return;
    const Project& p = *r.project;
    CHECK(p.width == kMaxCanvasSize && p.height == 1080);
    CHECK(p.cues.size() == 3);
    const Cue& a = p.cues[0];
    CHECK(a.inPoint == 0.0 && a.outPoint == 3.0 && a.speed == 4.0 && a.playCount == 0 && a.fadeIn == 60.0);
    CHECK(a.volumeDb == 12.0 && a.color.empty() && a.gotoCue.empty() && !a.loudness && a.scale == 0.01 && !a.thumbTime);
    CHECK(p.cues[1].id != "Q1" && !p.cues[1].id.empty()); // id repetido recebe um novo
    CHECK(p.cues[2].outPoint == 0.0);                      // trim minúsculo anulado
    CHECK(p.outputs.size() == 1 && p.outputs[0].monitor == 0);
    CHECK(!r.warnings.empty());
    CHECK(!parseProject("{}").project);
    CHECK(!parseProject("lixo").project);

    // Projecto gravado na 0.8.0 (formato 3, CUEPLAYER): abre sem avisos e as cues ficam.
    auto v3 = parseProject(R"({"format":"smartplayer-project","version":3,"cues":[{"id":"Q1","path":"a.mp4"}],
        "compositions":[{"id":"comp1","layers":[]}],"outputs":[{"id":"O1","slices":[{"id":"S1"}]}]})");
    CHECK(v3.project && v3.project->cues.size() == 1 && v3.project->outputs.size() == 1);
    CHECK(v3.warnings.empty());
    auto future = parseProject(R"({"format":"smartplayer-project","version":9,"cues":[]})");
    CHECK(future.project && !future.warnings.empty());

    // Projecto antigo (0.6): cada media passa a uma cue.
    auto old = parseProject(R"({"format":"smartplayer-project","version":1,"canvases":[{"id":"C1","width":1280,"height":720}],
        "media":[{"id":"m1","path":"a.mp4","loopMode":"infinite"},{"id":"m2","path":"b.mov","loopMode":"once-freeze"}],
        "outputs":[{"id":"O1","type":"ndi"}]})");
    CHECK(old.project && old.project->cues.size() == 2 && old.project->width == 1280);
    if (old.project && old.project->cues.size() == 2) {
        CHECK(old.project->cues[0].playCount == 0 && old.project->cues[1].playCount == 1);
        CHECK(old.project->outputs.size() == 1 && old.project->outputs[0].type == OutputType::Ndi);
    }
}

static void testProtocol() {
    using namespace smartplayer::protocol;
    auto play = parseCommand(R"({"cmd":"play","cue":3,"paused":true})");
    CHECK(play.command && play.command->type == CommandType::Play && play.command->cue == 3 && play.command->paused &&
          !play.command->cut);
    CHECK(!parseCommand(R"({"cmd":"play"})").command);
    CHECK(!parseCommand(R"({"cmd":"play","cue":-1})").command);
    CHECK(!parseCommand(R"({"cmd":"transport","action":"fly"})").command);
    CHECK(!parseCommand(R"({"cmd":"seek"})").command);
    CHECK(!parseCommand("nada").command);
    CHECK(!parseCommand(R"({"cmd":"explodir"})").command);
    auto neg = parseCommand(R"({"cmd":"seek","time":-4})");
    CHECK(neg.command && neg.command->time == 0.0);

    // estado seguro (F30): retomar ou descartar o show interrompido
    auto rs = parseCommand(R"({"cmd":"resume_show"})");
    CHECK(rs.command && rs.command->type == CommandType::ResumeShow);
    auto discardCmd = parseCommand(R"({"cmd":"discard_resume"})");
    CHECK(discardCmd.command && discardCmd.command->type == CommandType::DiscardResume);
    auto reload = parseCommand(R"({"cmd":"reload_api"})");
    CHECK(reload.command && reload.command->type == CommandType::ReloadApi);
    EngineStatus es;
    es.awaitingGo = true;
    es.resumeCueId = "Q4";
    es.resumeTime = 33.25;
    auto back = parseResponse(statusResponse(es));
    CHECK(back.status && back.status->awaitingGo && back.status->resumeCueId == "Q4" &&
          back.status->resumeTime == 33.25);
    auto plain = parseResponse(statusResponse(EngineStatus{}));
    CHECK(plain.status && !plain.status->awaitingGo && plain.status->resumeCueId.empty());

    // Fase B: medições da cue no ar (aditivas). Ida e volta; linha antiga sem os campos lê-se com os valores por omissão.
    {
        EngineStatus pb;
        pb.playPath = "hardware";
        pb.pixelFormat = "nv12";
        pb.framesLate = 3;
        pb.framesDropped = 7;
        pb.decodeMsAvg = 1.25;
        pb.decodeMsWorst = 3.5;
        pb.fellBack = true;
        pb.stalled = true;
        pb.optimized = "stale";
        auto b = parseResponse(statusResponse(pb));
        CHECK(b.status && b.status->optimized == "stale");
        CHECK(b.status && b.status->playPath == "hardware" && b.status->pixelFormat == "nv12" &&
              b.status->framesLate == 3 && b.status->framesDropped == 7 && b.status->decodeMsAvg == 1.25 &&
              b.status->decodeMsWorst == 3.5 && b.status->fellBack && b.status->stalled);
        CHECK(plain.status && plain.status->playPath.empty() && plain.status->framesLate == 0 &&
              plain.status->decodeMsWorst == 0.0 && !plain.status->fellBack && !plain.status->stalled);
        CHECK(plain.status && plain.status->optimized.empty());
        auto old = parseResponse(R"({"ok":true,"status":{"version":"1","cue":2,"state":"playing"}})");
        CHECK(old.status && old.status->cue == 2 && old.status->playPath.empty() && old.status->framesDropped == 0 &&
              !old.status->stalled && old.status->optimized.empty());
        // Fase D: "optimized" so aceita "used" e "stale"; o resto cai em "".
        for (const char* v : {"used", "stale"}) {
            EngineStatus os;
            os.optimized = v;
            auto r = parseResponse(statusResponse(os));
            CHECK(r.status && r.status->optimized == v);
        }
        auto junkOpt = parseResponse(R"({"ok":true,"status":{"optimized":"banana"}})");
        auto typeOpt = parseResponse(R"({"ok":true,"status":{"optimized":7}})");
        CHECK(junkOpt.status && junkOpt.status->optimized.empty() && typeOpt.status && typeOpt.status->optimized.empty());
        // Tipos errados e valores absurdos não lançam e caem nos valores por omissão.
        auto wrong = parseResponse(R"({"ok":true,"status":{"playPath":5,"pixelFormat":[],"framesLate":"x","framesDropped":-4,)"
                                   R"("decodeMsAvg":"y","decodeMsWorst":-1,"fellBack":"sim","stalled":3}})");
        CHECK(wrong.status && wrong.status->playPath.empty() && wrong.status->pixelFormat.empty() &&
              wrong.status->framesLate == 0 && wrong.status->framesDropped == 0 && wrong.status->decodeMsAvg == 0.0 &&
              wrong.status->decodeMsWorst == 0.0 && !wrong.status->fellBack && !wrong.status->stalled);
    }

    // Ida e volta de todos os comandos.
    std::vector<Command> all;
    for (int t = 0; t <= static_cast<int>(CommandType::ReloadApi); ++t) {
        Command c;
        c.type = static_cast<CommandType>(t);
        c.path = "C:/shows/ação.smartplayer";
        c.cue = 7;
        c.cut = true;
        c.on = true;
        c.time = 12.5;
        c.action = TransportAction::Stop;
        c.settings.audioDevice = "{0.0.0.00000000}.{abc}";
        c.settings.previewFps = 25;
        all.push_back(c);
    }
    for (const auto& c : all) {
        auto b = parseCommand(serializeCommand(c));
        CHECK(b.command && b.command->type == c.type);
        if (!b.command) continue;
        switch (c.type) {
        case CommandType::LoadProject: CHECK(b.command->path == c.path); break;
        case CommandType::Play: CHECK(b.command->cue == 7 && b.command->cut && !b.command->paused); break;
        case CommandType::Transport: CHECK(b.command->action == TransportAction::Stop); break;
        case CommandType::Seek:
        case CommandType::SeekRemaining: CHECK(b.command->time == 12.5); break;
        case CommandType::SetSettings: CHECK(b.command->settings == c.settings); break;
        case CommandType::SetShowMode:
        case CommandType::SetTestCard: CHECK(b.command->on); break;
        default: break;
        }
    }

    EngineStatus s;
    s.version = "0.7.0";
    s.cue = 2;
    s.cueId = "Q3";
    s.state = "playing";
    s.mediaTime = 14.0;
    s.elapsed = 4.0;
    s.remaining = 26.0;
    s.passDuration = 10.0;
    s.pass = 1;
    s.nextCue = 3;
    s.audioOk = true;
    s.audioDevice = "Altifalantes";
    s.levelL = 0.5;
    s.renderMs = 2.5;
    s.vramUsedMb = 512.0;
    s.vramBudgetMb = 7000.0;
    s.gpuName = "NVIDIA GeForce RTX 5060 Ti";
    s.outputs.push_back({"O1", 1, true, "", "display", "OMEN 27"});
    auto r = parseResponse(statusResponse(s));
    CHECK(r.ok && r.status);
    if (r.status) {
        const auto& x = *r.status;
        CHECK(x.cue == 2 && x.cueId == "Q3" && x.state == "playing" && x.mediaTime == 14.0 && x.elapsed == 4.0);
        CHECK(x.remaining == 26.0 && x.passDuration == 10.0 && x.pass == 1 && x.nextCue == 3 && !x.infinite);
        CHECK(x.audioOk && x.audioDevice == "Altifalantes" && x.levelL == 0.5);
        CHECK(x.outputs.size() == 1 && x.outputs[0].detail == "OMEN 27");
        CHECK(x.renderMs == 2.5 && x.vramUsedMb == 512.0 && x.vramBudgetMb == 7000.0);
        CHECK(x.gpuName == "NVIDIA GeForce RTX 5060 Ti");
    }
    DisplayInfo d;
    d.id = "\\\\.\\DISPLAY2";
    d.name = "OMEN 27";
    d.width = 2560;
    d.index = 1;
    auto dr = parseResponse(displaysResponse({d}));
    CHECK(dr.ok && dr.displays && dr.displays->size() == 1 && dr.displays->front().name == "OMEN 27");
    auto ar = parseResponse(audioDevicesResponse({{"id1", "Colunas", true}}));
    CHECK(ar.ok && ar.audioDevices && ar.audioDevices->size() == 1 && ar.audioDevices->front().isDefault);
    auto e = parseResponse(errorResponse("falhou"));
    CHECK(!e.ok && e.error == "falhou");
}

static void testShowState() {
    ShowState s;
    s.projectPath = "C:/shows/gala.smartplayer";
    s.showMode = true;
    s.cueId = "Q4";
    s.cueTime = 33.25;
    s.paused = true;
    ShowState b;
    CHECK(parseShowState(serializeShowState(s), b));
    CHECK(b.projectPath == s.projectPath && b.showMode && b.cueId == "Q4" && b.cueTime == 33.25 && b.paused);
    CHECK(!parseShowState("{}", b));
    CHECK(!parseShowState(R"({"format":"outro"})", b));
}

static void testCountdown() {
    Project p;
    Cue a = makeCue("C:/v/Abertura.mp4");
    a.id = "Q1";
    a.label = "INTRO";
    Cue b = makeCue("C:/v/Break.mov");
    b.id = "Q2";
    p.cues = {a, b};
    protocol::EngineStatus s;
    CHECK(!computeCountdown(p, s).active); // nada no ar
    s.cue = 0;
    s.state = "playing";
    s.passDuration = 80.0;
    s.elapsed = 20.0;
    s.remaining = 60.0;
    s.nextCue = 1;
    auto c = computeCountdown(p, s);
    CHECK(c.active && c.running && c.remaining == 60.0 && c.duration == 80.0 && c.elapsed == 20.0);
    CHECK(c.cueLabel == "INTRO" && c.cueNumber == 1 && c.nextName == "Break.mov" && c.mediaName == "Abertura");
    auto adv = advanceCountdown(c, 2.5);
    CHECK(std::abs(adv.remaining - 57.5) < 1e-9);
    CHECK(advanceCountdown(c, 500).remaining == 0.0);
    // Segunda passagem de 3: conta o total.
    s.pass = 1;
    s.remaining = 140.0;
    c = computeCountdown(p, s);
    CHECK(c.elapsed == 100.0 && c.duration == 240.0);
    // Pausa: não anda.
    s.state = "paused";
    c = computeCountdown(p, s);
    CHECK(!c.running && advanceCountdown(c, 3).remaining == 140.0);
    // Loop infinito: conta a passagem e recomeça.
    s.state = "playing";
    s.infinite = true;
    s.pass = 5;
    s.elapsed = 70.0;
    c = computeCountdown(p, s);
    CHECK(c.loops && c.remaining == 10.0 && c.duration == 80.0);
    CHECK(std::abs(advanceCountdown(c, 15).remaining - 75.0) < 1e-9);
    s.state = "stopped";
    CHECK(!computeCountdown(p, s).active);
    CHECK(formatCountdown(0.2) == "00:01" && formatCountdown(61) == "01:01" && formatCountdown(3725) == "1:02:05");
    CHECK(formatCountdown(-4) == "00:00" && formatCountdown(std::nan("")) == "00:00");
    CHECK(countdownJson(computeCountdown(p, protocol::EngineStatus{}), "Show").find("\"active\":false") != std::string::npos);
}

static void testLoudness() {
    // EBU Tech 3341: seno de 1 kHz a -23 dBFS em L e R = -23 LUFS (±0.1).
    const int rate = 48000;
    const double amp = std::pow(10.0, -23.0 / 20.0);
    std::vector<float> buf(static_cast<std::size_t>(rate) * 2 * 20);
    for (std::size_t i = 0; i < buf.size() / 2; ++i) {
        const float v = static_cast<float>(amp * std::sin(2.0 * 3.14159265358979 * 1000.0 * i / rate));
        buf[2 * i] = v;
        buf[2 * i + 1] = v;
    }
    LoudnessMeter m(rate, 2);
    m.add(buf.data(), buf.size() / 2);
    auto l = m.integrated();
    CHECK(l && std::abs(*l - (-23.0)) < 0.1);
    CHECK(m.peakDb() && std::abs(*m.peakDb() - (-23.0)) < 0.05);
    CHECK(std::abs(m.seconds() - 20.0) < 1e-9);
    // A 44.1 kHz dá o mesmo.
    LoudnessMeter m44(44100, 2);
    std::vector<float> b44(44100 * 2 * 10);
    for (std::size_t i = 0; i < b44.size() / 2; ++i) {
        const float v = static_cast<float>(amp * std::sin(2.0 * 3.14159265358979 * 1000.0 * i / 44100.0));
        b44[2 * i] = v;
        b44[2 * i + 1] = v;
    }
    m44.add(b44.data(), b44.size() / 2);
    CHECK(m44.integrated() && std::abs(*m44.integrated() - (-23.0)) < 0.1);
    // Silêncio e entradas estranhas.
    LoudnessMeter s(48000, 2);
    std::vector<float> zero(48000 * 2 * 3, 0.0f);
    s.add(zero.data(), zero.size() / 2);
    CHECK(!s.integrated() && !s.peakDb());
    std::vector<float> nan(1000, std::nanf(""));
    s.add(nan.data(), 500);
    s.add(nullptr, 100);
    CHECK(!s.integrated());
    // Porta relativa: 10 s a -23 + 10 s a -60 -> o silêncio relativo é ignorado.
    LoudnessMeter g(rate, 2);
    g.add(buf.data(), buf.size() / 4);
    std::vector<float> quiet(buf.size() / 2);
    const double qa = std::pow(10.0, -60.0 / 20.0) / amp;
    for (std::size_t i = 0; i < quiet.size(); ++i) quiet[i] = static_cast<float>(buf[i] * qa);
    g.add(quiet.data(), quiet.size() / 2);
    CHECK(g.integrated() && std::abs(*g.integrated() - (-23.0)) < 0.2);
}

void testOsc() {
    using namespace smartplayer::osc;
    // Ida e volta com os três tipos.
    Message m{"/mitti/playCueWithCueID", {std::string("12"), std::int32_t{3}, 0.5f}};
    const auto bytes = encodeMessage(m);
    CHECK(bytes.size() % 4 == 0);
    auto d = decodePacket(bytes.data(), bytes.size());
    CHECK(d.size() == 1 && d[0].address == m.address && d[0].args.size() == 3);
    if (d.size() == 1 && d[0].args.size() == 3) {
        CHECK(d[0].stringArg(0) == "12" && d[0].stringArg(1) == "3");
        double v = 0;
        CHECK(d[0].numberArg(v, 2) && v == 0.5);
        CHECK(d[0].numberArg(v, 0) && v == 12.0);
    }
    // Sem argumentos (tag ",") e sem type tag nenhuma.
    auto e = encodeMessage({"/mitti/play", {}});
    d = decodePacket(e.data(), e.size());
    CHECK(d.size() == 1 && d[0].address == "/mitti/play" && d[0].args.empty());
    const std::uint8_t bare[] = {'/', 'a', 0, 0};
    CHECK(decodePacket(bare, sizeof bare).size() == 1);
    // Bundle com duas mensagens.
    std::vector<std::uint8_t> b = {'#', 'b', 'u', 'n', 'd', 'l', 'e', 0, 0, 0, 0, 0, 0, 0, 0, 1};
    for (const auto& part : {encodeMessage({"/mitti/goto30", {}}), encodeMessage({"/mitti/togglePlay", {}})}) {
        const auto n = static_cast<std::uint32_t>(part.size());
        b.insert(b.end(), {static_cast<std::uint8_t>(n >> 24), static_cast<std::uint8_t>(n >> 16),
                           static_cast<std::uint8_t>(n >> 8), static_cast<std::uint8_t>(n)});
        b.insert(b.end(), part.begin(), part.end());
    }
    d = decodePacket(b.data(), b.size());
    CHECK(d.size() == 2 && d[1].address == "/mitti/togglePlay");
    // Lixo: nunca lança, devolve nada.
    const std::uint8_t junk[] = {'x', 'y', 'z', 0};
    CHECK(decodePacket(junk, sizeof junk).empty());
    CHECK(decodePacket(nullptr, 0).empty());
    std::mt19937 rng(7);
    for (int i = 0; i < 3000; ++i) {
        std::vector<std::uint8_t> r(static_cast<std::size_t>(4 * (rng() % 40)));
        for (auto& c : r) c = static_cast<std::uint8_t>(rng());
        if (!r.empty() && rng() % 2) r[0] = '/';
        (void)decodePacket(r.data(), r.size());
    }
    // String sem terminador dentro do pacote: rejeitada.
    const std::uint8_t open[] = {'/', 'a', 'b', 'c'};
    CHECK(decodePacket(open, sizeof open).empty());
}

void testEngineConfig() {
    EngineConfig c;
    c.gpu = "NVIDIA GeForce RTX 4060 Laptop GPU";
    CHECK(engineConfigFromJson(engineConfigToJson(c)) == c);
    CHECK(engineConfigFromJson("lixo").gpu.empty());
    CHECK(engineConfigFromJson(R"({"gpu":5})").gpu.empty());
    CHECK(engineConfigFromJson("{}").gpu.empty());
    {   // API de rede: omissoes seguras (so loopback, sem token) e tolerancia a lixo
        const ApiConfig def;
        CHECK(def.enabled && def.port == 8088 && def.bind == "127.0.0.1" && def.token.empty());
        CHECK(EngineConfig{}.api == def);
        CHECK(engineConfigFromJson(R"({"gpu":"x"})").api == def);
        CHECK(engineConfigFromJson(R"({"api":5})").api == def);
        CHECK(engineConfigFromJson(R"({"api":{"port":"x"}})").api == def);
        CHECK(engineConfigFromJson(R"({"api":{"bind":7,"token":false,"enabled":"sim"}})").api == def);
        CHECK(engineConfigFromJson(R"({"api":{"port":0}})").api.port == 8088);
        CHECK(engineConfigFromJson(R"({"api":{"port":70000}})").api.port == 8088);
        CHECK(engineConfigFromJson(R"({"api":{"port":80}})").api.port == 8088);
        CHECK(engineConfigFromJson(R"({"api":{"port":8099}})").api.port == 8099);
        CHECK(!engineConfigFromJson(R"({"api":{"enabled":false}})").api.enabled);
        CHECK(engineConfigFromJson(R"({"api":{"bind":""}})").api.bind == "127.0.0.1"); // vazio nunca abre a rede
        CHECK(engineConfigFromJson(R"({"api":{"bind":")" + std::string(200, 'b') + R"("}})").api.bind.size() == 64);
        CHECK(engineConfigFromJson(R"({"api":{"token":")" + std::string(300, 't') + R"("}})").api.token.size() == 128);
        EngineConfig a;
        a.gpu = "g";
        a.api.enabled = false;
        a.api.port = 9000;
        a.api.bind = "0.0.0.0";
        a.api.token = "segredo";
        CHECK(engineConfigFromJson(engineConfigToJson(a)) == a);
        CHECK(!(a == EngineConfig{}));
    }
    const auto dir = std::filesystem::temp_directory_path() / "smartplayer_test_engcfg";
    std::filesystem::create_directories(dir);
    const auto f = dir / "engine_config.json";
    CHECK(saveEngineConfig(f, c));
    CHECK(loadEngineConfig(f) == c);
    CHECK(loadEngineConfig(dir / "nao_existe.json").gpu.empty());
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
}

static void testStartup() {
    CHECK(paths::dataDir().filename() == "SmartPlayer");
    CHECK(paths::startupConfigFile().filename() == "startup.json");
    CHECK(paths::stopMarkerFile().filename() == "stopped_on_purpose");

    CHECK(startupConfigFromJson("lixo").policy == StartupPolicy::Safe);
    CHECK(startupConfigFromJson("{}").policy == StartupPolicy::Safe);
    CHECK(startupConfigFromJson(R"({"policy":"banana"})").policy == StartupPolicy::Safe);
    CHECK(startupConfigFromJson(R"({"policy":5})").policy == StartupPolicy::Safe);
    CHECK(startupConfigFromJson(R"({"policy":"resume"})").policy == StartupPolicy::Resume);
    StartupConfig c;
    c.policy = StartupPolicy::Resume;
    c.lastProject = "C:/Shows/Ação.smartplayer";
    CHECK(startupConfigFromJson(startupConfigToJson(c)) == c);

    ShowState s;
    CHECK(!isRecoverable(s));
    s.projectPath = "C:/Shows/gala.smartplayer";
    CHECK(isRecoverable(s));

    CHECK(decideStartup(false, false, StartupPolicy::Safe, StartupTrigger::Logon, false) == StartupAction::Normal);
    CHECK(decideStartup(false, false, StartupPolicy::Resume, StartupTrigger::Logon, false) == StartupAction::Normal);
    CHECK(decideStartup(true, false, StartupPolicy::Safe, StartupTrigger::Logon, false) == StartupAction::SafeHold);
    CHECK(decideStartup(true, false, StartupPolicy::Resume, StartupTrigger::Logon, false) == StartupAction::ResumeAuto);
    CHECK(decideStartup(true, true, StartupPolicy::Safe, StartupTrigger::Logon, false) == StartupAction::Adopt);
    CHECK(decideStartup(false, true, StartupPolicy::Resume, StartupTrigger::Logon, false) == StartupAction::Adopt);
    // saída intencional: só a tarefa guarda respeita a marca
    CHECK(decideStartup(true, false, StartupPolicy::Safe, StartupTrigger::Guard, true) == StartupAction::StayStopped);
    CHECK(decideStartup(false, false, StartupPolicy::Resume, StartupTrigger::Guard, true) == StartupAction::StayStopped);
    CHECK(decideStartup(true, true, StartupPolicy::Safe, StartupTrigger::Guard, true) == StartupAction::Adopt);
    CHECK(decideStartup(true, false, StartupPolicy::Safe, StartupTrigger::Logon, true) == StartupAction::SafeHold);
    CHECK(decideStartup(true, false, StartupPolicy::Safe, StartupTrigger::Manual, true) == StartupAction::SafeHold);
    CHECK(decideStartup(true, false, StartupPolicy::Safe, StartupTrigger::Guard, false) == StartupAction::SafeHold);

    const auto dir = std::filesystem::temp_directory_path() / "smartplayer_test_startup";
    std::filesystem::create_directories(dir);
    CHECK(saveStartupConfig(dir / "startup.json", c));
    CHECK(loadStartupConfig(dir / "startup.json") == c);
    CHECK(loadStartupConfig(dir / "nao_existe.json").policy == StartupPolicy::Safe);
    CHECK(!stopMarkerPresent(dir / "stopped_on_purpose"));
    CHECK(writeStopMarker(dir / "stopped_on_purpose"));
    CHECK(stopMarkerPresent(dir / "stopped_on_purpose"));
    CHECK(clearStopMarker(dir / "stopped_on_purpose"));
    CHECK(!stopMarkerPresent(dir / "stopped_on_purpose"));
    CHECK(clearStopMarker(dir / "stopped_on_purpose")); // já não existe: continua a ser sucesso
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
}

static void testEnginePriority() {
    using namespace smartplayer::protocol;
    // O motor corre sempre em prioridade alta; "realtime" nunca é aceite (podia bloquear o sistema).
    CHECK(EngineSettings{}.priority == "high");
    auto prio = [](const char* json) {
        auto r = parseCommand(json);
        CHECK(r.command.has_value());
        return r.command ? r.command->settings.priority : std::string("?");
    };
    CHECK(prio(R"({"cmd":"set_settings"})") == "high");
    CHECK(prio(R"({"cmd":"set_settings","priority":"realtime"})") == "high");
    CHECK(prio(R"({"cmd":"set_settings","priority":"lixo"})") == "high");
    CHECK(prio(R"({"cmd":"set_settings","priority":"normal"})") == "normal");
    CHECK(prio(R"({"cmd":"set_settings","priority":"above_normal"})") == "above_normal");
    CHECK(prio(R"({"cmd":"set_settings","priority":"high"})") == "high");
}

static void testAutostartTask() {
    const std::string xml = buildAutostartTaskXml("C:\\Program Files\\Smart & Player\\Ação\\smartplayer-watchdog.exe",
                                                  "--startup", AutostartTaskKind::Guard);
    CHECK(xml.find("<Interval>PT1M</Interval>") != std::string::npos);
    CHECK(xml.find("<LogonTrigger>") == std::string::npos);
    const std::string logon =
        buildAutostartTaskXml("C:\\x\\smartplayer-watchdog.exe", "--startup --logon", AutostartTaskKind::Logon);
    CHECK(logon.find("<Delay>PT15S</Delay>") != std::string::npos);
    CHECK(logon.find("<Interval>") == std::string::npos);
    CHECK(logon.find("<Arguments>--startup --logon</Arguments>") != std::string::npos);
    CHECK(xml.find("<MultipleInstancesPolicy>IgnoreNew</MultipleInstancesPolicy>") != std::string::npos);
    CHECK(xml.find("<RunLevel>LeastPrivilege</RunLevel>") != std::string::npos);
    CHECK(xml.find("<Arguments>--startup</Arguments>") != std::string::npos);
    CHECK(xml.find("Smart &amp; Player") != std::string::npos); // & escapado
    CHECK(xml.find("Smart & Player") == std::string::npos);
    CHECK(xml.find("Ação") != std::string::npos); // acentos preservados (UTF-8)
    CHECK(buildAutostartTaskXml("a<b>.exe", "", AutostartTaskKind::Guard).find("a&lt;b&gt;.exe") != std::string::npos);
}

static std::string hexOf(const std::string& s) {
    static const char* d = "0123456789abcdef";
    std::string o;
    for (unsigned char c : s) {
        o.push_back(d[c >> 4]);
        o.push_back(d[c & 15]);
    }
    return o;
}

// Frame de cliente (com mascara 01 02 03 04), como um browser/Node o enviaria.
static std::string clientFrame(unsigned char opcode, bool fin, const std::string& payload, bool masked = true) {
    std::string f;
    f.push_back(static_cast<char>((fin ? 0x80 : 0) | opcode));
    const std::size_t n = payload.size();
    const unsigned char mbit = masked ? 0x80 : 0;
    if (n < 126) {
        f.push_back(static_cast<char>(mbit | n));
    } else if (n <= 65535) {
        f.push_back(static_cast<char>(mbit | 126));
        f.push_back(static_cast<char>(n >> 8));
        f.push_back(static_cast<char>(n & 255));
    } else {
        f.push_back(static_cast<char>(mbit | 127));
        for (int i = 7; i >= 0; --i) f.push_back(static_cast<char>((static_cast<unsigned long long>(n) >> (8 * i)) & 255));
    }
    if (masked) {
        const unsigned char key[4] = {1, 2, 3, 4};
        for (int i = 0; i < 4; ++i) f.push_back(static_cast<char>(key[i]));
        for (std::size_t i = 0; i < n; ++i) f.push_back(static_cast<char>(static_cast<unsigned char>(payload[i]) ^ key[i % 4]));
    } else {
        f += payload;
    }
    return f;
}

static void testApiCodec() {
    using namespace smartplayer::api;
    CHECK(base64Encode("Man") == "TWFu");
    CHECK(base64Encode("Ma") == "TWE=");
    CHECK(base64Encode("M") == "TQ==");
    CHECK(base64Encode("").empty());
    CHECK(hexOf(sha1("abc")) == "a9993e364706816aba3e25717850c26c9cd0d89d");
    CHECK(hexOf(sha1("")) == "da39a3ee5e6b4b0d3255bfef95601890afd80709");
    CHECK(sha1(std::string(1000, 'a')).size() == 20); // varios blocos
    CHECK(wsAcceptKey("dGhlIHNhbXBsZSBub25jZQ==") == "s3pPLMBiTxaQ9kYGzzhZRbK+xOo="); // RFC 6455

    HttpRequest r;
    CHECK(parseHttpRequest("GET /api/v1/state?token=a%20b HTTP/1.1\r\nHost: x\r\nAuthorization: Bearer T1\r\n\r\n", r) ==
          HttpParse::Ok);
    CHECK(r.method == "GET");
    CHECK(r.path == "/api/v1/state");
    CHECK(queryParam(r.query, "token") == "a b");
    CHECK(queryParam(r.query, "outro").empty());
    CHECK(r.headers["host"] == "x");
    CHECK(extractToken(r) == "T1"); // o cabecalho tem prioridade
    HttpRequest q;
    CHECK(parseHttpRequest("GET /api/v1/ws?token=Q2 HTTP/1.1\r\nHost: x\r\n\r\n", q) == HttpParse::Ok);
    CHECK(extractToken(q) == "Q2");
    HttpRequest none;
    CHECK(parseHttpRequest("GET / HTTP/1.1\r\n\r\n", none) == HttpParse::Ok);
    CHECK(extractToken(none).empty());

    HttpRequest tmp;
    CHECK(parseHttpRequest("GET /x HTTP/1.1\r\nHost: x\r\n", tmp) == HttpParse::Incomplete);
    CHECK(parseHttpRequest("", tmp) == HttpParse::Incomplete);
    CHECK(parseHttpRequest("POST / HTTP/1.1\r\n\r\n", tmp) == HttpParse::Bad);
    CHECK(parseHttpRequest("lixo sem estrutura\r\n\r\n", tmp) == HttpParse::Bad);
    CHECK(parseHttpRequest(std::string(9000, 'a'), tmp) == HttpParse::Bad);
    CHECK(parseHttpRequest("GET /x HTTP/1.1\r\nX: " + std::string(9000, 'a') + "\r\n\r\n", tmp) == HttpParse::Bad);

    HttpRequest up;
    CHECK(parseHttpRequest("GET /api/v1/ws HTTP/1.1\r\nHost: x\r\nUpgrade: websocket\r\nConnection: keep-alive, Upgrade\r\n"
                           "Sec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\nSec-WebSocket-Version: 13\r\n\r\n",
                           up) == HttpParse::Ok);
    CHECK(isWebSocketUpgrade(up));
    CHECK(!isWebSocketUpgrade(r));
    HttpRequest nokey;
    CHECK(parseHttpRequest("GET /api/v1/ws HTTP/1.1\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n\r\n", nokey) ==
          HttpParse::Ok);
    CHECK(!isWebSocketUpgrade(nokey));

    {   // sem token: so Host que seja IP ou localhost, e Origin (browser) igual ao Host - contra paginas web
        // maliciosas e DNS rebinding
        auto mk = [](const std::string& host, const std::string& origin) {
            std::string raw = "GET /api/v1/ws HTTP/1.1\r\n";
            if (!host.empty()) raw += "Host: " + host + "\r\n";
            if (!origin.empty()) raw += "Origin: " + origin + "\r\n";
            raw += "\r\n";
            HttpRequest x;
            (void)parseHttpRequest(raw, x);
            return x;
        };
        CHECK(requestTrusted(mk("127.0.0.1:8088", "")));
        CHECK(requestTrusted(mk("localhost:8088", "")));
        CHECK(requestTrusted(mk("[::1]:8088", "")));
        CHECK(requestTrusted(mk("192.168.1.5:8088", "http://192.168.1.5:8088")));
        CHECK(requestTrusted(mk("", "")));              // cliente sem Host nem Origin (nao-browser)
        CHECK(!requestTrusted(mk("127.0.0.1:8088", "http://evil.com")));
        CHECK(!requestTrusted(mk("127.0.0.1:8088", "null"))); // file:// e paginas isoladas
        CHECK(!requestTrusted(mk("evil.com:8088", "")));       // DNS rebinding
        CHECK(!requestTrusted(mk("evil.com:8088", "http://evil.com:8088")));
        CHECK(!requestTrusted(mk("", "http://evil.com")));
    }
    CHECK(tokenMatches("", "x"));
    CHECK(tokenMatches("", ""));
    CHECK(tokenMatches("abc", "abc"));
    CHECK(!tokenMatches("abc", "abd"));
    CHECK(!tokenMatches("abc", "ab"));
    CHECK(!tokenMatches("abc", "abcd"));
    CHECK(!tokenMatches("abc", ""));

    const std::string resp = httpResponse(401, "text/plain", "no");
    CHECK(resp.find("401") != std::string::npos);
    CHECK(resp.find("Content-Length: 2") != std::string::npos);
    CHECK(resp.find("Connection: close") != std::string::npos);
    CHECK(resp.size() >= 2 && resp.substr(resp.size() - 2) == "no");
    const std::string hs = wsHandshakeResponse("dGhlIHNhbXBsZSBub25jZQ==");
    CHECK(hs.find("101") != std::string::npos);
    CHECK(hs.find("Sec-WebSocket-Accept: s3pPLMBiTxaQ9kYGzzhZRbK+xOo=") != std::string::npos);
    CHECK(hs.size() >= 4 && hs.substr(hs.size() - 4) == "\r\n\r\n");

    CHECK(wsEncodeText(std::string(5, 'x')).size() == 2 + 5);
    CHECK(wsEncodeText(std::string(200, 'x')).size() == 4 + 200);
    CHECK(wsEncodeText(std::string(70000, 'x')).size() == 10 + 70000);
    CHECK(static_cast<unsigned char>(wsEncodeText("hi")[0]) == 0x81);
    CHECK(static_cast<unsigned char>(wsEncodeText("hi")[1]) == 2); // sem mascara
    CHECK(wsEncodeClose(1000).size() == 4);
    CHECK(static_cast<unsigned char>(wsEncodePong("a")[0]) == 0x8A);
    CHECK(static_cast<unsigned char>(wsEncodePing("")[0]) == 0x89 && wsEncodePing("").size() == 2);
    CHECK(wsEncodePing(std::string(300, 'x')).size() == 2 + 125); // controlo: no maximo 125 bytes

    {
        WsParser p;
        WsMessage m;
        const std::string f = clientFrame(0x1, true, "hi");
        p.feed(f.data(), f.size());
        CHECK(p.next(m) == WsParser::Status::Message);
        CHECK(m.type == WsMessage::Text && m.payload == "hi");
        CHECK(p.next(m) == WsParser::Status::NeedMore);
    }
    {   // byte a byte e com payload medio (16 bits de tamanho)
        WsParser p;
        WsMessage m;
        const std::string body(300, 'z');
        const std::string f = clientFrame(0x1, true, body);
        for (char c : f) p.feed(&c, 1);
        CHECK(p.next(m) == WsParser::Status::Message);
        CHECK(m.payload == body);
    }
    {   // fragmentos: texto sem FIN + continuacao
        WsParser p;
        WsMessage m;
        const std::string a = clientFrame(0x1, false, "he");
        const std::string b = clientFrame(0x0, true, "llo");
        p.feed(a.data(), a.size());
        CHECK(p.next(m) == WsParser::Status::NeedMore);
        p.feed(b.data(), b.size());
        CHECK(p.next(m) == WsParser::Status::Message);
        CHECK(m.type == WsMessage::Text && m.payload == "hello");
    }
    {   // ping e close
        WsParser p;
        WsMessage m;
        const std::string f1 = clientFrame(0x9, true, "x");
        const std::string f2 = clientFrame(0x8, true, std::string("\x03\xe8", 2));
        p.feed(f1.data(), f1.size());
        p.feed(f2.data(), f2.size());
        CHECK(p.next(m) == WsParser::Status::Message && m.type == WsMessage::Ping && m.payload == "x");
        CHECK(p.next(m) == WsParser::Status::Message && m.type == WsMessage::Close);
    }
    {   // sem mascara, demasiado grande, binario, controlo fragmentado: erro
        const std::string bad[] = {clientFrame(0x1, true, "hi", false), clientFrame(0x1, true, std::string(70000, 'x')),
                                   clientFrame(0x2, true, "bin"), clientFrame(0x9, false, "p")};
        for (const std::string& f : bad) {
            WsParser p;
            WsMessage m;
            p.feed(f.data(), f.size());
            CHECK(p.next(m) == WsParser::Status::Error);
            CHECK(p.next(m) == WsParser::Status::Error); // erro e permanente
        }
    }
    {   // ruido aleatorio: nunca rebenta nem fica em ciclo
        std::mt19937 rng(99);
        for (int i = 0; i < 5000; ++i) {
            std::string buf(rng() % 300, '\0');
            for (char& c : buf) c = static_cast<char>(rng() % 256);
            WsParser p;
            WsMessage m;
            p.feed(buf.data(), buf.size());
            for (int k = 0; k < 400 && p.next(m) == WsParser::Status::Message; ++k) {
            }
            HttpRequest hr;
            (void)parseHttpRequest(buf, hr);
            (void)queryParam(buf, "token");
        }
        CHECK(true);
    }
}

static void testApiState() {
    Project p;
    p.name = "Show \"A\"\nlinha";
    p.cues.resize(3);
    for (std::size_t i = 0; i < 3; ++i) {
        p.cues[i].id = "Q" + std::to_string(i + 1);
        p.cues[i].label = "L" + std::to_string(i + 1);
        p.cues[i].name = "Cue " + std::to_string(i + 1);
        p.cues[i].path = "C:\\v\\f" + std::to_string(i + 1) + ".mp4";
    }
    p.cues[1].inPoint = 2.0;
    p.cues[1].outPoint = 12.0;
    p.cues[1].speed = 2.0; // 5 s reais
    p.cues[2].playCount = 0; // loop infinito

    protocol::EngineStatus s;
    s.version = "1.2";
    s.projectName = p.name;
    s.showMode = true;
    s.fps = 59.9;
    s.uptimeSeconds = 100.0;
    s.cue = 1;
    s.cueId = "Q2";
    s.state = "playing";
    s.elapsed = 3.0;
    s.remaining = 12.5;
    s.passDuration = 15.5;
    s.nextCue = 2;
    protocol::OutputStatus o;
    o.id = "out1";
    o.ok = true;
    o.type = "display";
    o.detail = "OMEN 27";
    s.outputs.push_back(o);

    const auto j = nlohmann::json::parse(apiStateJson(s, p, 1700000000123LL));
    CHECK(j["type"] == "state");
    CHECK(j["serverTimeMs"] == 1700000000123LL);
    CHECK(j["project"] == p.name);
    CHECK(j["engine"]["version"] == "1.2" && j["engine"]["showMode"] == true && j["engine"]["awaitingGo"] == false);
    CHECK(j["cue"]["index"] == 1 && j["cue"]["id"] == "Q2" && j["cue"]["label"] == "L2" && j["cue"]["name"] == "Cue 2");
    CHECK(j["cue"]["state"] == "playing" && j["cue"]["remaining"] == 12.5 && j["cue"]["elapsed"] == 3.0);
    CHECK(j["cue"]["next"]["index"] == 2 && j["cue"]["next"]["id"] == "Q3" && j["cue"]["next"]["label"] == "L3");
    CHECK(j["countdown"]["text"] == "00:13" && j["countdown"]["running"] == true && j["countdown"]["active"] == true);
    CHECK(j["outputs"].size() == 1 && j["outputs"][0]["id"] == "out1" && j["outputs"][0]["ok"] == true);

    protocol::EngineStatus idle;
    idle.cue = -1;
    const auto ji = nlohmann::json::parse(apiStateJson(idle, p, 5));
    CHECK(ji["cue"]["index"] == -1 && ji["cue"]["next"].is_null() && ji["countdown"]["active"] == false);
    CHECK(!ji["cue"].contains("playback")); // sem cue no ar não há medições
    CHECK(j["cue"].contains("playback")); // com cue no ar há sempre o objeto (mesmo sem medições ainda)
    CHECK(j["cue"]["playback"]["path"] == "" && j["cue"]["playback"]["stalled"] == false);
    CHECK(j["cue"]["playback"]["optimized"] == ""); // fase D: sem versao otimizada
    {
        protocol::EngineStatus m = s;
        m.playPath = "hardware";
        m.pixelFormat = "nv12";
        m.framesLate = 2;
        m.framesDropped = 5;
        m.decodeMsAvg = 1.2;
        m.decodeMsWorst = 3.4;
        m.fellBack = true;
        m.stalled = true;
        m.optimized = "used";
        const auto jm = nlohmann::json::parse(apiStateJson(m, p, 5));
        const auto& pb = jm["cue"]["playback"];
        CHECK(pb["optimized"] == "used");
        CHECK(pb["path"] == "hardware" && pb["pixelFormat"] == "nv12" && pb["framesLate"] == 2 && pb["framesDropped"] == 5);
        CHECK(pb["decodeMsAvg"] == 1.2 && pb["decodeMsWorst"] == 3.4 && pb["fellBack"] == true && pb["stalled"] == true);
        m.decodeMsAvg = std::nan("");
        const auto jn = nlohmann::json::parse(apiStateJson(m, p, 5)); // NaN nunca estraga o JSON
        CHECK(jn["cue"]["playback"]["decodeMsAvg"] == 0.0);
    }
    protocol::EngineStatus bad = s;
    bad.cue = 99; // fora da lista (projeto trocado): nao rebenta
    bad.nextCue = 77;
    const auto jb = nlohmann::json::parse(apiStateJson(bad, p, 5));
    CHECK(jb["cue"]["index"] == -1 && jb["cue"]["next"].is_null());
    protocol::EngineStatus hold;
    hold.awaitingGo = true;
    hold.resumeCueId = "Q2";
    hold.resumeTime = 4.5;
    const auto jh = nlohmann::json::parse(apiStateJson(hold, p, 5));
    CHECK(jh["engine"]["awaitingGo"] == true && jh["engine"]["resumeCueId"] == "Q2" && jh["engine"]["resumeTime"] == 4.5);

    Project ugly = p;
    ugly.name = "a\xff\xfe" "b";
    protocol::EngineStatus nan = s;
    nan.remaining = std::nan("");
    bool parsed = true;
    try {
        const auto stateDoc = nlohmann::json::parse(apiStateJson(nan, ugly, 5));
        const auto listDoc = nlohmann::json::parse(apiPlaylistJson(ugly));
        parsed = stateDoc.is_object() && listDoc.is_object();
    } catch (...) {
        parsed = false;
    }
    CHECK(parsed); // UTF-8 invalido e NaN dao sempre JSON valido

    const auto pl = nlohmann::json::parse(apiPlaylistJson(p));
    CHECK(pl["type"] == "playlist" && pl["project"] == p.name && pl["cues"].size() == 3);
    CHECK(pl["cues"][0]["index"] == 0 && pl["cues"][0]["id"] == "Q1" && pl["cues"][0]["duration"] == 0.0);
    CHECK(pl["cues"][1]["duration"] == 5.0 && pl["cues"][2]["loops"] == true && pl["cues"][1]["loops"] == false);
    CHECK(nlohmann::json::parse(apiPlaylistJson(Project{}))["cues"].empty());

    CHECK(apiCommandName(R"({"cmd":"play","cue":2})") == "play");
    CHECK(apiCommandName("lixo").empty() && apiCommandName("{}").empty() && apiCommandName(R"({"cmd":5})").empty());
    for (const char* ok : {"ping", "get_status", "play", "transport", "seek", "seek_remaining", "set_show_mode",
                           "set_test_card", "resume_show", "discard_resume", "fade_out", "fade_out_hold", "panic"})
        CHECK(apiCommandAllowed(ok));
    for (const char* no : {"shutdown", "restart", "load_project", "set_settings", "reload_api", "list_displays",
                           "list_audio_devices", "", "PLAY"})
        CHECK(!apiCommandAllowed(no));

    auto r1 = nlohmann::json::parse(apiReply(R"({"id":7,"cmd":"play"})", R"({"ok":true})"));
    CHECK(r1["type"] == "reply" && r1["id"] == 7 && r1["ok"] == true);
    auto r2 = nlohmann::json::parse(apiReply(R"({"cmd":"play"})", R"({"ok":false,"error":"nada no ar"})"));
    CHECK(!r2.contains("id") && r2["ok"] == false && r2["error"] == "nada no ar");
    auto r3 = nlohmann::json::parse(apiReply(R"({"id":"abc","cmd":"x"})", "lixo"));
    CHECK(r3["id"] == "abc" && r3["ok"] == false);
    auto r4 = nlohmann::json::parse(apiReply(R"({"id":{"x":1},"cmd":"x"})", R"({"ok":true})"));
    CHECK(!r4.contains("id")); // so numeros e textos curtos servem de id
}

void testMeter() {
    using namespace smartplayer;
    CHECK(levelToDb(1.0) == 0.0);
    CHECK(std::fabs(levelToDb(0.5) - (-6.0206)) < 1e-3);
    CHECK(levelToDb(0.0) == kMeterFloorDb);
    CHECK(levelToDb(std::nan("")) == kMeterFloorDb);
    CHECK(levelToDb(-3.0) == kMeterFloorDb);
    CHECK(levelToDb(1e-9) == kMeterFloorDb);
    CHECK(levelToDb(2.0) == 0.0);
    CHECK(litSegments(-100.0) == 0 && litSegments(-60.0) == 0 && litSegments(-59.9) == 0);
    CHECK(litSegments(-58.0) == 1 && litSegments(-30.0) == 15 && litSegments(-2.0) == 29 && litSegments(0.0) == 30);
    CHECK(zoneForSegment(20) == MeterZone::Green && zoneForSegment(21) == MeterZone::Amber);
    CHECK(zoneForSegment(26) == MeterZone::Amber && zoneForSegment(27) == MeterZone::Red && zoneForSegment(29) == MeterZone::Red);

    MeterModel m;
    CHECK(m.lit() == 0 && m.peakSegment() == -1);
    m.update(1.0, 0.04);
    CHECK(m.levelDb == 0.0 && m.lit() == 30 && m.peakSegment() == 29);
    m.update(0.0, 0.5); // cai 20 dB; o pico ainda esta retido
    CHECK(std::fabs(m.levelDb - (-20.0)) < 1e-9 && m.peakDb == 0.0);
    m.update(0.0, 0.6); // a retencao (1 s) passou: o pico cai 18 dB
    CHECK(std::fabs(m.levelDb - (-44.0)) < 1e-9 && std::fabs(m.peakDb - (-18.0)) < 1e-9);
    m.update(0.5, 0.04); // som novo: ataque instantaneo e pico novo
    CHECK(std::fabs(m.levelDb - levelToDb(0.5)) < 1e-9 && std::fabs(m.peakDb - levelToDb(0.5)) < 1e-9);
    m.update(std::nan(""), 0.04); // lixo conta como silencio e nunca estraga o estado
    CHECK(std::isfinite(m.levelDb) && std::isfinite(m.peakDb));
    m.update(1.0, -1.0); // dt invalido conta como 0
    CHECK(m.levelDb == 0.0);
    m.reset();
    CHECK(m.lit() == 0 && m.peakSegment() == -1 && m.sincePeak == 0.0);
}

void testTimeState() {
    using namespace smartplayer;
    auto cd = [](bool active, bool running, bool loops, double rem, const char* state) {
        Countdown c;
        c.active = active;
        c.running = running;
        c.loops = loops;
        c.remaining = rem;
        c.state = state;
        return c;
    };
    const double W = 30.0, D = 10.0;
    CHECK(timeStateFor(cd(false, false, false, 0, "stopped"), false, W, D) == TimeState::Idle);
    CHECK(timeStateFor(cd(false, false, false, 0, "stopped"), true, W, D) == TimeState::AwaitingGo);
    CHECK(timeStateFor(cd(true, false, false, 50, "loading"), false, W, D) == TimeState::Loading);
    CHECK(timeStateFor(cd(true, false, false, 50, "paused"), false, W, D) == TimeState::Paused);
    CHECK(timeStateFor(cd(true, false, false, 0, "ended"), false, W, D) == TimeState::Paused);
    CHECK(timeStateFor(cd(true, true, false, 31.0, "playing"), false, W, D) == TimeState::Playing);
    CHECK(timeStateFor(cd(true, true, false, 30.0, "playing"), false, W, D) == TimeState::Warn);
    CHECK(timeStateFor(cd(true, true, false, 10.5, "playing"), false, W, D) == TimeState::Warn);
    CHECK(timeStateFor(cd(true, true, false, 10.0, "playing"), false, W, D) == TimeState::Danger);
    CHECK(timeStateFor(cd(true, true, false, 0.0, "playing"), false, W, D) == TimeState::Danger);
    CHECK(timeStateFor(cd(true, true, true, 2.0, "playing"), false, W, D) == TimeState::Playing); // loop infinito
    CHECK(std::string(timeStateName(TimeState::AwaitingGo)) == "awaiting_go");
}

void testCueEnd() {
    using namespace smartplayer;
    Cue c;
    CHECK(endBehaviorOf(c) == EndBehavior::Follow);
    setEndBehavior(c, EndBehavior::Loop);
    CHECK(c.playCount == 0 && !c.pauseAtEnd && !c.clearAtEnd && c.gotoCue.empty() && endBehaviorOf(c) == EndBehavior::Loop);
    setEndBehavior(c, EndBehavior::Hold); // escolher outra desativa o loop
    CHECK(c.playCount == 1 && c.pauseAtEnd && !c.clearAtEnd && endBehaviorOf(c) == EndBehavior::Hold);
    setEndBehavior(c, EndBehavior::Clear);
    CHECK(!c.pauseAtEnd && c.clearAtEnd && endBehaviorOf(c) == EndBehavior::Clear);
    setEndBehavior(c, EndBehavior::GoTo, "Q7");
    CHECK(!c.clearAtEnd && c.gotoCue == "Q7" && endBehaviorOf(c) == EndBehavior::GoTo);
    setEndBehavior(c, EndBehavior::GoTo, "");
    CHECK(c.gotoCue.empty() && endBehaviorOf(c) == EndBehavior::Follow);

    applyEndChoice(c, EndBehavior::Loop);
    applyEndChoice(c, EndBehavior::Loop); // tocar na opcao ativa volta a Seguir
    CHECK(endBehaviorOf(c) == EndBehavior::Follow && c.playCount == 1);

    Cue legacy; // projeto antigo com varias opcoes
    legacy.pauseAtEnd = true;
    legacy.clearAtEnd = true;
    legacy.gotoCue = "Q2";
    legacy.playCount = 0;
    CHECK(endBehaviorOf(legacy) == EndBehavior::Loop);
    legacy.playCount = 1;
    CHECK(endBehaviorOf(legacy) == EndBehavior::Hold);
    legacy.pauseAtEnd = false;
    CHECK(endBehaviorOf(legacy) == EndBehavior::Clear);
    legacy.clearAtEnd = false;
    CHECK(endBehaviorOf(legacy) == EndBehavior::GoTo);

    Cue times; // 3 repeticoes antigas: mostra Seguir e nao e apagado por engano
    times.playCount = 3;
    CHECK(endBehaviorOf(times) == EndBehavior::Follow);
    applyEndChoice(times, EndBehavior::Follow);
    CHECK(times.playCount == 3);
    applyEndChoice(times, EndBehavior::Hold);
    CHECK(times.playCount == 1 && times.pauseAtEnd);
}

void testHoldFade() {
    using namespace smartplayer;
    HoldFade f;
    CHECK(!f.active && f.gain() == 1.0 && !f.finished());
    f.begin(3.0);
    CHECK(f.active && f.gain() == 1.0 && !f.finished());
    f.advance(1.5);
    CHECK(std::fabs(f.gain() - 0.5) < 1e-9 && !f.finished());
    f.advance(-5.0); // dt invalido nao anda para tras
    CHECK(std::fabs(f.gain() - 0.5) < 1e-9);
    f.advance(std::nan(""));
    CHECK(std::fabs(f.gain() - 0.5) < 1e-9);
    f.advance(1.5);
    CHECK(f.gain() == 0.0 && f.finished());
    f.advance(10.0); // depois de acabar fica a zero
    CHECK(f.gain() == 0.0 && f.finished());
    f.cancel();
    CHECK(!f.active && f.gain() == 1.0 && !f.finished());
    f.begin(0.0); // sem duracao: acaba ja, audio a zero
    CHECK(f.finished() && f.gain() == 0.0);
    f.begin(std::nan(""));
    CHECK(f.finished() && f.gain() == 0.0);
}

// PANIC: para tudo ja, preto, recomecar do zero. Sem parametros; pode vir pela API (Companion).
void testPanicCommand() {
    using namespace smartplayer::protocol;
    auto p = parseCommand(R"({"cmd":"panic"})");
    CHECK(p.command && p.command->type == CommandType::Panic);
    Command c;
    c.type = CommandType::Panic;
    auto rt = parseCommand(serializeCommand(c));
    CHECK(rt.command && rt.command->type == CommandType::Panic);
    CHECK(smartplayer::apiCommandAllowed("panic"));
    CHECK(!parseCommand(R"({"cmd":"panico"})").command); // o nome tem de ser exato
}

void testFadeCommands() {
    using namespace smartplayer::protocol;
    auto a = parseCommand(R"({"cmd":"fade_out","time":2.5})");
    CHECK(a.command && a.command->type == CommandType::FadeOut && a.command->time == 2.5);
    auto b = parseCommand(R"({"cmd":"fade_out_hold"})");
    CHECK(b.command && b.command->type == CommandType::FadeOutHold && b.command->time == 3.0);
    CHECK(!parseCommand(R"({"cmd":"fade_out","time":-1})").command);
    CHECK(!parseCommand(R"({"cmd":"fade_out_hold","time":61})").command);
    CHECK(!parseCommand(R"({"cmd":"fade_out","time":"3"})").command);
    CHECK(parseCommand(R"({"cmd":"fade_out","time":0})").command.has_value());
    Command c;
    c.type = CommandType::FadeOutHold;
    c.time = 4.0;
    auto rt = parseCommand(serializeCommand(c));
    CHECK(rt.command && rt.command->type == CommandType::FadeOutHold && rt.command->time == 4.0);
    Command d;
    d.type = CommandType::FadeOut;
    d.time = 1.5;
    auto rt2 = parseCommand(serializeCommand(d));
    CHECK(rt2.command && rt2.command->type == CommandType::FadeOut && rt2.command->time == 1.5);
}

// Um PC com um so ecra: esse ecra e o do operador (Studio + Windows) e nunca pode ser a saida.
// Menu "Saidas": que ecras ha, que saidas existem e quais estao ativas (check) ou nao.
void testOutputsOverview() {
    using namespace smartplayer;
    protocol::DisplayInfo main, proj;
    main.id = "\\\\.\\DISPLAY1"; main.name = "Operador"; main.adapter = "GPU A"; main.width = 2560; main.height = 1440;
    main.refreshHz = 60; main.primary = true; main.index = 0;
    proj.id = "\\\\.\\DISPLAY2"; proj.name = "Projetor"; proj.adapter = "GPU B"; proj.width = 1920; proj.height = 1080;
    proj.refreshHz = 50; proj.index = 1;
    Output o1; o1.id = "o1"; o1.name = "Saida 1"; o1.type = OutputType::Display; o1.displayId = proj.id;
    Output o2; o2.id = "o2"; o2.name = "Saida 2"; o2.type = OutputType::Display; o2.enabled = false; o2.displayId = main.id;
    Output o3; o3.id = "o3"; o3.name = "NDI"; o3.type = OutputType::Ndi;
    protocol::OutputStatus s1; s1.id = "o1"; s1.ok = true; s1.detail = "Projetor";
    protocol::OutputStatus s3; s3.id = "o3"; s3.ok = false; s3.error = "sem rede";

    // Motor ligado: a saida 1 esta no ar; a 2 esta desligada; a NDI falhou.
    auto ov = buildOutputsOverview({main, proj}, {o1, o2, o3}, {s1, s3}, true);
    CHECK(ov.displays.size() == 2 && ov.outputs.size() == 3);
    CHECK(!ov.displays[0].inUse && ov.displays[0].display.primary);
    CHECK(ov.displays[1].inUse && ov.displays[1].outputNames.size() == 1 && ov.displays[1].outputNames[0] == "Saida 1");
    CHECK(ov.outputs[0].active && ov.outputs[0].display && ov.outputs[0].display->id == proj.id);
    CHECK(!ov.outputs[1].active && !ov.outputs[1].enabled && ov.outputs[1].display && ov.outputs[1].display->primary);
    CHECK(!ov.outputs[2].active && ov.outputs[2].enabled && !ov.outputs[2].display && ov.outputs[2].error == "sem rede");
    CHECK(ov.outputs[0].detail == "Projetor");

    // Sem motor nada esta "ativo", mas os ecras e as saidas continuam a listar-se.
    auto off = buildOutputsOverview({main, proj}, {o1, o2, o3}, {}, false);
    CHECK(!off.outputs[0].active && !off.displays[1].inUse && off.outputs[0].display);

    // Saida sem id de ecra usa o indice; com id que ja nao existe fica sem ecra (nunca salta para outro).
    Output byIndex; byIndex.id = "o4"; byIndex.type = OutputType::Display; byIndex.monitor = 1;
    Output gone; gone.id = "o5"; gone.type = OutputType::Display; gone.displayId = "\\\\.\\DISPLAY9";
    auto ov2 = buildOutputsOverview({main, proj}, {byIndex, gone}, {}, true);
    CHECK(ov2.outputs[0].display && ov2.outputs[0].display->id == proj.id);
    CHECK(!ov2.outputs[1].display);

    // Um unico ecra e sem saidas: lista so o ecra, sem usar.
    auto solo = buildOutputsOverview({main}, {}, {}, true);
    CHECK(solo.displays.size() == 1 && !solo.displays[0].inUse && solo.outputs.empty());
}

void testOutputPlacement() {
    using smartplayer::OutputType;
    using smartplayer::PlacementKind;
    using smartplayer::decideOutputPlacement;
    // Sem ecra externo (0 ou 1 ecra), um Display vira janela pequena - mesmo que o ecra "exista".
    CHECK(decideOutputPlacement(OutputType::Display, 1, true) == PlacementKind::SmallWindow);
    CHECK(decideOutputPlacement(OutputType::Display, 1, false) == PlacementKind::SmallWindow);
    CHECK(decideOutputPlacement(OutputType::Display, 0, false) == PlacementKind::SmallWindow);
    // Com dois ou mais ecras: ecra inteiro se o ecra configurado existe; senao, o aviso de ecra em falta.
    CHECK(decideOutputPlacement(OutputType::Display, 2, true) == PlacementKind::Fullscreen);
    CHECK(decideOutputPlacement(OutputType::Display, 3, true) == PlacementKind::Fullscreen);
    CHECK(decideOutputPlacement(OutputType::Display, 2, false) == PlacementKind::MissingScreen);
    // O ecra principal do Windows e o do operador: mesmo havendo mais ecras, uma saida Display
    // configurada nele abre em janela pequena e nunca o ocupa.
    CHECK(decideOutputPlacement(OutputType::Display, 2, true, true) == PlacementKind::SmallWindow);
    CHECK(decideOutputPlacement(OutputType::Display, 3, true, true) == PlacementKind::SmallWindow);
    CHECK(decideOutputPlacement(OutputType::Display, 2, true, false) == PlacementKind::Fullscreen);
    CHECK(decideOutputPlacement(OutputType::Display, 2, false, true) == PlacementKind::MissingScreen);
    CHECK(decideOutputPlacement(OutputType::Window, 2, true, true) == PlacementKind::Window);
    // O tipo Window e sempre uma janela normal; nao depende dos ecras.
    CHECK(decideOutputPlacement(OutputType::Window, 1, true) == PlacementKind::Window);
    CHECK(decideOutputPlacement(OutputType::Window, 2, false) == PlacementKind::Window);

    // Tamanho da janela pequena: cabe em 640x360 mantendo a proporcao do canvas.
    auto sz = smartplayer::smallOutputSize(1920, 1080);
    CHECK(sz.width == 640 && sz.height == 360);
    sz = smartplayer::smallOutputSize(1080, 1920); // vertical
    CHECK(sz.height == 360 && sz.width == 203);
    sz = smartplayer::smallOutputSize(10752, 1920); // ultra-panoramico
    CHECK(sz.width == 640 && sz.height == 114);
    sz = smartplayer::smallOutputSize(0, 0); // canvas invalido: tamanho por omissao
    CHECK(sz.width == 640 && sz.height == 360);
    sz = smartplayer::smallOutputSize(100000, 100); // nunca fica minusculo
    CHECK(sz.width == 640 && sz.height >= 90);
}

// Modelo de media (analise de ficheiros) e perfil da maquina: ida e volta em JSON.
void testMediaModel() {
    MediaFileInfo m;
    m.ok = true;
    m.container = "mov,mp4,m4a,3gp,3g2,mj2";
    m.hasVideo = true;
    m.codec = "prores";
    m.profile = "4444";
    m.fourcc = "ap4h";
    m.width = 3840;
    m.height = 2160;
    m.bitDepth = 12;
    m.chroma = "444";
    m.hasAlpha = true;
    m.fpsNominal = 25.0;
    m.fpsAverage = 24.9;
    m.variableFps = true;
    m.fieldOrder = FieldOrder::Interlaced;
    m.bitrateAvgMbps = 700.5;
    m.bitratePeakMbps = 900.25;
    m.intraOnly = true;
    m.colorSpace = "bt709";
    m.hdr = true;
    m.durationSec = 12.5;
    m.audioStreams = 2;
    m.audioCodec = "pcm_s16le";
    m.rotation = 90;
    const MediaFileInfo r = mediaFileInfoFromJson(mediaFileInfoToJson(m));
    CHECK(r.ok && r.hasVideo && !r.isStill);
    CHECK(r.codec == "prores" && r.profile == "4444" && r.fourcc == "ap4h");
    CHECK(r.width == 3840 && r.height == 2160 && r.bitDepth == 12 && r.chroma == "444");
    CHECK(r.hasAlpha && r.variableFps && r.intraOnly && r.hdr);
    CHECK(r.fieldOrder == FieldOrder::Interlaced);
    CHECK(r.fpsNominal == 25.0 && r.fpsAverage == 24.9);
    CHECK(r.bitrateAvgMbps == 700.5 && r.bitratePeakMbps == 900.25);
    CHECK(r.durationSec == 12.5 && r.audioStreams == 2 && r.audioCodec == "pcm_s16le" && r.rotation == 90);
    CHECK(r.colorSpace == "bt709" && r.container == m.container);

    // Lixo nunca lanca nem passa por valido.
    CHECK(!mediaFileInfoFromJson("lixo").ok);
    CHECK(!mediaFileInfoFromJson("").ok);
    CHECK(!mediaFileInfoFromJson("{\"width\":\"x\"}").ok);
    CHECK(mediaFileInfoFromJson("{\"width\":\"x\"}").width == 0);
    CHECK(mediaFileInfoFromJson("{\"ok\":true,\"codec\":\"h264\",\"extra\":[1,2]}").codec == "h264");

    MachineProfile p;
    GpuProfile g;
    g.name = "AMD Radeon PRO W6800";
    g.vendor = "amd";
    g.vramMb = 32768;
    g.inUse = true;
    p.gpus.push_back(g);
    p.hwProbeOk = true;
    p.hwDecode.push_back({"h264", 8, "420", 4096, 4096});
    p.hwDecode.push_back({"hevc", 10, "420", 8192, 4320});
    p.hwEncoders = {"h264_amf"};
    p.cpuName = "Intel i7-3770";
    p.cpuThreads = 8;
    p.ramMb = 32768;
    p.diskReadMBps = 1500.5;
    p.driver = "31.0.1";
    p.ffmpegVersion = "n9.0.2";
    p.capturedAt = "2026-11-23T21:00:00Z";
    const MachineProfile q = machineProfileFromJson(machineProfileToJson(p));
    CHECK(q.version == 1 && q.hwProbeOk);
    CHECK(q.gpus.size() == 1 && q.gpus[0].name == g.name && q.gpus[0].vendor == "amd");
    CHECK(q.gpus[0].vramMb == 32768 && q.gpus[0].inUse);
    CHECK(q.hwDecode.size() == 2 && q.hwDecode[0].codec == "h264" && q.hwDecode[0].maxWidth == 4096);
    CHECK(q.hwDecode[1].bitDepth == 10 && q.hwDecode[1].chroma == "420" && q.hwDecode[1].maxHeight == 4320);
    CHECK(q.hwEncoders.size() == 1 && q.hwEncoders[0] == "h264_amf");
    CHECK(q.cpuName == p.cpuName && q.cpuThreads == 8 && q.ramMb == 32768);
    CHECK(q.diskReadMBps == 1500.5 && q.driver == "31.0.1" && q.ffmpegVersion == "n9.0.2");
    CHECK(q.capturedAt == p.capturedAt);

    CHECK(!machineProfileFromJson("{").hwProbeOk);
    CHECK(!machineProfileFromJson("").hwProbeOk);
    CHECK(machineProfileFromJson("{\"hwProbeOk\":true,\"campoNovo\":1}").hwProbeOk);
    CHECK(paths::machineProfileFile().filename() == "machine_profile.json");
}

// Veredito verde/amarelo/vermelho (spec codecs, seccao 5).
namespace {
bool hasReason(const Verdict& v, ReasonCode c) {
    for (const auto& r : v.reasons)
        if (r.code == c) return true;
    return false;
}
DecodeTest decodeOk(double speed) {
    DecodeTest t;
    t.done = true;
    t.ok = true;
    t.speed = speed;
    return t;
}
} // namespace

void testVerdict() {
    MachineProfile P;
    P.hwProbeOk = true;
    P.hwDecode.push_back({"h264", 8, "420", 4096, 4096});
    P.hwDecode.push_back({"hevc", 10, "420", 8192, 4320});
    P.diskReadMBps = 1500;
    GpuProfile g;
    g.name = "gpu";
    P.gpus.push_back(g);

    MediaFileInfo V; // H.264 1920x1080 25 fps
    V.ok = true;
    V.hasVideo = true;
    V.codec = "h264";
    V.width = 1920;
    V.height = 1080;
    V.bitDepth = 8;
    V.chroma = "420";
    V.fpsNominal = V.fpsAverage = 25;
    V.bitrateAvgMbps = 20;
    V.bitratePeakMbps = 40;

    auto run = [&](const MachineProfile& mp, const MediaFileInfo& mi, std::optional<DecodeTest> t,
                   EngineTiers tiers = EngineTiers{}) {
        VerdictContext c;
        c.tiers = tiers;
        c.test = t;
        return computeVerdict(mp, mi, c);
    };

    // Imagem fixa e so audio: verde sem razoes. Ficheiro que nao abre: vermelho.
    MediaFileInfo still;
    still.ok = true;
    still.isStill = true;
    still.hasVideo = true;
    still.width = 1920;
    still.height = 1080;
    Verdict v = run(P, still, std::nullopt);
    CHECK(v.level == Level::Green && v.reasons.empty());
    MediaFileInfo audio;
    audio.ok = true;
    audio.audioStreams = 1;
    v = run(P, audio, std::nullopt);
    CHECK(v.level == Level::Green && v.reasons.empty());
    MediaFileInfo bad;
    bad.error = "nao abre";
    v = run(P, bad, std::nullopt);
    CHECK(v.level == Level::Red && hasReason(v, ReasonCode::CannotOpen));

    // Sem teste real nunca ha verde; a velocidade decide.
    v = run(P, V, decodeOk(6.0));
    CHECK(v.level == Level::Green && v.tier == Tier::Software && v.reasons.empty());
    v = run(P, V, decodeOk(1.5));
    CHECK(v.level == Level::Yellow && hasReason(v, ReasonCode::SlowDecode));
    v = run(P, V, decodeOk(1.0));
    CHECK(v.level == Level::Red && hasReason(v, ReasonCode::SlowDecode));
    DecodeTest failed;
    failed.done = true;
    failed.error = "falhou";
    v = run(P, V, failed);
    CHECK(v.level == Level::Red && hasReason(v, ReasonCode::CannotOpen));
    v = run(P, V, std::nullopt);
    CHECK(v.level == Level::Yellow && hasReason(v, ReasonCode::NotTested));

    // Avisos amarelos: fps variavel, entrelacado, HDR.
    MediaFileInfo w = V;
    w.variableFps = true;
    v = run(P, w, decodeOk(6.0));
    CHECK(v.level == Level::Yellow && hasReason(v, ReasonCode::VariableFps));
    w = V;
    w.fieldOrder = FieldOrder::Interlaced;
    v = run(P, w, decodeOk(6.0));
    CHECK(v.level == Level::Yellow && hasReason(v, ReasonCode::Interlaced));
    w = V;
    w.hdr = true;
    v = run(P, w, decodeOk(6.0));
    CHECK(v.level == Level::Yellow && hasReason(v, ReasonCode::Hdr));

    // Tamanho: o limite e da textura do video, nao do canvas.
    w = V;
    w.width = 20000;
    v = run(P, w, decodeOk(6.0));
    CHECK(v.level == Level::Red && hasReason(v, ReasonCode::TooLarge));
    VerdictContext wide;
    wide.canvasWidth = 10752;
    wide.canvasHeight = 1920;
    wide.test = decodeOk(6.0);
    v = computeVerdict(P, V, wide);
    CHECK(!hasReason(v, ReasonCode::TooLarge) && v.level == Level::Green);

    // Disco.
    MachineProfile slowDisk = P;
    slowDisk.diskReadMBps = 300;
    w = V;
    w.bitratePeakMbps = 900;
    w.bitrateAvgMbps = 800;
    v = run(slowDisk, w, decodeOk(6.0));
    CHECK(v.level == Level::Red && hasReason(v, ReasonCode::DiskTooSlow));
    MachineProfile noDisk = P;
    noDisk.diskReadMBps = 0;
    w = V;
    w.bitrateAvgMbps = 150;
    w.bitratePeakMbps = 150;
    v = run(noDisk, w, decodeOk(6.0));
    CHECK(v.level == Level::Yellow && hasReason(v, ReasonCode::DiskUnknown));
    v = run(noDisk, V, decodeOk(6.0));
    CHECK(!hasReason(v, ReasonCode::DiskUnknown) && v.level == Level::Green);

    // Caminhos: hardware so com sondagem boa e capacidade que cobre o ficheiro.
    EngineTiers hw;
    hw.hardware = true;
    v = run(P, V, decodeOk(6.0), hw);
    CHECK(v.tier == Tier::Hardware && v.level == Level::Green);
    w = V;
    w.width = 8192;
    w.height = 4320;
    v = run(P, w, decodeOk(6.0), hw);
    CHECK(v.tier == Tier::Software);
    MachineProfile blind = P;
    blind.hwProbeOk = false;
    v = run(blind, V, decodeOk(6.0), hw);
    CHECK(v.tier == Tier::Software && hasReason(v, ReasonCode::HwProbeFailed) && v.level == Level::Yellow);
    w = V;
    w.codec = "hap";
    w.hapVariant = "hap_q";
    EngineTiers gpu;
    gpu.gpu = true;
    v = run(P, w, decodeOk(6.0), gpu);
    CHECK(v.tier == Tier::Gpu);
    w.hapVariant = "hap_r";
    v = run(P, w, decodeOk(6.0), gpu);
    CHECK(v.level == Level::Red && hasReason(v, ReasonCode::UnsupportedVariant));
    EngineTiers none;
    none.software = false;
    v = run(P, V, decodeOk(6.0), none);
    CHECK(v.level == Level::Red && v.tier == Tier::None);

    // Motor de hoje: software, hardware (D3D11VA) e GPU direta (HAP). Sem dizer nada, o veredito
    // conta com o hardware: um H.264 que a placa cobre toca por hardware.
    const EngineTiers now = currentEngineTiers();
    CHECK(now.software && now.hardware && now.gpu);
    VerdictContext byDefault;
    byDefault.test = decodeOk(6.0);
    v = computeVerdict(P, V, byDefault);
    CHECK(v.tier == Tier::Hardware && v.level == Level::Green);
    byDefault.tiers = EngineTiers{}; // quem quer so software di-lo
    v = computeVerdict(P, V, byDefault);
    CHECK(v.tier == Tier::Software);
    // HAP no motor de hoje: um hap_q com teste bom toca pela GPU e fica verde; as variantes que nao tocamos ficam
    // vermelhas; HAP Q Alpha nao tem caminho direto (o teste real decide pelo software).
    VerdictContext hapCtx;
    hapCtx.test = decodeOk(6.0);
    MediaFileInfo hq = V;
    hq.codec = "hap";
    hq.hapVariant = "hap_q";
    v = computeVerdict(P, hq, hapCtx);
    CHECK(v.tier == Tier::Gpu && v.level == Level::Green);
    hq.hapVariant = "hap_r";
    v = computeVerdict(P, hq, hapCtx);
    CHECK(v.level == Level::Red && hasReason(v, ReasonCode::UnsupportedVariant));
    hq.hapVariant = "hap_q_alpha";
    v = computeVerdict(P, hq, hapCtx);
    CHECK(v.tier == Tier::Software);


    // Todas as razoes tem texto.
    const ReasonCode all[] = {ReasonCode::CannotOpen,  ReasonCode::NotTested,   ReasonCode::SlowDecode,
                              ReasonCode::VariableFps, ReasonCode::Interlaced,  ReasonCode::Hdr,
                              ReasonCode::TooLarge,    ReasonCode::DiskTooSlow, ReasonCode::DiskUnknown,
                              ReasonCode::HwProbeFailed, ReasonCode::UnsupportedVariant};
    for (const ReasonCode c : all) CHECK(!reasonText(Reason{c, "x"}).empty());
}

// Escolha do formato de otimizacao (spec codecs, seccao 7): so a decisao, sem converter nada.
namespace {
bool hasWarning(const OptimizeProposal& p, OptWarning w) {
    for (const auto x : p.warnings)
        if (x == w) return true;
    return false;
}
Verdict redSlow() {
    Verdict v;
    v.level = Level::Red;
    v.tier = Tier::Software;
    v.reasons.push_back({ReasonCode::SlowDecode, "0.5x"});
    return v;
}
} // namespace

void testOptimizePlan() {
    MachineProfile P;
    P.hwProbeOk = true;
    P.hwDecode.push_back({"h264", 8, "420", 4096, 4096});
    P.diskReadMBps = 1500;

    MediaFileInfo prores; // ProRes 4444 12 bit com alpha, 4K
    prores.ok = true;
    prores.hasVideo = true;
    prores.codec = "prores";
    prores.width = 3840;
    prores.height = 2160;
    prores.bitDepth = 12;
    prores.chroma = "444";
    prores.hasAlpha = true;
    prores.fpsNominal = prores.fpsAverage = 25;

    OptimizeContext ctx;

    // Verde, sem fixa e so audio: nada a fazer.
    MediaFileInfo hd;
    hd.ok = true;
    hd.hasVideo = true;
    hd.codec = "h264";
    hd.width = 1920;
    hd.height = 1080;
    hd.fpsNominal = hd.fpsAverage = 25;
    Verdict green;
    green.level = Level::Green;
    green.tier = Tier::Software;
    CHECK(chooseOptimizeTarget(P, hd, green, ctx).target == OptTarget::None);
    MediaFileInfo still = hd;
    still.isStill = true;
    CHECK(chooseOptimizeTarget(P, still, redSlow(), ctx).target == OptTarget::None);
    MediaFileInfo audio;
    audio.ok = true;
    CHECK(chooseOptimizeTarget(P, audio, redSlow(), ctx).target == OptTarget::None);
    // So falta o teste real, ou nao abre: otimizar nao resolve.
    Verdict untested;
    untested.level = Level::Yellow;
    untested.reasons.push_back({ReasonCode::NotTested, ""});
    CHECK(chooseOptimizeTarget(P, hd, untested, ctx).target == OptTarget::None);
    Verdict broken;
    broken.reasons.push_back({ReasonCode::CannotOpen, ""});
    CHECK(chooseOptimizeTarget(P, hd, broken, ctx).target == OptTarget::None);

    // Alpha: so HAP Alpha; nunca muda resolucao nem fps.
    OptimizeProposal p = chooseOptimizeTarget(P, prores, redSlow(), ctx);
    CHECK(p.target == OptTarget::HapAlpha);
    CHECK(hasWarning(p, OptWarning::BitDepthReduced));
    CHECK(!hasWarning(p, OptWarning::AlphaLost));
    CHECK(p.outWidth == 3840 && p.outHeight == 2160 && p.outFps == 25);
    ctx.quality = OptQuality::Quality;
    ctx.hapQAlphaAvailable = true;
    CHECK(chooseOptimizeTarget(P, prores, redSlow(), ctx).target == OptTarget::HapQAlpha);
    ctx.hapQAlphaAvailable = false;
    CHECK(chooseOptimizeTarget(P, prores, redSlow(), ctx).target == OptTarget::HapAlpha);

    // Sem alpha: equilibrado = HAP, qualidade = HAP Q.
    MediaFileInfo opaque = prores;
    opaque.hasAlpha = false;
    opaque.bitDepth = 10;
    opaque.chroma = "422";
    ctx.quality = OptQuality::Quality;
    p = chooseOptimizeTarget(P, opaque, redSlow(), ctx);
    CHECK(p.target == OptTarget::HapQ);
    CHECK(hasWarning(p, OptWarning::BitDepthReduced) && hasWarning(p, OptWarning::ChromaReduced));
    ctx.quality = OptQuality::Balanced;
    CHECK(chooseOptimizeTarget(P, opaque, redSlow(), ctx).target == OptTarget::Hap);

    // Disco lento: H.264 intra so sem alpha, com descodificador e codificador de hardware.
    MachineProfile slow = P;
    slow.diskReadMBps = 200;
    slow.hwEncoders = {"h264_amf"};
    p = chooseOptimizeTarget(slow, opaque, redSlow(), ctx);
    CHECK(p.target == OptTarget::H264Intra);
    CHECK(p.outWidth == 3840 && p.outHeight == 2160);
    p = chooseOptimizeTarget(slow, prores, redSlow(), ctx); // com alpha
    CHECK(p.target == OptTarget::HapAlpha && hasWarning(p, OptWarning::DiskMayBeSlow));
    MachineProfile noEnc = slow;
    noEnc.hwEncoders.clear();
    p = chooseOptimizeTarget(noEnc, opaque, redSlow(), ctx);
    CHECK(p.target == OptTarget::Hap && hasWarning(p, OptWarning::DiskMayBeSlow));

    // Fps variavel: passa a constante igual ao medio.
    MediaFileInfo vfr = hd;
    vfr.variableFps = true;
    vfr.fpsAverage = 29.97;
    vfr.fpsNominal = 30;
    Verdict yellowVfr;
    yellowVfr.level = Level::Yellow;
    yellowVfr.reasons.push_back({ReasonCode::VariableFps, ""});
    p = chooseOptimizeTarget(P, vfr, yellowVfr, ctx);
    CHECK(p.target == OptTarget::Hap && p.outFps == 29.97 && hasWarning(p, OptWarning::VfrToCfr));
    CHECK(p.outWidth == 1920 && p.outHeight == 1080);

    // Maior que a textura da placa: sem solucao.
    MediaFileInfo huge = hd;
    huge.width = 20000;
    p = chooseOptimizeTarget(P, huge, redSlow(), ctx);
    CHECK(p.target == OptTarget::None && hasWarning(p, OptWarning::NoSolution));
}

void testPixelFormat() {
    struct Row {
        const char* name;
        int planes, bits, csx, csy;
        bool alpha, rgb, gray, jpeg;
    };
    const Row rows[] = {
        {"yuv420p", 3, 8, 1, 1, false, false, false, false},
        {"yuv422p", 3, 8, 1, 0, false, false, false, false},
        {"yuv444p", 3, 8, 0, 0, false, false, false, false},
        {"yuvj420p", 3, 8, 1, 1, false, false, false, true},
        {"yuvj422p", 3, 8, 1, 0, false, false, false, true},
        {"yuvj444p", 3, 8, 0, 0, false, false, false, true},
        {"yuva420p", 4, 8, 1, 1, true, false, false, false},
        {"yuva422p", 4, 8, 1, 0, true, false, false, false},
        {"yuva444p", 4, 8, 0, 0, true, false, false, false},
        {"yuv420p9le", 3, 9, 1, 1, false, false, false, false},
        {"yuv420p10le", 3, 10, 1, 1, false, false, false, false},
        {"yuv420p12le", 3, 12, 1, 1, false, false, false, false},
        {"yuv420p16le", 3, 16, 1, 1, false, false, false, false},
        {"yuv422p10le", 3, 10, 1, 0, false, false, false, false},
        {"yuv444p12le", 3, 12, 0, 0, false, false, false, false},
        {"yuv444p16le", 3, 16, 0, 0, false, false, false, false},
        {"yuva444p10le", 4, 10, 0, 0, true, false, false, false},
        {"gray", 1, 8, 0, 0, false, false, true, false},
        {"gray10le", 1, 10, 0, 0, false, false, true, false},
        {"gray12le", 1, 12, 0, 0, false, false, true, false},
        {"gbrp", 3, 8, 0, 0, false, true, false, false},
        {"gbrap", 4, 8, 0, 0, true, true, false, false},
        {"gbrp10le", 3, 10, 0, 0, false, true, false, false},
        {"gbrap12le", 4, 12, 0, 0, true, true, false, false},
    };
    for (const Row& r : rows) {
        const PixelFormatInfo f = classifyPixelFormat(r.name);
        CHECK(f.supported);
        CHECK(f.layout == PlaneLayout::Planar);
        CHECK(f.planes == r.planes);
        CHECK(f.bitDepth == r.bits);
        CHECK(f.chromaShiftX == r.csx && f.chromaShiftY == r.csy);
        CHECK(f.hasAlpha == r.alpha);
        CHECK(f.rgbPlanar == r.rgb);
        CHECK(f.gray == r.gray);
        CHECK(f.jpegRange == r.jpeg);
    }
    // Tudo o resto vai para o caminho de reserva (sws_scale -> BGRA). NV12/P010 são do caminho H.
    for (const char* name : {"yuv420p10be", "bgra", "bgr24", "rgb24", "pal8", "nv12", "p010le", "yuv420p11le",
                             "yuv420p10", "yuvj420p10le", "yuv440p", "yuv411p", "gbrpf32le", "", "lixo"}) {
        const PixelFormatInfo f = classifyPixelFormat(name);
        CHECK(!f.supported);
        CHECK(f.layout == PlaneLayout::Packed);
        CHECK(f.planes == 0);
    }

    // resolveColor: etiqueta do ficheiro; sem etiqueta, 709 a partir de 720 linhas e 601 abaixo.
    struct ColorCase {
        const char* space;
        const char* range;
        int height;
        bool jpeg;
        YuvMatrix matrix;
        bool full;
    };
    const ColorCase cases[] = {
        {"bt709", "tv", 1080, false, YuvMatrix::Bt709, false},
        {"smpte170m", "pc", 480, false, YuvMatrix::Bt601, true},
        {"bt470bg", "tv", 576, false, YuvMatrix::Bt601, false},
        {"bt2020nc", "limited", 2160, false, YuvMatrix::Bt2020, false},
        {"bt2020_ncl", "full", 2160, false, YuvMatrix::Bt2020, true},
        {"bt709", "tv", 480, false, YuvMatrix::Bt709, false}, // a etiqueta ganha à altura
        {"", "", 576, false, YuvMatrix::Bt601, false},
        {"", "", 719, false, YuvMatrix::Bt601, false},
        {"", "", 720, false, YuvMatrix::Bt709, false},
        {"", "", 1080, false, YuvMatrix::Bt709, false},
        {"unknown", "unknown", 300, false, YuvMatrix::Bt601, false},
        {"", "", 1080, true, YuvMatrix::Bt709, true}, // yuvj*: o intervalo é sempre completo
        {"smpte170m", "tv", 480, true, YuvMatrix::Bt601, true},
    };
    for (const ColorCase& c : cases) {
        const ColorParams p = resolveColor(c.space, c.range, c.height, c.jpeg);
        CHECK(p.matrix == c.matrix);
        CHECK(p.fullRange == c.full);
    }

    // yuvToRgbParams: aplicada em double, a matriz tem de dar preto, branco e cinzento médio certos.
    struct Coef { YuvMatrix m; double kr, kb; };
    const Coef coefs[] = {{YuvMatrix::Bt601, 0.299, 0.114}, {YuvMatrix::Bt709, 0.2126, 0.0722},
                          {YuvMatrix::Bt2020, 0.2627, 0.0593}};
    auto apply = [](const YuvToRgb& p, double y, double cb, double cr, double out[3]) {
        const double Y = y * p.yScale + p.yBias, U = cb * p.cScale + p.cBias, V = cr * p.cScale + p.cBias;
        for (int i = 0; i < 3; ++i) out[i] = p.m[i][0] * Y + p.m[i][1] * U + p.m[i][2] * V + p.offset[i];
    };
    for (const Coef& c : coefs)
        for (const int bits : {8, 10, 12, 16})
            for (const bool full : {false, true}) {
                const YuvToRgb p = yuvToRgbParams(ColorParams{c.m, full}, bits);
                const double top = std::ldexp(1.0, bits) - 1.0; // 2^bits - 1
                const double sh = std::ldexp(1.0, bits - 8);    // 2^(bits-8)
                const double yMin = full ? 0.0 : 16.0 * sh, yMax = full ? top : 235.0 * sh;
                const double centre = 128.0 * sh;
                double rgb[3];
                apply(p, yMin / top, centre / top, centre / top, rgb);
                for (double v : rgb) CHECK(std::fabs(v - 0.0) < 0.002);
                apply(p, yMax / top, centre / top, centre / top, rgb);
                for (double v : rgb) CHECK(std::fabs(v - 1.0) < 0.002);
                apply(p, 0.5 * (yMin + yMax) / top, centre / top, centre / top, rgb);
                for (double v : rgb) CHECK(std::fabs(v - 0.5) < 0.002);
                // Matriz certa: um vermelho puro tem de dar R~1, G~0, B~0 (Kr/Kb do padrão).
                const double yR = c.kr, cbR = -c.kr / (2.0 * (1.0 - c.kb)), crR = 0.5;
                const double rng = full ? top : 219.0 * sh, crng = full ? top : 224.0 * sh;
                const double yBlack = full ? 0.0 : 16.0 * sh;
                apply(p, (yBlack + yR * rng) / top, (centre + cbR * crng) / top, (centre + crR * crng) / top, rgb);
                CHECK(rgb[0] > 0.99 && rgb[1] < 0.01 && rgb[2] < 0.01);
            }
    // Valores do spec: vermelho BT.709 limited 8 bit (Y=63, Cb=102, Cr=240).
    {
        const YuvToRgb p = yuvToRgbParams(ColorParams{YuvMatrix::Bt709, false}, 8);
        double rgb[3];
        apply(p, 63.0 / 255.0, 102.0 / 255.0, 240.0 / 255.0, rgb);
        CHECK(rgb[0] > 0.98 && rgb[1] < 0.02 && rgb[2] < 0.02);
    }
    // Posição do croma: esquerda (H.264/HEVC sem etiqueta), centro (JPEG), topo.
    {
        const PixelFormatInfo p420 = classifyPixelFormat("yuv420p"), p422 = classifyPixelFormat("yuv422p"),
                              p444 = classifyPixelFormat("yuv444p"), pj = classifyPixelFormat("yuvj420p");
        CHECK(resolveChromaOffset("", p420).x == 0.25f && resolveChromaOffset("", p420).y == 0.f);
        CHECK(resolveChromaOffset("unspecified", p420).x == 0.25f);
        CHECK(resolveChromaOffset("left", p420).x == 0.25f && resolveChromaOffset("left", p420).y == 0.f);
        CHECK(resolveChromaOffset("center", p420).x == 0.f && resolveChromaOffset("center", p420).y == 0.f);
        CHECK(resolveChromaOffset("topleft", p420).x == 0.25f && resolveChromaOffset("topleft", p420).y == 0.25f);
        CHECK(resolveChromaOffset("bottomleft", p420).y == -0.25f);
        CHECK(resolveChromaOffset("", pj).x == 0.f);                          // JPEG: centro
        CHECK(resolveChromaOffset("", p422).x == 0.25f && resolveChromaOffset("top", p422).y == 0.f); // 4:2:2: sem subamostragem vertical
        CHECK(resolveChromaOffset("", p444).x == 0.f && resolveChromaOffset("topleft", p444).y == 0.f);
    }
    // Bits fora do intervalo não rebentam: usam 8 ou 16.
    {
        const YuvToRgb lo = yuvToRgbParams(ColorParams{}, 0);
        const YuvToRgb hi = yuvToRgbParams(ColorParams{}, 99);
        CHECK(std::isfinite(lo.yScale) && std::isfinite(hi.yScale));
    }
}

void testPlaybackPolicy() {
    MachineProfile prof;
    prof.hwProbeOk = true;
    prof.hwDecode = {{"h264", 8, "420", 4096, 4096}, {"hevc", 10, "420", 8192, 8192}, {"hevc", 8, "420", 8192, 8192}};
    MediaFileInfo h264;
    h264.ok = true;
    h264.hasVideo = true;
    h264.codec = "h264";
    h264.width = 1920;
    h264.height = 1080;
    h264.bitDepth = 8;
    h264.chroma = "420";
    const MachineProfile none; // sem perfil

    // --- choosePlaybackPath
    PathChoice c = choosePlaybackPath(prof, true, h264, false, false, 0);
    CHECK(c.tier == Tier::Hardware && c.tryHardware);
    c = choosePlaybackPath(none, false, h264, false, false, 0); // sem perfil: tenta na mesma
    CHECK(c.tier == Tier::Hardware && c.tryHardware);
    MachineProfile failed;                                       // a sondagem correu e falhou
    c = choosePlaybackPath(failed, true, h264, false, false, 0);
    CHECK(c.tier == Tier::Software && !c.tryHardware && c.why.find("sondagem") != std::string::npos);
    MediaFileInfo big = h264; // a placa disse que só faz 4096
    big.width = 8192;
    big.height = 4320;
    c = choosePlaybackPath(prof, true, big, false, false, 0);
    CHECK(c.tier == Tier::Software && !c.tryHardware && !c.why.empty());
    MediaFileInfo hevc10 = h264;
    hevc10.codec = "hevc";
    hevc10.bitDepth = 10;
    c = choosePlaybackPath(prof, true, hevc10, false, false, 0);
    CHECK(c.tryHardware);
    MediaFileInfo hevc422 = hevc10; // 10 bit 4:2:2: o D3D11VA não faz
    hevc422.chroma = "422";
    c = choosePlaybackPath(none, false, hevc422, false, false, 0);
    CHECK(c.tier == Tier::Software && !c.tryHardware);
    MediaFileInfo h264_12 = h264;
    h264_12.bitDepth = 12;
    CHECK(!choosePlaybackPath(none, false, h264_12, false, false, 0).tryHardware);
    for (const char* codec : {"prores", "hap", "notchlc", "dnxhd", "mjpeg", "mpeg2video", ""}) {
        MediaFileInfo o = h264;
        o.codec = codec;
        CHECK(!choosePlaybackPath(none, false, o, false, false, 0).tryHardware);
    }
    for (const char* codec : {"vp9", "av1", "hevc"}) {
        MediaFileInfo o = h264;
        o.codec = codec;
        CHECK(choosePlaybackPath(none, false, o, false, false, 0).tryHardware);
    }
    MediaFileInfo unknownDepth = h264; // bitDepth 0 e croma vazio = 8 bit 4:2:0
    unknownDepth.bitDepth = 0;
    unknownDepth.chroma.clear();
    CHECK(choosePlaybackPath(none, false, unknownDepth, false, false, 0).tryHardware);
    CHECK(!choosePlaybackPath(prof, true, h264, true, false, 0).tryHardware);   // WARP
    CHECK(!choosePlaybackPath(prof, true, h264, false, true, 0).tryHardware);   // dispositivo perdido
    CHECK(choosePlaybackPath(prof, true, h264, false, false, kHwSessionLimit - 1).tryHardware);
    CHECK(!choosePlaybackPath(prof, true, h264, false, false, kHwSessionLimit).tryHardware);
    CHECK(!choosePlaybackPath(prof, true, h264, false, false, kHwSessionLimit + 3).tryHardware);
    MediaFileInfo audioOnly;
    audioOnly.ok = true;
    CHECK(choosePlaybackPath(prof, true, audioOnly, false, false, 0).tier == Tier::Software);
    MediaFileInfo still = h264;
    still.isStill = true;
    CHECK(!choosePlaybackPath(prof, true, still, false, false, 0).tryHardware);
    // hwCovers é a mesma regra do veredito.
    CHECK(hwCovers(prof, h264) && !hwCovers(prof, big) && !hwCovers(failed, h264));
    // HAP: caminho G (GPU direta) para hap, hap_alpha e hap_q, sem hardware de video; HAP Q Alpha e as variantes que
    // nao tocamos ficam no software (a decisao final e do teste real). Sem GPU a sério (WARP) ou com o dispositivo
    // perdido nao ha caminho direto. Ter as sessoes de hardware esgotadas nao afeta o HAP.
    MediaFileInfo hapInfo = h264;
    hapInfo.codec = "hap";
    hapInfo.bitDepth = 0;
    hapInfo.chroma.clear();
    for (const char* variant : {"hap", "hap_alpha", "hap_q"}) {
        hapInfo.hapVariant = variant;
        c = choosePlaybackPath(prof, true, hapInfo, false, false, 0);
        CHECK(c.tier == Tier::Gpu && !c.tryHardware && !c.why.empty());
        CHECK(choosePlaybackPath(none, false, hapInfo, false, false, 0).tier == Tier::Gpu);
        CHECK(choosePlaybackPath(prof, true, hapInfo, false, false, kHwSessionLimit + 2).tier == Tier::Gpu);
        c = choosePlaybackPath(prof, true, hapInfo, true, false, 0); // WARP
        CHECK(c.tier == Tier::Software && !c.tryHardware);
        c = choosePlaybackPath(prof, true, hapInfo, false, true, 0); // dispositivo perdido
        CHECK(c.tier == Tier::Software && !c.tryHardware);
    }
    for (const char* variant : {"hap_q_alpha", "hap_r", "hap_hdr", "hap_alpha_only", ""}) {
        hapInfo.hapVariant = variant;
        c = choosePlaybackPath(prof, true, hapInfo, false, false, 0);
        CHECK(c.tier == Tier::Software && !c.tryHardware);
    }
    CHECK(hapDirectVariant("hap") && hapDirectVariant("hap_alpha") && hapDirectVariant("hap_q"));
    CHECK(!hapDirectVariant("hap_q_alpha") && !hapDirectVariant("hap_r") && !hapDirectVariant(""));

    // --- StallWatch (relógio simulado)
    {
        StallWatch w;
        CHECK(!w.update(0.0, true, true, 0.04));
        CHECK(!w.update(0.5, true, false, 0.04));   // 0,5 s sem frame: ainda não
        CHECK(!w.update(0.99, true, false, 0.04));
        CHECK(w.update(1.01, true, false, 0.04));   // passou 1 s: dispara
        CHECK(!w.update(1.5, true, false, 0.04));   // não repete
        CHECK(!w.update(3.0, true, false, 0.04));
        w.reset();
        CHECK(!w.update(3.1, true, false, 0.04));   // reset: volta a contar de zero
        CHECK(!w.update(3.9, true, false, 0.04));
        CHECK(w.update(4.2, true, false, 0.04));    // novo bloqueio
    }
    {
        StallWatch w; // frames novos mantêm-no calado
        for (int i = 0; i < 200; ++i) CHECK(!w.update(i * 0.04, true, true, 0.04));
    }
    {
        StallWatch w; // em pausa nunca dispara, e a pausa não conta como bloqueio
        CHECK(!w.update(0.0, true, true, 0.04));
        CHECK(!w.update(10.0, false, false, 0.04));
        CHECK(!w.update(20.0, false, false, 0.04));
        CHECK(!w.update(20.5, true, false, 0.04));  // retoma: conta desde aqui
        CHECK(w.update(21.6, true, false, 0.04));
    }
    {
        StallWatch w; // 5 fps: limite = 20 frames = 4 s
        CHECK(!w.update(0.0, true, true, 0.2));
        CHECK(!w.update(3.9, true, false, 0.2));
        CHECK(w.update(4.1, true, false, 0.2));
    }
    {
        StallWatch w; // duração de frame inválida: usa 1/30 sem rebentar
        CHECK(!w.update(0.0, true, true, 0.0));
        CHECK(!w.update(0.9, true, false, -1.0));
        CHECK(w.update(1.1, true, false, std::nan("")));
    }

    // --- planPreload
    auto same = [](const std::vector<int>& a, const std::vector<int>& b) { return a == b; };
    PreloadPlan pp = planPreload({}, {}, 1);
    CHECK(pp.open.empty() && pp.drop.empty());
    pp = planPreload({}, {3}, 1); // nada a pré-carregar: descarta o que estava pronto
    CHECK(pp.open.empty() && same(pp.drop, {3}));
    pp = planPreload({5}, {}, 1);
    CHECK(same(pp.open, {5}) && pp.drop.empty());
    pp = planPreload({1, 1, 2, 3}, {}, 1); // repetidos ignorados; no máximo kMaxPreloadAhead
    CHECK(same(pp.open, {1, 2}));
    pp = planPreload({-1, 4, -7}, {}, 0); // negativos ignorados
    CHECK(same(pp.open, {4}));
    pp = planPreload({0, 0, 1}, {}, 0); // lista em loop: [0,0,1] = 0 e 1
    CHECK(same(pp.open, {0, 1}));
    pp = planPreload({7, 8}, {}, 3); // orçamento: 3 em uso + 1 = 4
    CHECK(same(pp.open, {7}));
    pp = planPreload({7, 8}, {}, kMaxOpenDecoders);
    CHECK(pp.open.empty());
    pp = planPreload({7, 8}, {}, kMaxOpenDecoders + 2);
    CHECK(pp.open.empty());
    pp = planPreload({7, 8}, {7}, 3); // 7 já pronto conta no orçamento: 3 + 1 = 4, não abre o 8
    CHECK(pp.open.empty() && pp.drop.empty());
    pp = planPreload({8, 9}, {7, 8}, 2); // a ordem mudou: descarta o 7, mantém o 8, abre o 9
    CHECK(same(pp.drop, {7}) && same(pp.open, {9}));
    pp = planPreload({7}, {7, 7}, 1); // duplicado em "prontos" não gera descartes
    CHECK(pp.open.empty() && pp.drop.empty());
    pp = planPreload({9, 8}, {8, 9}, 2); // mesmos índices por outra ordem: nada a fazer
    CHECK(pp.open.empty() && pp.drop.empty());
    pp = planPreload({1, 2, 3}, {3}, 1); // 3 já não está nos 2 primeiros: descarta e abre 1 e 2
    CHECK(same(pp.drop, {3}) && same(pp.open, {1, 2}));

    // --- adoptDecision: uma cue pré-carregada só se adota se for exatamente a que vai tocar
    {
        Cue ready;
        ready.id = "Q2";
        ready.path = "a.mp4";
        ready.inPoint = 1.0;
        ready.outPoint = 5.0;
        ready.playCount = 2;
        ready.speed = 1.0;
        const Cue want = ready;
        CHECK(adoptDecision(ready, want, 1.0, 1.0));
        Cue alt = want;
        alt.id = "Q3";
        CHECK(!adoptDecision(ready, alt, 1.0, 1.0)); // outra cue
        alt = want;
        alt.path = "b.mp4";
        CHECK(!adoptDecision(ready, alt, 1.0, 1.0)); // o ficheiro mudou
        alt = want;
        alt.inPoint = 0.5;
        CHECK(!adoptDecision(ready, alt, 1.0, 1.0));
        alt = want;
        alt.outPoint = 6.0;
        CHECK(!adoptDecision(ready, alt, 1.0, 1.0));
        alt = want;
        alt.playCount = 0;
        CHECK(!adoptDecision(ready, alt, 1.0, 1.0));
        alt = want;
        alt.speed = 2.0;
        CHECK(!adoptDecision(ready, alt, 1.0, 1.0));
        CHECK(!adoptDecision(ready, want, 1.0, 2.5)); // arranque noutro ponto (recuperação / GOTO)
        CHECK(!adoptDecision(ready, want, 0.0, 1.0)); // o pré-carregado arrancou noutro ponto
        alt = want; // parâmetros "suaves" não impedem a adoção
        alt.name = "outro nome";
        alt.volumeDb = -6.0;
        alt.fadeIn = 1.5;
        alt.crossfade = 2.0;
        alt.pauseAtEnd = true;
        CHECK(adoptDecision(ready, alt, 1.0, 1.0));
    }
}

// Snappy (HAP): vectores com bytes exactos, fluxos invalidos e ruido com guardas.
void testSnappy() {
    using Bytes = std::vector<std::uint8_t>;
    auto run = [](const Bytes& in, std::size_t cap, Bytes& out) {
        out.assign(cap, 0);
        std::size_t written = 0;
        const bool ok = snappyDecompress(in.data(), in.size(), out.data(), cap, written);
        out.resize(ok ? written : 0);
        return ok;
    };
    auto str = [](const Bytes& b) { return std::string(b.begin(), b.end()); };
    auto lengthOf = [](const Bytes& in, std::size_t& len) {
        return snappyUncompressedLength(in.data(), in.size(), len);
    };
    Bytes out;
    std::size_t len = 99;

    // Vazio
    const Bytes empty = {0x00};
    CHECK(lengthOf(empty, len) && len == 0);
    CHECK(run(empty, 0, out) && out.empty());

    // Literal curto
    const Bytes lit = {0x03, 0x08, 'a', 'b', 'c'};
    CHECK(lengthOf(lit, len) && len == 3);
    CHECK(run(lit, 3, out) && str(out) == "abc");
    CHECK(run(lit, 100, out) && str(out) == "abc"); // capacidade a mais nao muda nada

    // Corrida: copia de 1 byte de offset (tipo 1), sobreposta
    const Bytes runA = {0x08, 0x00, 'a', 0x0D, 0x01};
    CHECK(run(runA, 8, out) && str(out) == "aaaaaaaa");

    // Copia com offset de 2 bytes (tipo 2)
    const Bytes copy2 = {0x08, 0x0C, 'a', 'b', 'c', 'd', 0x0E, 0x04, 0x00};
    CHECK(run(copy2, 8, out) && str(out) == "abcdabcd");

    // Copia com offset de 4 bytes (tipo 3)
    const Bytes copy4 = {0x0A, 0x10, 'a', 'b', 'c', 'd', 'e', 0x13, 0x05, 0x00, 0x00, 0x00};
    CHECK(run(copy4, 10, out) && str(out) == "abcdeabcde");

    // Literal longo (70 bytes: o comprimento vai num byte extra)
    Bytes longLit = {0x46, 0xF0, 0x45};
    Bytes longWant;
    for (int i = 0; i < 70; ++i) {
        const std::uint8_t b = static_cast<std::uint8_t>(i * 7 + 1);
        longLit.push_back(b);
        longWant.push_back(b);
    }
    CHECK(run(longLit, 70, out) && out == longWant);

    // Invalidos: tudo tem de dar false
    const Bytes truncated = {0x03, 0x08, 'a', 'b'};
    CHECK(!run(truncated, 3, out));
    const Bytes offsetZero = {0x08, 0x00, 'a', 0x0D, 0x00};
    CHECK(!run(offsetZero, 8, out));
    const Bytes offsetTooFar = {0x08, 0x00, 'a', 0x0D, 0x02};
    CHECK(!run(offsetTooFar, 8, out));
    const Bytes huge = {0x81, 0x80, 0x80, 0x80, 0x04}; // 2^30 + 1
    CHECK(!lengthOf(huge, len));
    CHECK(!run(huge, 100, out));
    CHECK(!run(lit, 2, out));                      // capacidade menor que o declarado
    const Bytes tooShort = {0x05, 0x08, 'a', 'b', 'c'}; // declara 5, produz 3
    CHECK(!run(tooShort, 5, out));
    const Bytes tooLong = {0x02, 0x08, 'a', 'b', 'c'};  // declara 2, produz 3
    CHECK(!run(tooLong, 2, out));
    const Bytes sixByteVarint = {0x80, 0x80, 0x80, 0x80, 0x80, 0x01};
    CHECK(!lengthOf(sixByteVarint, len));
    CHECK(!lengthOf(Bytes{}, len));                // nem um byte
    CHECK(!lengthOf(Bytes{0x80}, len));            // varint truncado

    // Ruido: nunca estoira, nunca escreve fora do destino, nunca diz que escreveu mais do que cabe
    constexpr int kGuard = 16;
    std::mt19937 rng(777);
    int bad = 0;
    auto guarded = [&](const Bytes& in, std::size_t cap) {
        Bytes buf(kGuard + cap + kGuard, 0xA5);
        std::size_t written = 123456;
        const bool ok = snappyDecompress(in.data(), in.size(), buf.data() + kGuard, cap, written);
        bool guards = true;
        for (int i = 0; i < kGuard; ++i) guards = guards && buf[i] == 0xA5 && buf[kGuard + cap + i] == 0xA5;
        if (!guards) ++bad;
        if (ok && written > cap) ++bad;
    };
    for (int i = 0; i < 20000; ++i) {
        Bytes in(rng() % 65);
        for (auto& b : in) b = static_cast<std::uint8_t>(rng());
        guarded(in, rng() % 200);
    }
    const Bytes bases[] = {lit, runA, copy2, copy4, longLit};
    for (int i = 0; i < 5000; ++i) {
        Bytes in = bases[rng() % 5];
        const int n = 1 + static_cast<int>(rng() % 3);
        for (int k = 0; k < n; ++k) in[rng() % in.size()] = static_cast<std::uint8_t>(rng());
        guarded(in, 80);
    }
    CHECK(bad == 0);
}

// Frames HAP: secoes, instrucoes de descodificacao, chunks e ruido. Sem HAP Q Alpha (fora de ambito).
void testHapFormat() {
    using Bytes = std::vector<std::uint8_t>;
    auto le32 = [](Bytes& b, std::uint32_t v) {
        for (int i = 0; i < 4; ++i) b.push_back(static_cast<std::uint8_t>(v >> (8 * i)));
    };
    auto cat = [](Bytes a, const Bytes& b) {
        a.insert(a.end(), b.begin(), b.end());
        return a;
    };
    auto section = [&](std::uint8_t type, const Bytes& payload, bool ext = false) {
        Bytes s;
        if (ext) {
            s = {0, 0, 0, type};
            le32(s, static_cast<std::uint32_t>(payload.size()));
        } else {
            const std::size_t n = payload.size();
            s = {static_cast<std::uint8_t>(n), static_cast<std::uint8_t>(n >> 8), static_cast<std::uint8_t>(n >> 16), type};
        }
        return cat(s, payload);
    };
    // "Compressor" Snappy so de literais: comprimento + um literal.
    auto snappyLit = [&](const Bytes& raw) {
        Bytes s;
        std::size_t n = raw.size();
        do {
            s.push_back(static_cast<std::uint8_t>((n & 0x7F) | (n > 0x7F ? 0x80 : 0)));
            n >>= 7;
        } while (n);
        const std::size_t len = raw.size();
        if (len <= 60) {
            s.push_back(static_cast<std::uint8_t>((len - 1) << 2));
        } else if (len <= 256) {
            s.push_back(0xF0);
            s.push_back(static_cast<std::uint8_t>(len - 1));
        } else {
            s.push_back(0xF4);
            s.push_back(static_cast<std::uint8_t>((len - 1) & 0xFF));
            s.push_back(static_cast<std::uint8_t>((len - 1) >> 8));
        }
        return cat(s, raw);
    };
    auto pattern = [](std::size_t n, int seed) {
        Bytes b(n);
        for (std::size_t i = 0; i < n; ++i) b[i] = static_cast<std::uint8_t>(i * static_cast<std::size_t>(seed) + 1);
        return b;
    };
    // Frame "complexo" (0xC_): chunks cru ou Snappy, com ou sem tabela de offsets.
    auto complexFrame = [&](std::uint8_t texNibble, const std::vector<Bytes>& raws, const std::vector<int>& snappy,
                            bool withOffsets, std::uint32_t offsetShift = 0) {
        Bytes data, comp, sizes, offs;
        for (std::size_t i = 0; i < raws.size(); ++i) {
            const Bytes c = snappy[i] ? snappyLit(raws[i]) : raws[i];
            comp.push_back(snappy[i] ? 0x0B : 0x0A);
            le32(sizes, static_cast<std::uint32_t>(c.size()));
            le32(offs, static_cast<std::uint32_t>(data.size()) + offsetShift);
            data = cat(data, c);
        }
        Bytes instr = cat(section(0x02, comp), section(0x03, sizes));
        if (withOffsets) instr = cat(instr, section(0x04, offs));
        return section(static_cast<std::uint8_t>(0xC0 | texNibble), cat(section(0x01, instr), data));
    };
    auto decodeAll = [](const Bytes& pkt, const HapParse& p, Bytes& out) {
        const HapTexture& t = p.frame.texture;
        out.assign(t.bytes, 0);
        bool ok = true;
        for (std::size_t i = 0; i < t.chunks.size(); ++i)
            ok = hapDecodeChunk(pkt.data(), pkt.size(), t, i, out.data(), out.size()) && ok;
        return ok;
    };
    auto bad = [](const Bytes& pkt, int w = 64, int h = 64) {
        const HapParse p = parseHapFrame(pkt.data(), pkt.size(), w, h);
        return !p.ok && !p.error.empty();
    };
    Bytes out;

    // Tamanhos das texturas BC (dimensoes arredondadas a multiplos de 4)
    CHECK(hapTextureBytes(HapTexFormat::Dxt1, 64, 64) == 2048);
    CHECK(hapTextureBytes(HapTexFormat::Dxt5, 64, 64) == 4096);
    CHECK(hapTextureBytes(HapTexFormat::YcocgDxt5, 64, 64) == 4096);
    CHECK(hapTextureBytes(HapTexFormat::Dxt1, 62, 46) == 8u * 16 * 12);
    CHECK(hapTextureBytes(HapTexFormat::Dxt5, 62, 46) == 16u * 16 * 12);

    // A_: sem compressao (BC1, 64x64)
    const Bytes bc1 = pattern(2048, 3);
    const Bytes frameA = section(0xAB, bc1);
    HapParse p = parseHapFrame(frameA.data(), frameA.size(), 64, 64);
    CHECK(p.ok && p.error.empty());
    CHECK(p.frame.texture.format == HapTexFormat::Dxt1 && p.frame.texture.bytes == 2048);
    CHECK(p.frame.texture.chunks.size() == 1 && p.frame.texture.chunks[0].compressor == HapCompressor::None);
    CHECK(decodeAll(frameA, p, out) && out == bc1);

    // A_ com cabecalho estendido de 8 bytes
    const Bytes frameAext = section(0xAB, bc1, true);
    p = parseHapFrame(frameAext.data(), frameAext.size(), 64, 64);
    CHECK(p.ok && decodeAll(frameAext, p, out) && out == bc1);

    // B_: Snappy no frame todo (BC3 e YCoCg)
    const Bytes bc3 = pattern(4096, 5);
    const Bytes frameB = section(0xBE, snappyLit(bc3));
    p = parseHapFrame(frameB.data(), frameB.size(), 64, 64);
    CHECK(p.ok && p.frame.texture.format == HapTexFormat::Dxt5);
    CHECK(p.frame.texture.chunks.size() == 1 && p.frame.texture.chunks[0].compressor == HapCompressor::Snappy);
    CHECK(decodeAll(frameB, p, out) && out == bc3);
    const Bytes frameQ = section(0xBF, snappyLit(bc3));
    p = parseHapFrame(frameQ.data(), frameQ.size(), 64, 64);
    CHECK(p.ok && p.frame.texture.format == HapTexFormat::YcocgDxt5 && decodeAll(frameQ, p, out) && out == bc3);

    // C_: 4 chunks Snappy, com e sem tabela de offsets: o resultado e o mesmo
    std::vector<Bytes> raw4;
    for (int i = 0; i < 4; ++i) raw4.push_back(Bytes(bc3.begin() + i * 1024, bc3.begin() + (i + 1) * 1024));
    const std::vector<int> allSnappy = {1, 1, 1, 1};
    const Bytes frameC = complexFrame(0x0E, raw4, allSnappy, true);
    const Bytes frameCno = complexFrame(0x0E, raw4, allSnappy, false);
    p = parseHapFrame(frameC.data(), frameC.size(), 64, 64);
    HapParse pNo = parseHapFrame(frameCno.data(), frameCno.size(), 64, 64);
    CHECK(p.ok && pNo.ok && p.frame.texture.chunks.size() == 4 && pNo.frame.texture.chunks.size() == 4);
    if (p.ok && pNo.ok && p.frame.texture.chunks.size() == 4 && pNo.frame.texture.chunks.size() == 4) {
        for (std::size_t i = 0; i < 4; ++i) {
            const HapChunk& a = p.frame.texture.chunks[i];
            const HapChunk& b = pNo.frame.texture.chunks[i];
            CHECK(a.dstOffset == 1024 * i && a.dstSize == 1024 && a.compressor == HapCompressor::Snappy);
            // Com a tabela de offsets as instrucoes sao 20 bytes maiores (cabecalho 4 + 4 offsets de 4 bytes):
            // os dados comecam 20 bytes mais tarde, mas cada chunk tem o mesmo tamanho e o mesmo destino.
            CHECK(a.srcOffset == b.srcOffset + 20 && a.srcSize == b.srcSize && a.dstOffset == b.dstOffset);
        }
        const HapChunk& last = p.frame.texture.chunks[3];
        CHECK(last.srcOffset + last.srcSize == frameC.size());
        CHECK(decodeAll(frameC, p, out) && out == bc3);
        CHECK(decodeAll(frameCno, pNo, out) && out == bc3);
    }

    // C_ com compressores mistos (o chunk 2 sem compressao)
    std::vector<Bytes> raw4b;
    for (int i = 0; i < 4; ++i) raw4b.push_back(Bytes(bc1.begin() + i * 512, bc1.begin() + (i + 1) * 512));
    const Bytes frameMix = complexFrame(0x0B, raw4b, {1, 1, 0, 1}, true);
    p = parseHapFrame(frameMix.data(), frameMix.size(), 64, 64);
    CHECK(p.ok && p.frame.texture.format == HapTexFormat::Dxt1);
    CHECK(p.ok && p.frame.texture.chunks.size() == 4 && p.frame.texture.chunks[2].compressor == HapCompressor::None);
    CHECK(p.ok && decodeAll(frameMix, p, out) && out == bc1);

    // Invalidos: sempre ok=false com uma frase
    CHECK(bad(Bytes{}));
    CHECK(bad(Bytes(frameA.begin(), frameA.end() - 10)));       // seccao maior que o pacote
    CHECK(bad(Bytes{0, 0, 0, 0xAB, 1, 2, 3}));                  // tamanho zero sem cabecalho estendido
    CHECK(bad(section(0xAB, pattern(2047, 3))));                // cru com tamanho errado
    CHECK(bad(section(0xBB, snappyLit(pattern(100, 3)))));      // Snappy com comprimento errado
    CHECK(bad(section(0x5B, bc1)));                             // compressor desconhecido
    CHECK(bad(frameA, 0, 64) && bad(frameA, 64, 0) && bad(frameA, kHapMaxDimension + 1, 64) && bad(frameA, 64, -4));
    // tabela de compressores sem tabela de tamanhos
    CHECK(bad(section(0xCB, cat(section(0x01, section(0x02, Bytes{0x0A})), bc1))));
    // contagens diferentes (2 compressores, 3 tamanhos)
    {
        Bytes sizes3;
        for (int i = 0; i < 3; ++i) le32(sizes3, 100);
        const Bytes instr = cat(section(0x02, Bytes{0x0A, 0x0A}), section(0x03, sizes3));
        CHECK(bad(section(0xCB, cat(section(0x01, instr), bc1))));
    }
    // mais chunks do que o limite
    {
        Bytes comp(kHapMaxChunks + 1, 0x0A), sizes;
        for (int i = 0; i < kHapMaxChunks + 1; ++i) le32(sizes, 1);
        const Bytes instr = cat(section(0x02, comp), section(0x03, sizes));
        CHECK(bad(section(0xCB, cat(section(0x01, instr), Bytes(kHapMaxChunks + 1, 7)))));
    }
    // offset de chunk fora do pacote; soma dos chunks diferente da textura
    CHECK(bad(complexFrame(0x0B, raw4b, {1, 1, 0, 1}, true, 100000)));
    CHECK(bad(complexFrame(0x0B, {pattern(1000, 3), pattern(1000, 3)}, {0, 0}, true)));
    // variantes que nao tocamos pelo caminho direto
    for (int v : {0xAC, 0xA2, 0xA3, 0xA1, 0xAD}) { // BC7, BC6 (2), alpha so, varias imagens (HAP Q Alpha)
        const Bytes f = section(static_cast<std::uint8_t>(v), bc1);
        const HapParse pv = parseHapFrame(f.data(), f.size(), 64, 64);
        CHECK(!pv.ok && pv.error.find("unsupported HAP variant") != std::string::npos);
    }

    // Ruido: nunca estoira; quando diz ok, todos os intervalos estao dentro do pacote e batem certo
    auto sane = [&](const Bytes& pkt, int w, int h) {
        const HapParse r = parseHapFrame(pkt.data(), pkt.size(), w, h);
        if (!r.ok) return !r.error.empty();
        const HapTexture& t = r.frame.texture;
        if (t.bytes != hapTextureBytes(t.format, w, h)) return false;
        if (t.chunks.empty() || t.chunks.size() > static_cast<std::size_t>(kHapMaxChunks)) return false;
        std::uint64_t sum = 0;
        for (const HapChunk& c : t.chunks) {
            if (static_cast<std::uint64_t>(c.srcOffset) + c.srcSize > pkt.size()) return false;
            if (c.dstOffset != sum) return false;
            sum += c.dstSize;
        }
        if (sum != t.bytes) return false;
        Bytes dst(t.bytes);
        for (std::size_t i = 0; i < t.chunks.size(); ++i) (void)hapDecodeChunk(pkt.data(), pkt.size(), t, i, dst.data(), dst.size());
        return true;
    };
    std::mt19937 rng(4242);
    int badRuns = 0;
    for (int i = 0; i < 20000; ++i) {
        Bytes pkt(rng() % 97);
        for (auto& b : pkt) b = static_cast<std::uint8_t>(rng());
        if (!sane(pkt, 64, 64)) ++badRuns;
    }
    const Bytes bases[] = {frameA, frameAext, frameB, frameQ, frameC, frameCno, frameMix};
    for (int i = 0; i < 5000; ++i) {
        Bytes pkt = bases[rng() % 7];
        const int n = 1 + static_cast<int>(rng() % 3);
        for (int k = 0; k < n; ++k) pkt[rng() % pkt.size()] = static_cast<std::uint8_t>(rng());
        if (rng() % 4 == 0) pkt.resize(rng() % pkt.size());
        if (!sane(pkt, 64, 64)) ++badRuns;
    }
    CHECK(badRuns == 0);
}


// ---------------------------------------------------------------- Ficheiros otimizados (fase D)
void testOptimizedMedia() {
    namespace fs = std::filesystem;
    const fs::path dir = fs::temp_directory_path() / "smartplayer_optimized_test";
    std::error_code ec;
    fs::remove_all(dir, ec);
    fs::create_directories(dir, ec);
    auto write = [](const fs::path& p, const std::string& data) {
        std::ofstream f(p, std::ios::binary | std::ios::trunc);
        f.write(data.data(), static_cast<std::streamsize>(data.size()));
    };
    const fs::path src = dir / "clip.mp4";
    std::string big(3 * 1024 * 1024, 'a');
    for (std::size_t i = 0; i < big.size(); ++i) big[i] = static_cast<char>(i * 7 + (i >> 9));
    write(src, big);

    // Impressao digital: estavel; muda com o inicio, o fim e o tamanho; ficheiro inexistente nao lanca.
    SourceFingerprint a = fingerprintFile(src);
    CHECK(a.ok && a.size == big.size() && a.headTailHash != 0);
    CHECK(fingerprintFile(src).headTailHash == a.headTailHash);
    std::string b = big;
    b[10] ^= 1;
    write(src, b);
    CHECK(fingerprintFile(src).headTailHash != a.headTailHash);
    b = big;
    b[b.size() - 5] ^= 1;
    write(src, b);
    CHECK(fingerprintFile(src).headTailHash != a.headTailHash);
    write(src, big + "x");
    CHECK(fingerprintFile(src).size == big.size() + 1);
    CHECK(!fingerprintFile(dir / "nao_existe.mp4").ok);
    CHECK(!fingerprintFile(dir).ok); // uma pasta nao e um ficheiro
    write(src, big);
    a = fingerprintFile(src);

    // Identidade em JSON: ida e volta; lixo nunca lanca e da source.ok=false.
    OptimizedIdentity id;
    id.source = a;
    id.target = "hap";
    id.options = "chunks=4";
    id.toolVersion = "1";
    id.machineKey = "GPU|8";
    id.outputSize = 1000;
    const OptimizedIdentity back = optimizedIdentityFromJson(optimizedIdentityToJson(id));
    CHECK(back.source.ok && back.source.size == a.size && back.source.mtime == a.mtime &&
          back.source.headTailHash == a.headTailHash);
    CHECK(back.target == "hap" && back.options == "chunks=4" && back.toolVersion == "1" && back.machineKey == "GPU|8" &&
          back.outputSize == 1000);
    CHECK(!optimizedIdentityFromJson("lixo").source.ok);
    CHECK(!optimizedIdentityFromJson("").source.ok);
    CHECK(!optimizedIdentityFromJson("{\"source\":5}").source.ok);
    CHECK(!optimizedIdentityFromJson("{\"source\":{\"size\":\"x\"}}").source.ok);

    // Nomes: <nome>.<8 hex>.<alvo>.mov sem caracteres proibidos no Windows.
    const std::string name = optimizedFileName("meu clip: 1/2*?", a, "hap_alpha");
    CHECK(name.size() > 20 && name.substr(name.size() - 14) == ".hap_alpha.mov");
    CHECK(name.find_first_of("<>:\"/\\|?*") == std::string::npos);
    CHECK(optimizedFileName("x", a, "hap") == optimizedFileName("x", a, "hap")); // estavel
    SourceFingerprint other = a;
    other.headTailHash ^= 1;
    CHECK(optimizedFileName("x", a, "hap") != optimizedFileName("x", other, "hap"));
    CHECK(optimizedDir(dir / "show.smartplayer") == dir / "optimized");
    CHECK(identityFileFor(fs::path("a") / "b.mov").filename() == "b.mov.json");

    // Resolver: so se a fonte e o ficheiro baterem certo com a identidade gravada.
    const fs::path outDir = optimizedDir(dir / "show.smartplayer");
    fs::create_directories(outDir, ec);
    const fs::path out = outDir / name;
    write(out, std::string(1000, 'o'));
    write(identityFileFor(out), optimizedIdentityToJson(id));
    const std::string s = src.string(), o = out.string();
    OptimizedUse why = OptimizedUse::None;
    CHECK(resolveOptimized(s, o) == OptimizedUse::Use);
    CHECK(playablePath(s, o, &why) == o && why == OptimizedUse::Use);
    CHECK(resolveOptimized(s, "") == OptimizedUse::None);
    CHECK(playablePath(s, "", &why) == s && why == OptimizedUse::None);
    b = big;
    b[100] ^= 1; // a fonte foi editada
    write(src, b);
    CHECK(resolveOptimized(s, o) == OptimizedUse::SourceChanged);
    CHECK(playablePath(s, o) == s);
    write(src, big);
    CHECK(resolveOptimized(s, o) == OptimizedUse::Use);
    write(out, std::string(999, 'o')); // o otimizado foi cortado
    CHECK(resolveOptimized(s, o) == OptimizedUse::FileChanged);
    CHECK(playablePath(s, o) == s);
    fs::remove(out, ec);
    CHECK(resolveOptimized(s, o) == OptimizedUse::FileMissing);
    CHECK(playablePath(s, o) == s);
    write(out, std::string(1000, 'o'));
    fs::remove(identityFileFor(out), ec); // sem identidade nunca se usa
    CHECK(resolveOptimized(s, o) == OptimizedUse::None);
    write(identityFileFor(out), "lixo");
    CHECK(resolveOptimized(s, o) == OptimizedUse::None);

    // Chave da maquina: a GPU em uso (ou a primeira) e as threads.
    MachineProfile m;
    m.gpus = {{"Radeon", "amd", 1000, false}, {"Intel UHD", "intel", 100, true}};
    m.cpuThreads = 8;
    CHECK(machineKey(m) == "Intel UHD|8");
    m.gpus[1].inUse = false;
    CHECK(machineKey(m) == "Radeon|8");
    CHECK(machineKey(MachineProfile{}) == "|0");

    // O projeto guarda o caminho otimizado (aditivo): ida e volta, e um projeto sem o campo carrega vazio.
    Project p = Project::makeDefault();
    Cue q;
    q.id = "Q1";
    q.path = "C:/media/a.mp4";
    q.optimizedPath = "C:/media/optimized/a.1234abcd.hap.mov";
    p.cues.push_back(q);
    const auto r = parseProject(serializeProject(p));
    CHECK(r.project && !r.project->cues.empty() && r.project->cues.back().optimizedPath == q.optimizedPath);
    q.optimizedPath.clear();
    p.cues.back() = q;
    const auto r2 = parseProject(serializeProject(p));
    CHECK(r2.project && !r2.project->cues.empty() && r2.project->cues.back().optimizedPath.empty());
    fs::remove_all(dir, ec);
}

// ---------------------------------------------------------------- Regras de otimizacao (fase D)
void testOptimizeRules() {
    // Chunks do HAP: proporcionais aos nucleos, 1..64, nunca mais de altura/16.
    CHECK(hapChunksFor(1, 1080) == 1);
    CHECK(hapChunksFor(16, 1080) == 16);
    CHECK(hapChunksFor(128, 2160) == kMaxHapChunks);
    CHECK(hapChunksFor(128, 64) == 4);
    CHECK(hapChunksFor(0, 1080) == 1);
    CHECK(hapChunksFor(-3, 1080) == 1);
    CHECK(hapChunksFor(8, 0) == 1);
    CHECK(hapChunksFor(8, 10) == 1);

    // Estimativas.
    MediaFileInfo info;
    info.ok = true;
    info.hasVideo = true;
    info.width = 1920;
    info.height = 1080;
    info.fpsAverage = 25;
    info.durationSec = 10;
    const OptimizeEstimate hap = estimateOptimize(info, OptTarget::Hap, 0);
    CHECK(hap.bytes > 0 && hap.seconds > 0);
    CHECK(std::abs(hap.bytes - 1920.0 * 1080.0 * 0.5 * 250.0) < 1.0);
    const OptimizeEstimate hapQ = estimateOptimize(info, OptTarget::HapQ, 0);
    CHECK(std::abs(hapQ.bytes - 2.0 * hap.bytes) < 1.0);
    CHECK(std::abs(estimateOptimize(info, OptTarget::HapAlpha, 0).bytes - hapQ.bytes) < 1.0);
    MediaFileInfo longer = info;
    longer.durationSec = 20;
    CHECK(estimateOptimize(longer, OptTarget::Hap, 0).seconds > hap.seconds);
    CHECK(estimateOptimize(info, OptTarget::Hap, 4.0).seconds < hap.seconds); // descodificar mais depressa
    CHECK(estimateOptimize(info, OptTarget::H264Intra, 0).bytes > 0);
    const OptimizeEstimate none = estimateOptimize(info, OptTarget::None, 0);
    CHECK(none.bytes == 0 && none.seconds == 0);
    MediaFileInfo nofps = info;
    nofps.fpsAverage = 0;
    nofps.fpsNominal = 0;
    CHECK(estimateOptimize(nofps, OptTarget::Hap, 0).bytes > 0); // assume 25 fps
    MediaFileInfo nodur = info;
    nodur.durationSec = 0;
    CHECK(estimateOptimize(nodur, OptTarget::Hap, 0).bytes == 0);

    // Espaco livre: precisa de 20% de folga.
    CHECK(hasEnoughSpace(1200, 1000));
    CHECK(!hasEnoughSpace(1199, 1000));
    CHECK(hasEnoughSpace(0, 0));
    CHECK(!hasEnoughSpace(100, 1e18));

    // Nunca converter a competir com um show: so se o motor nao escreveu o estado ha pouco.
    ShowState st;
    CHECK(optimizerMayRun(st, 0.0, false));       // sem show mode
    st.showMode = true;
    CHECK(!optimizerMayRun(st, 1.0, false));      // show mode e motor vivo
    CHECK(!optimizerMayRun(st, -1.0, false));     // relogio estranho conta como recente
    CHECK(optimizerMayRun(st, 60.0, false));      // estado velho: motor parado
    CHECK(optimizerMayRun(st, 1.0, true));        // --force
    CHECK(optimizerMayRun(st, kOptimizerShowStateMaxAgeSec, false));

    // Perfil importado: palpite honesto (HAP nunca; coberto pelo hardware nunca; so o pesado).
    MachineProfile prof;
    prof.hwProbeOk = true;
    prof.hwDecode.push_back(HwDecodeCap{"h264", 8, "420", 1920, 1080});
    MediaFileInfo h264;
    h264.ok = true;
    h264.hasVideo = true;
    h264.codec = "h264";
    h264.bitDepth = 8;
    h264.chroma = "420";
    h264.width = 1920;
    h264.height = 1080;
    h264.fpsAverage = 25;
    CHECK(!needsOptimizeForProfile(prof, h264));          // coberto e leve
    MediaFileInfo uhd = h264;
    uhd.width = 3840;
    uhd.height = 2160;
    CHECK(needsOptimizeForProfile(prof, uhd));            // 4K que a placa do perfil nao cobre
    prof.hwDecode[0].maxWidth = 4096;
    prof.hwDecode[0].maxHeight = 2304;
    CHECK(!needsOptimizeForProfile(prof, uhd));           // agora coberto
    MediaFileInfo prores = h264;
    prores.codec = "prores";
    CHECK(!needsOptimizeForProfile(prof, prores));        // 1080p nao coberto mas leve
    prores.bitratePeakMbps = 300;
    CHECK(needsOptimizeForProfile(prof, prores));         // pico alto
    prores.bitratePeakMbps = 0;
    prores.fieldOrder = FieldOrder::Interlaced;
    CHECK(needsOptimizeForProfile(prof, prores));
    prores.fieldOrder = FieldOrder::Progressive;
    prores.variableFps = true;
    CHECK(needsOptimizeForProfile(prof, prores));
    MediaFileInfo hapFile = uhd;
    hapFile.codec = "hap";
    hapFile.hapVariant = "hap";
    CHECK(!needsOptimizeForProfile(prof, hapFile));           // HAP vai direto para a GPU
    CHECK(!needsOptimizeForProfile(prof, MediaFileInfo{})); // ficheiro invalido
    MediaFileInfo still = uhd;
    still.isStill = true;
    CHECK(!needsOptimizeForProfile(prof, still));
    CHECK(needsOptimizeForProfile(MachineProfile{}, uhd)); // perfil vazio: nao cobre nada

    // Nomes do alvo: ida e volta.
    const OptTarget all[] = {OptTarget::Hap, OptTarget::HapAlpha, OptTarget::HapQ, OptTarget::HapQAlpha, OptTarget::H264Intra};
    for (const OptTarget t : all) {
        const std::string n = optTargetName(t);
        CHECK(!n.empty() && optTargetFromName(n) == t);
    }
    CHECK(optTargetName(OptTarget::Hap) == "hap");
    CHECK(optTargetName(OptTarget::HapAlpha) == "hap_alpha");
    CHECK(optTargetName(OptTarget::HapQ) == "hap_q");
    CHECK(optTargetName(OptTarget::H264Intra) == "h264_intra");
    CHECK(optTargetName(OptTarget::None).empty());
    CHECK(optTargetFromName("lixo") == OptTarget::None);
    CHECK(optTargetFromName("") == OptTarget::None);

    // O que se perde, em texto curto.
    OptimizeProposal prop;
    CHECK(describeLoss(prop, info).empty());
    prop.warnings = {OptWarning::AlphaLost, OptWarning::VfrToCfr};
    const std::string loss = describeLoss(prop, info);
    CHECK(loss.find("alfa") != std::string::npos && loss.find("constante") != std::string::npos);
    prop.warnings = {OptWarning::BitDepthReduced};
    MediaFileInfo ten = info;
    ten.bitDepth = 10;
    CHECK(describeLoss(prop, ten).find("10") != std::string::npos);
    prop.warnings = {OptWarning::ChromaReduced, OptWarning::DiskMayBeSlow, OptWarning::NoSolution};
    CHECK(!describeLoss(prop, info).empty());

    // Codificador H.264 por hardware do perfil (a conversao so frames chave): nvenc, amf, qsv; o resto cai no software.
    MachineProfile enc;
    CHECK(pickH264Encoder(enc).empty());
    enc.hwEncoders = {"hevc_amf", "h264_amf"};
    CHECK(pickH264Encoder(enc) == "h264_amf");
    enc.hwEncoders = {"h264_qsv", "h264_amf", "h264_nvenc"};
    CHECK(pickH264Encoder(enc) == "h264_nvenc");
    enc.hwEncoders = {"h264_qsv", "h264_amf"};
    CHECK(pickH264Encoder(enc) == "h264_amf");
    enc.hwEncoders = {"h264_mf", "libopenh264"};
    CHECK(pickH264Encoder(enc).empty());
}

int main() {
    testLoudness();
    testProject();
    testProjectTolerance();
    testProtocol();
    testShowState();
    testCountdown();
    testQuadAndPreview();
    testMapping();
    testLayerProps();
    testVersion();
    testFuzzNeverThrows();
    testAtomicWrite();
    testOsc();
    testEngineConfig();
    testStartup();
    testAutostartTask();
    testEnginePriority();
    testApiCodec();
    testApiState();
    testMeter();
    testTimeState();
    testCueEnd();
    testHoldFade();
    testOutputPlacement();
    testOutputsOverview();
    testFadeCommands();
    testPanicCommand();
    testMediaModel();
    testVerdict();
    testOptimizePlan();
    testPixelFormat();
    testPlaybackPolicy();
    testOptimizedMedia();
    testOptimizeRules();
    testSnappy();
    testHapFormat();
    std::printf("%d verificações, %d falhas\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
