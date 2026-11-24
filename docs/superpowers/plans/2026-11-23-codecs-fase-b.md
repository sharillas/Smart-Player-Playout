# Codecs, fase B: caminhos de reprodução e pré-carregamento. Plano de implementação

> **Para quem executa:** SUB-SKILL OBRIGATÓRIA: usar superpowers:subagent-driven-development (recomendado) ou superpowers:executing-plans para implementar este plano tarefa a tarefa. Os passos usam caixas (`- [ ]`) para acompanhamento.

**Objetivo:** o motor passa a tocar com a cor convertida **na placa gráfica** (sem `sws_scale` na CPU), descodifica H.264/HEVC/VP9/AV1 por **hardware (D3D11VA)** quando a máquina o faz, cai em software sozinho se o hardware falhar, vigia descodificadores bloqueados, **pré-carrega a cue seguinte** e mostra no estado da API que caminho está a ser usado.

**Arquitetura:** a descodificação continua em `VideoDecoder` (thread própria), mas em vez de um buffer BGRA entrega um `VideoFrame` que **segura o `AVFrame` do FFmpeg** (sem cópia) e diz se é BGRA (caminho de reserva), planar (software) ou D3D11 (hardware). O `Renderer` converte para a textura BGRA da cue **com um shader** (`kVideoConvertShader`), por isso `drawLayer`, crossfades, efeitos e saídas **não mudam**. A lógica pura (formatos de píxel, matriz de cor, escolha do caminho, vigilância, orçamento de pré-carregamento) vive no núcleo portátil e é testada em tabelas; o que usa D3D11 e FFmpeg é testado numa biblioteca nova `smartplayer_playback`.

**Tecnologias:** C++20, MSVC `/W4` (zero avisos), CMake+Ninja, FFmpeg n9.0.2 partilhado, D3D11 + HLSL (`d3dcompiler`), FFmpeg `d3d11va`.

**Spec:** `docs/superpowers/specs/2026-11-23-codecs-playout-design.md` (aprovado). Esta fase cobre as secções 3 (caminhos S e H, cor no shader, plano B, vigilância), 6 (pré-carregamento e orçamento) e as alterações de estado da 8. O caminho G (HAP) é a fase C.

## Restrições globais

- Núcleo (`src/core`) sem Windows nem Qt, testado em `tests/core_tests.cpp` (macro `CHECK`, funções `testXxx()` chamadas no `main`), namespace `smartplayer`. Nenhuma exceção sai de módulo nenhum.
- Nada bloqueia o render loop: abrir, descodificar e destruir acontecem nas threads dos descodificadores e no `reaper` (`VideoDecoder::retireAsync`). O render loop só faz cópias e passes de GPU curtos.
- **Nunca parar o show por falha de hardware de vídeo:** o hardware que falha (ao abrir ou a meio) reabre em software no tempo em que ia; o ecrã mantém o último frame.
- Texto novo visível em português e inglês (`tr()` + `smartplayer_studio_pt_PT.ts`) só se houver interface; esta fase mexe no motor e na API (em inglês), por isso não deve haver texto novo no Studio.
- API só com alterações **aditivas** (`docs/API.md`); o módulo Companion e os seus testes (`node --test`, 15) não mudam.
- **Não há passos de commit:** o utilizador só faz commits quando os pede, e nunca com co-autores ou frases de ferramentas.
- Build e testes: `cmd /c H:\Tools\bt.cmd` (`BUILD_EXIT`/`TEST_EXIT`; logs em `build\b.log`, `build\ct.log`; ctest esconde o stdout, por isso correr `build\bin\<teste>.exe` diretamente **só dentro de uma shell com o PATH do Qt/FFmpeg**, ou usar `ctest -V`). Antes de recompilar: `Get-Process smartplayer* | Stop-Process -Force`.
- **Testes pequenos:** clips minúsculos, tempos e threads limitados, nada de 4K sintético (um teste desses já esgotou recursos neste PC). Os testes de GPU usam um canvas pequeno e correm só no Windows; se não houver dispositivo D3D11, dizem "sem GPU" e saem sem falhar.
- Zero avisos do compilador. Scripts de ajuda em `H:\Tools\` com prefixo `fase_b_` (já houve um script antigo com o mesmo nome a corromper um ficheiro).
- Constantes novas (todas "a validar com medições", em `playback_policy.h`): `kMaxOpenDecoders = 4`, `kMaxPreloadAhead = 2`, `kHwSessionLimit = 4`, `kStallSeconds = 1.0`, `kStallFrames = 20`.

## Chamadas minhas (a rever)

1. **Converter para a textura BGRA da cue com um passe de shader** em vez de mudar `drawLayer`: a conversão é o único código novo na GPU; as camadas, efeitos, crossfade, saídas e NDI ficam exatamente como estão. Custo: uma textura BGRA por cue (como hoje) e um passe extra por frame novo.
2. **O `VideoFrame` segura o `AVFrame` (contagem de referências), sem cópia.** Poupa a memcpy de frames grandes na thread do descodificador. Custo: a fila de 3 frames segura 3 frames do FFmpeg (o `thread_count=0` pede buffers extra ao descodificador, o que funciona).
3. **Mudança visível, para melhor: a cor passa a ser BT.709 nas fontes HD.** O código de hoje chama `sws_scale` sem indicar a matriz, por isso o swscale usa BT.601 para tudo. A regra do spec (etiqueta do ficheiro; sem etiqueta, 709 a partir de 720 linhas, 601 abaixo; intervalo `limited`/`full` da etiqueta) corrige isto. Os testes comparam com o swscale **configurado com a mesma matriz** (`sws_setColorspaceDetails`), nunca com o comportamento antigo.
4. **Perfil da máquina só como pista:** o motor lê `machine_profile.json` se existir (feito pelo "Check file" do Studio) para saltar o hardware em perfis/tamanhos que a placa disse não fazer. Sem perfil ou com perfil velho, tenta o hardware na mesma: o plano B automático cobre o resto. Assim a Fase B não depende de o operador ter corrido a verificação.
5. **Hardware só para** H.264, HEVC, VP9 e AV1 em 8 ou 10 bit 4:2:0 (é o que o D3D11VA descodifica); tudo o resto é software, com cor no shader. Sem hardware em `usingSoftwareFallback()` (WARP) nem com o dispositivo perdido.
6. **`currentEngineTiers().hardware` só passa a `true` na última tarefa**, quando o caminho H está verificado; é isso que desliga a nota "(o leitor ainda não os usa)" do "Check file" e deixa o veredito contar com hardware.
7. **Pré-carregamento:** até `kMaxPreloadAhead` cues à frente (a seguinte e a seguinte a essa, respeitando `gotoCue` e a lista em loop), no máximo `kMaxOpenDecoders` descodificadores abertos no total; um salto para uma cue não pré-carregada abre-a a frio, como hoje. O som da cue pré-carregada só entra no `AudioOutput` quando ela começa.

## Foco da revisão (casos que o spec implica mas nenhuma tarefa nomeia)

1. Larguras e alturas ímpares ou não múltiplas de 2/4 (planos de croma arredondados para cima) e `linesize` diferente da largura, em todos os formatos planares (Tarefas 2 e 4).
2. 10, 12 e 16 bit, intervalo `limited` e `full`, alpha reto (ProRes 4444, NotchLC) e `yuvj420p`: o branco, o preto e o cinzento médio têm de dar os valores certos (Tarefas 2 e 4).
3. Hardware: reservatório de frames do descodificador esgotado pela fila (bloqueio), fim de ficheiro com `drain`, seek e loop (repor `flush`), e o frame D3D11 a ser usado depois de a cue ser destruída (Tarefa 5).
4. Pré-carregamento: a cue pré-carregada só pode ser adotada se In/Out/passagens/velocidade/arranque forem iguais; senão abre-se a frio. Editar a cue seguinte ou apagá-la com ela já pré-carregada descarta a cópia (Tarefa 6).
5. Dispositivo D3D11 perdido ou WARP: nunca se tenta hardware; um descodificador que bloqueia não pode bloquear o render loop nem o `retireAsync` (Tarefas 5 e 6).

## Estrutura de ficheiros

- **Criar** `src/core/include/smartplayer/core/pixel_format.h` + `src/core/pixel_format.cpp`: `classifyPixelFormat`, `resolveColor`, `yuvToRgbParams`.
- **Criar** `src/core/include/smartplayer/core/playback_policy.h` + `src/core/playback_policy.cpp`: constantes, `choosePlaybackPath`, `StallWatch`, `planPreload`.
- **Modificar** `src/core/include/smartplayer/core/verdict.h` / `verdict.cpp` (`currentEngineTiers`), `protocol.h` / `protocol.cpp` (campos aditivos de `EngineStatus`), `api_state.cpp`, `src/core/CMakeLists.txt`, `tests/core_tests.cpp`, `docs/API.md`.
- **Modificar** `src/engine/video_decoder.h/.cpp` (`VideoFrame`, caminhos S/H, plano B), `src/engine/renderer.h/.cpp` (conversão, dispositivo com suporte de vídeo e multithread, `uploadFrame`), `src/engine/cue_player.h/.cpp` (vigilância, contadores, pré-carregamento), `src/engine/CMakeLists.txt`.
- **Criar** `src/engine/hw_decode.h/.cpp` (D3D11VA do FFmpeg ligado ao dispositivo do renderer) e `src/engine/video_convert.h/.cpp` (shader e texturas de planos).
- **Criar** `src/playback/CMakeLists.txt` (biblioteca estática `smartplayer_playback` com `renderer`, `video_decoder`, `reaper`, `hw_decode`, `video_convert`; o motor passa a ligar-se a ela) e `tests/playback_tests.cpp` (executável `smartplayer_playback_tests`, só Windows).
- **Modificar** `scripts/make-codec-fixtures.ps1` e `tests/fixtures/` (dois clips novos de 640×360).

---

### Tarefa 1: Biblioteca `smartplayer_playback` e teste de ida e volta no renderer

**Ficheiros:** criar `src/playback/CMakeLists.txt`, `tests/playback_tests.cpp`; modificar `CMakeLists.txt` (raiz), `src/engine/CMakeLists.txt`, `tests/CMakeLists.txt`, `scripts/make-codec-fixtures.ps1`.

**Interfaces:**
- Produz: o alvo `smartplayer_playback` (STATIC; PUBLIC include `src/engine`; PUBLIC `smartplayer_core smartplayer_winutil FFmpeg::avformat FFmpeg::avcodec FFmpeg::avutil FFmpeg::swscale d3d11 dxgi d3dcompiler`) e o executável `smartplayer_playback_tests` (ctest `playback`, `TIMEOUT 120`, DLLs do FFmpeg copiadas como nos outros testes). Os ficheiros do motor continuam onde estão: a biblioteca lista-os por caminho (`../engine/renderer.cpp`, `../engine/video_decoder.cpp`, `../engine/reaper.cpp`).
- Consome: nada novo.

- [ ] **Passo 1: escrever o teste (RED).** Em `tests/playback_tests.cpp` (próprio `CHECK`/`main`, `GpuHarness` que cria um `Renderer` e um canvas 64×64): `testRendererRoundTrip()` faz `upload` de um `VideoFrame` BGRA 64×64 com um gradiente conhecido, `beginCanvas`, `drawLayer` com `LayerProps{}` por omissão, e lê o canvas com `captureCanvas` (repetir `beginCanvas`/`drawLayer`/`captureCanvas` até o `sink` ser chamado, no máximo 8 voltas, porque a cópia é assíncrona). Afirma que os 64×64 píxeis lidos são iguais aos enviados (tolerância 1). Se `Renderer::init` falhar, imprime `sem GPU` e sai com 0.
- [ ] **Passo 2: ver falhar.** `bt.cmd`: falha por o alvo não existir.
- [ ] **Passo 3: criar o alvo** como descrito em Interfaces; o motor liga a `smartplayer_playback` em vez de listar os três ficheiros. Só Windows (`if(WIN32)`).
- [ ] **Passo 4: gerar dois clips novos** no script de fixtures: `h264_hd.mp4` e `hevc_hd.mp4`, 640×360, 10 frames, `testsrc2`, CRF alto (ficam em poucos KB); servem para os testes de hardware (o D3D11VA recusa clips minúsculos). Documentar no script que **nunca** se geram clips grandes.
- [ ] **Passo 5: ver passar** (`bt.cmd`: `BUILD_EXIT=0`, `TEST_EXIT=0`, 4/4 testes) e confirmar que o motor continua a compilar e a arrancar (`t10_start.ps1`, `studio vivo: True`).

---

### Tarefa 2: Formatos de píxel e cor (núcleo, puro)

**Ficheiros:** criar `pixel_format.h/.cpp`; modificar `src/core/CMakeLists.txt`, `tests/core_tests.cpp` (`testPixelFormat`).

**Interfaces (produz):**
```cpp
enum class PlaneLayout { Packed, Planar };           // Packed = BGRA de reserva
struct PixelFormatInfo {
    bool supported = false;       // false = usar o caminho de reserva (sws_scale -> BGRA)
    PlaneLayout layout = PlaneLayout::Packed;
    int planes = 0;               // 1 (Y) .. 4 (YUVA)
    int bitDepth = 8;             // 8, 9, 10, 12, 14 ou 16 (valores nos bits baixos de 16)
    int chromaShiftX = 0, chromaShiftY = 0;  // 4:2:0 = 1,1; 4:2:2 = 1,0; 4:4:4 = 0,0
    bool hasAlpha = false;
    bool rgbPlanar = false;       // gbrp / gbrap: sem matriz de cor
    bool gray = false;
};
PixelFormatInfo classifyPixelFormat(const std::string& ffmpegName);
enum class YuvMatrix { Bt601, Bt709, Bt2020 };
struct ColorParams { YuvMatrix matrix = YuvMatrix::Bt709; bool fullRange = false; };
ColorParams resolveColor(const std::string& colorSpace, const std::string& colorRange, int height, bool jpegRange);
struct YuvToRgb { float m[3][3]; float offset[3]; float yScale, yBias, cScale, cBias; };
YuvToRgb yuvToRgbParams(const ColorParams&, int bitDepth);
```
Regras: `yuv420p`, `yuv422p`, `yuv444p`, `yuvj420p/422p/444p` (`jpegRange=true`), `yuva420p/422p/444p`, os `…p9/10/12/16le`, `gray`, `gray10le`, `gray12le`, `gbrp`, `gbrap`, `gbrp10le`, `gbrap12le` ⇒ `supported`; NV12/P010 são do caminho H e ficam `supported=false` aqui. Big-endian, RGB/BGR empacotado, paleta e o resto ⇒ `supported=false`. `resolveColor`: nomes FFmpeg `bt709`, `smpte170m`, `bt470bg`, `bt2020nc`/`bt2020_ncl`; `tv`/`limited` e `pc`/`full`; sem etiqueta, 709 a partir de 720 linhas e 601 abaixo; `jpegRange` força `fullRange`.

- [ ] **Passo 1: escrever `testPixelFormat` (RED).** Tabela de nomes (todos os acima, mais `yuv420p10be`, `bgra`, `pal8`, `nv12`, `""`, `"lixo"`) com camadas, planos, bits e croma esperados; `resolveColor` com os 9 casos (etiqueta, sem etiqueta a 576/720/1080, `jpegRange`); `yuvToRgbParams`: para cada matriz e `bitDepth` em {8,10,12,16}, aplicar a matriz em `double` ao **preto** (Y no mínimo do intervalo), **branco** e **cinzento médio** (limited e full) e afirmar RGB = 0, 1, 0,5 com erro < 0,002; vermelho puro BT.709 limited (Y=63, Cb=102, Cr=240 em 8 bit) dá R > 0,98, G < 0,02, B < 0,02.
- [ ] **Passo 2: ver falhar** (`bt.cmd`: não compila).
- [ ] **Passo 3: implementar** as três funções com os coeficientes oficiais (Kr/Kb: 601 = 0,299/0,114; 709 = 0,2126/0,0722; 2020 = 0,2627/0,0593). Sem exceções, sem estado global.
- [ ] **Passo 4: ver passar** (`bt.cmd`, 0 avisos, 3/3 hoje + o novo).

---

### Tarefa 3: Política de reprodução (núcleo, pura)

**Ficheiros:** criar `playback_policy.h/.cpp`; modificar `src/core/CMakeLists.txt`, `tests/core_tests.cpp` (`testPlaybackPolicy`).

**Interfaces (produz):**
```cpp
inline constexpr int kMaxOpenDecoders = 4, kMaxPreloadAhead = 2, kHwSessionLimit = 4, kStallFrames = 20;
inline constexpr double kStallSeconds = 1.0;

struct PathChoice { Tier tier = Tier::Software; bool tryHardware = false; std::string why; };
// `profile` pode ser vazio (hwProbeOk=false e sem lista): nesse caso tenta-se o hardware mesmo assim.
PathChoice choosePlaybackPath(const MachineProfile& profile, bool haveProfile, const MediaFileInfo& info,
                              bool softwareRenderer, bool deviceLost, int hwSessionsInUse);

class StallWatch {                       // devolve true UMA vez por bloqueio
public:
    bool update(double nowSec, bool shouldBePlaying, bool gotNewFrame, double frameDurSec);
    void reset();
};

struct PreloadCandidate { int cueIndex; bool alreadyOpen; };
// `order`: o que vem a seguir, por ordem (já resolvido com gotoCue/loop); `openNow`: descodificadores abertos
// pelo slot atual e pelo anterior. Devolve os índices a pré-carregar e os a descartar.
struct PreloadPlan { std::vector<int> open; std::vector<int> drop; };
PreloadPlan planPreload(const std::vector<int>& order, const std::vector<int>& readyNow, int slotsInUse);
```
Regras: hardware só para `h264|hevc|vp9|av1`, 8 ou 10 bit, 4:2:0 (croma vazio conta como 4:2:0), sem WARP, sem dispositivo perdido, `hwSessionsInUse < kHwSessionLimit`; com perfil válido (`hwProbeOk`) só se `hwCovers` (nova função partilhada com o veredito: **mover** `hwCovers` de `verdict.cpp` para `playback_policy.h` e usá-la nos dois sítios); com perfil que falhou (`haveProfile && !hwProbeOk`) ⇒ software (`why="sondagem de hardware falhou"`). `StallWatch`: só conta enquanto `shouldBePlaying`; dispara quando passou `max(kStallSeconds, kStallFrames*frameDur)` sem frame novo; depois de disparar só volta a disparar após `reset()`. `planPreload`: abre no máximo `kMaxPreloadAhead` índices distintos de `order` e nunca deixa `slotsInUse + open + já prontos` acima de `kMaxOpenDecoders`; descarta os prontos que já não estão nos primeiros `kMaxPreloadAhead` de `order`; ignora índices repetidos e negativos.

- [ ] **Passo 1: escrever `testPlaybackPolicy` (RED).** Tabela de `choosePlaybackPath` (cada regra acima, incluindo perfil vazio ⇒ tenta; 10 bit 4:2:2 ⇒ software; WARP; sessões esgotadas); `StallWatch` com um relógio simulado (sem frame 0,5 s ⇒ não; 1,01 s ⇒ sim; continua sem frame ⇒ não repete; `reset` e novo bloqueio ⇒ sim; pausado ⇒ nunca; fps baixo 5 fps ⇒ limite 4 s); `planPreload` (lista vazia, 1 elemento, repetidos, loop `[0,0,1]`, orçamento a 3 slots, descarte quando a ordem muda).
- [ ] **Passo 2: ver falhar.**
- [ ] **Passo 3: implementar** (inclui mover `hwCovers`; o teste do veredito da Fase A não pode mudar de resultado).
- [ ] **Passo 4: ver passar** (`bt.cmd`).

---

### Tarefa 4: Caminho S sem `sws_scale` (cor no shader)

**Ficheiros:** modificar `video_decoder.h/.cpp`, `renderer.h/.cpp`; criar `video_convert.h/.cpp`; modificar `tests/playback_tests.cpp`.

**Interfaces:**
- Consome: `classifyPixelFormat`, `resolveColor`, `yuvToRgbParams` (Tarefa 2).
- Produz:
```cpp
struct VideoFrame {
    enum class Kind { Bgra, Planar, D3d11 };
    Kind kind = Kind::Bgra;
    std::vector<std::uint8_t> bgra;            // Kind::Bgra (caminho de reserva, como hoje)
    std::shared_ptr<void> holder;              // segura o AVFrame (Planar/D3d11)
    const std::uint8_t* plane[4] = {};         // Planar: início de cada plano
    int stride[4] = {};
    PixelFormatInfo format;                    // Planar
    ColorParams color;
    void* d3dTexture = nullptr; unsigned d3dIndex = 0; // D3d11 (Tarefa 5)
    int width = 0, height = 0;
    double time = 0.0;
};
bool Renderer::uploadFrame(GpuTexture& tex, const VideoFrame& frame);   // substitui upload() nos chamadores
```
`Renderer::upload(GpuTexture&, const VideoFrame&)` passa a tratar só `Kind::Bgra`; `uploadFrame` despacha por `kind`. Para `Planar`: cria (e reutiliza) texturas de plano `R8_UNORM` ou `R16_UNORM` (planos 0 e 3 à resolução total, 1 e 2 com o croma), carrega-as por `Map(WRITE_DISCARD)` respeitando `stride`, e desenha um triângulo de ecrã inteiro com `kVideoConvertShader` para a `GpuTexture` (agora `BIND_RENDER_TARGET | BIND_SHADER_RESOURCE`, `DEFAULT`). O shader aplica `YuvToRgb` (constantes num cbuffer), repõe os valores de 9–16 bit (`scale = 65535 / (2^bits − 1)`), usa o alpha do plano 3 (ou 1,0), e para `rgbPlanar` ordena G,B,R sem matriz. Amostragem `POINT` nos planos de croma com coordenadas por píxel (sem esborratar bordas ímpares).

- [ ] **Passo 1: escrever os testes (RED)** em `playback_tests.cpp`: `testPlanarMatchesReference()`: para cada fixture suportada em software (`h264.mp4`, `hevc.mp4`, `prores422.mov`, `prores4444_alpha.mov`, `dnxhr.mov`, `mjpeg.mov`, `vp9.webm`, `av1.mp4`, `h264_hd.mp4`), abrir com `VideoDecoder` (modo software forçado), pegar no 1.º frame, passá-lo por `uploadFrame` e ler o canvas (como na Tarefa 1); a referência é o **mesmo frame** convertido com `sws_scale` depois de `sws_setColorspaceDetails` com a matriz/intervalo de `resolveColor`. Afirma erro médio absoluto ≤ 2/255 por canal e 99,9 % dos píxeis com erro ≤ 8/255 em RGB, e **alpha** exato ±2 no ProRes 4444. Mais: `testOddSizes()` (um `VideoFrame` planar montado à mão: 63×37, 4:2:0, `stride` maior que a largura, valores conhecidos) e `testFallbackFormats()` (um frame `bgra` e um `pal8` seguem pelo caminho de reserva sem falhar). Os clips em que o descodificador do FFmpeg não existir nesta build ficam como "sem amostra", não como passagem.
- [ ] **Passo 2: ver falhar.**
- [ ] **Passo 3: implementar** `VideoFrame` novo, a emissão no `VideoDecoder` (planar quando `classifyPixelFormat(...).supported`, senão `sws_scale` para BGRA como hoje; `AVFrame` clonado com `av_frame_clone` e guardado em `holder`; limites de tamanho como hoje), `Renderer::uploadFrame` e o shader. Atualizar `CuePlayer` para chamar `uploadFrame`.
- [ ] **Passo 4: ver passar** (`bt.cmd`, 0 avisos) e confirmar à mão no motor real que um MP4 H.264 e um MOV ProRes 4444 aparecem com a cor certa (lançar com `t10_start.ps1`, tocar uma cue pela API, ler `GET /api/v1/state`; capturar o preview com o próprio Studio).

---

### Tarefa 5: Caminho H (D3D11VA) e plano B

**Ficheiros:** criar `hw_decode.h/.cpp`; modificar `video_decoder.h/.cpp`, `renderer.h/.cpp`, `video_convert.cpp`, `tests/playback_tests.cpp`.

**Interfaces:**
- Consome: `choosePlaybackPath` (Tarefa 3); `VideoFrame::Kind::D3d11` (Tarefa 4).
- Produz:
```cpp
enum class DecodeMode { Auto, SoftwareOnly };
// `ID3D11Device*` do renderer. Quem decide `Auto` ou `SoftwareOnly` é o CuePlayer, com
// `choosePlaybackPath`, contando ele próprio os slots que estão em hardware.
VideoDecoder(std::string utf8Path, DecodeRange range, double startTime,
             DecodeMode mode = DecodeMode::Auto, ID3D11Device* device = nullptr);
enum class DecodePath { Software, Hardware };
DecodePath VideoDecoder::path() const;
bool VideoDecoder::fellBackToSoftware() const;     // o hardware falhou e passou a software
std::string VideoDecoder::pixelFormatName() const; // para o estado da API
```
O `Renderer` cria o dispositivo com `D3D11_CREATE_DEVICE_VIDEO_SUPPORT` e liga `ID3D10Multithread::SetMultithreadProtected(TRUE)`; se a criação com suporte de vídeo falhar, tenta sem ele e `hardwareDecodeAvailable()` devolve `false`. `hw_decode` cria o `AVHWDeviceContext` D3D11VA **sobre esse dispositivo** (`AVD3D11VADeviceContext.device`, com `lock/unlock` do contexto) e escolhe `AV_PIX_FMT_D3D11` no `get_format`, com `extra_hw_frames = kMaxQueuedFrames + 4` para a fila nunca esgotar o reservatório. O frame D3D11 chega como textura em matriz (`data[0]`) + índice (`data[1]`); `uploadFrame` copia essa fatia (`CopySubresourceRegion`) para uma textura NV12/P010 própria da cue e converte com o mesmo shader (planos Y `R8/R16` e UV `R8G8/R16G16` via SRVs do formato). Plano B: se `avcodec_open2`/`get_format` falharem, ou se o descodificador devolver erro de hardware (`AVERROR_EXTERNAL`) a meio, o `VideoDecoder` fecha o contexto de hardware, reabre em software **no tempo do último frame emitido** e marca `fellBackToSoftware()`; regista no log uma linha `hardware decode failed: ... , a usar software`.

- [ ] **Passo 1: escrever os testes (RED).** `testHardwareMatchesSoftware()`: com `h264_hd.mp4` e `hevc_hd.mp4`, o 1.º frame por hardware (`DecodeMode::Auto`) e por software (`SoftwareOnly`), os dois passados por `uploadFrame` e lidos do canvas, diferem ≤ 2/255 em média e ≤ 8/255 em 99,9 % dos píxeis; afirma `path()==Hardware` **quando** `hardwareDecodeAvailable()` (senão imprime "sem hardware" e salta, sem passar em falso). `testHardwareFallback()`: uma variável de ambiente só de testes `SMARTPLAYER_TEST_FORCE_HW_FAIL=1` faz o `get_format` recusar o hardware; o 1.º frame sai por software, `fellBackToSoftware()==true`, e a imagem é igual à do software. `testHardwareStream()`: descodificar os 10 frames do `h264_hd.mp4` por hardware, **dar a volta** (`passes=3`, exercita seek/flush) e `drained()` no fim, sem erro e sem bloquear (limite de 10 s). `testBrokenFile()`: um MP4 truncado por hardware acaba em `State::Error` sem bloquear.
- [ ] **Passo 2: ver falhar.**
- [ ] **Passo 3: implementar.** A fila guarda frames D3D11 enquanto estão na fila; **`recycle`/descarte têm de largar a referência já**, para o reservatório não esgotar. O descodificador nunca toca no contexto de imediato do renderer: só o render loop copia/converte.
- [ ] **Passo 4: ver passar** (`bt.cmd`, 0 avisos) e, à mão, tocar um H.264 e um HEVC reais curtos no motor (`t10_start.ps1`) e confirmar no log `GPU:`/`hardware decode` e no uso de CPU que baixou (Gestor de Tarefas ou `Get-Counter`), sem correr nada de 4K sintético.

---

### Tarefa 6: Vigilância, contadores e pré-carregamento no `CuePlayer`

**Ficheiros:** modificar `cue_player.h/.cpp`, `video_decoder.h/.cpp`, `engine_app.cpp`; modificar `tests/playback_tests.cpp`.

**Interfaces:**
- Consome: `StallWatch`, `planPreload`, `choosePlaybackPath` (Tarefa 3); `DecodeMode`, `fellBackToSoftware` (Tarefa 5).
- Produz:
```cpp
struct PlaybackStats {                       // por slot, lido por fillStatus
    std::string path;                        // "software" | "hardware"
    std::string pixelFormat;
    long long framesLate = 0, framesDropped = 0;
    double decodeMsAvg = 0, decodeMsWorst = 0;     // pior das últimas 100 amostras
    bool fellBack = false, stalled = false;
};
void CuePlayer::setPreloadOrder(const std::vector<std::pair<int, Cue>>& next); // chamado pelo motor
```
`VideoDecoder` passa a medir o tempo de descodificação de cada frame (`steady_clock`) e a contar frames descartados por atraso (os que `takeFrameFor` salta). O `CuePlayer` usa um `StallWatch` por slot: quando dispara, regista, reabre **uma vez** o `VideoDecoder` em `SoftwareOnly` no tempo atual (`seekCueTime`-like, mantendo a textura, ou seja o último frame fica no ecrã) e marca `stalled`/`fellBack`; segundo bloqueio na mesma cue: só regista (nunca repete em ciclo). **Pré-carregamento:** o motor chama `setPreloadOrder` com a seguinte e a seguinte a essa (`Project::nextCue` duas vezes, sem repetir a que está no ar); `CuePlayer` mantém `std::vector<Slot> ready_` abertos e parados no 1.º frame (descodificador de vídeo e de áudio criados; o som só vai ao `AudioOutput` ao adotar). `start()` adota o slot pronto se `cue.id` coincidir e **In, Out, passagens, velocidade e tempo de arranque** forem iguais (senão descarta-o e abre a frio); `updateCue`/`setPreloadOrder` com a cue alterada ou removida descartam a cópia.

- [ ] **Passo 1: escrever os testes (RED).** Como o `CuePlayer` precisa de `AudioOutput` (WASAPI), os testes de integração dele ficam na verificação à mão (Passo 5); aqui testa-se o que é testável sem som: `testDecoderStats()` (a medição de tempo e a contagem de descartados num clip de 10 frames: `decodeMsAvg > 0`, `framesDropped` sobe quando se pede um `mediaTime` muito à frente), `testPreloadedDecoderHasFrameAtOnce()` (abrir um `VideoDecoder` parado, esperar até 3 s por `takeOldest()` e afirmar que o 1.º frame existe **antes** de qualquer `start`; é o ganho do pré-carregamento) e `testBusyDecoderIsRetiredFast()` (um `VideoDecoder` em plena descodificação, clip de 10 frames em loop infinito, é entregue a `retireAsync` e a chamada volta em < 50 ms; o destrutor real corre no `reaper`). A lógica de adoção e de descarte fica numa função pura `adoptDecision(readyCue, wantedCue, readyStart, wantedStart)` no núcleo (`playback_policy.h`) com a sua tabela de testes em `testPlaybackPolicy`.
- [ ] **Passo 2: ver falhar.**
- [ ] **Passo 3: implementar.**
- [ ] **Passo 4: ver passar** (`bt.cmd`).
- [ ] **Passo 5: verificação à mão no motor real** (com `SMARTPLAYER_SIMULATE_DISPLAYS=1` se for preciso): um show de 3 cues curtas pela API; com o pré-carregamento o GO da cue 2 mostra o 1.º frame no mesmo ciclo (estado `playing` na 1.ª leitura depois do GO); forçar o plano B com `SMARTPLAYER_TEST_FORCE_HW_FAIL=1` e ver no log; apagar a cue seguinte com ela pré-carregada e tocar a seguinte sem erro.

---

### Tarefa 7: Estado do motor e API (aditivo)

**Ficheiros:** modificar `protocol.h/.cpp`, `api_state.cpp`, `engine/cue_player.cpp` (`fillStatus`), `docs/API.md`, `tests/core_tests.cpp`.

**Interfaces (produz):** `EngineStatus` ganha `std::string playPath` (`"software"|"hardware"|""`), `std::string pixelFormat`, `long long framesLate`, `long long framesDropped`, `double decodeMsAvg`, `double decodeMsWorst`, `bool fellBack`, `bool stalled`. JSON do motor (`protocol.cpp`) e `apiStateJson` acrescentam um objeto `cue.playback` **só quando há cue no ar**: `{"path":"hardware","pixelFormat":"nv12","framesLate":0,"framesDropped":0,"decodeMsAvg":1.2,"decodeMsWorst":3.4,"fellBack":false,"stalled":false}`. Clientes antigos ignoram-no; mensagens sem estes campos continuam a ler-se (valores por omissão).

- [ ] **Passo 1: escrever os testes (RED).** Em `testProtocol`/`testApiState`: ida e volta de `EngineStatus` com os campos novos; uma linha **antiga** (sem os campos) lê-se com os valores por omissão; `apiStateJson` com cue no ar contém `cue.playback.path`; sem cue no ar **não** tem `playback`; campos de tipo errado não lançam e caem nos valores por omissão.
- [ ] **Passo 2: ver falhar.**
- [ ] **Passo 3: implementar** e documentar em `docs/API.md` (campo a campo, marcado como aditivo da fase B).
- [ ] **Passo 4: ver passar** (`bt.cmd`) e correr `node --test` em `companion-module-smartplayer` (tem de continuar 15/15).

---

### Tarefa 8: Ligar o hardware ao veredito, documentar e verificar tudo

**Ficheiros:** modificar `verdict.cpp` (`currentEngineTiers`), `tests/core_tests.cpp`, `docs/MEDIA.md`, `docs/ARCHITECTURE.md`, `docs/ROADMAP.md`, `docs/FAILURE-MODES.md`.

- [ ] **Passo 1: teste (RED).** `testVerdict`: com `EngineTiers{software=true, hardware=true}` e um perfil que cobre H.264, o veredito de um H.264 tem `tier == Tier::Hardware`; `currentEngineTiers().hardware == true`. (Os testes da Fase A que usam `currentEngineTiers()` por omissão passam a ter de dizer o que querem: onde dependiam de "só software", passam `EngineTiers{}` explícito.)
- [ ] **Passo 2: ver falhar; Passo 3: pôr `hardware=true` em `currentEngineTiers()`; Passo 4: ver passar.**
- [ ] **Passo 5: documentação.** `MEDIA.md` (caminhos S e H, cor no shader, mudança de BT.601 para a matriz certa, plano B, vigilância, pré-carregamento, constantes "a validar"); `ARCHITECTURE.md` (secção nova "Reprodução: caminhos e conversão de cor"); `ROADMAP.md` (marcar descodificação por hardware e pré-carregamento); `FAILURE-MODES.md` com **F52** (o hardware de vídeo falha ao abrir ou a meio: reabre em software no mesmo tempo; verificado com a falha forçada e à mão), **F53** (descodificador bloqueado: o ecrã mantém o último frame, tenta uma vez em software, nunca bloqueia o render loop) e **F54** (pré-carregamento com a cue alterada ou removida: descarta e abre a frio).
- [ ] **Passo 6: verificação final.** `bt.cmd` (0 avisos; todos os testes a passar, incluindo `playback`), `node --test` 15/15, lançar o Studio e o motor (`t10_start.ps1`), tocar à mão um H.264, um HEVC, um ProRes 4444 com alpha e o NotchLC de 16 GB (só a abrir e tocar uns segundos: já se sabe que em software dá 0,47×), confirmar `cue.playback` na API e o "Check file" sem a nota "(o leitor ainda não os usa)".

---

## Verificação da fase

Fecha com: compilação sem avisos, todos os testes (`core`, `ui`, `media`, `playback`) a passar, Companion 15/15, verificação à mão no motor real (cor, hardware, plano B forçado, pré-carregamento, bloqueio simulado) e os modos de falha F52 a F54 escritos. **Não verificado em hardware real:** NVIDIA e Intel (só há a AMD W6800): o D3D11VA é genérico, mas qualquer particularidade de driver só aparece lá; o plano B automático é a rede de segurança.
