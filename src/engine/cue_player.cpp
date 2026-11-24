#include "cue_player.h"

#include "smartplayer/core/log.h"

#include <algorithm>
#include <cmath>

namespace smartplayer {
namespace {

constexpr double kStartTimeout = 4.0; // s à espera do 1.º frame antes de arrancar o relógio na mesma

double clamp01(double v) { return std::isfinite(v) ? std::clamp(v, 0.0, 1.0) : 1.0; }

double dbToLinear(double db) { return std::pow(10.0, db / 20.0); }

} // namespace

CuePlayer::~CuePlayer() {
    for (Slot& r : ready_) retire(r);
    ready_.clear();
    retire(prev_);
    retire(cur_);
}

int CuePlayer::hardwareSessions() const {
    int n = 0;
    auto count = [&n](const Slot& s) {
        if (s.video && s.video->hardwareSession()) ++n;
    };
    count(cur_);
    count(prev_);
    for (const Slot& r : ready_) count(r);
    return n;
}

void CuePlayer::openDecoders(Slot& s, double startTime, bool attachAudio) {
    s.startTime = startTime;
    // Tenta sempre o hardware (o plano B para software é automático); só o orçamento de sessões o impede.
    const bool hw = renderer_.hardwareDecodeAvailable() && hardwareSessions() < kHwSessionLimit;
    // HAP direto: blocos BC para a placa quando ela os amostra (nunca em WARP nem com o dispositivo perdido).
    const bool hapDirect = renderer_.hapDirectAvailable() && !renderer_.deviceLost();
    // Versao otimizada (fase D): so se a identidade e a fonte baterem certo; senao toca o original.
    if (s.playFile.empty()) {
        s.playFile = playablePath(s.cue.path, s.cue.optimizedPath, &s.optUse);
        if (s.optUse == OptimizedUse::SourceChanged || s.optUse == OptimizedUse::FileMissing || s.optUse == OptimizedUse::FileChanged)
            log::warn("cue " + s.cue.id + ": a versao otimizada esta desatualizada ou em falta; toca o original");
        else if (s.optUse == OptimizedUse::Use)
            log::info("cue " + s.cue.id + ": a tocar a versao otimizada");
    }
    s.video = std::make_unique<VideoDecoder>(s.playFile, s.range, startTime, DecodeMode::Auto, hw ? renderer_.device() : nullptr,
                                             hapDirect);
    if (s.audioHandle) audio_.removeSource(s.audioHandle);
    s.audioHandle = 0;
    s.audio = std::make_shared<AudioDecoder>(s.playFile, s.range, startTime, s.cue.speed);
    if (attachAudio) s.audioHandle = audio_.addSource(s.audio);
    s.stall.reset();
    s.clock = MediaClock{};
    s.clock.speed = s.cue.speed;
    s.clock.frozen = startTime;
}

void CuePlayer::retire(Slot& s) {
    if (s.video) VideoDecoder::retireAsync(std::move(s.video));
    if (s.audioHandle) audio_.removeSource(s.audioHandle);
    s = Slot{};
}

void CuePlayer::start(const Cue& cue, int index, const StartOptions& opts) {
    retire(prev_); // um crossfade de cada vez
    const auto now = Clock::now();
    const bool crossfade = !opts.cut && cue.crossfade > 0.0 && cur_.active && (cur_.hasFrame || cur_.clock.started);
    if (cur_.active) {
        if (crossfade) {
            prev_ = std::move(cur_);
            prev_.trans = Trans::Out;
            prev_.transStart = now;
            prev_.transSeconds = cue.crossfade;
        } else {
            retire(cur_);
        }
    }
    const double startTime = std::max(cue.inPoint, opts.startTime >= 0.0 ? opts.startTime : cue.inPoint);
    // Pré-carregada e igual ao que se pede (cue, ficheiro, In, Out, passagens, velocidade e ponto de arranque)?
    // Adota-a; qualquer outra cópia pré-carregada desta cue é descartada.
    Slot adopted;
    bool haveAdopted = false;
    for (std::size_t i = 0; i < ready_.size();) {
        if (!haveAdopted && ready_[i].video && adoptDecision(ready_[i].cue, cue, ready_[i].startTime, startTime)) {
            adopted = std::move(ready_[i]);
            haveAdopted = true;
            ready_.erase(ready_.begin() + static_cast<std::ptrdiff_t>(i));
        } else if (ready_[i].cue.id == cue.id) {
            retire(ready_[i]);
            ready_.erase(ready_.begin() + static_cast<std::ptrdiff_t>(i));
        } else {
            ++i;
        }
    }
    if (haveAdopted) {
        cur_ = std::move(adopted);
        cur_.audioHandle = audio_.addSource(cur_.audio); // só agora o som vai para o AudioOutput
    } else {
        cur_ = Slot{};
    }
    cur_.active = true;
    cur_.cue = cue;
    cur_.index = index;
    cur_.range.in = cue.inPoint;
    cur_.range.out = cue.outPoint;
    cur_.range.passes = cue.playCount;
    cur_.fadeInEnabled = !opts.cut;
    cur_.pendingPause = opts.paused;
    cur_.startedAt = now;
    if (crossfade) {
        cur_.trans = Trans::In;
        cur_.transStart = now;
        cur_.transSeconds = cue.crossfade;
    }
    if (!haveAdopted) openDecoders(cur_, startTime);
    log::info("cue " + std::to_string(index + 1) + " (" + cue.displayName() + ")" + (opts.paused ? " pronta" : " a tocar") +
              (haveAdopted ? " [pré-carregada]" : ""));
}

void CuePlayer::stop(double fadeSeconds) {
    if (!cur_.active) return;
    retire(prev_);
    if (fadeSeconds > 0.0 && (cur_.hasFrame || cur_.clock.started)) {
        prev_ = std::move(cur_);
        prev_.trans = Trans::Out;
        prev_.transStart = Clock::now();
        prev_.transSeconds = fadeSeconds;
    } else {
        retire(cur_);
    }
    cur_ = Slot{};
}

void CuePlayer::openReady(int index, const Cue& cue) {
    Slot r;
    r.cue = cue;
    r.index = index;
    r.range.in = cue.inPoint;
    r.range.out = cue.outPoint;
    r.range.passes = cue.playCount;
    openDecoders(r, cue.inPoint, /*attachAudio=*/false);
    ready_.push_back(std::move(r));
}

void CuePlayer::setPreloadOrder(const std::vector<std::pair<int, Cue>>& next) {
    // 1) Descarta as cópias que já não correspondem à cue pedida (alterada, removida ou fora da lista).
    for (std::size_t i = 0; i < ready_.size();) {
        bool keep = false;
        for (const auto& [idx, c] : next) {
            if (idx == ready_[i].index && adoptDecision(ready_[i].cue, c, ready_[i].startTime, c.inPoint)) {
                keep = true;
                break;
            }
        }
        if (keep) {
            ++i;
        } else {
            retire(ready_[i]);
            ready_.erase(ready_.begin() + static_cast<std::ptrdiff_t>(i));
        }
    }
    // 2) Plano: o que abrir e o que descartar por causa do limite de descodificadores.
    std::vector<int> order, readyNow;
    for (const auto& n : next) order.push_back(n.first);
    for (const Slot& r : ready_) readyNow.push_back(r.index);
    const int inUse = (cur_.active ? 1 : 0) + (prev_.active ? 1 : 0);
    const PreloadPlan plan = planPreload(order, readyNow, inUse);
    for (int idx : plan.drop) {
        for (std::size_t i = 0; i < ready_.size(); ++i) {
            if (ready_[i].index != idx) continue;
            retire(ready_[i]);
            ready_.erase(ready_.begin() + static_cast<std::ptrdiff_t>(i));
            break;
        }
    }
    for (int idx : plan.open) {
        for (const auto& [i2, c] : next) {
            if (i2 == idx) {
                openReady(idx, c);
                break;
            }
        }
    }
}

void CuePlayer::reopenInSoftware(Slot& s) {
    // O último frame fica no ecrã (a textura mantém-se); o descodificador novo continua do tempo atual.
    if (s.video) {
        const DecoderStats ds = s.video->stats();
        s.carryDropped += ds.framesDropped;
        s.carryLate += ds.framesLate;
        s.swByStall = s.video->path() != DecodePath::Software; // hardware ou GPU direta: o plano B e o software
        VideoDecoder::retireAsync(std::move(s.video));
    }
    const double t = std::max(s.range.in, s.clock.now());
    s.startTime = t;
    s.video = std::make_unique<VideoDecoder>(s.playFile.empty() ? s.cue.path : s.playFile, s.range, t, DecodeMode::SoftwareOnly, nullptr);
    s.stall.reset();
}

CuePlayer::PlaybackStats CuePlayer::stats() const {
    PlaybackStats st;
    if (!cur_.active || !cur_.video) return st;
    const DecoderStats ds = cur_.video->stats();
    // O caminho dos frames que estão mesmo a sair (e "" enquanto o ficheiro ainda não deu o 1.º frame).
    const DecodePath dp = cur_.video->path();
    st.path = ds.framesDecoded == 0 ? "" : (dp == DecodePath::Hardware ? "hardware" : dp == DecodePath::Gpu ? "gpu" : "software");
    st.pixelFormat = cur_.video->pixelFormatName();
    st.framesDropped = cur_.carryDropped + ds.framesDropped;
    st.framesLate = cur_.carryLate + ds.framesLate;
    st.decodeMsAvg = ds.decodeMsAvg;
    st.decodeMsWorst = ds.decodeMsWorst;
    st.fellBack = cur_.video->fellBackToSoftware() || cur_.swByStall;
    st.stalled = cur_.stalled;
    st.optimized = cur_.optUse == OptimizedUse::Use ? "used"
                   : (cur_.optUse == OptimizedUse::None ? "" : "stale");
    return st;
}

void CuePlayer::setPaused(bool paused) {
    if (!cur_.active) return;
    if (!cur_.clock.started) {
        cur_.pendingPause = paused;
        return;
    }
    if (!paused) {
        cur_.holding = false;
        cur_.holdFade.cancel();
        cur_.freezeVideo = false;
    }
    cur_.clock.setPaused(paused);
}

void CuePlayer::fadeOutAndHold(double seconds) {
    if (!cur_.active || cur_.holding || cur_.holdFade.active) return;
    cur_.holdFade.begin(seconds);
    cur_.freezeVideo = true;
    cur_.holdTick = Clock::now();
}

void CuePlayer::holdAtEnd() {
    if (!cur_.active) return;
    cur_.holding = true;
    if (cur_.clock.started) cur_.clock.setPaused(true);
}

void CuePlayer::seekCueTime(double cueTime) {
    if (!cur_.active || !std::isfinite(cueTime)) return;
    const double end = endTime(cur_);
    double t = std::max(cur_.range.in, cueTime);
    if (end > 0.0) t = std::min(t, std::max(cur_.range.in, end - 0.04));
    const bool wasPaused = cur_.clock.started ? cur_.clock.paused : cur_.pendingPause;
    // A textura fica: o frame actual mantém-se até o descodificador novo ter o primeiro.
    if (cur_.video) VideoDecoder::retireAsync(std::move(cur_.video));
    openDecoders(cur_, t);
    cur_.pendingPause = wasPaused; // um salto não muda a pausa
    cur_.holding = false;
    cur_.holdFade.cancel();
    cur_.freezeVideo = false;
    cur_.endHandled = false;
}

void CuePlayer::seekInPass(double secondsFromIn) {
    if (!cur_.active) return;
    const double len = passLength(cur_);
    const double t = cur_.clock.now();
    int pass = 0;
    if (len > 0.0 && t > cur_.range.in) pass = static_cast<int>(std::floor((t - cur_.range.in) / len));
    if (cur_.range.passes > 0) pass = std::clamp(pass, 0, cur_.range.passes - 1);
    double off = std::max(0.0, secondsFromIn);
    if (len > 0.0) off = std::min(off, len - 0.04);
    seekCueTime(cur_.range.in + pass * len + off);
}

void CuePlayer::seekRemaining(double seconds) {
    if (!cur_.active) return;
    const double len = passLength(cur_);
    if (len <= 0.0) return;
    const double speed = std::max(0.01, cur_.cue.speed);
    double end = endTime(cur_);
    if (end <= 0.0) {
        // Loop infinito: fim da passagem actual.
        const double t = cur_.clock.now();
        const double pass = std::floor(std::max(0.0, t - cur_.range.in) / len);
        end = cur_.range.in + (pass + 1.0) * len;
    }
    seekCueTime(end - seconds * speed);
}

void CuePlayer::updateCue(const Cue& cue, int index) {
    // Uma cópia pré-carregada desta cue que já não coincide (ficheiro, In, Out, passagens, velocidade) descarta-se;
    // a seguinte chamada a setPreloadOrder reabre-a com os valores novos. Os parâmetros "suaves" não contam.
    for (std::size_t i = 0; i < ready_.size();) {
        if (ready_[i].cue.id == cue.id && !adoptDecision(ready_[i].cue, cue, ready_[i].startTime, ready_[i].startTime)) {
            retire(ready_[i]);
            ready_.erase(ready_.begin() + static_cast<std::ptrdiff_t>(i));
        } else {
            ++i;
        }
    }
    if (cur_.active && cur_.cue.id == cue.id) {
        // Só parâmetros "suaves": o que já está a tocar não é interrompido.
        Cue& c = cur_.cue;
        c.label = cue.label;
        c.name = cue.name;
        c.color = cue.color;
        c.notes = cue.notes;
        c.pauseAtEnd = cue.pauseAtEnd;
        c.clearAtEnd = cue.clearAtEnd;
        c.pauseAtStart = cue.pauseAtStart;
        c.fadeIn = cue.fadeIn;
        c.fadeOut = cue.fadeOut;
        c.crossfade = cue.crossfade;
        c.gotoCue = cue.gotoCue;
        c.muted = cue.muted;
        c.volumeDb = cue.volumeDb;
        c.normalize = cue.normalize;
        c.loudness = cue.loudness;
        c.peakDb = cue.peakDb;
        c.fit = cue.fit;
        c.scale = cue.scale;
        c.posX = cue.posX;
        c.posY = cue.posY;
        cur_.index = index;

        // In/Out, repetições e velocidade mudados com a cue no ar: aplica já, a partir
        // do ponto onde está (antes só contava na próxima vez que a cue tocasse).
        if (c.inPoint != cue.inPoint || c.outPoint != cue.outPoint || c.playCount != cue.playCount || c.speed != cue.speed) {
            const double fileDur = cur_.video ? std::max(0.0, cur_.video->duration()) : 0.0;
            int pass = 0;
            double local = 0.0;
            cur_.range.split(cur_.clock.now(), fileDur, pass, local);
            c.inPoint = cue.inPoint;
            c.outPoint = cue.outPoint;
            c.playCount = cue.playCount;
            c.speed = cue.speed;
            cur_.range.in = c.inPoint;
            cur_.range.out = c.outPoint;
            cur_.range.passes = c.playCount;
            const double len = passLength(cur_);
            if (cur_.range.passes > 0) pass = std::min(pass, cur_.range.passes - 1);
            if (len > 0.0) {
                // Mesma passagem; posição no ficheiro dentro do novo In..Out (se ficou depois
                // do novo Out, salta para o fim dessa passagem: segue para a próxima / acaba).
                const double off = std::clamp(local - cur_.range.in, 0.0, std::max(0.0, len - 0.04));
                seekCueTime(cur_.range.in + pass * len + off);
            } else {
                seekCueTime(cur_.range.in);
            }
        }
    }
    if (prev_.active && prev_.cue.id == cue.id) prev_.index = index;
}

double CuePlayer::passLength(const Slot& s) const {
    if (!s.video) return 0.0;
    if (s.video->isStill()) {
        // Imagem fixa: o ponto Out dá a duração; sem Out fica no ecrã até ao próximo GO.
        return s.cue.outPoint > s.cue.inPoint ? s.cue.outPoint - s.cue.inPoint : 0.0;
    }
    if (!s.video->opened()) return 0.0;
    const double d = s.video->duration();
    // Duração minúscula = provavelmente imagem que ainda não se sabe que é fixa.
    if (s.video->state() != VideoDecoder::State::NoVideo && d > 0.0 && d < 0.2) return 0.0;
    return s.range.passLength(d);
}

double CuePlayer::endTime(const Slot& s) const {
    const double len = passLength(s);
    if (len <= 0.0 || s.range.passes <= 0) return 0.0;
    return s.range.in + s.range.passes * len;
}

float CuePlayer::opacity(const Slot& s) const {
    if (!s.active) return 0.0f;
    double a = 1.0;
    const auto now = Clock::now();
    if (s.trans != Trans::None) {
        const double p = s.transSeconds > 0.0
                             ? std::chrono::duration<double>(now - s.transStart).count() / s.transSeconds
                             : 1.0;
        a *= s.trans == Trans::In ? clamp01(p) : 1.0 - clamp01(p);
    }
    // (Antes de o relógio arrancar - ex. a meio de um salto - usa o tempo congelado.)
    const double speed = std::max(0.01, s.cue.speed);
    const double t = s.clock.now();
    if (s.fadeInEnabled && s.cue.fadeIn > 0.0) a *= clamp01((t - s.range.in) / speed / s.cue.fadeIn);
    if (s.cue.fadeOut > 0.0) {
        const double end = endTime(s);
        if (end > 0.0) a *= clamp01((end - t) / speed / s.cue.fadeOut);
    }
    return static_cast<float>(a);
}

void CuePlayer::updateSlot(Slot& s, const Project& project) {
    if (!s.active) return;
    const auto now = Clock::now();
    if (s.holdFade.active) {
        s.holdFade.advance(std::chrono::duration<double>(now - s.holdTick).count());
        s.holdTick = now;
        if (s.holdFade.finished() && !s.holding) {
            // Fim do fade: som a zero, imagem parada; fica como "parada no fim" ate ao GO seguinte.
            s.holding = true;
            s.freezeVideo = false;
            if (s.clock.started) s.clock.setPaused(true);
        }
    }
    bool gotNewFrame = false;
    if (s.video && !s.clock.started) {
        const auto vs = s.video->state();
        bool begin = false;
        double at = s.startTime;
        if (auto first = s.video->takeOldest()) {
            // O relógio arranca no 1.º frame: abrir um ficheiro lento não faz o vídeo começar "a meio".
            if (renderer_.uploadFrame(s.tex, *first)) s.hasFrame = true;
            gotNewFrame = true;
            at = first->time;
            s.video->recycle(std::move(first));
            begin = true;
        } else if (vs == VideoDecoder::State::NoVideo) {
            // Só áudio: arranca quando o som estiver pronto (ou se não houver som).
            begin = !s.audio || s.audio->hasData() || s.audio->finished();
        } else if (vs == VideoDecoder::State::Error || vs == VideoDecoder::State::Ended) {
            begin = true;
        }
        if (!begin && std::chrono::duration<double>(now - s.startedAt).count() > kStartTimeout) begin = true;
        if (begin) {
            s.clock.begin(at);
            if (s.pendingPause || s.holding) s.clock.setPaused(true);
            s.pendingPause = false;
        }
    } else if (s.video && s.clock.started && !s.freezeVideo) {
        if (auto frame = s.video->takeFrameFor(s.clock.now())) {
            if (renderer_.uploadFrame(s.tex, *frame)) s.hasFrame = true;
            s.video->recycle(std::move(frame));
            gotNewFrame = true;
        }
    }
    // Vigilância: a tocar mas sem frame novo há demasiado tempo = descodificador bloqueado. Nunca bloqueia o
    // render loop: o último frame fica no ecrã, tenta-se UMA vez em software e depois só se regista.
    if (s.video && s.clock.started) {
        const bool shouldPlay = !s.clock.paused && !s.holding && !s.holdFade.active && !s.freezeVideo &&
                                !s.video->isStill() && s.video->state() == VideoDecoder::State::Playing && !s.video->drained();
        const double nowSec = std::chrono::duration<double>(now.time_since_epoch()).count();
        if (s.stall.update(nowSec, shouldPlay, gotNewFrame, s.video->frameDuration())) {
            s.stalled = true;
            if (!s.reopened) {
                s.reopened = true;
                log::warn("descodificador bloqueado em \"" + s.cue.displayName() + "\": reaberto em software");
                reopenInSoftware(s);
            } else {
                log::warn("descodificador bloqueado outra vez em \"" + s.cue.displayName() + "\" (só registado)");
            }
        }
    }
    // Som: mesmo relógio, ganho = volume + normalização + master, vezes os fades.
    if (s.audioHandle) {
        double gain = 0.0;
        if (!s.cue.muted && s.clock.started)
            gain = dbToLinear(s.cue.gainDb(project.normalizeTargetLufs) + project.masterVolumeDb) * opacity(s) * s.holdFade.gain();
        audio_.updateSource(s.audioHandle, s.clock, static_cast<float>(gain));
    }
}

void CuePlayer::update(const Project& project) {
    updateSlot(cur_, project);
    if (prev_.active) {
        const double p = prev_.transSeconds > 0.0
                             ? std::chrono::duration<double>(Clock::now() - prev_.transStart).count() / prev_.transSeconds
                             : 1.0;
        if (p >= 1.0) retire(prev_);
        else updateSlot(prev_, project);
    }
}

void CuePlayer::draw() {
    for (const Slot* s : {&prev_, &cur_}) {
        if (!s->active || !s->hasFrame) continue;
        const float a = opacity(*s);
        if (a <= 0.0f) continue;
        LayerProps p;
        p.fit = s->cue.fit;
        p.scale = s->cue.scale;
        p.posX = s->cue.posX;
        p.posY = s->cue.posY;
        renderer_.drawLayer(s->tex, p, a);
    }
}

bool CuePlayer::reachedEnd() const {
    if (!cur_.active || !cur_.clock.started || cur_.holding || cur_.holdFade.active) return false;
    if (!cur_.video) return true;
    const auto vs = cur_.video->state();
    if (vs == VideoDecoder::State::Error) return secondsSinceStart() > 1.0; // ficheiro estragado: segue o show
    const double end = endTime(cur_);
    if (end > 0.0 && cur_.clock.now() >= end) return true;
    if (cur_.video->isStill()) return false; // imagem sem duração: fica até ao próximo GO
    if (vs == VideoDecoder::State::NoVideo) return cur_.range.passes > 0 && (!cur_.audio || cur_.audio->finished());
    return cur_.range.passes > 0 && cur_.video->drained();
}

double CuePlayer::secondsSinceStart() const {
    if (!cur_.active) return 0.0;
    return std::chrono::duration<double>(Clock::now() - cur_.startedAt).count();
}

double CuePlayer::cueTime() const { return cur_.active ? cur_.clock.now() : 0.0; }

void CuePlayer::fillStatus(protocol::EngineStatus& s) const {
    if (!cur_.active) {
        s.state = "stopped";
        return;
    }
    s.cue = cur_.index;
    s.cueId = cur_.cue.id;
    const double speed = std::max(0.01, cur_.cue.speed);
    const double t = cur_.clock.now();
    const double len = passLength(cur_);
    const double in = cur_.range.in;
    s.fileDuration = cur_.video ? std::max(0.0, cur_.video->duration()) : 0.0;
    s.infinite = cur_.range.passes <= 0;
    if (len > 0.0) {
        int pass = static_cast<int>(std::floor(std::max(0.0, t - in) / len));
        if (cur_.range.passes > 0) pass = std::clamp(pass, 0, cur_.range.passes - 1);
        const double local = std::clamp(t - pass * len, in, in + len);
        s.pass = pass;
        s.mediaTime = local;
        s.elapsed = (local - in) / speed;
        s.passDuration = len / speed;
        const double end = endTime(cur_);
        s.remaining = end > 0.0 ? std::max(0.0, (end - t) / speed) : std::max(0.0, (in + len - local) / speed);
    } else {
        s.mediaTime = t;
        s.elapsed = std::max(0.0, t - in) / speed;
    }
    const auto vs = cur_.video ? cur_.video->state() : VideoDecoder::State::Error;
    const bool audioBad = !cur_.audio || cur_.audio->state() == AudioDecoder::State::Error ||
                          cur_.audio->state() == AudioDecoder::State::NoAudio;
    if (vs == VideoDecoder::State::Error && audioBad) {
        s.state = "error";
        s.error = cur_.video ? cur_.video->error() : "sem descodificador";
    } else if (!cur_.clock.started) {
        s.state = "loading";
    } else if (cur_.holding) {
        s.state = "ended";
    } else if (cur_.clock.paused) {
        s.state = "paused";
    } else {
        s.state = "playing";
    }
    if (s.state != "error" && vs == VideoDecoder::State::Error) s.error = cur_.video->error();

    const PlaybackStats st = stats();
    s.playPath = st.path;
    s.pixelFormat = st.pixelFormat;
    s.framesLate = st.framesLate;
    s.framesDropped = st.framesDropped;
    s.decodeMsAvg = st.decodeMsAvg;
    s.decodeMsWorst = st.decodeMsWorst;
    s.fellBack = st.fellBack;
    s.stalled = st.stalled;
    s.optimized = st.optimized;
}

} // namespace smartplayer
