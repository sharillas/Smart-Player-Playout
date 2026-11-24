# Arranque seguro e vigilância do watchdog — Plano de implementação

> **Para quem executa:** SUB-SKILL OBRIGATÓRIA: usar superpowers:subagent-driven-development (recomendado) ou superpowers:executing-plans. Os passos usam caixas `- [ ]`.

**Objetivo:** depois de um reinício do PC o Smart Player arranca sozinho em estado seguro (saída preta, à espera de "go"); se o watchdog morrer, volta em ≤ 60 s e adota o motor que já está a tocar.

**Arquitetura:** a decisão de arranque é uma função pura no núcleo portável (`startup.h`), testada em Linux e Windows. O watchdog usa-a no arranque (`--startup`), o motor ganha o modo `--hold` e dois comandos novos no protocolo (`resume_show`, `discard_resume`), o Studio mostra uma faixa com Retomar/Descartar e instala a tarefa agendada do Windows, e um script reversível prepara o PC do show.

**Tecnologias:** C++20, CMake + Ninja, MSVC 14.44, Qt 6.8.3, nlohmann/json, FFmpeg 9.0, PowerShell 5.1.

**Spec:** `docs/superpowers/specs/2026-11-22-arranque-seguro-watchdog-design.md`

## Restrições globais

- A tarefa agendada tem de funcionar para o utilizador normal, sem administrador.
- A lógica de decisão do arranque fica no núcleo portável (`src/core`), com testes unitários.
- Crash ou bloqueio do **motor** (F01/F02) mantém a retoma imediata na mesma cue; o estado seguro só se aplica a sessões que acabaram mal.
- O estado seguro é saída **preta** (não mira de teste).
- Prioridade do motor `HIGH_PRIORITY_CLASS`, do watchdog `ABOVE_NORMAL_PRIORITY_CLASS`; nunca Realtime.
- Duas tarefas agendadas: início de sessão (atraso de 15 s, `--startup --logon`) e guarda (repetição de 1 minuto, instâncias novas ignoradas, `--startup`).
- Sair de propósito (Sair, fechar a janela, Parar motor) fecha o motor e o watchdog e apaga o estado do show; o crash do Studio não.
- Quem executa este plano nunca corre `scripts/show-mode.ps1 -Enable`/`-Disable` (só o utilizador, como administrador).
- Nada de commits com co-autor ou menção ao Claude. Commits só quando o utilizador pedir (o repositório ainda não tem commits); por isso este plano não tem passos de commit.
- Alterações nunca tocam em `H:\Smart-Play-Cue` nem em `H:\Smart-Play-Cue\VIDEOHOST-PLAYER`.
- Comando de compilação e testes no PC (PowerShell, a partir de qualquer pasta):
  `$env:PATH="C:\Users\smartvideodesktop01\AppData\Roaming\Python\Python312\Scripts;$env:PATH"; cmd /c 'call "H:\Tools\msvc\setup_x64.bat" && cmake --build H:\Smart-Player\build && ctest --test-dir H:\Smart-Player\build --output-on-failure'`
  A seguir chamado **`BUILD+TEST`**. Saída esperada: `100% tests passed`.
- Antes de recompilar, fechar `smartplayer-studio/engine/watchdog` (`Get-Process smartplayer-* | Stop-Process`), senão o linker não consegue escrever os `.exe`.

## Foco da revisão

Entradas que o desenho não nomeia e que mais provavelmente falham em palco:

1. `show_state.json` corrompido, vazio ou sem projeto no arranque: tem de contar como "sem estado" (arranque normal), nunca como estado seguro com lixo. (Task 1)
2. `startup.json` em falta, corrompido ou com política desconhecida: tem de dar **estado seguro**, nunca retoma automática por engano. (Task 1)
3. A pasta do projeto ainda não está disponível no início de sessão (disco externo ou rede a montar): o motor em `--hold` não pode perder o estado gravado e tenta de novo. (Task 3)
4. Enquanto aguarda "go", o motor não pode sobrescrever o `show_state.json` com um estado vazio (não há cue ativa). (Task 3)
5. O caminho do `smartplayer-watchdog.exe` tem espaços, acentos ou `&`: o XML da tarefa agendada tem de os escapar. (Task 6)
6. Depois de o operador sair de propósito, a tarefa guarda não pode ressuscitar o programa; no início de sessão seguinte tem de arrancar. (Tasks 1, 4 e 5)

---

## Estrutura de ficheiros

| Ficheiro | Responsabilidade |
|---|---|
| `src/core/include/smartplayer/core/startup.h`, `src/core/startup.cpp` (novos) | política de arranque, `startup.json`, `decideStartup`, `isRecoverable` |
| `src/core/include/smartplayer/core/autostart_task.h`, `src/core/autostart_task.cpp` (novos) | XML da tarefa agendada (função pura) |
| `src/core/include/smartplayer/core/paths.h`, `paths.cpp` | `startupConfigFile()` |
| `src/core/include/smartplayer/core/protocol.h`, `protocol.cpp` | comandos `ResumeShow`, `DiscardResume`; campos de estado `awaitingGo`, `resumeCueId`, `resumeTime` |
| `src/winutil/process_tuning.h`, `process_tuning.cpp` (novos) | prioridade e power throttling do processo |
| `src/engine/engine_app.h`, `engine_app.cpp`, `main.cpp` | `--hold`, espera de "go", prioridade |
| `src/watchdog/main.cpp` | `--startup`, adoção do motor, prioridade |
| `src/studio/prefs.h`, `settings_dialog.cpp`, `main_window.cpp`, `autostart.h`, `autostart.cpp` (novo), `CMakeLists.txt` | definição, faixa, tarefa agendada |
| `scripts/show-mode.ps1`, `docs/SHOW-PC.md` (novos) | preparação do PC do show |
| `tests/core_tests.cpp` | testes do núcleo |

---

## Task 1: Núcleo — política de arranque e decisão

**Files:**
- Create: `src/core/include/smartplayer/core/startup.h`, `src/core/startup.cpp`
- Modify: `src/core/CMakeLists.txt` (acrescentar `startup.cpp`), `src/core/include/smartplayer/core/paths.h` e `src/core/paths.cpp` (`startupConfigFile()` = `dataDir() / "startup.json"`), `tests/core_tests.cpp`

**Interfaces — Produces** (namespace `smartplayer`):
```cpp
enum class StartupPolicy { Safe, Resume };
struct StartupConfig {
    StartupPolicy policy = StartupPolicy::Safe;
    std::string lastProject;                 // UTF-8; "" = nenhum
    bool operator==(const StartupConfig&) const = default;
};
std::string startupConfigToJson(const StartupConfig&);
StartupConfig startupConfigFromJson(const std::string&);   // tolerante: lixo -> predefinições
StartupConfig loadStartupConfig(const std::filesystem::path& file);
bool saveStartupConfig(const std::filesystem::path& file, const StartupConfig&, std::string* error = nullptr);

enum class StartupAction { Normal, Adopt, ResumeAuto, SafeHold, StayStopped };
enum class StartupTrigger { Manual, Logon, Guard };
bool isRecoverable(const ShowState&);   // true se projectPath não vazio
StartupAction decideStartup(bool hasRecoverableState, bool engineAlive, StartupPolicy policy,
                            StartupTrigger trigger, bool stopMarkerPresent);
bool writeStopMarker(const std::filesystem::path& file);    // cria o ficheiro "stopped_on_purpose"
bool clearStopMarker(const std::filesystem::path& file);    // apaga-o (true também se já não existia)
bool stopMarkerPresent(const std::filesystem::path& file);
std::filesystem::path paths::startupConfigFile();   // dataDir()/"startup.json"
std::filesystem::path paths::stopMarkerFile();      // dataDir()/"stopped_on_purpose"
```
Regras de `decideStartup`: `engineAlive` → `Adopt`; senão `trigger == Guard` com marca presente → `StayStopped`; senão sem estado recuperável → `Normal`; senão `Resume` → `ResumeAuto`, `Safe` → `SafeHold`. A marca é ignorada com `Logon` e `Manual`.

- [ ] **Step 1: Escrever o teste que falha** — `static void testStartup()` em `tests/core_tests.cpp` (incluir `smartplayer/core/startup.h`, chamar em `main` depois de `testEngineConfig()`):

```cpp
static void testStartup() {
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
    CHECK(clearStopMarker(dir / "stopped_on_purpose"));   // já não existe: continua a ser sucesso
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
}
```
Foco 1, 2 e 6 estão neste teste (`isRecoverable` vazio; política desconhecida/inválida → `Safe`).

- [ ] **Step 2: Compilar e ver falhar** — `BUILD+TEST` → erro de compilação `startup.h` não existe.
- [ ] **Step 3: Implementar** `startup.h/.cpp` com as assinaturas acima; JSON `{"format":"smartplayer-startup","policy":"safe"|"resume","lastProject":"..."}` (`engine_config.cpp` é o modelo; escrita com `writeFileAtomic(..., keepBackup=false)`).
- [ ] **Step 4: Compilar e passar** — `BUILD+TEST` → `100% tests passed`.

---

## Task 2: Protocolo — comandos e estado do "à espera de go"

**Files:** Modify `src/core/include/smartplayer/core/protocol.h`, `src/core/protocol.cpp`, `tests/core_tests.cpp`.

**Interfaces — Produces:** `CommandType::ResumeShow` e `CommandType::DiscardResume`, acrescentados **depois** de `Restart` (JSON `{"cmd":"resume_show"}` e `{"cmd":"discard_resume"}`); em `EngineStatus`: `bool awaitingGo = false; std::string resumeCueId; double resumeTime = 0.0;` (JSON `awaitingGo`, `resumeCueId`, `resumeTime`).

- [ ] **Step 1: Escrever o teste que falha** em `testProtocol()`: o laço de ida e volta passa a ir até `CommandType::DiscardResume` (em vez de `Restart`) e a `switch` não precisa de caso novo (comandos sem argumentos); e acrescentar:

```cpp
    auto rs = parseCommand(R"({"cmd":"resume_show"})");
    CHECK(rs.command && rs.command->type == CommandType::ResumeShow);
    auto dr = parseCommand(R"({"cmd":"discard_resume"})");
    CHECK(dr.command && dr.command->type == CommandType::DiscardResume);
    EngineStatus es;
    es.awaitingGo = true;
    es.resumeCueId = "Q4";
    es.resumeTime = 33.25;
    auto back = parseResponse(statusResponse(es));
    CHECK(back.status && back.status->awaitingGo && back.status->resumeCueId == "Q4" &&
          back.status->resumeTime == 33.25);
    CHECK(!parseResponse(statusResponse(EngineStatus{})).status->awaitingGo);
```
- [ ] **Step 2: Compilar e ver falhar** — `BUILD+TEST` → erro (`ResumeShow` não existe).
- [ ] **Step 3: Implementar** enum, parsing (`parseCommand`), `serializeCommand` e os três campos em `statusResponse`/`parseResponse` (tolerantes: campo em falta → valor por omissão).
- [ ] **Step 4: Compilar e passar** — `BUILD+TEST` → `100% tests passed`.

---

## Task 3: Motor — modo `--hold` (estado seguro)

**Files:** Modify `src/engine/engine_app.h`, `src/engine/engine_app.cpp`, `src/engine/main.cpp`.

**Interfaces — Consumes:** `ShowState`/`loadShowState`/`saveShowState` (`show_state.h`), `CommandType::ResumeShow|DiscardResume`, `EngineStatus::awaitingGo|resumeCueId|resumeTime` (Task 2).
**Produces:** `Options::hold` (flag `--hold`, só com `--recover`); `void EngineApp::holdRecover()`; membros `bool awaitingGo_`, `ShowState pending_`.

Comportamento a implementar (o implementador escolhe o resto):
- `--recover --hold` chama `holdRecover()` em vez de `recover()`: carrega o projeto do estado gravado, **não toca nenhuma cue** (a saída fica preta), guarda o estado em `pending_`, `awaitingGo_ = true`, regista `log::warn("ESTADO SEGURO: a aguardar go (cue <id> a <t> s)")`.
- Foco 3: se `loadProject` falhar em `holdRecover()`, **não** apaga nem sobrescreve o estado; volta a tentar de 2 em 2 s no ciclo principal (sem bloquear o render) e regista a primeira falha e depois uma linha a cada 30 s.
- Foco 4: enquanto `awaitingGo_`, `saveStateIfDue` grava `pending_` (nunca um estado sem cue).
- `ResumeShow`: toca a cue `pending_.cueId` a partir de `pending_.cueTime`, sem pausa e com `cut = true`; limpa `awaitingGo_`.
- `DiscardResume`: limpa `awaitingGo_` e `clearShowState()`; a saída continua preta.
- Qualquer `Play`, `Transport`, `Seek` ou `SeekRemaining` do operador (UI ou OSC) também limpa `awaitingGo_` antes de executar.
- `statusResponse` publica `awaitingGo`, `resumeCueId`, `resumeTime`.
- `main.cpp`: `--hold` ignorado (com aviso no log) sem `--recover`.

- [ ] **Step 1: Implementar** conforme acima.
- [ ] **Step 2: `BUILD+TEST`** → compila sem erros nem avisos; `100% tests passed`.
- [ ] **Step 3: Verificação manual (estado seguro).** Fechar processos `smartplayer-*`. Criar um projeto de teste `H:\Smart-Player\build\sp_hold_test.smartplayer` (com o Studio: abrir, adicionar um vídeo qualquer, guardar), anotar o `id` da cue. Escrever `%LOCALAPPDATA%\SmartPlayer\show_state.json` com `{"format":"smartplayer-show-state","version":2,"projectPath":"<caminho>","showMode":false,"cue":"<id>","cueTime":5.0,"paused":false,"testCard":false}`. Correr `smartplayer-engine.exe --recover --hold` e esperar 10 s.
  Esperado: `smartplayer-engine.log` tem `ESTADO SEGURO: a aguardar go`; a janela de saída está preta; `show_state.json` continua com a mesma cue e `cueTime` 5.0; o processo não sai. Fechar o motor.
- [ ] **Step 4: Verificação manual (disco em falta).** Repetir o passo 3 com `projectPath` apontando para uma pasta que ainda não existe; esperar 10 s; depois criar essa pasta/copiar o projeto para lá.
  Esperado: o log mostra a falha uma vez e, depois de o ficheiro aparecer, `ESTADO SEGURO: a aguardar go`; `show_state.json` nunca fica vazio.

---

## Task 4: Watchdog — `--startup`, adoção do motor e prioridade

**Files:**
- Create: `src/winutil/process_tuning.h`, `src/winutil/process_tuning.cpp` (acrescentar ao `CMakeLists.txt` da winutil)
- Modify: `src/watchdog/main.cpp`

**Interfaces — Produces:** `void smartplayer::winutil::applyProcessTuning(unsigned long priorityClass);` — chama `SetPriorityClass` e desliga `PROCESS_POWER_THROTTLING_EXECUTION_SPEED` (`SetProcessInformation(..., ProcessPowerThrottling, ...)`). **Consumes:** `decideStartup`, `isRecoverable`, `loadStartupConfig`, `paths::startupConfigFile`, `loadShowState` (Task 1).

Comportamento a implementar:
- Argumentos novos `--startup` e `--logon`. Sem `--startup`, tudo como hoje, mais: apagar a marca de saída intencional (arranque manual pelo Studio).
- Com `--startup`, antes do ciclo principal: abrir o heartbeat; `engineAlive` = `magic == kHeartbeatMagic`, `enginePid != 0` e `OpenProcess(SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION, ...)` com o processo ainda ativo. Estado = `loadShowState` com sucesso **e** `isRecoverable`. Política = `loadStartupConfig(paths::startupConfigFile()).policy`. Origem: `--startup --logon` → `Logon` (apaga a marca antes de decidir); só `--startup` → `Guard`. `stopMarkerPresent(paths::stopMarkerFile())` alimenta o último argumento de `decideStartup`.
  - `Normal`: arranca como hoje; se não houver `--project`, usa `lastProject` do `startup.json` quando existir.
  - `ResumeAuto`: primeiro arranque do motor com `--recover`.
  - `SafeHold`: primeiro arranque com `--recover --hold`. Arranques seguintes (crash do motor) voltam a `--recover` simples, nunca `--hold`.
  - `Adopt`: não lança motor; espera por esse processo com a mesma vigilância de bloqueio. Quando sair, o ciclo normal relança.
  - `StayStopped`: regista `arranque: saída intencional, a terminar` e sai com código 0 sem lançar nada.
- Refatorar o laço interno de vigilância (espera 250 ms, contador, `kHangTimeout`, `TerminateProcess`) numa função partilhada pelo arranque normal e pela adoção, para a adoção não duplicar a lógica.
- Registar no log a decisão (`log::info("arranque: <Normal|Adotar|Retoma automática|Estado seguro>")`).
- No início de `wWinMain`: `applyProcessTuning(ABOVE_NORMAL_PRIORITY_CLASS)`.

- [ ] **Step 1: Implementar** `process_tuning` e as alterações do watchdog.
- [ ] **Step 2: `BUILD+TEST`** → compila sem erros nem avisos.
- [ ] **Step 3: Verificação manual (adoção).** Abrir o Studio e tocar um vídeo em loop. Em PowerShell: `Stop-Process -Name smartplayer-watchdog -Force`. Confirmar que o vídeo continua a tocar. Correr `H:\Smart-Player\build\bin\smartplayer-watchdog.exe --startup`.
  Esperado: `watchdog.log` diz `arranque: Adotar`, não aparece um segundo `smartplayer-engine.exe` (`Get-Process smartplayer-engine` mostra 1) e o vídeo não pisca. Depois `Stop-Process -Name smartplayer-engine -Force`: o watchdog adotante relança o motor com `--recover`.
- [ ] **Step 4: Verificação manual (estado seguro após reinício simulado).** Fechar tudo, deixar `show_state.json` do Task 3, definir `startup.json` com `{"format":"smartplayer-startup","policy":"safe"}`, correr `smartplayer-watchdog.exe --startup`.
  Esperado: `arranque: Estado seguro`, saída preta, motor em `--hold`. Repetir com `"policy":"resume"`: `arranque: Retoma automática` e a cue toca. Repetir com `startup.json` apagado: estado seguro (Foco 2).
- [ ] **Step 5: Verificação manual (saída intencional).** Fechar tudo e criar o ficheiro vazio `%LOCALAPPDATA%\SmartPlayer\stopped_on_purpose`. Correr `smartplayer-watchdog.exe --startup`: sai logo, `watchdog.log` diz `saída intencional` e `Get-Process smartplayer-*` está vazio. Correr `smartplayer-watchdog.exe --startup --logon`: arranca normalmente e o ficheiro desaparece.

---

## Task 5: Studio — definição, faixa de retoma e `startup.json`

**Files:** Modify `src/studio/prefs.h`, `src/studio/settings_dialog.cpp`, `src/studio/main_window.cpp` (e `.h` se preciso), `translations/smartplayer_studio_pt_PT.ts` via `scripts/translations.py`.

**Interfaces — Consumes:** `StartupConfig`, `saveStartupConfig`, `paths::startupConfigFile`, `writeStopMarker`, `clearStopMarker`, `paths::stopMarkerFile` (Task 1); `CommandType::ResumeShow|DiscardResume`, `EngineStatus::awaitingGo|resumeCueId|resumeTime` (Task 2).
**Produces:** `prefs::startupPolicy()` / `prefs::setStartupPolicy(...)` (chave `startup/policy`, valores `"safe"` e `"resume"`, predefinição `"safe"`).

Comportamento a implementar:
- Definições, separador Geral: lista "Depois de um reinício do PC" com "Estado seguro: saída preta até eu dar o go (recomendado)" e "Retomar automaticamente a cue em que ficou".
- Ao mudar a definição, ao abrir/guardar um projeto e ao arrancar o Studio: `saveStartupConfig(paths::startupConfigFile(), {policy, lastProject})`. O Studio **não** apaga um `lastProject` válido ao arrancar sem projeto aberto.
- Faixa no topo da janela principal quando o último estado recebido tem `awaitingGo`: "Show interrompido. Retomar a cue <resumeCueId> aos <mm:ss>?" com botões **Retomar** (envia `ResumeShow`) e **Descartar** (envia `DiscardResume`). A faixa desaparece quando `awaitingGo` volta a falso (por exemplo, o operador deu "go" por OSC).
- Se o Studio for fechado e aberto com o motor ainda à espera, a faixa reaparece (vem do estado publicado).
- **Sair de propósito:** `closeEvent` (Sair, atalho, fechar a janela) e `stopEngine()` passam a: confirmar ("Sair do Smart Player? O show e o motor vão parar."; `prefs::confirmQuit()` como hoje, mas sempre confirmar se houver cue a tocar), `writeStopMarker(paths::stopMarkerFile())`, enviar `Shutdown`, esperar até 5 s que a ligação ao motor caia e só então fechar. Se o motor não responder, fecha na mesma (a marca já está escrita). O texto atual "The engine and the show keep running." sai. O crash do Studio não passa por aqui.
- Ao arrancar o Studio: `clearStopMarker(paths::stopMarkerFile())`.
- Textos novos com `tr()`; correr `python scripts/translations.py` e depois `python scripts/translations.py --check` → `OK`.

- [ ] **Step 1: Implementar** conforme acima.
- [ ] **Step 2: `BUILD+TEST`** → compila sem erros nem avisos; `translations.py --check` → OK.
- [ ] **Step 3: Verificação manual.** Repetir o passo 4 da Task 4 com o Studio aberto: a faixa aparece com a cue e o tempo certos. **Retomar** → a cue toca a partir de ~5 s. Repetir e carregar **Descartar** → saída preta, faixa some, `show_state.json` apagado. Repetir e dar "go" por OSC (um comando OSC de play no namespace `/smartplayer/...`, o alias já existente no Studio) → faixa some.
- [ ] **Step 4: Verificação manual (sair).** Com uma cue a tocar, **Ficheiro > Sair** e confirmar: a saída fecha, `Get-Process smartplayer-*` fica vazio, `show_state.json` desaparece e, passados 70 s, nada voltou a arrancar. Repetir com o botão de fechar da janela e com **Parar motor**. Depois abrir o Studio à mão: arranca normalmente. Por fim, terminar o Studio à força (`Stop-Process -Name smartplayer-studio -Force`): motor e watchdog continuam a correr.

---

## Task 6: Tarefa agendada do Windows

**Files:**
- Create: `src/core/include/smartplayer/core/autostart_task.h`, `src/core/autostart_task.cpp` (acrescentar ao `CMakeLists.txt` do núcleo), `src/studio/autostart.h`, `src/studio/autostart.cpp` (acrescentar ao `CMakeLists.txt` do Studio)
- Modify: `src/studio/settings_dialog.cpp`, `tests/core_tests.cpp`

**Interfaces — Produces:**
```cpp
// núcleo (portável)
enum class AutostartTaskKind { Logon, Guard };
std::string buildAutostartTaskXml(const std::string& watchdogExeUtf8, const std::string& arguments,
                                  AutostartTaskKind kind);
// Studio (Windows): gerem as duas tarefas "Smart Player Logon" e "Smart Player Guard" em conjunto
bool installAutostartTask(const QString& watchdogExe, QString* error);   // schtasks /Create /TN <nome> /XML <tmp> /F (x2)
bool removeAutostartTask(QString* error);                                // schtasks /Delete /TN <nome> /F (x2)
bool isAutostartTaskInstalled();                                         // as duas existem (schtasks /Query /TN <nome>)
```
O XML (Task Scheduler 1.2, `encoding="UTF-8"`) tem, nas duas tarefas: `MultipleInstancesPolicy` = `IgnoreNew`; `ExecutionTimeLimit` = `PT0S`; `DisallowStartIfOnBatteries` e `StopIfGoingOnBatteries` = `false`; `StartWhenAvailable` = `true`; principal com `LogonType` `InteractiveToken` e `RunLevel` `LeastPrivilege`; ação `Exec` com `Command` = exe. **Logon:** `LogonTrigger` com `<Delay>PT15S</Delay>`, sem repetição, `Arguments` = `--startup --logon`. **Guard:** `TimeTrigger` com `StartBoundary` fixo no passado (`2026-01-01T00:00:00`) e `<Repetition><Interval>PT1M</Interval></Repetition>`, sem `LogonTrigger`, `Arguments` = `--startup`.

- [ ] **Step 1: Escrever o teste que falha** — `static void testAutostartTask()` em `tests/core_tests.cpp`, chamado em `main`:

```cpp
static void testAutostartTask() {
    const std::string xml = buildAutostartTaskXml("C:\\Program Files\\Smart & Player\\Ação\\smartplayer-watchdog.exe", "--startup", AutostartTaskKind::Guard);
    CHECK(xml.find("<Interval>PT1M</Interval>") != std::string::npos);
    CHECK(xml.find("<LogonTrigger>") == std::string::npos);
    const std::string logon = buildAutostartTaskXml("C:\\x\\smartplayer-watchdog.exe", "--startup --logon", AutostartTaskKind::Logon);
    CHECK(logon.find("<Delay>PT15S</Delay>") != std::string::npos);
    CHECK(logon.find("<Interval>") == std::string::npos);
    CHECK(logon.find("<Arguments>--startup --logon</Arguments>") != std::string::npos);
    CHECK(xml.find("<MultipleInstancesPolicy>IgnoreNew</MultipleInstancesPolicy>") != std::string::npos);
    CHECK(xml.find("<RunLevel>LeastPrivilege</RunLevel>") != std::string::npos);
    CHECK(xml.find("<Arguments>--startup</Arguments>") != std::string::npos);
    CHECK(xml.find("Smart &amp; Player") != std::string::npos);      // Foco 5: & escapado
    CHECK(xml.find("Smart & Player") == std::string::npos);
    CHECK(xml.find("Ação") != std::string::npos);                    // acentos preservados (UTF-8)
    CHECK(buildAutostartTaskXml("a<b>.exe", "", AutostartTaskKind::Guard).find("a&lt;b&gt;.exe") != std::string::npos);
}
```
- [ ] **Step 2: Compilar e ver falhar** — `BUILD+TEST` → erro (`autostart_task.h` não existe).
- [ ] **Step 3: Implementar** `buildAutostartTaskXml` (escapar `& < > " '` nos textos) e depois as três funções do Studio, que escrevem o XML num ficheiro temporário em `%TEMP%` (UTF-8) e chamam `schtasks` por `QProcess` (sem `cmd /c`, argumentos separados). Em `settings_dialog.cpp`: caixa "Arrancar com o Windows" (estado = `isAutostartTaskInstalled()`) que instala/remove a tarefa e mostra o erro se falhar. O caminho do watchdog é o `smartplayer-watchdog.exe` ao lado do Studio.
- [ ] **Step 4: Compilar e passar** — `BUILD+TEST` → `100% tests passed`.
- [ ] **Step 5: Verificação manual (sem administrador).** Numa PowerShell **normal**: ligar a caixa; `schtasks /Query /TN "Smart Player Guard" /V /FO LIST` mostra a tarefa com repetição de 1 minuto e `IgnoreNew`, e `schtasks /Query /TN "Smart Player Logon" /V /FO LIST` mostra o gatilho de início de sessão com atraso de 15 s. Fechar o watchdog (`Stop-Process -Name smartplayer-watchdog -Force`) e esperar até 70 s: `Get-Process smartplayer-watchdog` volta a existir e `watchdog.log` diz `arranque: Adotar` se o motor ainda estava vivo. Desligar a caixa: a tarefa desaparece.

---

## Task 7: Prioridade alta por predefinição

**Files:** Modify `src/core/include/smartplayer/core/protocol.h` (predefinição de `EngineSettings::priority`), `src/core/protocol.cpp` (predefinição ao ler JSON), `src/engine/engine_app.cpp:374-377` e `:472`, `src/studio/settings_dialog.cpp` (predefinição da lista), `tests/core_tests.cpp`.

**Interfaces — Consumes:** `winutil::applyProcessTuning` (Task 4).

- [ ] **Step 1: Escrever o teste que falha** em `testProtocol()`: `CHECK(EngineSettings{}.priority == "high");` e `CHECK(parseCommand(R"({"cmd":"set_settings"})").command->settings.priority == "high");` (campo em falta → `high`); `CHECK(parseCommand(R"({"cmd":"set_settings","priority":"realtime"})").command->settings.priority == "high");` (valor desconhecido, incluindo `realtime`, nunca é aceite).
- [ ] **Step 2: Compilar e ver falhar** — `BUILD+TEST` → falha desses `CHECK`.
- [ ] **Step 3: Implementar**: predefinição `"high"` em estrutura e parsing (valores aceites só `normal`, `above_normal`, `high`); no motor, `applyProcessTuning(HIGH_PRIORITY_CLASS)` no arranque (linha 472) e ao aplicar definições (linhas 374-377, usando a classe pedida).
- [ ] **Step 4: Compilar e passar** — `BUILD+TEST` → `100% tests passed`. Verificação manual: com o motor a correr, `(Get-Process smartplayer-engine).PriorityClass` → `High`; watchdog → `AboveNormal`.

---

## Task 8: Script e guia do "modo show" do PC

**Files:** Create `scripts/show-mode.ps1`, `docs/SHOW-PC.md`.

**Interfaces — Produces:** `scripts/show-mode.ps1 -Enable [-DisableUpdates] | -Disable | -Status`; guarda os valores anteriores em `%ProgramData%\SmartPlayer\show-mode-backup.json` para o `-Disable` os repor.

Conteúdo do script (cada ponto é reversível):
- Exige administrador (`#Requires -RunAsAdministrator`), exceto `-Status` (só lê).
- **Windows Update:** política `HKLM:\SOFTWARE\Policies\Microsoft\Windows\WindowsUpdate\AU` com `NoAutoRebootWithLoggedOnUsers=1` e `AUOptions=2` (avisar antes de descarregar/instalar). Com `-DisableUpdates`: acrescenta `NoAutoUpdate=1` e põe o serviço `wuauserv` em `Disabled`; mostra o aviso "o PC deixa de receber correções de segurança até correr -Disable" e pede confirmação (`Read-Host`).
- **Energia:** `powercfg /setactive SCHEME_MIN`; `powercfg /change standby-timeout-ac 0`, `monitor-timeout-ac 0`, `disk-timeout-ac 0`; `powercfg /hibernate off`; `HiberbootEnabled=0` em `HKLM:\SYSTEM\CurrentControlSet\Control\Session Manager\Power`.
- **Antivírus:** `Add-MpPreference -ExclusionPath <pasta do Smart Player>` e a pasta de média pedida em `-MediaFolder` (opcional).
- **Ecrã de bloqueio:** desliga a proteção de ecrã e o bloqueio ao reativar (`HKCU:\Control Panel\Desktop` `ScreenSaveActive=0`; política `InactivityTimeoutSecs` a 0).
- `-Status` imprime, por ponto, o valor atual e se está no estado "modo show".

`docs/SHOW-PC.md` (português): o que o script faz e porquê; como correr como administrador; como reverter; e, sem script, o que não é do software: **BIOS** "Restore on AC Power Loss = Power On" e **início de sessão automático do Windows** (`netplwiz`), com o aviso de que o início de sessão automático deixa o PC acessível a quem o ligar.

- [ ] **Step 1: Escrever o script e o guia.**
- [ ] **Step 2: Verificar sintaxe sem executar o modo ativo.** Em PowerShell normal: `$e=$null; [System.Management.Automation.Language.Parser]::ParseFile('H:\Smart-Player\scripts\show-mode.ps1',[ref]$null,[ref]$e); $e.Count` → `0`; e `powershell -File H:\Smart-Player\scripts\show-mode.ps1 -Status` termina com código 0 e imprime os valores atuais sem alterar nada.
- [ ] **Step 3: O utilizador testa** `-Enable` e `-Disable` numa PowerShell de administrador e confirma que `-Status` volta ao original.

---

## Task 9: Documentação e verificação final

**Files:** Modify `docs/FAILURE-MODES.md` (F04 e F30 para "Feito", com a descrição da solução), `docs/ROADMAP.md` (fiabilidade: marcar "Arranque automático ... (F30) e vigilância do próprio watchdog (F04)"), `README.md` (uma linha sobre arranque seguro e `SHOW-PC.md`), `CLAUDE.md` (nada a mudar se as regras continuam certas).

- [ ] **Step 1: Atualizar os ficheiros** acima.
- [ ] **Step 2: Compilação limpa.** Fechar processos `smartplayer-*`, apagar `H:\Smart-Player\build` e reconfigurar com os comandos da sessão anterior (`cmake -S ... -B ... -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH=H:/Tools/Qt/6.8.3/msvc2022_64 -DFFMPEG_ROOT=H:/Smart-Player/third_party/ffmpeg`), depois `BUILD+TEST` → 0 erros, 0 avisos, `100% tests passed`; `windeployqt` outra vez no Studio.
- [ ] **Step 3: Cenário completo no PC.** (a) Studio a tocar → matar o watchdog → tarefa agendada repõe-no em ≤ 70 s e o vídeo não pisca. (b) Matar o motor → retoma imediata na mesma cue. (c) Matar tudo à força e arrancar `smartplayer-watchdog.exe --startup` → estado seguro, faixa no Studio, **Retomar** toca. (d) Repetir (c) com a política "Retomar automaticamente" → toca sozinho. (e) Sair de propósito: motor e watchdog fecham e a tarefa guarda não os ressuscita em 70 s; num novo início de sessão arrancam outra vez.
- [ ] **Step 4: Linux.** No contentor, copiar o `src/core`, `tests` e CMake do PC e correr o build do núcleo com ASan/UBSan + `ctest` → `100% tests passed`.

---

## Auto-revisão (feita ao escrever)

- **Cobertura do desenho:** deteção de sessão que acabou mal e `decideStartup` → Task 1; política configurável e `startup.json` → Tasks 1 e 5; modo seguro preto com Retomar/Descartar → Tasks 2, 3 e 5; adoção do motor → Task 4; tarefa agendada com 15 s/1 min/IgnoreNew → Task 6; prioridade alta e sem power throttling → Tasks 4 e 7; modo show do PC (Update, energia, antivírus, BIOS/auto-login só documentados) → Task 8; saída intencional e marca → Tasks 1, 4 e 5; verificação → Task 9.
- **Tipos:** `StartupPolicy`, `StartupConfig`, `StartupAction`, `decideStartup`, `isRecoverable` (Task 1) são usados com os mesmos nomes nas Tasks 4 e 5; `ResumeShow`/`DiscardResume` e `awaitingGo`/`resumeCueId`/`resumeTime` (Task 2) nas Tasks 3 e 5; `applyProcessTuning` (Task 4) na Task 7.
- **Proporção:** o plano tem testes em código só onde o núcleo os pode correr (Tasks 1, 2, 6, 7); o resto é comportamento e verificação manual, porque motor, watchdog e Studio só correm no Windows com ecrã.
- **Limite conhecido:** motor, watchdog e Studio não têm testes automáticos (o harness de falhas da Fase 1 vai cobri-los); por isso as Tasks 3 a 6 têm verificação manual passo a passo.
