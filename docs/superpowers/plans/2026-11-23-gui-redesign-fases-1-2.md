# Redesenho da interface (fases 1 e 2) Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Dar ao Smart Player Studio o novo tema e o ecrã do modo Espetáculo (faixa de tempo, medidores de hardware, ações imediatas, fim do cue), com os comandos de motor que isso exige.

**Architecture:** A lógica do ecrã (medidores, estado do tempo, escolha do fim do cue, curva do fade out e manter) vive no núcleo portátil `smartplayer_core`, com testes automáticos. Os componentes visuais novos vivem numa biblioteca Qt `smartplayer_ui`, testada fora do ecrã. O Studio ganha uma página Espetáculo ligada ao `showMode_` que já existe, e o motor ganha dois comandos (`fade_out`, `fade_out_hold`).

**Tech Stack:** C++20, Qt 6.8.3 Widgets, CMake+Ninja, MSVC 14.44, FFmpeg (só no motor). Núcleo compilável também em GCC (ASan/UBSan).

**Spec:** `docs/superpowers/specs/2026-11-23-gui-redesign-design.md`

## Global Constraints

- Não se mexe nos repositórios originais (`H:\Smart-Play-Cue`, etc.): só leitura.
- Sem commits: o utilizador não os pediu. Onde um plano normal teria "Commit", este tem "Checkpoint" (uma linha no ledger `.superpowers/ledger.md`).
- O código-fonte e os textos da interface estão em inglês (`tr("...")`); a tradução portuguesa fica em `src/studio/translations/smartplayer_studio_pt_PT.ts`. Comentários em português, como no resto do código. Todo o texto novo passa `python scripts\translations.py` e depois `python scripts\translations.py --check`.
- `smartplayer_core` não depende de Qt nem de Windows e compila com `-Wall -Wextra` sem avisos em GCC e em MSVC.
- Zero avisos de compilação novos (o único aviso aceite é o CMP0144 do CMake).
- Ecrã mínimo suportado 1280×720; nenhum widget novo pode forçar uma janela maior.
- Mantêm-se os atalhos existentes. O Show Mode continua a bloquear a edição; só as ações de palco do desenho (secção 5.5) ficam ativas.
- Build e testes no PC do utilizador: `cmd /c H:\Tools\bt.cmd` (escreve `build\b.log` e `build\ct.log`). Build limpa: `H:\Tools\clean_build.cmd` e depois `H:\Tools\Qt\6.8.3\msvc2022_64\bin\windeployqt.exe --release --no-translations build\bin\smartplayer-studio.exe`; depois de uma build limpa recriar os projetos de teste com `mkproj.ps1`.
- Edições de ficheiros no PC: com as ferramentas do desktop-commander (`write_file` com `mode: "rewrite"`, scripts Python em `H:\Tools\` que preservam UTF-8 e CRLF). Só parar processos `smartplayer-*`.

## Review Focus

1. Medidores com nível `NaN`, negativo ou fora de 0..1 (áudio mono, sem áudio, motor offline) mostram vazio ou limitados, nunca lixo nem crash (Task 1 e Task 8).
2. Cue em loop infinito nunca passa a âmbar nem a vermelho por o tempo da passagem acabar (Task 2).
3. Projetos antigos com várias opções de fim ao mesmo tempo, ou `playCount` N>1: o ecrã mostra uma opção coerente e não reescreve o cue até o utilizador escolher (Task 3).
4. `fade_out_hold` com o cue a acabar durante o fade, em pausa, ou com salto durante o fade: sem avançar sozinho, sem áudio residual (Task 4 e Task 6).
5. Motor offline ou a reiniciar com o ecrã Espetáculo aberto: faixa e medidores neutros, sem texto antigo; nomes de cue muito longos cortados com reticências (Task 8 e Task 9).

## File Structure

Criar:
- `src/core/include/smartplayer/core/meter.h`, `src/core/meter.cpp`: escala e balística dos medidores.
- `src/core/include/smartplayer/core/time_state.h`, `src/core/time_state.cpp`: estado e cor do tempo restante.
- `src/core/include/smartplayer/core/cue_end.h`, `src/core/cue_end.cpp`: escolha única do fim do cue.
- `src/core/include/smartplayer/core/hold_fade.h`, `src/core/hold_fade.cpp`: curva do fade out e manter.
- `src/studio/ui/CMakeLists.txt`, `theme.h/.cpp`, `stage_button.h/.cpp`, `hardware_meter.h/.cpp`, `time_band.h/.cpp`, `end_behavior_bar.h/.cpp`, `stage_actions_bar.h/.cpp`, `show_playlist.h/.cpp`: biblioteca `smartplayer_ui`.
- `src/studio/show_view.h/.cpp`: página Espetáculo (usa `PreviewWidget` e `WaveformView`, que ficam no executável).
- `tests/ui_tests.cpp`: testes dos componentes, fora do ecrã.

Alterar: `src/core/CMakeLists.txt`, `src/core/include/smartplayer/core/protocol.h`, `src/core/protocol.cpp`, `src/core/api_state.cpp`, `src/engine/cue_player.h/.cpp`, `src/engine/engine_app.cpp`, `src/studio/CMakeLists.txt`, `src/studio/main.cpp`, `src/studio/main_window.h/.cpp`, `src/studio/engine_client.cpp`, `src/studio/prefs.h`, `src/studio/settings_dialog.cpp`, `src/studio/translations/smartplayer_studio_pt_PT.ts`, `tests/core_tests.cpp`, `tests/CMakeLists.txt`, `docs/API.md`, `docs/ARCHITECTURE.md`, `docs/ROADMAP.md`.

---

### Task 1: Medidores (escala, zonas, balística)

**Files:**
- Create: `src/core/include/smartplayer/core/meter.h`, `src/core/meter.cpp`
- Modify: `src/core/CMakeLists.txt` (acrescentar `meter.cpp` por ordem alfabética), `tests/core_tests.cpp`

**Interfaces:**
- Produces (namespace `smartplayer`):
  - `inline constexpr int kMeterSegments = 30;` `inline constexpr double kMeterFloorDb = -60.0;`
  - `double levelToDb(double linear);` (≤0, NaN ou infinito → `kMeterFloorDb`; limita a `[kMeterFloorDb, 0]`)
  - `int litSegments(double db);` (`clamp(floor((db + 60) / 2), 0, 30)`; os segmentos `0..lit-1` acendem)
  - `enum class MeterZone { Green, Amber, Red };` `MeterZone zoneForSegment(int index);` (0..20 verde, 21..26 âmbar, 27..29 vermelho)
  - `struct MeterModel { double holdSeconds = 1.0; double releaseDbPerSecond = 40.0; double peakFallDbPerSecond = 30.0; double levelDb = kMeterFloorDb; double peakDb = kMeterFloorDb; double sincePeak = 0.0; void update(double linear, double dtSeconds); void reset(); int lit() const; int peakSegment() const; };`
    - `update`: `dt` negativo ou não finito conta como 0. `levelDb = max(target, levelDb - releaseDbPerSecond*dt)` (ataque instantâneo). Se `levelDb >= peakDb` então `peakDb = levelDb` e `sincePeak = 0`; senão `sincePeak += dt` e, se `sincePeak > holdSeconds`, `peakDb = max(levelDb, peakDb - peakFallDbPerSecond*dt)`.
    - `lit() = litSegments(levelDb)`; `peakSegment() = litSegments(peakDb) - 1` (-1 = sem marcador).

- [ ] **Step 1: Write the failing test.** Em `tests/core_tests.cpp` incluir `smartplayer/core/meter.h`, acrescentar `testMeter()` antes de `main` e chamá-la em `main` depois de `testApiState();`:

```cpp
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
    m.update(0.0, 0.5);                       // cai 20 dB; o pico ainda está retido
    CHECK(std::fabs(m.levelDb - (-20.0)) < 1e-9 && m.peakDb == 0.0);
    m.update(0.0, 0.6);                       // retenção (1 s) passou: o pico cai 18 dB
    CHECK(std::fabs(m.levelDb - (-44.0)) < 1e-9 && std::fabs(m.peakDb - (-18.0)) < 1e-9);
    m.update(0.5, 0.04);                      // som novo: ataque instantâneo e pico novo
    CHECK(std::fabs(m.levelDb - levelToDb(0.5)) < 1e-9 && std::fabs(m.peakDb - levelToDb(0.5)) < 1e-9);
    m.update(std::nan(""), 0.04);             // lixo conta como silêncio e nunca estraga o estado
    CHECK(std::isfinite(m.levelDb) && std::isfinite(m.peakDb));
    m.update(1.0, -1.0);                      // dt inválido conta como 0
    CHECK(m.levelDb == 0.0);
    m.reset();
    CHECK(m.lit() == 0 && m.peakSegment() == -1 && m.sincePeak == 0.0);
}
```

- [ ] **Step 2: Run to verify it fails.** Run: `cmd /c H:\Tools\bt.cmd`, depois ler a cauda de `build\b.log`. Expected: erro de compilação "Cannot open include file: 'smartplayer/core/meter.h'".
- [ ] **Step 3: Implement** `meter.h` e `meter.cpp` com as assinaturas acima (funções livres e `MeterModel`; só `<cmath>` e `<algorithm>`) e acrescentar `meter.cpp` ao `add_library` de `src/core/CMakeLists.txt`.
- [ ] **Step 4: Run to verify it passes.** Run: `cmd /c H:\Tools\bt.cmd`. Expected: build sem avisos novos, ctest 100%, e em `build\ct.log` a linha "… verificações, 0 falhas".
- [ ] **Step 5: Checkpoint.** Uma linha no ledger: `Task 1: complete (meter.h/.cpp; tests: bt.cmd -> <N> verificações, 0 falhas)`.

---

### Task 2: Estado e cor do tempo restante

**Files:**
- Create: `src/core/include/smartplayer/core/time_state.h`, `src/core/time_state.cpp`
- Modify: `src/core/CMakeLists.txt`, `tests/core_tests.cpp`

**Interfaces:**
- Consumes: `smartplayer::Countdown` (`countdown.h`: `active`, `running`, `loops`, `remaining`, `state`).
- Produces:
  - `enum class TimeState { Idle, Playing, Warn, Danger, Paused, Loading, AwaitingGo };`
  - `TimeState timeStateFor(const Countdown& c, bool awaitingGo, double warnSeconds, double dangerSeconds);`
    - `awaitingGo` → `AwaitingGo` (mesmo sem cue). Senão `!c.active` → `Idle`. `c.state == "loading"` → `Loading`. `!c.running` (pausa, "ended", parado) → `Paused`. Em andamento: `c.loops` → `Playing` sempre (um loop infinito nunca avisa); senão `remaining <= dangerSeconds` → `Danger`, `remaining <= warnSeconds` → `Warn`, senão `Playing`.
  - `const char* timeStateName(TimeState s);` ("idle", "playing", "warn", "danger", "paused", "loading", "awaiting_go")

- [ ] **Step 1: Write the failing test.** `testTimeState()` em `tests/core_tests.cpp` (incluir `time_state.h`, chamar em `main`):

```cpp
void testTimeState() {
    using namespace smartplayer;
    auto cd = [](bool active, bool running, bool loops, double rem, const char* state) {
        Countdown c; c.active = active; c.running = running; c.loops = loops; c.remaining = rem; c.state = state; return c;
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
```

- [ ] **Step 2: Run to verify it fails.** Run: `cmd /c H:\Tools\bt.cmd`. Expected: erro de compilação (cabeçalho inexistente).
- [ ] **Step 3: Implement** `time_state.h/.cpp` conforme as regras acima; acrescentar `time_state.cpp` a `src/core/CMakeLists.txt`.
- [ ] **Step 4: Run to verify it passes.** Run: `cmd /c H:\Tools\bt.cmd`. Expected: ctest 100%, "0 falhas".
- [ ] **Step 5: Checkpoint** no ledger: `Task 2: complete (time_state; tests: bt.cmd -> <N> verificações, 0 falhas)`.

---

### Task 3: Escolha única do fim do cue

**Files:**
- Create: `src/core/include/smartplayer/core/cue_end.h`, `src/core/cue_end.cpp`
- Modify: `src/core/CMakeLists.txt`, `tests/core_tests.cpp`

**Interfaces:**
- Consumes: `smartplayer::Cue` (`project.h`: `playCount`, `pauseAtEnd`, `clearAtEnd`, `gotoCue`).
- Produces:
  - `enum class EndBehavior { Follow, Loop, Hold, Clear, GoTo };`
  - `EndBehavior endBehaviorOf(const Cue& c);` (precedência `Loop` = `playCount == 0`, depois `Hold` = `pauseAtEnd`, `Clear` = `clearAtEnd`, `GoTo` = `gotoCue` não vazio, senão `Follow`)
  - `void setEndBehavior(Cue& c, EndBehavior b, const std::string& gotoCue = {});` (repõe `playCount = 1`, `pauseAtEnd = false`, `clearAtEnd = false`, `gotoCue` vazio e depois aplica `b`: `Loop` → `playCount = 0`; `Hold` → `pauseAtEnd`; `Clear` → `clearAtEnd`; `GoTo` com id não vazio → `gotoCue = id`, com id vazio fica `Follow`)
  - `void applyEndChoice(Cue& c, EndBehavior clicked, const std::string& gotoCue = {});` (clicar na opção ativa volta a `Follow`; clicar em `Follow` quando já é `Follow` não altera nada, para não apagar um `playCount` N>1 antigo)

- [ ] **Step 1: Write the failing test.** `testCueEnd()` (incluir `cue_end.h`, chamar em `main`):

```cpp
void testCueEnd() {
    using namespace smartplayer;
    Cue c;
    CHECK(endBehaviorOf(c) == EndBehavior::Follow);
    setEndBehavior(c, EndBehavior::Loop);
    CHECK(c.playCount == 0 && !c.pauseAtEnd && !c.clearAtEnd && c.gotoCue.empty() && endBehaviorOf(c) == EndBehavior::Loop);
    setEndBehavior(c, EndBehavior::Hold);   // escolher outra desativa o loop
    CHECK(c.playCount == 1 && c.pauseAtEnd && !c.clearAtEnd && endBehaviorOf(c) == EndBehavior::Hold);
    setEndBehavior(c, EndBehavior::Clear);
    CHECK(!c.pauseAtEnd && c.clearAtEnd && endBehaviorOf(c) == EndBehavior::Clear);
    setEndBehavior(c, EndBehavior::GoTo, "Q7");
    CHECK(!c.clearAtEnd && c.gotoCue == "Q7" && endBehaviorOf(c) == EndBehavior::GoTo);
    setEndBehavior(c, EndBehavior::GoTo, "");
    CHECK(c.gotoCue.empty() && endBehaviorOf(c) == EndBehavior::Follow);

    applyEndChoice(c, EndBehavior::Loop);
    applyEndChoice(c, EndBehavior::Loop);   // tocar na opção ativa volta a Seguir
    CHECK(endBehaviorOf(c) == EndBehavior::Follow && c.playCount == 1);

    Cue legacy;                               // projeto antigo com várias opções
    legacy.pauseAtEnd = true; legacy.clearAtEnd = true; legacy.gotoCue = "Q2"; legacy.playCount = 0;
    CHECK(endBehaviorOf(legacy) == EndBehavior::Loop);
    legacy.playCount = 1;
    CHECK(endBehaviorOf(legacy) == EndBehavior::Hold);
    legacy.pauseAtEnd = false;
    CHECK(endBehaviorOf(legacy) == EndBehavior::Clear);
    legacy.clearAtEnd = false;
    CHECK(endBehaviorOf(legacy) == EndBehavior::GoTo);

    Cue times;                                // 3 repetições antigas: mostra Seguir e não é apagado por engano
    times.playCount = 3;
    CHECK(endBehaviorOf(times) == EndBehavior::Follow);
    applyEndChoice(times, EndBehavior::Follow);
    CHECK(times.playCount == 3);
    applyEndChoice(times, EndBehavior::Hold);
    CHECK(times.playCount == 1 && times.pauseAtEnd);
}
```

- [ ] **Step 2: Run to verify it fails.** Run: `cmd /c H:\Tools\bt.cmd`. Expected: erro de compilação (cabeçalho inexistente).
- [ ] **Step 3: Implement** `cue_end.h/.cpp` e acrescentar `cue_end.cpp` ao `add_library`.
- [ ] **Step 4: Run to verify it passes.** Run: `cmd /c H:\Tools\bt.cmd`. Expected: ctest 100%, "0 falhas".
- [ ] **Step 5: Checkpoint** no ledger: `Task 3: complete (cue_end; tests: bt.cmd -> <N> verificações, 0 falhas)`.

---

### Task 4: Curva do fade out e manter

**Files:**
- Create: `src/core/include/smartplayer/core/hold_fade.h`, `src/core/hold_fade.cpp`
- Modify: `src/core/CMakeLists.txt`, `tests/core_tests.cpp`

**Interfaces:**
- Produces: `struct HoldFade { bool active = false; double seconds = 0.0; double elapsed = 0.0; void begin(double fadeSeconds); void advance(double dtSeconds); void cancel(); double gain() const; bool finished() const; };`
  - `begin`: `active = true`, `elapsed = 0`; `fadeSeconds` ≤ 0 ou não finito → `seconds = 0` (termina logo). `advance`: só se `active`; `dt` negativo ou não finito conta como 0. `gain()`: `1.0` se `!active`; `0.0` se `seconds <= 0`; senão `clamp(1 - elapsed/seconds, 0, 1)` (linear, como os fades dos cues). `finished()`: `active && elapsed >= seconds`. `cancel`: volta ao estado inicial.

- [ ] **Step 1: Write the failing test.** `testHoldFade()` (incluir `hold_fade.h`, chamar em `main`):

```cpp
void testHoldFade() {
    using namespace smartplayer;
    HoldFade f;
    CHECK(!f.active && f.gain() == 1.0 && !f.finished());
    f.begin(3.0);
    CHECK(f.active && f.gain() == 1.0 && !f.finished());
    f.advance(1.5);
    CHECK(std::fabs(f.gain() - 0.5) < 1e-9 && !f.finished());
    f.advance(-5.0);                          // dt inválido não anda para trás
    CHECK(std::fabs(f.gain() - 0.5) < 1e-9);
    f.advance(std::nan(""));
    CHECK(std::fabs(f.gain() - 0.5) < 1e-9);
    f.advance(1.5);
    CHECK(f.gain() == 0.0 && f.finished());
    f.advance(10.0);                          // depois de acabar fica a zero
    CHECK(f.gain() == 0.0 && f.finished());
    f.cancel();
    CHECK(!f.active && f.gain() == 1.0 && !f.finished());
    f.begin(0.0);                             // sem duração: acaba já, áudio a zero
    CHECK(f.finished() && f.gain() == 0.0);
    f.begin(std::nan(""));
    CHECK(f.finished() && f.gain() == 0.0);
}
```

- [ ] **Step 2: Run to verify it fails.** Run: `cmd /c H:\Tools\bt.cmd`. Expected: erro de compilação (cabeçalho inexistente).
- [ ] **Step 3: Implement** `hold_fade.h/.cpp` e acrescentar `hold_fade.cpp` ao `add_library`.
- [ ] **Step 4: Run to verify it passes.** Run: `cmd /c H:\Tools\bt.cmd`. Expected: ctest 100%, "0 falhas".
- [ ] **Step 5: Checkpoint** no ledger: `Task 4: complete (hold_fade; tests: bt.cmd -> <N> verificações, 0 falhas)`.

---

### Task 5: Comandos `fade_out` e `fade_out_hold` no protocolo e na API

**Files:**
- Modify: `src/core/include/smartplayer/core/protocol.h`, `src/core/protocol.cpp`, `src/core/api_state.cpp` (`apiCommandAllowed`, linha ~93), `tests/core_tests.cpp` (`testProtocol`, `testApiState`), `docs/API.md`

**Interfaces:**
- Produces: `CommandType::FadeOut` e `CommandType::FadeOutHold` (acrescentar no fim do `enum class CommandType`, depois de `ReloadApi`). Usam o campo `Command::time` (segundos). JSON: `{"cmd":"fade_out","time":3}` e `{"cmd":"fade_out_hold","time":3}`. `time` é opcional (omitido = 3.0); tem de ser número finito com `0 <= time <= 60`, senão `parseCommand` devolve o erro `"fade_out: 'time' inválido"` (respetivamente `"fade_out_hold: 'time' inválido"`). `serializeCommand` escreve sempre `time`.
- O motor (Task 6) lê `Command::time`; a API só precisa de os deixar passar.

- [ ] **Step 1: Write the failing test.** Em `testProtocol` acrescentar (seguindo o estilo dos testes de `seek_remaining` que já lá estão):

```cpp
    {
        using namespace smartplayer::protocol;
        auto a = parseCommand(R"({"cmd":"fade_out","time":2.5})");
        CHECK(a.command && a.command->type == CommandType::FadeOut && a.command->time == 2.5);
        auto b = parseCommand(R"({"cmd":"fade_out_hold"})");
        CHECK(b.command && b.command->type == CommandType::FadeOutHold && b.command->time == 3.0);
        CHECK(!parseCommand(R"({"cmd":"fade_out","time":-1})").command);
        CHECK(!parseCommand(R"({"cmd":"fade_out_hold","time":61})").command);
        CHECK(!parseCommand(R"({"cmd":"fade_out","time":"3"})").command);
        CHECK(parseCommand(R"({"cmd":"fade_out","time":0})").command.has_value());
        Command c; c.type = CommandType::FadeOutHold; c.time = 4.0;
        auto rt = parseCommand(serializeCommand(c));
        CHECK(rt.command && rt.command->type == CommandType::FadeOutHold && rt.command->time == 4.0);
    }
```

Em `testApiState`, acrescentar `"fade_out", "fade_out_hold"` à lista dos comandos permitidos (`for (const char* ok : {...})`).

- [ ] **Step 2: Run to verify it fails.** Run: `cmd /c H:\Tools\bt.cmd`. Expected: erro de compilação (`CommandType::FadeOut` não existe).
- [ ] **Step 3: Implement.** Acrescentar os dois valores ao enum; em `parseCommand` tratar `"fade_out"` e `"fade_out_hold"` com a mesma validação numérica que `"seek"` usa para `time`, com o intervalo e o valor por omissão acima; em `serializeCommand` os dois casos; em `apiCommandAllowed` acrescentar os dois nomes; atualizar o comentário de pedidos no topo de `protocol.h` e a tabela de comandos de `docs/API.md` (duas linhas: `fade_out` e `fade_out_hold`, parâmetro `time` em segundos, por omissão 3, máximo 60).
- [ ] **Step 4: Run to verify it passes.** Run: `cmd /c H:\Tools\bt.cmd`. Expected: ctest 100%, "0 falhas".
- [ ] **Step 5: Checkpoint** no ledger: `Task 5: complete (protocol + API whitelist; tests: bt.cmd -> <N> verificações, 0 falhas)`.

---

### Task 6: Motor — `fade_out` e `fade_out_hold`

**Files:**
- Modify: `src/engine/cue_player.h`, `src/engine/cue_player.cpp`, `src/engine/engine_app.cpp`

**Interfaces:**
- Consumes: `HoldFade` (Task 4), `Command::time` e `CommandType::FadeOut/FadeOutHold` (Task 5), `CuePlayer::stop(double fadeSeconds)` (existente).
- Produces: `void CuePlayer::fadeOutAndHold(double seconds);` e dois casos em `EngineApp::handle`.

Comportamento de `fadeOutAndHold` (no `Slot` atual, `cur_`):
- Sem cue ativa ou já em `holding`: não faz nada.
- Acrescentar ao `Slot` os membros `HoldFade holdFade;`, `bool freezeVideo = false;` e `Clock::time_point holdTick;`.
- Ao começar: `holdFade.begin(seconds)`, `freezeVideo = true`, `holdTick = Clock::now()`.
- Em `updateSlot`: se `freezeVideo`, não enviar frames novos para a textura (a imagem fica no frame atual); avançar `holdFade` com o tempo desde `holdTick`; multiplicar o ganho do áudio por `holdFade.gain()` quando `holdFade.active`; quando `holdFade.finished()` passar a `holding = true`, pausar o relógio (`clock.setPaused(true)`) e `freezeVideo = false`; o `holdFade` fica ativo (ganho 0) até o slot ser reiniciado.
- `reachedEnd()` devolve `false` enquanto `holdFade.active` (o cue não avança sozinho a meio do fade nem depois).
- `seekCueTime` e `setPaused(false)` chamam `holdFade.cancel()` e `freezeVideo = false`.
- Em pausa durante o fade: o `holdFade` continua em tempo real (com o relógio parado não há som) e, ao retomar (`setPaused(false)`), cancela-se e o cue volta ao normal.
- O estado publicado passa a `ended` quando `holding` (já é assim), e o GO seguinte avança (ramo "parada no fim" de `Transport`).

No `engine_app.cpp`, em `handle`, acrescentar:
- `CommandType::FadeOut`: sem cue (`!player_->active()`) → `errorResponse("nada no ar")`; senão `player_->stop(c.time)`, `log::info("fade out " + std::to_string(c.time) + " s")`, `saveStateIfDue(true)`, `okResponse()`.
- `CommandType::FadeOutHold`: sem cue → `errorResponse("nada no ar")`; senão `player_->fadeOutAndHold(c.time)`, log, `saveStateIfDue(true)`, `okResponse()`.

- [ ] **Step 1: Implement** conforme acima (a curva e os casos limite já estão testados na Task 4; aqui só a ligação).
- [ ] **Step 2: Build.** Run: `cmd /c H:\Tools\bt.cmd`. Expected: build do motor sem avisos novos, ctest 100%.
- [ ] **Step 3: Verificar no motor real.** Arrancar o motor com o projeto de teste e uma cue de vídeo com som (`H:\Tools\mkproj.ps1` cria `build\sp_api_test.smartplayer`; arrancar com o watchdog como nas verificações da API), tocar a cue e usar um cliente WebSocket da API (Node 24 tem `WebSocket`):
  `node -e "const ws=new WebSocket('ws://127.0.0.1:8088/api/v1/ws');ws.onopen=()=>ws.send(JSON.stringify({id:1,cmd:'fade_out_hold',time:3}));ws.onmessage=e=>console.log(e.data.slice(0,200))"`
  Expected: resposta `{"type":"reply","id":1,"ok":true}`; durante 3 s o `levelL`/`levelR` do estado descem até 0; ao fim `cue.state` passa a `ended` e fica; um `play` seguinte (`transport` `toggle`) avança para a cue seguinte. Repetir com `fade_out` (`time` 2): `cue.state` passa a `stopped` ao fim de 2 s. Com nada a tocar, ambos respondem `"ok":false,"error":"nada no ar"`. Casos limite: (a) `transport` `pause` durante o fade deixa o cue em pausa e sem som, e um `resume` a seguir cancela o fade e o som volta; (b) `seek_remaining` durante o fade cancela-o; (c) cue com 10 s por tocar e `fade_out_hold` com `time` 30: o cue não avança sozinho quando o ficheiro acaba e aos 30 s fica em `ended`.
- [ ] **Step 4: Verificação visual (utilizador).** Com o Studio aberto: durante o `fade_out_hold` a imagem do preview fica parada e o som desce. Registar no ledger que ficou pendente do utilizador.
- [ ] **Step 5: Checkpoint** no ledger: `Task 6: complete (motor: fade_out e fade_out_hold; testes: bt.cmd + verificação real)`.

---

### Task 7: Biblioteca `smartplayer_ui`, tema e botão de palco

**Files:**
- Create: `src/studio/ui/CMakeLists.txt`, `src/studio/ui/theme.h`, `src/studio/ui/theme.cpp`, `src/studio/ui/stage_button.h`, `src/studio/ui/stage_button.cpp`, `tests/ui_tests.cpp`
- Modify: `src/studio/CMakeLists.txt`, `src/studio/main.cpp`, `tests/CMakeLists.txt`

**Interfaces:**
- Consumes: `smartplayer::TimeState` (Task 2).
- Produces (`#include "ui/theme.h"`, namespace `theme`; todas devolvem `QColor` salvo indicação):
  - Cores fixas: `bg()` 0x0b0e14, `panel()` 0x131822, `line()` 0x232b3a, `text()` 0xe6eaf0, `textDim()` 0x8b97a8, `textMuted()` 0x6b7788, `accent()` 0x38bdf8, `accentDim()` 0x0f3347, `ok()` 0x3ddc84, `warn()` 0xf5b73d, `danger()` 0xff5a52, `programTag()` 0xc0392b, `meterOff()` 0x1a2230.
  - Por estado do tempo (`smartplayer::TimeState`): `stateBand(s)` (fundo da faixa), `stateFill(s)` (parte já decorrida), `stateText(s)` (rótulo):

    | Estado | band | fill | text |
    |---|---|---|---|
    | Idle | 0x131822 | 0x1a2230 | 0x8b97a8 |
    | Playing | 0x10261b | 0x17402a | 0x7fd1a3 |
    | Warn | 0x2a2110 | 0x5a4512 | 0xf5b73d |
    | Danger | 0x2d1412 | 0x6b231f | 0xff6b61 |
    | Paused | 0x131822 | 0x232b3a | 0xaab6c6 |
    | Loading | 0x131822 | 0x232b3a | 0xaab6c6 |
    | AwaitingGo | 0x0f3347 | 0x15506d | 0x7fd3fb |
  - `constexpr int kRadius = 8; constexpr int kRadiusSmall = 6;` (espaçamento em múltiplos de 4 px)
  - `QFont font(int pixelSize, bool medium = false);` (Segoe UI; os dígitos de Segoe UI já têm largura fixa)
  - `QString styleSheet();` regras só para `QPushButton[role="chip"]` (com `:checked`, `:hover`, `:disabled`), `[role="go"]`, `[role="plain"]`, `[role="stop"]`, `QToolTip` e as barras de scroll; não mexe nos diálogos existentes (fase 4).
  - `void apply(QApplication& app);` estilo Fusion, paleta escura com as cores acima e a `styleSheet()`.
- Produces (`#include "ui/stage_button.h"`): `class StageButton : public QPushButton` com `enum class Role { Chip, Go, Plain, Stop };` e construtor `StageButton(const QString& text, Role role, QWidget* parent = nullptr)`. Escreve a propriedade `role` ("chip", "go", "plain", "stop"); `Chip` é checkable; alturas mínimas 34 (chip), 50 (go), 40 (plain, stop); cursor de mão.
- A biblioteca: `qt_add_library(smartplayer_ui STATIC ...)` com `target_include_directories(smartplayer_ui PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/..)` e `target_link_libraries(smartplayer_ui PUBLIC Qt6::Widgets smartplayer_core)`; fica em `src/studio/ui/` e é chamada com `add_subdirectory(ui)` logo depois de `qt_standard_project_setup()` em `src/studio/CMakeLists.txt`. O executável `smartplayer-studio` passa a ligar `smartplayer_ui`.

- [ ] **Step 1: Write the failing test.** Criar `tests/ui_tests.cpp` com `QApplication` fora do ecrã (`QT_QPA_PLATFORM=offscreen`, também definido no `main` com `qputenv` se estiver vazio), a mesma macro `CHECK` de `core_tests.cpp` e:

```cpp
static int g_styleWarnings = 0;
static void countWarnings(QtMsgType, const QMessageLogContext&, const QString& msg) {
    if (msg.contains("stylesheet", Qt::CaseInsensitive) || msg.contains("Could not parse")) ++g_styleWarnings;
}

void testTheme(QApplication& app) {
    using smartplayer::TimeState;
    CHECK(theme::bg() == QColor(0x0b0e14) && theme::accent() == QColor(0x38bdf8));
    CHECK(theme::stateFill(TimeState::Danger) == QColor(0x6b231f));
    CHECK(theme::stateBand(TimeState::Playing) == QColor(0x10261b));
    CHECK(theme::stateText(TimeState::AwaitingGo) == QColor(0x7fd3fb));
    qInstallMessageHandler(countWarnings);
    theme::apply(app);
    qInstallMessageHandler(nullptr);
    CHECK(g_styleWarnings == 0);
    CHECK(!theme::styleSheet().isEmpty());

    StageButton chip("Loop", StageButton::Role::Chip), go("GO", StageButton::Role::Go);
    CHECK(chip.property("role").toString() == "chip" && chip.isCheckable());
    CHECK(go.property("role").toString() == "go" && !go.isCheckable());
    CHECK(chip.minimumHeight() >= 34 && go.minimumHeight() >= 50);
}
```

Em `tests/CMakeLists.txt`, depois do alvo do núcleo:

```cmake
if(TARGET smartplayer_ui)
    find_package(Qt6 6.5 QUIET COMPONENTS Widgets)
    add_executable(smartplayer_ui_tests ui_tests.cpp)
    target_link_libraries(smartplayer_ui_tests PRIVATE smartplayer_ui Qt6::Widgets)
    add_test(NAME ui COMMAND smartplayer_ui_tests)
    set_tests_properties(ui PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
endif()
```

Se o `ctest` não encontrar as DLLs do Qt, acrescentar a `set_tests_properties` o `ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:Qt6::Widgets>"` (CMake ≥ 3.22) em vez de copiar DLLs.

- [ ] **Step 2: Run to verify it fails.** Run: `cmd /c H:\Tools\bt.cmd`. Expected: erro de compilação (`ui/theme.h` não existe).
- [ ] **Step 3: Implement** `theme.h/.cpp` e `stage_button.h/.cpp`, a `CMakeLists.txt` da biblioteca e as alterações de CMake descritas. Em `src/studio/main.cpp` substituir o estilo Fusion e a paleta escura que lá estão por `theme::apply(app)`.
- [ ] **Step 4: Run to verify it passes.** Run: `cmd /c H:\Tools\bt.cmd`. Expected: build sem avisos novos, ctest com `core` e `ui` a 100%. Abrir o Studio (`build\bin\smartplayer-studio.exe`) e confirmar que arranca com o aspeto escuro e que nada deixou de se ver (fase 1 não muda comportamento).
- [ ] **Step 5: Checkpoint** no ledger: `Task 7: complete (smartplayer_ui + theme + StageButton; tests: bt.cmd -> core e ui 100%)`.

---

### Task 8: Componentes visuais do modo Espetáculo

**Files:**
- Create em `src/studio/ui/`: `hardware_meter.h/.cpp`, `time_band.h/.cpp`, `end_behavior_bar.h/.cpp`, `stage_actions_bar.h/.cpp`, `show_playlist.h/.cpp`
- Modify: `src/studio/ui/CMakeLists.txt`, `tests/ui_tests.cpp`

**Interfaces:**
- Consumes: `MeterModel`, `litSegments`, `zoneForSegment`, `kMeterSegments` (Task 1); `TimeState` (Task 2); `EndBehavior` (Task 3); `theme::*` e `StageButton` (Task 7).
- Produces:
  - `class HardwareMeter : public QWidget` (`ui/hardware_meter.h`): `void setLevels(double left, double right)` (lineares, guarda o último valor do motor; lixo aceite); `void tick(double dtSeconds)` (atualiza os dois `MeterModel` e repinta); `void reset()`; `QRect segmentRect(int channel, int index) const` (canal 0 = L, 1 = R; índice 0 = segmento de baixo; em coordenadas do widget); `const smartplayer::MeterModel& model(int channel) const`; `sizeHint()` 92×200, tamanho mínimo 80×150. Desenha a escala em dB à esquerda (0, -6, -12, -18, -30, -60), duas colunas de 30 segmentos com `theme::ok()` (verde), `theme::warn()` (âmbar), `theme::danger()` (vermelho) e `theme::meterOff()`, e o marcador de pico (o segmento do `peakSegment()` aceso).
  - `struct TimeBandData { smartplayer::TimeState state = smartplayer::TimeState::Idle; QString label; QString title; QString time; QString tenths; double progress = 0.0; };` e `class TimeBand : public QWidget` (`ui/time_band.h`): `void setData(const TimeBandData&)`; `const TimeBandData& data() const`; `void tick(double dtSeconds)` (fase do pulso; só avança em `Danger`); `double pulse() const` (0..1; 0 fora de `Danger` e na fase 0); `sizeHint()` 680×84, altura mínima 84. Pinta o fundo `stateBand`, a parte esquerda `progress` com `stateFill` (clareada até 15% pelo `pulse`), o `label` e o `title` à esquerda e `time` (≈64 px) com `tenths` (≈30 px) à direita.
  - `class EndBehaviorBar : public QWidget` (`ui/end_behavior_bar.h`): cinco `StageButton` Chip com `objectName` `endFollow`, `endLoop`, `endHold`, `endClear`, `endGoto` e textos `tr("Follow")`, `tr("Loop ∞")`, `tr("Hold last frame")`, `tr("Clear to black")`, `tr("Go to…")`. `void setBehavior(smartplayer::EndBehavior b, const QString& gotoTarget = {})` (só o botão de `b` fica ativo; com `GoTo` e destino, o texto passa a `tr("Go to %1")`); `void setEnabledForCue(bool)`. Sinais: `void chosen(smartplayer::EndBehavior clicked)` e `void gotoRequested(const QPoint& globalPos)`. Um clique nunca muda sozinho o estado visual: o estado só muda por `setBehavior`.
  - `class StageActionsBar : public QWidget` (`ui/stage_actions_bar.h`): `StageButton` Plain com `objectName` `fadeOut`, `fadeOutHold`, `goto30`, `goto20`, `goto10` e textos `tr("Fade out %1 s")`, `tr("Fade out and hold")`, `tr("GOTO 30 s")`, `tr("20 s")`, `tr("10 s")`. `void setQuickFadeSeconds(double)`; `void setEnabledForPlaying(bool)`. Sinais: `void fadeOutRequested()`, `void fadeOutHoldRequested()`, `void gotoRemainingRequested(double seconds)`.
  - `struct ShowCueRow { QString number; QString name; QString badges; bool playing = false; bool next = false; double progress = 0.0; };` e `class ShowPlaylist : public QWidget` (`ui/show_playlist.h`): `void setRows(const std::vector<ShowCueRow>&)`; `void ensureVisible(int index)`; `QRect rowRect(int index) const`; `int rowAt(const QPoint& p) const`; sinal `void playRequested(int index)` (duplo clique numa linha); scroll por roda do rato; largura mínima 170; nomes longos cortados com reticências; linha a tocar com barra de acento e de progresso, próximo cue com a marca `tr("next")`.

- [ ] **Step 1: Write the failing tests.** Em `tests/ui_tests.cpp`, funções chamadas a partir de `main` (cada uma recebe nada e usa widgets locais):

```cpp
static QColor pixelAt(QWidget& w, QPoint p) { return QColor(w.grab().toImage().pixel(p)); }
static QPoint centerOf(const QRect& r) { return r.center(); }

void testHardwareMeter() {
    HardwareMeter m;
    m.resize(92, 200);
    m.setLevels(1.0, 0.0);
    m.tick(0.04);
    CHECK(pixelAt(m, centerOf(m.segmentRect(0, 0))) == theme::ok());
    CHECK(pixelAt(m, centerOf(m.segmentRect(0, 29))) == theme::danger());
    CHECK(pixelAt(m, centerOf(m.segmentRect(0, 23))) == theme::warn());
    CHECK(pixelAt(m, centerOf(m.segmentRect(1, 0))) == theme::meterOff());
    m.setLevels(0.0, 0.0);
    m.tick(0.5);                                   // nível desce 20 dB; o marcador de pico fica
    CHECK(pixelAt(m, centerOf(m.segmentRect(0, 28))) == theme::meterOff());
    CHECK(pixelAt(m, centerOf(m.segmentRect(0, 29))) == theme::danger());
    m.setLevels(std::nan(""), -4.0);               // lixo: nada de crash nem de valores estranhos
    m.tick(0.04);
    CHECK(std::isfinite(m.model(0).levelDb) && std::isfinite(m.model(1).levelDb));
    m.reset();
    CHECK(m.model(0).lit() == 0 && m.model(1).lit() == 0);
}

void testTimeBand() {
    using smartplayer::TimeState;
    TimeBand b;
    b.resize(400, 84);
    for (TimeState s : {TimeState::Idle, TimeState::Playing, TimeState::Warn, TimeState::Danger,
                        TimeState::Paused, TimeState::Loading, TimeState::AwaitingGo}) {
        TimeBandData d; d.state = s; d.progress = 0.5; d.label = "NOW"; d.title = "Opening"; d.time = "00:42"; d.tenths = ".3";
        b.setData(d);
        CHECK(pixelAt(b, QPoint(60, 6)) == theme::stateFill(s));    // zona já decorrida (metade esquerda)
        CHECK(pixelAt(b, QPoint(380, 6)) == theme::stateBand(s));   // zona por decorrer
    }
    TimeBandData z; z.state = TimeState::Idle; z.progress = 0.0;
    b.setData(z);                                                   // sem textos: não rebenta
    CHECK(pixelAt(b, QPoint(60, 6)) == theme::stateBand(TimeState::Idle));
    TimeBandData d2; d2.state = TimeState::Danger; d2.progress = 1.0;
    b.setData(d2);
    CHECK(b.pulse() == 0.0);
    b.tick(0.25);
    CHECK(b.pulse() > 0.0 && b.pulse() <= 1.0);
    d2.state = TimeState::Playing;
    b.setData(d2);
    b.tick(0.25);
    CHECK(b.pulse() == 0.0);
}

void testEndBehaviorBar() {
    using smartplayer::EndBehavior;
    EndBehaviorBar bar;
    std::vector<EndBehavior> chosen; int gotoAsked = 0;
    QObject::connect(&bar, &EndBehaviorBar::chosen, [&](EndBehavior e) { chosen.push_back(e); });
    QObject::connect(&bar, &EndBehaviorBar::gotoRequested, [&](const QPoint&) { ++gotoAsked; });
    auto btn = [&](const char* n) { return bar.findChild<QPushButton*>(n); };
    bar.setBehavior(EndBehavior::Loop);
    CHECK(btn("endLoop")->isChecked() && !btn("endHold")->isChecked() && !btn("endFollow")->isChecked());
    btn("endHold")->click();
    CHECK(chosen.size() == 1 && chosen[0] == EndBehavior::Hold);
    CHECK(btn("endLoop")->isChecked() && !btn("endHold")->isChecked());   // o estado só muda por setBehavior
    btn("endLoop")->click();
    CHECK(chosen.size() == 2 && chosen[1] == EndBehavior::Loop);
    btn("endGoto")->click();
    CHECK(gotoAsked == 1 && chosen.size() == 2);
    bar.setBehavior(EndBehavior::GoTo, "Q7");
    CHECK(btn("endGoto")->isChecked() && btn("endGoto")->text().contains("Q7"));
    bar.setEnabledForCue(false);
    CHECK(!btn("endLoop")->isEnabled());
}

void testStageActionsBar() {
    StageActionsBar bar;
    int out = 0, hold = 0; double goto_ = -1;
    QObject::connect(&bar, &StageActionsBar::fadeOutRequested, [&] { ++out; });
    QObject::connect(&bar, &StageActionsBar::fadeOutHoldRequested, [&] { ++hold; });
    QObject::connect(&bar, &StageActionsBar::gotoRemainingRequested, [&](double s) { goto_ = s; });
    bar.setEnabledForPlaying(true);
    bar.setQuickFadeSeconds(2.5);
    CHECK(bar.findChild<QPushButton*>("fadeOut")->text().contains("2.5"));
    bar.findChild<QPushButton*>("fadeOut")->click();
    bar.findChild<QPushButton*>("fadeOutHold")->click();
    bar.findChild<QPushButton*>("goto20")->click();
    CHECK(out == 1 && hold == 1 && goto_ == 20.0);
    bar.setEnabledForPlaying(false);
    bar.findChild<QPushButton*>("fadeOut")->click();
    CHECK(out == 1);
}

void testShowPlaylist() {
    ShowPlaylist pl;
    pl.resize(170, 200);
    std::vector<ShowCueRow> rows;
    for (int i = 0; i < 200; ++i) {
        ShowCueRow r; r.number = QString::number(i + 1); r.name = (i == 3) ? QString(300, 'x') : QString("Cue %1").arg(i + 1);
        r.playing = (i == 1); r.next = (i == 2); r.progress = 0.4; rows.push_back(r);
    }
    pl.setRows(rows);
    CHECK(!pl.grab().toImage().isNull());                       // nome de 300 caracteres: corta, não rebenta
    pl.ensureVisible(150);
    CHECK(pl.rect().intersects(pl.rowRect(150)));
    int played = -1;
    QObject::connect(&pl, &ShowPlaylist::playRequested, [&](int i) { played = i; });
    QTest::mouseDClick(&pl, Qt::LeftButton, {}, pl.rowRect(150).center());
    CHECK(played == 150);
    pl.setRows({});                                             // lista vazia
    CHECK(!pl.grab().toImage().isNull());
}
```

(Para o `QTest::mouseDClick` ligar `Qt6::Test` em `tests/CMakeLists.txt`, ou então enviar um `QMouseEvent` de duplo clique à mão; escolher o que for mais simples e deixar o teste igual.)

- [ ] **Step 2: Run to verify it fails.** Run: `cmd /c H:\Tools\bt.cmd`. Expected: erro de compilação (cabeçalhos dos componentes não existem).
- [ ] **Step 3: Implement** os cinco componentes e acrescentá-los à biblioteca. A pintura usa retângulos inteiros e cores opacas (para os pixels dos testes serem exatos); `HardwareMeter` e `TimeBand` não têm timers próprios (o Studio chama `tick`).
- [ ] **Step 4: Run to verify it passes.** Run: `cmd /c H:\Tools\bt.cmd`. Expected: ctest `core` e `ui` a 100%, sem avisos novos.
- [ ] **Step 5: Checkpoint** no ledger: `Task 8: complete (5 componentes; tests: bt.cmd -> core e ui 100%)`.

---

### Task 9: Dados do ecrã (formato do tempo, linhas da playlist, faixa)

**Files:**
- Create: `src/studio/ui/show_mapping.h`, `src/studio/ui/show_mapping.cpp`
- Modify: `src/studio/ui/CMakeLists.txt`, `tests/ui_tests.cpp`

**Interfaces:**
- Consumes: `Countdown`, `computeCountdown` (`countdown.h`), `Project`, `Cue`, `EngineStatus`, `timeStateFor` (Task 2), `endBehaviorOf` (Task 3), `TimeBandData`, `ShowCueRow` (Task 8).
- Produces (namespace `showmap`):
  - `void formatBandTime(double seconds, QString& main, QString& tenths);` (`mm:ss` ou `h:mm:ss` a partir de 1 h; décimas truncadas, nunca arredondadas para cima; negativo ou não finito → `"00:00"`, `".0"`)
  - `TimeBandData makeBandData(const smartplayer::Countdown& c, bool awaitingGo, bool engineConnected, double warnSeconds, double dangerSeconds);` (sem motor: estado `Idle`, `label = tr("Engine offline")`, `time = "--:--"`; sem cue: `label = tr("Ready")`; a tocar: `label = tr("NOW PLAYING · CUE %1")`, `title = c.cueLabel` não vazio ou `cueName`, `time/tenths` do `remaining`, `progress = elapsed/duration` limitado a 0..1 (0 se `duration <= 0`))
  - `std::vector<ShowCueRow> makeRows(const smartplayer::Project& p, int playingIndex, int nextIndex, double progress);` (`number` = o ID visível ou a posição, `name` = `displayName()`, `badges` com `"∞"` para `Loop`, `"❚❚"` para `Hold`, `"✕"` para `Clear`, `"→"` para `GoTo`; `playing`/`next`/`progress` só nas linhas certas)

- [ ] **Step 1: Write the failing test.** Em `tests/ui_tests.cpp`:

```cpp
void testShowMapping() {
    QString m, t;
    showmap::formatBandTime(42.34, m, t);    CHECK(m == "00:42" && t == ".3");
    showmap::formatBandTime(0.0, m, t);      CHECK(m == "00:00" && t == ".0");
    showmap::formatBandTime(3599.95, m, t);  CHECK(m == "59:59" && t == ".9");
    showmap::formatBandTime(3600.0, m, t);   CHECK(m == "1:00:00" && t == ".0");
    showmap::formatBandTime(-5.0, m, t);     CHECK(m == "00:00" && t == ".0");
    showmap::formatBandTime(std::nan(""), m, t); CHECK(m == "00:00" && t == ".0");

    smartplayer::Countdown c;
    auto off = showmap::makeBandData(c, false, false, 30, 10);
    CHECK(off.state == smartplayer::TimeState::Idle && off.time == "--:--" && !off.label.isEmpty());
    auto idle = showmap::makeBandData(c, false, true, 30, 10);
    CHECK(idle.state == smartplayer::TimeState::Idle && idle.time == "--:--");
    c.active = true; c.running = true; c.remaining = 8.0; c.elapsed = 52.0; c.duration = 60.0; c.cueNumber = 2;
    c.cueName = "Opening"; c.state = "playing";
    auto d = showmap::makeBandData(c, false, true, 30, 10);
    CHECK(d.state == smartplayer::TimeState::Danger && d.time == "00:08" && d.title == "Opening");
    CHECK(std::fabs(d.progress - 52.0 / 60.0) < 1e-9);
    c.duration = 0.0;
    CHECK(showmap::makeBandData(c, false, true, 30, 10).progress == 0.0);
    c.loops = true;
    CHECK(showmap::makeBandData(c, false, true, 30, 10).state == smartplayer::TimeState::Playing);

    smartplayer::Project p;
    for (int i = 0; i < 3; ++i) { smartplayer::Cue q; q.id = "Q" + std::to_string(i + 1); q.name = "Cue" + std::to_string(i + 1); p.cues.push_back(q); }
    smartplayer::setEndBehavior(p.cues[0], smartplayer::EndBehavior::Loop);
    smartplayer::setEndBehavior(p.cues[2], smartplayer::EndBehavior::Hold);
    auto rows = showmap::makeRows(p, 1, 2, 0.25);
    CHECK(rows.size() == 3 && rows[0].badges == "∞" && rows[2].badges == "❚❚" && rows[1].badges.isEmpty());
    CHECK(rows[1].playing && rows[1].progress == 0.25 && !rows[0].playing && rows[2].next && !rows[1].next);
    CHECK(showmap::makeRows(p, -1, -1, 0.0).size() == 3);
    CHECK(showmap::makeRows(smartplayer::Project{}, -1, -1, 0.0).empty());
}
```

- [ ] **Step 2: Run to verify it fails.** Run: `cmd /c H:\Tools\bt.cmd`. Expected: erro de compilação (`ui/show_mapping.h` não existe).
- [ ] **Step 3: Implement** `show_mapping.h/.cpp` (sem estado; `showmap` não é uma classe `QObject`, por isso os textos usam `QCoreApplication::translate("showmap", "...")` com os mesmos textos ingleses indicados acima) e acrescentar à biblioteca.
- [ ] **Step 4: Run to verify it passes.** Run: `cmd /c H:\Tools\bt.cmd`. Expected: ctest `core` e `ui` a 100%.
- [ ] **Step 5: Checkpoint** no ledger: `Task 9: complete (show_mapping; tests: bt.cmd -> core e ui 100%)`.

---

### Task 10: Página Espetáculo no Studio

Esta tarefa liga tudo ao Studio. A parte visual não tem teste automático (depende do motor e da memória partilhada do preview): o que se pode testar já foi testado nas tarefas 1 a 9; aqui a prova é a lista de verificação do passo final, corrida contra o motor real.

**Files:**
- Create: `src/studio/show_view.h`, `src/studio/show_view.cpp`
- Modify: `src/studio/CMakeLists.txt` (acrescentar os dois ficheiros), `src/studio/main_window.h`, `src/studio/main_window.cpp`, `src/studio/waveform_view.h`, `src/studio/waveform_view.cpp`, `src/studio/engine_client.cpp`, `src/studio/prefs.h`, `src/studio/settings_dialog.cpp`

**Interfaces:**
- Consumes: tudo das tarefas 1 a 9; `PreviewWidget`, `WaveformView`, `MediaCache` (existentes); `protocol::CommandType::FadeOut/FadeOutHold` (Task 5).
- Produces:
  - `prefs::quickFadeSeconds()` → `double`, chave `show/quickFadeSeconds`, por omissão `3.0`; controlo "Quick fade out (s)" (0.5 a 60) no separador das Preferências onde está a opção de confirmar a saída do Show Mode.
  - `WaveformView::setSeekRequiresDoubleClick(bool)`: com `true` o clique simples não salta; só o duplo clique emite `seekRequested`.
  - `class ShowView : public QWidget` (`show_view.h`): construtor `ShowView(MediaCache* media, QWidget* parent = nullptr)`; acessores `TimeBand* timeBand()`, `ShowPlaylist* playlist()`, `PreviewWidget* preview()`, `WaveformView* waveform()`, `HardwareMeter* meter()`, `EndBehaviorBar* endBar()`, `StageActionsBar* actions()`; `void setNext(const QString& title, const QString& duration)`; `void setPaused(bool paused)` (o botão Pausa passa a `tr("Resume")`); `void setControlsEnabled(bool)`; `void setHealth(bool engineOk, const QString& output, const QString& audio, double fps)` (linha de estado em baixo); sinais `goRequested()`, `pauseRequested()`, `stopRequested()`. Layout da secção 5.2 do desenho (faixa de tempo, playlist | PROGRAMA | medidores, forma de onda, fila de ações | A seguir + GO/Pausa/Stop, linha de estado). A forma de onda fica não editável e com `setSeekRequiresDoubleClick(true)`.

**Passos (cada um acaba com `cmd /c H:\Tools\bt.cmd` sem avisos novos e `ctest` a 100%):**

- [ ] **Step 1: Preferência e motor mais rápido.** Acrescentar `prefs::quickFadeSeconds()` e o controlo nas Preferências. Em `EngineClient` (`engine_client.cpp`, `kPollMs = 250`): acrescentar `kPollActiveMs = 50` e, depois de cada estado recebido, `pollTimer_.setInterval(status_.state == "playing" ? kPollActiveMs : kPollMs)`; o `statusInFlight_` que já existe impede pedidos acumulados.
- [ ] **Step 2: Medidor novo nas duas vistas.** Em `main_window.cpp` apagar a classe `LevelMeter` (linha ~64) e usar `HardwareMeter` no preview do Preparar (`meter_` passa a `HardwareMeter*`); `onEngineStatus` chama `setLevels(s.levelL, s.levelR)` e o `uiTimer_` (40 ms) chama `tick(0.040)`; ao desligar o motor (`onEngineConnection(false)`) chamar `reset()`.
- [ ] **Step 3: Forma de onda reutilizável.** Extrair de `MainWindow::updateSelection` (linhas ~1031 a 1057) a parte que alimenta a forma de onda para `void MainWindow::fillWaveform(WaveformView* w, const smartplayer::Cue& q)` e chamá-la de `updateSelection` (comportamento igual). Acrescentar `WaveformView::setSeekRequiresDoubleClick`.
- [ ] **Step 4: `ShowView`.** Implementar `show_view.h/.cpp` segundo o desenho; cada componente da biblioteca entra com os `tr()` em inglês (`tr("GO")`, `tr("Pause")`, `tr("Stop")`, `tr("NEXT")`, `tr("NOW")`, `tr("AT THE END OF THIS CUE")`, `tr("Engine")`, `tr("Output")`, `tr("Audio")`).
- [ ] **Step 5: Páginas e modo.** Em `MainWindow`: um `QStackedWidget* pages_` como widget central com a página atual (`mediaPage`, índice 0) e `showView_` (índice 1). No fim de `updateEditingEnabled()`: `pages_->setCurrentIndex(showMode_ ? 1 : 0)`. Confirmar com `Select-String F9` que a tecla está livre e dar `Qt::Key_F9` ao `showModeAction_`; o `setShowMode` existente (com a confirmação de saída) é o único caminho.
- [ ] **Step 6: Alimentar a página.** Em `onEngineStatus` e no `uiTimer_`: `showView_->timeBand()->setData(showmap::makeBandData(currentCountdown(), s.awaitingGo, engine_->isConnected(), prefs::countdownWarnSeconds(), prefs::countdownDangerSeconds()))`, `tick(0.040)`; `playlist()->setRows(showmap::makeRows(project_, playingCue_, s.nextCue, progresso))` (só refazer as linhas quando muda o projeto, o cue no ar ou o próximo; entre eles só o progresso); `setNext` com o nome e a duração do cue `s.nextCue`; `fillWaveform(showView_->waveform(), cueNoAr)` quando muda o cue no ar e a cabeça de leitura em cada `tick`; `endBar()->setBehavior(smartplayer::endBehaviorOf(cueNoAr), destinoDoGoto)` e `setEnabledForCue(playingCue_ >= 0)`; `actions()->setQuickFadeSeconds(prefs::quickFadeSeconds())` e `setEnabledForPlaying(s.state == "playing")`; `setHealth(engine_->isConnected(), primeira saída (detalhe), s.audioDevice, s.fps)`. `showView_->preview()` recebe os mesmos `setCanvasSize`, `setFps` e `setMediaFps` que o `preview_`. Sem motor: `timeBand` com dados de motor offline, `meter()->reset()`, controlos desativados. O Watchdog, a API e as frames perdidos não existem no estado do motor: ficam de fora desta fase (ledger: `Ruling`).
- [ ] **Step 7: Ações.** `goRequested`: com `awaitingGo` envia `ResumeShow`; com um cue a tocar, em pausa ou em `ended` chama o `nextCue()` existente; parado, toca o cue selecionado (ou o primeiro). `pauseRequested` → o `playPause()` existente. `stopRequested` → `stopPlayback()`. `actions()` → `FadeOut` / `FadeOutHold` com `prefs::quickFadeSeconds()` (comando `protocol::Command`, `engine_->send`) e `gotoRemaining(segundos)` (existente). O Space continua como está (`playPause`); verificar como está ligado e garantir que na página Espetáculo dispara uma vez só.
- [ ] **Step 8: Fim do cue.** `endBar()->chosen(b)`: se `playingCue_ < 0` ignora; senão `smartplayer::applyEndChoice(project_.cues[playingCue_], b)`, `markChanged()` (que grava e envia `load_project`; não passa por `onCueEdited`, que está bloqueado no Show Mode), atualizar a playlist do Preparar (`playlist_->refresh()`) e as linhas do Espetáculo. `endBar()->gotoRequested(pos)`: um `QMenu` com os cues (ID visível e nome), e ao escolher `applyEndChoice(cue, EndBehavior::GoTo, idEscolhido)`. No Preparar, `onIconClicked` para os ícones Loop, PauseEnd, Clear e Goto passa a chamar `applyEndChoice` (o ícone Goto continua a pedir o destino como hoje); a pintura dos ícones não muda.
- [ ] **Step 9: Lista de verificação com o motor real.** Arrancar o Studio com o projeto de teste e vários cues, passar para o Show Mode (`F9`) e confirmar, anotando cada ponto no ledger:
  1. A página Espetáculo aparece; sair do Show Mode pede a confirmação existente e volta ao Preparar.
  2. Faixa de tempo verde a tocar, âmbar e vermelha segundo os limites das Preferências, a pulsar só no vermelho; cue em loop infinito nunca avisa.
  3. Medidores a mexer com o som, fluidos (≈20 Hz), com o marcador de pico a ficar e a descer.
  4. "Fade out" faz parar o cue com fade; "Fade out e manter" baixa o som, a imagem fica parada, o estado passa a "ended" e o GO avança.
  5. Loop ∞ ligado a meio de um cue: sem falha audível nem visual (se houver, parar aqui e abrir a tarefa do motor descrita na secção 6.1 do desenho); só se desliga ao escolher outra opção, e a escolha aparece igual no Preparar.
  6. Manter último frame, Limpar para preto e Ir para… funcionam e ficam gravados no projeto (guardar, reabrir, o ecrã mostra a mesma opção).
  7. Com o motor parado: faixa "Engine offline", medidores a zero, ações desativadas; ao voltar o motor tudo regressa sem reiniciar o Studio.
  8. A forma de onda só salta com duplo clique; a edição de cues continua bloqueada.
  9. Janela a 1280×720: nada cortado nem sobreposto; nome de cue muito longo cortado com reticências.
- [ ] **Step 10: Checkpoint** no ledger: `Task 10: complete (ShowView + integração; verificação real: pontos 1-9 <resultado>)`. Pontos que só o utilizador pode ver (aspeto, ritmo dos medidores) ficam marcados como pendentes dele.

---

### Task 11: Traduções, documentação e verificação final

**Files:**
- Modify: `src/studio/translations/smartplayer_studio_pt_PT.ts`, `docs/ARCHITECTURE.md`, `docs/ROADMAP.md`, `docs/API.md` (já tocado na Task 5)

- [ ] **Step 1: Traduções.** Run: `python scripts\translations.py` (se o `lupdate` não apanhar os `tr()` de `src/studio/ui/`, acrescentar esses ficheiros como fontes do `qt_add_translations` em `src/studio/CMakeLists.txt`); preencher em PT todos os textos novos (Fade out, Fade out and hold, Follow, Loop ∞, Hold last frame, Clear to black, Go to…, NOW PLAYING · CUE %1, Engine offline, Ready, next, NEXT, AT THE END OF THIS CUE, Quick fade out (s), Resume, etc.); Run: `python scripts\translations.py --check`. Expected: sem textos por traduzir.
- [ ] **Step 2: Documentação.** `docs/ARCHITECTURE.md`: secção "Interface do Studio" com o tema (`theme`), a biblioteca `smartplayer_ui`, o fluxo Preparar/Espetáculo ligado ao Show Mode e a regra de que a lógica do ecrã vive no núcleo. `docs/ROADMAP.md`: marcar as fases 1 e 2 como feitas e deixar as fases 3 (Preparar, com o inventário técnico dos cues) e 4 (diálogos); registar como pendentes a faixa do show inteiro, as ações novas no módulo Companion e o Watchdog/API/frames perdidos na linha de estado.
- [ ] **Step 3: Build limpa e testes.** Run: `H:\Tools\clean_build.cmd`, depois `H:\Tools\Qt\6.8.3\msvc2022_64\bin\windeployqt.exe --release --no-translations build\bin\smartplayer-studio.exe`, recriar os projetos de teste (`mkproj.ps1`) e `cmd /c H:\Tools\bt.cmd`. Expected: 0 avisos de compilação (só o CMP0144), `ctest` `core` e `ui` a 100%.
- [ ] **Step 4: Núcleo em Linux com ASan/UBSan.** Copiar para `/mnt/user-data/uploads/Smart-Player/` (com `device_stage_files`) os ficheiros novos e alterados do núcleo (`meter`, `time_state`, `cue_end`, `hold_fade`, `protocol`, `api_state`, `CMakeLists.txt` do núcleo e `tests/core_tests.cpp`), compilar em `/tmp/spl2` com `-Wall -Wextra -fsanitize=address,undefined` e correr os testes. Expected: 0 avisos, 0 falhas.
- [ ] **Step 5: Revisão final.** Ler o código de todo o trabalho como um revisor independente contra o desenho e o plano (incluindo a secção Review Focus), corrigir só o que for Importante ou Crítico com um teste que falhe primeiro, e registar os `Ruling` e os menores adiados no ledger. Entregar ao utilizador: o que mudou, o que ficou por ver no ecrã, rulings e menores adiados.
- [ ] **Step 6: Checkpoint** no ledger: `Task 11: complete (traduções, docs, build limpa 0 avisos, ctest 100%, ASan 0)`.
