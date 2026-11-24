# Codecs, fase D: "Otimizar vídeo". Plano de implementação

> **Para quem executa:** SUB-SKILL OBRIGATÓRIA: superpowers:executing-plans (execução em linha, TDD, ledger). Os passos usam caixas (`- [ ]`).

**Objetivo:** o operador converte, com consentimento e sem tocar nos originais, só os ficheiros que a máquina não aguenta, para o melhor formato (HAP, HAP Alpha, HAP Q ou H.264 só com frames chave), num processo à parte `smartplayer-optimizer`; o motor usa a versão otimizada só se a identidade da fonte e do ficheiro baterem certo.

**Arquitetura:** lógica pura no núcleo (identidade e nomes dos ficheiros otimizados, resolução de qual ficheiro tocar, estimativas, regras de segurança, regra do perfil importado); a conversão em si é uma biblioteca em `src/media` (`optimize_run`, FFmpeg); o processo `smartplayer-optimizer` (`src/optimizer`) é um executável de consola que fala JSON por linhas no stdout; o Studio lança-o (`QProcess`) a partir de um diálogo novo; o `CuePlayer` resolve o caminho a tocar.

**Tecnologias:** C++20, MSVC `/W4` (zero avisos), CMake+Ninja, FFmpeg n9.0.2 (encoders `hap`, `h264_amf`/`nvenc`/`qsv`, `libopenh264`, swscale, swresample), Qt 6.8.3 Widgets.

**Spec:** `docs/superpowers/specs/2026-11-23-codecs-playout-design.md`, secção 7 e fase D. Brainstorming dispensado pelo utilizador em 2026-11-24 ("confio em si, depois mudamos"): as chamadas abaixo são minhas e revêem-se depois dos testes.

## Restrições globais

- Núcleo sem Windows nem Qt, testes em `tests/core_tests.cpp` (`CHECK`, `testXxx()` no `main`); media em `tests/media_tests.cpp`. Executáveis do Qt só por `ctest`. Build/testes: `cmd /c H:\Tools\bt.cmd`; um alvo: ninja (ver `fase_c_*` helpers; prefixo novo `fase_d_`). Antes de recompilar: `Get-Process smartplayer* -ErrorAction SilentlyContinue | Stop-Process -Force`.
- **Nunca tocar nos originais** e **nunca prometer qualidade que o ficheiro não tem**: sem upscale, resolução e fps como na fonte; só o fps variável passa a constante igual ao médio.
- Testes pequenos (clips minúsculos), tempos limitados, nada de 4K sintético. Zero avisos.
- Studio: texto novo com `tr()` e tradução PT em `translations/smartplayer_studio_pt_PT.ts`; API do motor só aditiva.
- Sem commits durante a fase (o utilizador pede-os no fim; só com a identidade dele, sem co-autores).
- Constantes "a validar": `kMinFreeSpaceFactor = 1.2`, `kFingerprintBytes = 1 MiB` (cabeça e cauda), `kOptimizerShowStateMaxAgeSec = 5`, `kMaxHapChunks = 64` (limite do codificador).

## Chamadas minhas (a rever)

1. **Impressão digital da fonte:** tamanho, data de modificação e FNV-1a de 64 bits da **cabeça e da cauda de 1 MiB** (não do ficheiro todo: há fontes de 16 GB). Custo: uma alteração só no meio de um ficheiro, com o mesmo tamanho e data, não se deteta.
2. **Descodificar em software** na conversão (FFmpeg com threads); o hardware de vídeo na conversão fica para depois. Custo: converte mais devagar; é seguro e igual em qualquer máquina.
3. **Áudio:** copia-se (`-c copy`) quando o contentor `.mov` aceita o codec; senão passa a PCM 16 bit com `swresample`. Nada se perde na cópia.
4. **"Retomar" = recomeçar limpo:** um cancelamento ou falha apaga o `.part`; não se continua a meio de um ficheiro (um HAP/H.264 intra só com frames chave podia retomar, mas o ganho não compensa a complexidade).
5. **Perfil importado:** o teste de descodificação real é desta máquina e não vale para a outra; para um perfil importado a proposta usa a regra `needsOptimizeForProfile` (não é HAP, a placa do perfil não o cobre e é > 1080p, ou > 100 Mbps de pico, ou entrelaçado/fps variável). É um palpite honesto, marcado "a validar".
6. **O motor usa a versão otimizada** (quando a identidade bate) mesmo se feita para outra máquina; só o Studio avisa "otimizado para outra máquina" (chave da máquina = GPU em uso + threads da CPU).
7. **Recusa em Show Mode:** o otimizador lê o `show_state` e recusa se `showMode` está ligado e o ficheiro foi escrito há menos de 5 s (motor vivo), a menos de `--force`; o Studio também não o lança em Show Mode.
8. **Visual do diálogo:** funcional e igual ao "Check file"; o aspeto combina-se depois dos testes.

---

### Tarefa 1: Identidade dos ficheiros otimizados e resolução do caminho (núcleo)

**Ficheiros:** criar `src/core/include/smartplayer/core/optimized_media.h`, `src/core/optimized_media.cpp` (+ `src/core/CMakeLists.txt`); modificar `project.h/.cpp` (campo `Cue::optimizedPath`, aditivo); testar em `tests/core_tests.cpp` (`testOptimizedMedia`, `testProject` estendido).

**Interfaces (produz):**
```cpp
struct SourceFingerprint { std::uint64_t size = 0; std::int64_t mtime = 0; std::uint64_t headTailHash = 0; bool ok = false; };
SourceFingerprint fingerprintFile(const std::filesystem::path&);          // nunca lança; ok=false se não abre
struct OptimizedIdentity { SourceFingerprint source; std::string target; std::string options; std::string toolVersion;
                           std::string machineKey; std::uint64_t outputSize = 0; };
std::string optimizedIdentityToJson(const OptimizedIdentity&);
OptimizedIdentity optimizedIdentityFromJson(const std::string&);          // lixo -> source.ok=false
std::string optimizedFileName(const std::string& sourceStem, const SourceFingerprint&, const std::string& target); // "<nome>.<hash8>.<alvo>.mov"
std::filesystem::path optimizedDir(const std::filesystem::path& projectFile);          // <pasta do projeto>/optimized
std::filesystem::path identityFileFor(const std::filesystem::path& optimizedFile);     // "<ficheiro>.json"
std::string machineKey(const MachineProfile&);                            // "<GPU em uso>|<threads>"
enum class OptimizedUse { None, Use, SourceChanged, FileMissing, FileChanged };
OptimizedUse resolveOptimized(const std::string& sourcePath, const std::string& optimizedPath);  // lê a identidade do disco
std::string playablePath(const std::string& sourcePath, const std::string& optimizedPath, OptimizedUse* why = nullptr);
```
- [ ] **Passo 1 (RED):** testes: impressão digital estável e muda com tamanho/conteúdo da cabeça/cauda; ficheiro inexistente `ok=false`; JSON ida-e-volta e lixo tolerado; nome `<stem>.<8 hex>.<alvo>.mov` sem caracteres proibidos; `playablePath` devolve a otimizada só com `Use` (fonte igual, ficheiro existe com o tamanho da identidade) e a original com `SourceChanged` (fonte editada), `FileMissing`, `FileChanged` (tamanho diferente) e `None` (sem identidade); `Cue::optimizedPath` faz ida-e-volta no projeto e um projeto sem o campo carrega com `""`.
- [ ] **Passo 2:** ver falhar (compilação). **Passo 3:** implementar (FNV-1a sobre cabeça e cauda de `kFingerprintBytes`). **Passo 4:** `smartplayer_core_tests` verde, 0 avisos.

### Tarefa 2: Regras de planeamento e segurança (núcleo)

**Ficheiros:** criar `src/core/include/smartplayer/core/optimize_rules.h`, `src/core/optimize_rules.cpp`; testar em `core_tests.cpp` (`testOptimizeRules`).

**Interfaces (produz):**
```cpp
int hapChunksFor(int targetCpuThreads, int height);                         // 1..64, proporcional aos núcleos, nunca > altura/16
struct OptimizeEstimate { double bytes = 0; double seconds = 0; };
OptimizeEstimate estimateOptimize(const MediaFileInfo&, OptTarget, double decodeSpeedX /*0 = desconhecida*/);
bool hasEnoughSpace(std::uint64_t freeBytes, double estimatedBytes);        // livre >= estimado * 1.2
bool optimizerMayRun(const ShowState&, double showStateAgeSec, bool force); // false com showMode e ficheiro recente
bool needsOptimizeForProfile(const MachineProfile& target, const MediaFileInfo&);
std::string optTargetName(OptTarget);                                       // "hap","hap_alpha","hap_q","h264_intra"
OptTarget optTargetFromName(const std::string&);
std::string describeLoss(const OptimizeProposal&, const MediaFileInfo&);    // texto curto PT (o Studio compõe com tr)
```
- [ ] **Passo 1 (RED):** tabelas: chunks (1 thread -> 1; 16 -> 16; 128 -> 64; altura 64 -> 4); estimativa HAP ≈ `w*h*0.5*frames` (alpha/Q 1.0), `seconds` cresce com a duração e é `>0`; `hasEnoughSpace` no limite; `optimizerMayRun` (sem show mode sim; show mode recente não; show mode velho sim; `force` sim); `needsOptimizeForProfile` (HAP não; H.264 4K que o perfil não cobre sim; H.264 1080p coberto não; 1080p não coberto pouco pesado não); nomes ida-e-volta.
- [ ] **Passo 2-4:** falhar, implementar, passar.

### Tarefa 3: Conversão para HAP (`src/media/optimize_run`)

**Ficheiros:** criar `src/media/include/smartplayer/media/optimize_run.h`, `src/media/optimize_run.cpp` (+ `src/media/CMakeLists.txt`, ligar `swresample`); fixture `tests/fixtures/odd_62x34.mp4` (+ `scripts/make-codec-fixtures.ps1`); testar em `tests/media_tests.cpp`.

**Interfaces (produz):**
```cpp
struct OptimizeJob { std::string sourcePath; std::filesystem::path outDir; OptTarget target = OptTarget::Hap;
                     int chunks = 1; int targetThreads = 0; std::string h264Encoder; /* T4 */
                     std::string machineKey; std::string toolVersion; };
struct OptimizeResult { bool ok = false; bool cancelled = false; std::string error;
                        std::filesystem::path outputFile; OptimizedIdentity identity; };
OptimizeResult runOptimize(const OptimizeJob&, const std::function<void(double)>& progress /*0..1*/,
                           const std::atomic<bool>& cancel, std::uint64_t freeSpaceOverride = 0 /*testes*/);
```
Comportamento: lê só a primeira pista de vídeo; descodifica em software; converte para RGBA com a **mesma matriz/intervalo de cor que o motor** (`resolveColor`) e a posição do croma; fps variável -> constante (fps médio, `outFps` da proposta); nunca muda resolução; larguras/alturas não múltiplas de 4 ficam como estão (o codificador `hap` arredonda por dentro e o motor mostra só a parte visível); áudio: cópia se o `.mov` aceita, senão PCM 16 bit; grava `<nome>.part` e só no fim renomeia (atómico) e escreve o `.json` de identidade; recusa antes de começar sem espaço (`hasEnoughSpace`), sem fonte legível, com alvo sem alpha para fonte com alpha (devolve erro "alpha would be lost" salvo pedido explícito: nunca, o alvo vem da proposta) ou ficheiro de saída já válido (reutiliza: `ok=true`, nada reescrito); no fim reabre o ficheiro e confere codec, dimensões, nº de frames e duração (±1 frame).
- [ ] **Passo 1 (RED):** testes: `h264_hd.mp4` -> HAP (codec `hap`, variante `hap`, 640x360, 10 frames, duração ≈ fonte); `prores4444_alpha.mov` -> `hap_alpha` com alpha preservado (canto transparente continua com alpha 0 após descodificar o resultado); `hap_q`; `vfr.mp4` -> fps constante (todos os `pts` espaçados igual); `odd_62x34.mp4` -> 62x34 sem deformar (visível = 62x34); imagem do resultado perto da fonte (erro médio < 12/255, `testsrc2`); cancelar antes do 1.º frame -> `cancelled`, sem `.part` nem saída; sem espaço (`freeSpaceOverride` 1 KB) -> erro e nada criado; fonte inexistente/lixo -> erro sem lançar; segunda chamada com saída válida não reescreve (mtime igual); identidade gravada e `resolveOptimized` dá `Use`.
- [ ] **Passo 2-4:** falhar (compilação), implementar, passar; `smartplayer_media_tests` verde.

### Tarefa 4: H.264 só com frames chave e áudio PCM

**Ficheiros:** modificar `optimize_run.cpp`; testar em `media_tests.cpp`.
- [ ] **Passo 1 (RED):** `OptTarget::H264Intra` com o 1.º codificador que abra entre o do perfil (`hwEncoders` `h264_amf|nvenc|qsv`) e `libopenh264`: resultado `h264`, 8 bit 4:2:0, **todas as frames chave** (`intraOnly` da análise); sem nenhum codificador utilizável -> erro claro e nada criado (teste dá "sem codificador" e passa); fonte com alpha recusada; áudio: fonte com áudio não-`.mov` (ex. `vp9.webm` com Opus, se houver; senão sintetizar um `.mkv` com Vorbis na criação das fixtures) acaba em PCM e dura o mesmo; fonte com AAC copia-se (mesmo `codec`).
- [ ] **Passo 2-4:** idem.

### Tarefa 5: O processo `smartplayer-optimizer`

**Ficheiros:** criar `src/optimizer/main.cpp`, `src/optimizer/CMakeLists.txt` (`add_subdirectory(src/optimizer)` na raiz, só Windows); `installer/smartplayer.iss` (+ o novo exe); testar em `media_tests.cpp` (fumo) e `core_tests` já cobre as regras.

Linha de comandos: `smartplayer-optimizer --source <ficheiro> --out-dir <pasta> --target hap|hap_alpha|hap_q|h264_intra [--chunks N] [--target-threads N] [--encoder nome] [--machine-key texto] [--force]`. Prioridade `BELOW_NORMAL_PRIORITY_CLASS`; recusa se `!optimizerMayRun(loadShowState, idade do ficheiro, force)`; stdout, uma linha JSON por evento: `{"event":"started"}`, `{"event":"progress","fraction":0.42}`, `{"event":"done","output":"...","identity":"..."}`, `{"event":"error","message":"..."}`; cancela quando o stdin fecha ou chega a linha `cancel`; códigos de saída 0 ok, 2 recusado (show mode), 3 erro, 4 cancelado; apaga `*.part` órfãos da pasta de saída ao arrancar.
- [ ] **Passo 1 (RED):** teste de fumo que corre o exe (via `CreateProcessW`) sobre `h264_hd.mp4`: sai 0, a última linha é `done`, o ficheiro existe e abre; com `--target` inválido sai 3 com `error`; com um `show_state` falso de Show Mode recente (variável de ambiente `SMARTPLAYER_DATA_DIR`, se `paths` a suportar; senão ruling) sai 2.
- [ ] **Passo 2-4:** idem.

### Tarefa 6: O motor toca a versão otimizada

**Ficheiros:** modificar `src/engine/cue_player.cpp/.h` (vídeo **e** áudio abrem `playablePath`), `src/core/api_state.cpp`/`protocol.cpp` (campo aditivo `cue.playback.optimized`: `""`, `"used"` ou `"stale"`), `docs/API.md`; testar em `core_tests.cpp` (já na T1) e à mão no motor real.
- [ ] **Passo 1:** teste do núcleo para o campo de estado (`playPath`-like) e para `api_state` com `optimized`.
- [ ] **Passo 2:** implementar; um aviso no log por cue quando a otimizada está desatualizada (`stale`), sem erro.
- [ ] **Passo 3:** verificação à mão: otimizar `h264_hd.mp4` com o exe, apontar a cue (`optimizedPath`) e ver `path:"gpu"` e `optimized:"used"`; alterar a fonte e ver `stale` + a original a tocar; apagar a otimizada e ver o mesmo.

### Tarefa 7: Studio: "Otimizar vídeo..."

**Ficheiros:** criar `src/studio/optimize_dialog.h/.cpp` (+ `src/studio/CMakeLists.txt`), ligar o botão em `main_window.cpp` (junto de "Check file..."), `translations/smartplayer_studio_pt_PT.ts`.
- Diálogo: alvo ("Esta máquina" / "Perfil importado..." com "Exportar perfil..."); tabela por cue de vídeo do projeto (ficheiro, formato atual, proposto, tamanho e tempo estimados, o que se perde, caixa "otimizar", alvo alterável); a análise corre em segundo plano com `checkFile` (ponte como o `CheckFileDialog`); "Otimizar" lança o processo, um ficheiro de cada vez, com barra e **Cancelar**; no fim põe `Cue::optimizedPath` nas cues e marca o projeto como alterado; "otimizado para outra máquina" quando a chave difere; projeto sem ficheiro gravado -> pede para gravar primeiro; Show Mode -> botão desligado.
- [ ] Sem teste automático do diálogo (os `ui_tests` só ligam a `smartplayer_ui`): compila sem avisos, `ctest` 4/4, e **captura de ecrã** do diálogo (helpers `fase_c_shot.ps1`). Fica registado como verificado só à vista.

### Tarefa 8: Documentação e verificação final

- [ ] `MEDIA.md` (fase D: fluxo, regras, pasta `optimized`, identidade, limites), `ARCHITECTURE.md` (processo `smartplayer-optimizer`), `ROADMAP.md`, `FAILURE-MODES.md` **F58** (otimizado corrompido ou desatualizado), **F59** (conversão a competir com um show), **F60** (disco cheio ou lento na conversão), `README.md` (menção). 
- [ ] `cmd /c H:\Tools\bt.cmd` (0 avisos, tudo a passar), `node --test` (15/15), verificação à mão com o motor real, auto-revisão final, rulings e menores adiados na resposta final.
