# Codecs, fase A: perfil da máquina, análise de ficheiros e veredito. Plano de implementação

> **Para quem executa:** SUB-SKILL OBRIGATÓRIA: usar superpowers:subagent-driven-development (recomendado) ou superpowers:executing-plans para implementar este plano tarefa a tarefa. Os passos usam caixas (`- [ ]`) para acompanhamento.

**Objetivo:** dizer, para qualquer ficheiro e para a máquina onde corre, se o Smart Player o toca bem (verde, amarelo, vermelho, com a razão) e propor como o otimizar, **sem alterar a reprodução**.

**Arquitetura:** lógica pura no núcleo portátil (`smartplayer_core`: estruturas, JSON, `computeVerdict`, `chooseOptimizeTarget`); leitura de ficheiros com FFmpeg numa biblioteca nova `smartplayer_media` (`src/media/`); sondagem da máquina no Windows em `smartplayer_winutil`; uma ferramenta de linha de comandos `smartplayer-mediacheck` e um diálogo mínimo no Studio usam tudo isto.

**Tecnologias:** C++20, MSVC `/W4` (zero avisos), CMake+Ninja, FFmpeg n9.0.2 partilhado (`third_party/ffmpeg`), nlohmann/json (já no núcleo), D3D11/DXGI, Qt 6.8 Widgets (só o diálogo).

**Spec:** `docs/superpowers/specs/2026-11-23-codecs-playout-design.md` (aprovado em 2026-11-23). Esta fase cobre as secções 1, 2, 5 e as regras da 7; a 3, 4, 6 e a produção de ficheiros da 7 ficam para as fases B, C e D.

## Restrições globais

- Núcleo (`src/core`) sem Windows nem Qt, com testes que correm em Linux e Windows (`tests/core_tests.cpp`, macro `CHECK`, uma função `testXxx()` chamada no `main`). Nomes no namespace `smartplayer`.
- Nenhuma exceção sai de módulo nenhum: erros viram `ok=false` com mensagem.
- Texto novo no Studio usa `tr()` e é traduzido em `src/studio/translations/smartplayer_studio_pt_PT.ts` na mesma alteração (fluxo: `cmd /c H:\Tools\lup.cmd`, depois `python H:\Tools\ts_list.py`, depois um `ts_fillN.py`).
- Escritas de ficheiros sempre atómicas (`writeFileAtomic`). Nada disto pode correr no render loop do motor.
- **Não há passos de commit:** o utilizador só faz commits quando os pede, e nunca com co-autores ou frases de ferramentas.
- Build e testes: `cmd /c H:\Tools\bt.cmd` (escreve `build\b.log` e `build\ct.log`, imprime `BUILD_EXIT` e `TEST_EXIT`). Antes de recompilar: `Get-Process smartplayer* | Stop-Process -Force`. Não correr nada pesado em paralelo: um teste com clips 4K sintéticos já esgotou recursos neste PC; **tudo o que é teste usa clips minúsculos e tempos limitados**.
- Constantes do veredito (do spec, "a validar"): vermelho abaixo de **1,2×** o tempo real, verde a partir de **2,0×**, textura máxima **16384**, disco vermelho acima de **metade** do débito medido, aviso de disco desconhecido a partir de **100 Mbps**.

## Foco da revisão (casos que o spec implica mas não nomeia)

1. Ficheiro inexistente, vazio, truncado ou que não é media: `ok=false` com erro, sem exceção nem bloqueio (Tarefas 4 e 5).
2. Caminhos com acentos e espaços (`Jingle Ação 01.mp4`) (Tarefa 4).
3. Só áudio (WAV, MP3) e imagens fixas: verde, sem campos de vídeo (Tarefas 2 e 4).
4. Falha ou capacidade desconhecida na sondagem de hardware: trata-se como **não suportado**, nunca como suportado (Tarefas 2 e 6).
5. Canvas e vídeos muito largos (o do utilizador é 10752×1920) e fps variável de vídeos da web (Tarefas 2 e 3).

## Estrutura de ficheiros

- Criar `src/core/include/smartplayer/core/media_model.h` + `src/core/media_model.cpp`: `MediaInfo`, `MachineProfile` e JSON de ambos.
- Criar `src/core/include/smartplayer/core/verdict.h` + `verdict.cpp`: `computeVerdict`, `currentEngineTiers`, `reasonText`.
- Criar `src/core/include/smartplayer/core/optimize_plan.h` + `optimize_plan.cpp`: `chooseOptimizeTarget`.
- Modificar `src/core/CMakeLists.txt`, `src/core/include/smartplayer/core/paths.h`, `src/core/paths.cpp` (`machineProfileFile()`), `tests/core_tests.cpp`, `tests/CMakeLists.txt`, `CMakeLists.txt` (raiz).
- Criar `src/media/` (`CMakeLists.txt`, `analyze.h/.cpp`, `decode_test.h/.cpp`).
- Criar `src/winutil/machine_probe.h/.cpp`; modificar `src/winutil/CMakeLists.txt`.
- Criar `src/mediacheck/` (`CMakeLists.txt`, `main.cpp`).
- Criar `tests/media_tests.cpp` e `scripts/make-codec-fixtures.ps1`; fixtures em `tests/fixtures/` (gerados, minúsculos).
- Modificar `src/studio/` (menu, `check_file_dialog.h/.cpp`, `CMakeLists.txt`, `main_window.cpp`), `.ts`, `docs/ROADMAP.md`, `docs/ARCHITECTURE.md`, `docs/FAILURE-MODES.md`; criar `docs/MEDIA.md`.

---

### Tarefa 1: Modelo de dados e JSON (`MediaInfo`, `MachineProfile`)

**Ficheiros:** criar `media_model.h/.cpp` (núcleo); modificar `core/CMakeLists.txt`, `paths.h/.cpp`; teste em `tests/core_tests.cpp`.

**Interfaces:**
- Produz (usado por todas as tarefas seguintes):
```cpp
enum class FieldOrder { Unknown, Progressive, Interlaced };
struct MediaInfo {
    bool ok = false; std::string error;            // ok=false: o resto não vale
    std::string container;                         // "mov,mp4,m4a,3gp,3g2,mj2" etc.
    bool hasVideo = false, isStill = false;
    std::string codec;                             // nome FFmpeg: "h264","hevc","prores","hap","notchlc","dnxhd",...
    std::string profile;                           // "High","HQ","4444"...; "" se desconhecido
    std::string fourcc;                            // etiqueta do contentor ("Hap1","Hap5","HapY","HapM","Hap7"...)
    std::string hapVariant;                        // "", "hap","hap_alpha","hap_q","hap_q_alpha","hap_alpha_only","hap_r","hap_hdr"
    int width = 0, height = 0, bitDepth = 0;
    std::string chroma;                            // "420","422","444","" 
    bool hasAlpha = false;
    double fpsNominal = 0, fpsAverage = 0; bool variableFps = false;
    FieldOrder fieldOrder = FieldOrder::Unknown;
    double bitrateAvgMbps = 0, bitratePeakMbps = 0; bool intraOnly = false;
    std::string colorSpace, colorTransfer, colorRange; bool hdr = false;
    double durationSec = 0; int audioStreams = 0; std::string audioCodec; int rotation = 0;
};
struct HwDecodeCap { std::string codec; int bitDepth = 8; std::string chroma; int maxWidth = 0, maxHeight = 0; };
struct GpuInfo { std::string name, vendor; int vramMb = 0; bool inUse = false; };   // vendor: "amd","nvidia","intel","other"
struct MachineProfile {
    int version = 1;
    std::vector<GpuInfo> gpus;
    bool hwProbeOk = false;                        // false = a sondagem falhou: tudo "desconhecido"
    std::vector<HwDecodeCap> hwDecode;
    std::vector<std::string> hwEncoders;           // "h264_amf","h264_nvenc","h264_qsv",...
    std::string cpuName; int cpuThreads = 0, ramMb = 0;
    double diskReadMBps = 0;                       // 0 = não medido
    std::string driver, ffmpegVersion, capturedAt; // capturedAt em ISO 8601
};
std::string mediaInfoToJson(const MediaInfo&);   MediaInfo mediaInfoFromJson(const std::string&);       // tolerante: lixo -> MediaInfo{} (ok=false)
std::string machineProfileToJson(const MachineProfile&);   MachineProfile machineProfileFromJson(const std::string&); // lixo -> MachineProfile{} (hwProbeOk=false)
namespace paths { std::filesystem::path machineProfileFile(); } // dataDir()/machine_profile.json
```

- [ ] **Passo 1: teste a falhar.** Em `tests/core_tests.cpp` acrescentar `testMediaModel()` (chamada no `main`) com: ida e volta de um `MediaInfo` preenchido (`codec="prores"`, `profile="4444"`, `width=3840`, `height=2160`, `bitDepth=12`, `chroma="444"`, `hasAlpha=true`, `variableFps=true`, `fieldOrder=Interlaced`) e de um `MachineProfile` com 1 GPU, 2 `HwDecodeCap`, `diskReadMBps=1500.5` (todos os campos iguais); `mediaInfoFromJson("lixo")` e `("")` e `("{\"width\":\"x\"}")` dão `ok == false` sem lançar; `machineProfileFromJson("{")` dá `hwProbeOk == false`; JSON com campos a mais é aceite; `paths::machineProfileFile().filename() == "machine_profile.json"`.
- [ ] **Passo 2: correr e ver falhar.** `cmd /c H:\Tools\bt.cmd`. Esperado: `BUILD_EXIT` ≠ 0 (cabeçalho em falta).
- [ ] **Passo 3: implementar** `media_model.h/.cpp` e `machineProfileFile()`, acrescentar ao `core/CMakeLists.txt`. JSON com nlohmann, `value()` com omissões, `try/catch` à volta de tudo (padrão de `engine_config.cpp`).
- [ ] **Passo 4: correr.** `bt.cmd`. Esperado: `BUILD_EXIT=0`, `TEST_EXIT=0`, zero avisos em `build\b.log`.

---

### Tarefa 2: Veredito (`computeVerdict`)

**Ficheiros:** criar `verdict.h/.cpp`; teste em `core_tests.cpp`.

**Interfaces:**
- Consome: `MediaInfo`, `MachineProfile` (Tarefa 1).
- Produz:
```cpp
enum class Level { Green, Yellow, Red };
enum class Tier { None, Gpu, Hardware, Software };       // Gpu = HAP direto (fase C); Hardware = D3D11VA (fase B)
enum class ReasonCode { CannotOpen, NotTested, SlowDecode, VariableFps, Interlaced, Hdr, TooLarge,
                        DiskTooSlow, DiskUnknown, HwProbeFailed, UnsupportedVariant };
struct Reason { ReasonCode code; std::string detail; }; // detail: ex. "1.5x", "20000 px"
struct EngineTiers { bool software = true, hardware = false, gpu = false; };
EngineTiers currentEngineTiers();                        // fase A: só software. As fases B e C ligam hardware e gpu aqui.
struct DecodeTest { bool done = false, ok = false; double speed = 0; std::string error; }; // speed: x tempo real, o pior das amostras
struct VerdictContext { int canvasWidth = 1920, canvasHeight = 1080; int simultaneousDecoders = 2;
                        EngineTiers tiers = currentEngineTiers(); std::optional<DecodeTest> test; };
struct Verdict { Level level = Level::Red; Tier tier = Tier::None; std::vector<Reason> reasons; };
Verdict computeVerdict(const MachineProfile&, const MediaInfo&, const VerdictContext&);
std::string reasonText(const Reason&);                   // português, para a linha de comandos
```
- Regras (spec secção 5; decisão minha: **sem teste real nunca há verde**, exceto imagem fixa ou só áudio):
  - Verde a imagem fixa e a ficheiros só de áudio (`!hasVideo` com `ok`), sem razões. `!info.ok` ⇒ Vermelho `CannotOpen`.
  - Caminho: HAP (`hapVariant` hap/hap_alpha/hap_q/hap_q_alpha) ⇒ `Gpu` se `tiers.gpu`; H.264/HEVC/AV1/VP9 ⇒ `Hardware` se `tiers.hardware` **e** `hwProbeOk` **e** existe `HwDecodeCap` com o mesmo codec, bits, croma e tamanho ≤ máximo; senão `Software` se `tiers.software`; senão `None` ⇒ Vermelho. `hapVariant` `hap_r`/`hap_hdr`/`hap_alpha_only` ⇒ Vermelho `UnsupportedVariant`. `tiers.hardware` com `hwProbeOk == false` ⇒ junta `HwProbeFailed` (Amarelo) e usa Software.
  - Vermelho: `TooLarge` se `width` ou `height` > 16384; `test.done && !test.ok` ⇒ `CannotOpen`; `test.speed` < 1,2 ⇒ `SlowDecode`; `DiskTooSlow` se `max(bitratePeak, bitrateAvg)/8 * simultaneousDecoders` > 0,5 × `diskReadMBps` (só com `diskReadMBps > 0`).
  - Amarelo: `test` ausente ⇒ `NotTested`; velocidade entre 1,2 e 2,0 ⇒ `SlowDecode`; `variableFps`; `fieldOrder == Interlaced`; `hdr`; `DiskUnknown` com `diskReadMBps == 0` e débito ≥ 100 Mbps.
  - Verde: velocidade ≥ 2,0 e nenhuma razão. O nível final é o pior das razões.

- [ ] **Passo 1: teste a falhar.** `testVerdict()` com um `MachineProfile P` (1 GPU, `hwProbeOk=true`, `hwDecode={h264 8bit 420 4096x4096, hevc 10bit 420 8192x4320}`, `diskReadMBps=1500`) e um `MediaInfo` H.264 1920×1080 25 fps (bitrate 20/40 Mbps). Asserções (cada uma numa linha `CHECK`):
  - imagem fixa e áudio ⇒ `Green` e `reasons.empty()`; `ok=false` ⇒ `Red`/`CannotOpen`.
  - H.264 com `test{done,ok,speed=6.0}` ⇒ `Green`, `tier == Software` (fase A); com `speed=1.5` ⇒ `Yellow` e razão `SlowDecode`; `speed=1.0` ⇒ `Red`; `test{done,!ok}` ⇒ `Red`/`CannotOpen`; sem `test` ⇒ `Yellow`/`NotTested`.
  - `variableFps=true` (speed 6) ⇒ `Yellow`/`VariableFps`; `Interlaced` ⇒ `Yellow`; `hdr` ⇒ `Yellow`; `width=20000` ⇒ `Red`/`TooLarge`; canvas 10752×1920 com vídeo 1920×1080 ⇒ sem `TooLarge`.
  - `diskReadMBps=300` e pico 900 Mbps com 2 descodificadores ⇒ `Red`/`DiskTooSlow`; `diskReadMBps=0` e débito 150 Mbps ⇒ `Yellow`/`DiskUnknown`; `diskReadMBps=0` e débito 20 Mbps ⇒ sem `DiskUnknown`.
  - `tiers{software=true,hardware=true}` com cap H.264 e vídeo 1920×1080 ⇒ `tier == Hardware`; vídeo 8192×4320 H.264 (acima do cap) ⇒ `Software`; `hwProbeOk=false` ⇒ `Software` + razão `HwProbeFailed` + `Yellow`; `tiers.gpu` com `hapVariant="hap_q"` ⇒ `Gpu`; `hapVariant="hap_r"` ⇒ `Red`/`UnsupportedVariant`; `tiers` todos falsos ⇒ `Red`, `tier == None`.
  - `reasonText` devolve texto não vazio para todos os `ReasonCode`.
- [ ] **Passo 2: correr e ver falhar.** `bt.cmd`, esperado `BUILD_EXIT` ≠ 0.
- [ ] **Passo 3: implementar** `verdict.h/.cpp` conforme as regras; as constantes (`kRedSpeed=1.2`, `kGreenSpeed=2.0`, `kMaxTextureSize=16384`, `kDiskRedFraction=0.5`, `kDiskUnknownMbps=100`) ficam no cabeçalho.
- [ ] **Passo 4: correr.** `bt.cmd`, esperado `BUILD_EXIT=0`, `TEST_EXIT=0`, sem avisos.

---

### Tarefa 3: Escolha do formato de otimização (`chooseOptimizeTarget`)

**Ficheiros:** criar `optimize_plan.h/.cpp`; teste em `core_tests.cpp`.

**Interfaces:**
- Consome: Tarefas 1 e 2.
- Produz:
```cpp
enum class OptTarget { None, Hap, HapAlpha, HapQ, HapQAlpha, H264Intra };
enum class OptQuality { Balanced, Quality };
enum class OptWarning { AlphaLost, BitDepthReduced, ChromaReduced, VfrToCfr, DiskMayBeSlow, NoSolution };
struct OptimizeContext { int canvasWidth = 1920, canvasHeight = 1080; int simultaneousDecoders = 2;
                         OptQuality quality = OptQuality::Balanced; bool hapQAlphaAvailable = false; };
struct OptimizeProposal { OptTarget target = OptTarget::None; int outWidth = 0, outHeight = 0; double outFps = 0;
                          std::vector<OptWarning> warnings; std::string reason; };
OptimizeProposal chooseOptimizeTarget(const MachineProfile&, const MediaInfo&, const Verdict&, const OptimizeContext&);
```
- Regras (spec secção 7): `None` se o veredito é Verde ou se é imagem/só áudio; **nunca altera** resolução nem fps (`outWidth/outHeight == info`, `outFps == info.fpsAverage`; só o fps variável passa a constante igual ao médio, com `VfrToCfr`); com alpha só `HapAlpha` (ou `HapQAlpha` se `hapQAlphaAvailable` e `Quality`), nunca `H264Intra`; fontes com mais de 8 bits ou croma superior a 4:2:0 e destino HAP ⇒ avisos `BitDepthReduced`/`ChromaReduced`; sem alpha: `Balanced` ⇒ `Hap`, `Quality` ⇒ `HapQ`; se o pior caso do HAP (`largura*altura*(0,5 sem alpha / 1,0 com alpha ou Q)*fps` bytes/s × `simultaneousDecoders`) excede 0,5 × `diskReadMBps` (`diskReadMBps > 0`) e não há alpha e há `HwDecodeCap` H.264 para a resolução e um codificador `h264_*` em `hwEncoders` ⇒ `H264Intra`, senão mantém HAP com `DiskMayBeSlow`; largura ou altura > 16384 ⇒ `None` com `NoSolution`. Se o veredito só é Amarelo por fps variável, o alvo segue as mesmas regras (HAP ou `H264Intra`) com `VfrToCfr`.

- [ ] **Passo 1: teste a falhar.** `testOptimizePlan()` com as tabelas do spec: Verde H.264 HD ⇒ `None`; ProRes 4444 12 bit com alpha 3840×2160 vermelho ⇒ `HapAlpha`, avisos contêm `BitDepthReduced`, **não** contêm `AlphaLost`, `outWidth==3840`, `outHeight==2160`; com `hapQAlphaAvailable` e `Quality` ⇒ `HapQAlpha`; ProRes 422 10 bit opaco `Quality` ⇒ `HapQ`, `Balanced` ⇒ `Hap`; fonte com alpha nunca dá `H264Intra` nem com disco lento; disco 200 MB/s com 4K opaco, `hwEncoders={"h264_amf"}` e cap H.264 4096 ⇒ `H264Intra`; o mesmo sem codificador ⇒ `Hap` + `DiskMayBeSlow`; fonte com `variableFps` e fps médio 29,97 ⇒ `outFps == 29.97` e aviso `VfrToCfr`; largura 20000 ⇒ `None` + `NoSolution`; só áudio e imagem fixa ⇒ `None`.
- [ ] **Passo 2: correr e ver falhar.** Esperado `BUILD_EXIT` ≠ 0.
- [ ] **Passo 3: implementar** `optimize_plan.h/.cpp`.
- [ ] **Passo 4: correr.** Esperado `BUILD_EXIT=0`, `TEST_EXIT=0`, sem avisos.

---

### Tarefa 4: Análise de ficheiros (`analyzeFile`) e ficheiros de teste

**Ficheiros:** criar `src/media/CMakeLists.txt`, `analyze.h/.cpp`, `scripts/make-codec-fixtures.ps1`, `tests/media_tests.cpp`; modificar `CMakeLists.txt` (raiz: `add_subdirectory(src/media)` depois de `src/core`, só se `find_package(FFmpeg QUIET)` achar o FFmpeg) e `tests/CMakeLists.txt` (alvo `smartplayer_media_tests`, `add_test(NAME media ...)`, só se existir `smartplayer_media`).

**Interfaces:**
- Consome: `MediaInfo` (Tarefa 1).
- Produz: `smartplayer_media` (STATIC, liga `smartplayer_core` e `FFmpeg::avformat avcodec avutil`) com
```cpp
MediaInfo analyzeFile(const std::string& utf8Path, double sampleSeconds = 2.0); // nunca lança; abre cabeçalhos e lê até ~sampleSeconds de pacotes
std::string ffmpegVersionString();                                               // av_version_info()
```
- Regras: `fpsNominal` = `r_frame_rate`, `fpsAverage` = `avg_frame_rate`, `variableFps` se diferem em mais de 1% **ou** se os `pts` dos pacotes amostrados têm durações irregulares; `intraOnly` se todos os pacotes de vídeo amostrados têm a flag chave; `hapVariant` deduzido do `fourcc` (`Hap1`=hap, `Hap5`=hap_alpha, `HapY`=hap_q, `HapM`=hap_q_alpha, `HapA`=hap_alpha_only, `Hap7`=hap_r, `HapH`=hap_hdr); `hdr` se a transferência é PQ ou HLG; imagem fixa (`isStill`) para PNG/JPEG/etc. (contentores `image2`, ou 1 frame); abrir com `avformat_open_input` por caminho UTF-8 (converter para o formato que o Windows pede, como `video_decoder.cpp`); *interrupt callback* com limite de 10 s.

**Fixtures** (`scripts/make-codec-fixtures.ps1`, usa `third_party\ffmpeg\bin\ffmpeg.exe`, 64×64, 2 s, poucos KB, escreve em `tests/fixtures/`): `h264.mp4` (`libopenh264`), `hevc.mp4` (`libkvazaar`), `prores422.mov` e `prores4444_alpha.mov` (`prores_ks`), `dnxhr.mov`, `mjpeg.mov`, `hap.mov`, `hap_alpha.mov`, `hap_q.mov` (codificador `hap`, opção `-format`), `vfr.mp4` (tempos irregulares), `tone.wav`, `tone.mp3`, `still.png`, e uma cópia `Jingle Ação 01.mp4` do `h264.mp4`. Onde a build não tem codificador (AV1, VP9, NotchLC) o script **escreve no fim a lista "sem amostra"**; o teste salta o que não existe e imprime "sem amostra". Se o utilizador deixar um NotchLC em `tests/fixtures/client/` o teste analisa-o também (só informativo).

- [ ] **Passo 1: gerar os ficheiros de teste.** `powershell -File scripts\make-codec-fixtures.ps1`. Esperado: ficheiros criados, cada um < 200 KB, lista final de "sem amostra".
- [ ] **Passo 2: teste a falhar.** `tests/media_tests.cpp` (mesmo estilo `CHECK`, `main` próprio) com: `h264.mp4` ⇒ `ok`, `codec=="h264"`, `width==64`, `hasVideo`, `!hasAlpha`; `prores4444_alpha.mov` ⇒ `codec=="prores"`, `hasAlpha`, `chroma=="444"`; `hap.mov` ⇒ `hapVariant=="hap"`, `hap_alpha.mov` ⇒ `"hap_alpha"`, `hap_q.mov` ⇒ `"hap_q"`; `prores422.mov`/`mjpeg.mov`/`dnxhr.mov` ⇒ `intraOnly`; `vfr.mp4` ⇒ `variableFps`; `h264.mp4` ⇒ `!variableFps`; `tone.wav` e `tone.mp3` ⇒ `ok`, `!hasVideo`, `audioStreams==1`; `still.png` ⇒ `isStill`; **ficheiro `Jingle Ação 01.mp4`** ⇒ `ok`; ficheiro inexistente, ficheiro vazio (0 bytes, criado no teste), o `h264.mp4` truncado a metade (cópia) e um `.txt` renomeado `.mp4` ⇒ `ok==false`, `!error.empty()`, **e terminam em menos de 15 s** (medido no teste).
- [ ] **Passo 3: correr e ver falhar.** `bt.cmd`, esperado `BUILD_EXIT` ≠ 0.
- [ ] **Passo 4: implementar** `analyze.h/.cpp` e `src/media/CMakeLists.txt`.
- [ ] **Passo 5: correr.** `bt.cmd`, esperado `BUILD_EXIT=0` e `TEST_EXIT=0` (3 testes: `core`, `ui`, `media`), sem avisos.

---

### Tarefa 5: Teste de descodificação real (`runDecodeTest`)

**Ficheiros:** criar `src/media/decode_test.h/.cpp`; testes em `tests/media_tests.cpp`.

**Interfaces:**
- Consome: `DecodeTest` (Tarefa 2), `analyzeFile` (Tarefa 4).
- Produz:
```cpp
enum class DecodeMode { Software, D3d11va };            // D3d11va só em Windows (dispositivo próprio do teste)
struct DecodeTestOptions { double secondsPerSample = 2.0; int samples = 3; DecodeMode mode = DecodeMode::Software;
                           bool convertToBgra = true;   // fase A: igual ao motor de hoje (sws_scale para BGRA)
                           double maxWallSeconds = 20.0; };
DecodeTest runDecodeTest(const std::string& utf8Path, const DecodeTestOptions& = {}); // nunca lança, nunca excede maxWallSeconds
```
- Regras: amostras em 10%, 50% e 90% da duração (ou no início se a duração é desconhecida); `speed` = segundos de media descodificados ÷ segundos de relógio na **pior** amostra; erros de pacote contam mas só o falhar a abrir ou muitos seguidos dá `ok=false`; limite de tempo por *interrupt callback*; `threads = 0` como o motor.

- [ ] **Passo 1: teste a falhar.** Em `media_tests.cpp`: `h264.mp4` e `hap.mov` em `Software` ⇒ `done && ok && speed > 1.0`; inexistente ⇒ `done && !ok`; o ficheiro truncado ⇒ regressa em menos de `maxWallSeconds`; com `maxWallSeconds=0.01` sobre `h264.mp4` ⇒ regressa em menos de 2 s (o limite é respeitado); `tone.wav` ⇒ `ok` (só áudio: `speed` não interessa, `ok=true`).
- [ ] **Passo 2: correr e ver falhar.** `bt.cmd`, esperado `BUILD_EXIT` ≠ 0.
- [ ] **Passo 3: implementar** `decode_test.h/.cpp` (modo `D3d11va` com `av_hwdevice_ctx_create(AV_HWDEVICE_TYPE_D3D11VA)`; se falhar, `ok=false` com a mensagem).
- [ ] **Passo 4: correr.** `bt.cmd`, esperado `BUILD_EXIT=0`, `TEST_EXIT=0`, sem avisos.

---

### Tarefa 6: Sondagem da máquina (Windows)

**Ficheiros:** criar `src/winutil/machine_probe.h/.cpp`; modificar `src/winutil/CMakeLists.txt` (`d3d11`, `dxgi`); teste em `tests/media_tests.cpp` (só Windows).

**Interfaces:**
- Consome: `MachineProfile` (Tarefa 1); `gpus.h` existente para o nome da placa que o motor usa.
- Produz:
```cpp
struct ProbeOptions { std::filesystem::path mediaDir; bool testDisk = true; };   // mediaDir vazio: não mede o disco
MachineProfile probeMachine(const ProbeOptions& = {});   // nunca lança; o que falhar fica "desconhecido"
```
- Regras (spec secção 1): GPUs por DXGI (nome, fabricante pelo VendorId, VRAM dedicada, `inUse` = a que `engine_config.json` escolhe, ou a de alto desempenho); `hwDecode` por `ID3D11VideoDevice` (`GetVideoDecoderProfile` e `CheckVideoDecoderFormat`, com abertura de teste de `CreateVideoDecoder` para confirmar o tamanho máximo em passos, p. ex. 1920, 3840, 4096, 7680, 8192, 16384) para H.264, HEVC (8 e 10 bit), VP9 e AV1; `hwEncoders` por tentativa de abrir cada codificador do FFmpeg `h264_amf/nvenc/qsv`, `hevc_amf/nvenc/qsv` com um frame minúsculo (ficam a cargo do chamador que liga FFmpeg: aqui só `hwDecode`); CPU (nome e threads), RAM por `GlobalMemoryStatusEx`; disco: ficheiro temporário de 256 MB em `mediaDir` com `FILE_FLAG_NO_BUFFERING` e `FILE_FLAG_DELETE_ON_CLOSE`, escrito e relido, com limite de 10 s (sem permissão de escrita ⇒ `diskReadMBps = 0`); falha na sondagem de vídeo ⇒ `hwProbeOk = false` e lista vazia.

- [ ] **Passo 1: teste a falhar.** Em `media_tests.cpp` (`#ifdef _WIN32`): `probeMachine({})` devolve `gpus.size() >= 1`, `cpuThreads >= 1`, `ramMb > 0`, `capturedAt` não vazio, `diskReadMBps == 0` (sem pasta); com `mediaDir = %TEMP%` ⇒ `diskReadMBps > 0` e o ficheiro temporário **já não existe**; ida e volta por `machineProfileToJson` mantém tudo; `hwProbeOk ? hwDecode tem H.264 : true` (informativo: imprime as capacidades encontradas neste PC).
- [ ] **Passo 2: correr e ver falhar.** `bt.cmd`, esperado `BUILD_EXIT` ≠ 0.
- [ ] **Passo 3: implementar** `machine_probe.h/.cpp`.
- [ ] **Passo 4: correr.** `bt.cmd`, esperado `BUILD_EXIT=0`, `TEST_EXIT=0`, sem avisos; o teste imprime a GPU e as capacidades (conferir à mão que a W6800 lista H.264 e HEVC).

---

### Tarefa 7: `smartplayer-mediacheck` (linha de comandos)

**Ficheiros:** criar `src/mediacheck/CMakeLists.txt`, `main.cpp`; modificar `CMakeLists.txt` (raiz, só `WIN32` e se há `smartplayer_media`); teste de fumo em `tests/media_tests.cpp` ou script.

**Interfaces:**
- Consome: Tarefas 1 a 6.
- Produz o executável `smartplayer-mediacheck.exe` (consola, sem janela do motor, **sem mutex do motor**, pode correr com o show a tocar):
  - `--machine [--media-dir <pasta>] [--save]`: sonda a máquina, imprime o perfil em português e, com `--save`, grava `paths::machineProfileFile()` (atómico). Preenche `ffmpegVersion` e `hwEncoders` (abre cada codificador `h264_*`/`hevc_*` com um frame minúsculo).
  - `--analyze <ficheiro> [--canvas LxA] [--json]`: analisa, corre o teste real (`runDecodeTest`), calcula `computeVerdict` com o perfil guardado (ou sonda se não existir) e imprime o relatório do **ficheiro de cliente** (spec, objetivo 8): abre ou não, codec/perfil, resolução, fps (e se é variável), alpha, débito, cor, o veredito com as razões em português (`reasonText`) e, se não for verde, a proposta de `chooseOptimizeTarget` e o que se perde. Aviso fixo no fim: "A reprodução ainda usa o caminho de software; hardware e HAP direto chegam nas fases seguintes" (sai quando `currentEngineTiers()` mudar).
  - Códigos de saída: 0 verde, 1 amarelo, 2 vermelho, 3 erro de utilização ou ficheiro ilegível.

- [ ] **Passo 1: teste a falhar.** Teste de fumo no `media_tests.cpp` que corre o executável (`smartplayer-mediacheck --analyze tests\fixtures\h264.mp4 --json`) e verifica: código de saída 0 ou 1 (nunca 3), o JSON contém `"codec":"h264"` e `"level"`; para `--analyze` de um ficheiro inexistente ⇒ código 3 e mensagem no stderr; `--machine` ⇒ código 0 e imprime a GPU.
- [ ] **Passo 2: correr e ver falhar.** `bt.cmd`, esperado `TEST_EXIT` ≠ 0 (executável em falta).
- [ ] **Passo 3: implementar** `main.cpp` (argumentos como `wWinMain` do motor, mas `wmain`; texto em português).
- [ ] **Passo 4: correr.** `bt.cmd`, esperado `BUILD_EXIT=0`, `TEST_EXIT=0`. Depois, à mão: `build\bin\smartplayer-mediacheck.exe --machine --save` e `--analyze` sobre os fixtures e (se existir) o NotchLC do utilizador em `tests\fixtures\client\`; colar o resultado na conversa.

---

### Tarefa 8: Diálogo "Verificar ficheiro" no Studio e documentação

**Ficheiros:** criar `src/studio/check_file_dialog.h/.cpp`; modificar `src/studio/CMakeLists.txt` (liga `smartplayer_media` quando há FFmpeg), `main_window.cpp/.h` (ação no menu *Media*, ou o menu que já agrupa ficheiros), `translations/smartplayer_studio_pt_PT.ts`, `docs/ROADMAP.md`, `docs/ARCHITECTURE.md`, `docs/FAILURE-MODES.md`; criar `docs/MEDIA.md`.

**Interfaces:**
- Consome: `analyzeFile`, `runDecodeTest`, `computeVerdict`, `chooseOptimizeTarget`, `paths::machineProfileFile()`.
- Produz: `class CheckFileDialog : public QDialog` com `void checkFile(const QString& path)` (corre em fundo num `QThreadPool` e atualiza o texto sem bloquear a interface); aceita **largar um ficheiro** na janela e tem botão "Escolher ficheiro…". Mostra um relatório de texto simples (semáforo verde/amarelo/vermelho, razões traduzidas com `tr()` por `ReasonCode`, proposta de otimização e avisos). O aspeto definitivo da lista de media e do "Otimizar vídeo" combina-se com o utilizador na fase D; este diálogo é deliberadamente simples.

- [ ] **Passo 1: teste a falhar.** Em `tests/ui_tests.cpp` (ou novo ficheiro se o diálogo ficar fora de `smartplayer_ui`): criar o diálogo, chamar `checkFile` com `tests/fixtures/h264.mp4` e com um caminho inexistente, `waitFor` (helper existente) até o relatório conter o nome do codec / a palavra "Erro"; sem exceções.
- [ ] **Passo 2: correr e ver falhar.** `bt.cmd`, esperado `BUILD_EXIT` ≠ 0.
- [ ] **Passo 3: implementar** o diálogo e a ação de menu; traduzir (fluxo `lup.cmd` → `ts_list.py` → `ts_fillN.py`, 0 por traduzir).
- [ ] **Passo 4: documentação.** `docs/MEDIA.md` (o que é o veredito, a linha de comandos, como ler o relatório, limites desta fase); `ROADMAP.md` (Fase 3: marcar perfil, análise e veredito como feitos; acrescentar fases B a D do spec); `ARCHITECTURE.md` (módulos `media`, `machine_probe`, `mediacheck`); `FAILURE-MODES.md` (F50 perfil da máquina desatualizado e F51 teste de descodificação sem resultado: o que o veredito faz nesses casos).
- [ ] **Passo 5: verificação final da fase.** `Get-Process smartplayer* | Stop-Process -Force`, `bt.cmd` (esperado `BUILD_EXIT=0`, `TEST_EXIT=0`, **0 avisos** em `b.log`), `python H:\Tools\ts_list.py` (0 por traduzir), `node --test` na pasta do módulo Companion (inalterado, 15/15). Arrancar o Studio com `powershell -File H:\Tools\t10_start.ps1` para o utilizador ver o diálogo.
