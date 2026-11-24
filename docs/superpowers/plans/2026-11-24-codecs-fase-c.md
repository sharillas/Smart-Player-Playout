# Codecs, fase C: HAP direto para a placa gráfica. Plano de implementação

> **Para quem executa:** SUB-SKILL OBRIGATÓRIA: usar superpowers:subagent-driven-development (recomendado) ou superpowers:executing-plans para implementar este plano tarefa a tarefa. Os passos usam caixas (`- [ ]`) para acompanhamento.

**Objetivo:** os ficheiros HAP (HAP, HAP Alpha e HAP Q) deixam de passar pelo descodificador do FFmpeg e pela conversão para RGBA na CPU: o motor lê os blocos DXT/BC comprimidos, só descomprime o Snappy (por chunks, em várias threads) e a placa gráfica descodifica o BC e converte a cor. Se alguma coisa falhar, o pacote cai para o FFmpeg sem parar a cue.

**Arquitetura:** a lógica pura (Snappy, secções e chunks do HAP) vive no núcleo portátil e é testada em tabelas e com ruído aleatório. `HapDecoder` (motor) transforma um pacote em buffers BC na CPU usando um pequeno conjunto de threads. `VideoDecoder` ganha um caminho "direto" que entrega `VideoFrame::Kind::Hap`; `Renderer::uploadFrame` carrega os blocos para texturas BC e um shader converte para a textura BGRA da cue (como na fase B: `drawLayer`, efeitos e saídas não mudam). A prova de correção é comparar a imagem com a que o FFmpeg dá para o mesmo ficheiro.

**Tecnologias:** C++20, MSVC `/W4` (zero avisos), CMake+Ninja, FFmpeg n9.0.2 partilhado (só demux e o plano B), D3D11 + HLSL.

**Âmbito decidido pelo utilizador em 2026-11-24 (prevalece sobre o texto das tarefas abaixo):**
- **HAP Q Alpha fica de fora desta fase**, tal como a validação em NVIDIA e Intel. O que isto muda em cada tarefa: (T2) `parseHapFrame` recusa o tipo `0x0D` (várias imagens) com `ok=false` e "unsupported HAP variant", e `HapTexFormat` só tem `Dxt1`, `Dxt5` e `YcocgDxt5` (sem `Rgtc1`); `HapFrame` tem sempre 1 textura. (T3) `VideoFrame` só leva 1 textura HAP (`hapCount` 0 ou 1), sem BC4 nem segundo `Texture2D`; o shader tem só os modos 0 (BC1/BC3) e 1 (YCoCg); `hapDirectAvailable()` só pede BC1 e BC3; sem os testes de BC4/alpha-extra. (T5) a etiqueta `HapM` não liga o caminho direto. (T6) `choosePlaybackPath` dá `Gpu` só a `hap`, `hap_alpha` e `hap_q`; `isHapPlayable` deixa de incluir `hap_q_alpha`, que segue o caminho normal (FFmpeg em software, com o teste de descodificação real a decidir o veredito) e um teste do núcleo fixa isto. (T7) sem referências a HAP Q Alpha como "verificável só com frames montados à mão": passa a "fora de âmbito".
- Tudo o resto do plano mantém-se.

**Spec:** `docs/superpowers/specs/2026-11-23-codecs-playout-design.md` (aprovado), secção 4 e a linha "Caminho G" da secção 3. Formato do HAP: `https://github.com/Vidvox/hap/blob/master/documentation/HapVideoDRAFT.md`.

## Restrições globais

- Núcleo (`src/core`) sem Windows nem Qt, testado em `tests/core_tests.cpp` (macro `CHECK`, funções `testXxx()` chamadas no `main`), namespace `smartplayer`. O CMake do núcleo lista os ficheiros: acrescentar os `.cpp` novos a `src/core/CMakeLists.txt`.
- Nada bloqueia o render loop: o Snappy e a leitura correm na thread do descodificador e nas suas threads de ajuda; o render loop só faz `UpdateSubresource` e um passe de shader.
- **Nunca parar a cue por causa de um pacote HAP mau:** o pacote que falha passa ao descodificador do FFmpeg (o HAP é intra: cada pacote é um frame completo, por isso a troca é por pacote, sem reabrir e sem mexer no tempo).
- **Nada de texto novo no Studio** (só motor e API, em inglês). API só com alterações **aditivas** (`docs/API.md`); o módulo Companion e os seus testes (`node --test`, 15) não mudam.
- **Não há passos de commit:** o utilizador só faz commits quando os pede, e nunca com co-autores ou frases de ferramentas.
- Build e testes: `cmd /c H:\Tools\bt.cmd` (`BUILD_EXIT`/`TEST_EXIT`; logs em `build\b.log` e `build\ct.log`). Um só alvo: `cmd /c "call H:\Tools\msvc\setup_x64.bat >nul 2>&1 && cd /d H:\Smart-Player\build && C:\Users\smartvideodesktop01\AppData\Roaming\python\Python312\Scripts\ninja.exe <alvo> > b2.log 2>&1"` (alvos `smartplayer_core_tests`, `smartplayer_playback_tests`). Os testes `core` e `playback` podem correr-se diretamente (`build\bin\<alvo>.exe` com `$env:PATH='H:\Smart-Player\build\bin;'+$env:PATH`). **Nunca correr executáveis do Qt (`smartplayer_ui_tests`, Studio) à mão** (mostra um popup de erro do Windows): só por `ctest`. Antes de recompilar: `Get-Process smartplayer* -ErrorAction SilentlyContinue | Stop-Process -Force`.
- **Testes pequenos:** clips minúsculos (64×64), tempos e threads limitados, nada de 4K sintético. Os testes de GPU usam um canvas pequeno, correm só no Windows e, sem dispositivo D3D11, dizem "sem GPU" e saem sem falhar.
- Zero avisos do compilador. Scripts de ajuda em `H:\Tools\` com prefixo `fase_c_`. Edições de ficheiros com `H:\Tools\gp.py` (`edit(rel, [(old, new)])`).
- Constantes novas (todas "a validar com medições", em `src/core/include/smartplayer/core/hap_format.h`): `kHapMaxChunks = 1024`, `kHapMaxDimension = 16384`, `kSnappyMaxLength = 1 GiB`; no motor: `kHapMaxWorkers = 4`, `kHapDirectMaxErrors = 5` (erros seguidos antes de desistir do caminho direto neste ficheiro).

## Chamadas minhas (a rever)

1. **Snappy próprio** (descodificador de ~100 linhas no núcleo) em vez de copiar a libsnappy: sem dependência nova nem licença a gerir, e o fuzz e a comparação com o FFmpeg provam-no. Custo: o código é nosso.
2. **O descodificador HAP não precisa do dispositivo D3D11:** produz blocos BC na CPU e o render loop carrega-os. Por isso o caminho direto liga-se com um parâmetro novo `gpuDirect` do `VideoDecoder` (por omissão `false`) e não com o dispositivo; o `CuePlayer` passa `Renderer::hapDirectAvailable()`.
3. **Converter para a textura BGRA da cue com um passe de shader**, como na fase B. O ganho real está na CPU e na memória da fila de frames (um frame BC1 é 8× mais pequeno que BGRA e BC3 4×), **não** na textura por cue, que continua BGRA como hoje. Não vou prometer mais do que isto.
4. **Plano B por pacote:** se um pacote falha (formato, Snappy, tamanhos), esse pacote vai para o `avcodec` do FFmpeg, que fica aberto sem uso. Depois de `kHapDirectMaxErrors` falhas seguidas, o resto do ficheiro segue pelo FFmpeg (`fellBackToSoftware()`, aviso no log).
5. **Só três variantes:** HAP (BC1), HAP Alpha (BC3) e HAP Q (YCoCg em BC3). HAP Q Alpha (decisão do utilizador, 2026-11-24), HAP R (BC7), HAP HDR (BC6) e alpha-only não usam o caminho direto; HAP R, HDR e alpha-only continuam como o veredito de hoje (não suportados), nunca se toca mal.
6. **Diferença visível possível:** a placa descodifica BC1/BC3 com arredondamentos ligeiramente diferentes dos do FFmpeg (±1 a 2 níveis). Documenta-se; os testes medem-na e não a escondem.
7. **Threads:** um conjunto pequeno por descodificador (`min(4, núcleos/2)`, prioridade abaixo do normal), só usado quando o frame tem 2 ou mais chunks; com 1 chunk descomprime na própria thread.
8. **`currentEngineTiers().gpu` só passa a `true` na tarefa 6**, quando o caminho está verificado.

## Foco da revisão (casos que o spec implica mas nenhuma tarefa nomeia)

1. Dados Snappy mentirosos: tamanho declarado enorme (bomba de descompressão), deslocamento de cópia a zero ou para trás do início, literal que passa o fim (Tarefa 1).
2. Secções e tabelas incoerentes: tamanho a zero com cabeçalho estendido, tabelas de chunks com contagens diferentes, offsets fora do pacote, soma dos chunks diferente do tamanho da textura (Tarefa 2).
3. Dimensões que não são múltiplas de 4: a textura BC é arredondada para cima e só a parte visível se mostra (Tarefa 3).
4. HAP Q Alpha: as duas imagens com dimensões diferentes, ou combinações que o spec não permite (Tarefas 2 e 3).
5. Tempo de vida: descodificador destruído com chunks ainda a correr nas threads de ajuda, frames devolvidos depois de a cue ser destruída, e seek/loop/fim de ficheiro com o caminho direto (Tarefas 4 e 5).

---

### Tarefa 1: Descompressão Snappy no núcleo

**Ficheiros:**
- Criar: `src/core/include/smartplayer/core/snappy.h`, `src/core/snappy.cpp` (acrescentar a `src/core/CMakeLists.txt`)
- Testar: `tests/core_tests.cpp` (`testSnappy`, chamada no `main`)

**Interfaces:**
- Produz:
```cpp
inline constexpr std::size_t kSnappyMaxLength = 1u << 30;
// Lê o comprimento descomprimido (varint no início). false se truncado, com mais de 5 bytes ou > kSnappyMaxLength.
bool snappyUncompressedLength(const std::uint8_t* src, std::size_t size, std::size_t& length);
// false se o fluxo for inválido, o comprimento declarado > dstCapacity ou o fluxo não produzir exatamente o
// comprimento declarado. Nunca lê fora de [src, src+size) nem escreve fora de [dst, dst+dstCapacity).
bool snappyDecompress(const std::uint8_t* src, std::size_t size, std::uint8_t* dst, std::size_t dstCapacity, std::size_t& written);
```

- [ ] **Passo 1: escrever `testSnappy` (RED).** Vetores à mão (bytes exatos): vazio `{0x00}` → 0 bytes; literal `{0x03, 0x08, 'a','b','c'}` → `"abc"`; corrida com cópia sobreposta `{0x08, 0x00,'a', 0x0D,0x01}` (cópia de 1 byte com offset 1, comprimento 7) → `"aaaaaaaa"`; cópia de 2 bytes `{0x08, 0x0C,'a','b','c','d', 0x0E,0x04,0x00}` → `"abcdabcd"`; literal longo de 70 bytes `{0x46, 0xF0, 0x45, ...70 bytes}`; uma cópia com offset de 4 bytes (tag `0x03`) que reproduz 5 bytes. Erros (todos `false`): fluxo truncado a meio de um literal; cópia com offset 0; offset maior do que o já escrito; comprimento declarado `1<<30 + 1`; `dstCapacity` menor que o declarado; fluxo mais curto que o declarado; varint com 6 bytes. Ruído: 20000 buffers pseudo-aleatórios (semente fixa, até 64 bytes) e 5000 mutações de um vetor válido, com 16 bytes de guarda antes e depois do destino: a guarda nunca muda e `written <= dstCapacity`.
- [ ] **Passo 2: ver falhar.** Correr o alvo `smartplayer_core_tests`. Expected: erro de compilação (`snappyDecompress` não declarado).
- [ ] **Passo 3: implementar** as duas funções em `snappy.cpp`. Formato do Snappy: varint de comprimento; depois elementos, com os 2 bits baixos da etiqueta a dizer literal (`0`: comprimento `(tag>>2)+1`, e `60..63` significa 1 a 4 bytes de comprimento a seguir), cópia de 1 byte de offset (`1`: comprimento `4+((tag>>2)&7)`, offset `((tag>>5)<<8)|próximo byte`), cópia de 2 bytes (`2`: comprimento `(tag>>2)+1`, offset little-endian de 2 bytes) ou de 4 bytes (`3`). A cópia faz-se byte a byte (pode sobrepor-se).
- [ ] **Passo 4: ver passar.** Expected: `testSnappy` sem falhas, `smartplayer_core_tests` com 0 falhas.

---

### Tarefa 2: Formato dos frames HAP no núcleo

**Ficheiros:**
- Criar: `src/core/include/smartplayer/core/hap_format.h`, `src/core/hap_format.cpp` (acrescentar a `src/core/CMakeLists.txt`)
- Testar: `tests/core_tests.cpp` (`testHapFormat`)

**Interfaces:**
- Consome: `snappyUncompressedLength`, `snappyDecompress` (Tarefa 1).
- Produz:
```cpp
inline constexpr int kHapMaxChunks = 1024;
inline constexpr int kHapMaxDimension = 16384;
enum class HapTexFormat { Dxt1, Dxt5, YcocgDxt5, Rgtc1 };     // BC1, BC3, BC3 (YCoCg escalado), BC4
enum class HapCompressor { None, Snappy };
struct HapChunk { HapCompressor compressor; std::uint32_t srcOffset, srcSize, dstOffset, dstSize; }; // srcOffset desde o início do pacote
struct HapTexture { HapTexFormat format; std::uint32_t bytes = 0; std::vector<HapChunk> chunks; };    // bytes = tamanho descomprimido
struct HapFrame { std::vector<HapTexture> textures; };         // 1 textura; HAP Q Alpha: YcocgDxt5 + Rgtc1
struct HapParse { bool ok = false; std::string error; HapFrame frame; };
// Bytes de uma textura BC com as dimensões arredondadas para cima a múltiplos de 4: BC1 e BC4 a 8 bytes por bloco 4x4, BC3 a 16.
std::size_t hapTextureBytes(HapTexFormat format, int width, int height);
// `width`/`height` são as dimensões do vídeo (visíveis). Nunca lança; `ok=false` traz uma frase em inglês curta.
HapParse parseHapFrame(const std::uint8_t* packet, std::size_t size, int width, int height);
// Descomprime o chunk `chunk` de `tex` para dst + chunk.dstOffset. false se o chunk estiver fora do pacote ou do destino.
bool hapDecodeChunk(const std::uint8_t* packet, std::size_t size, const HapTexture& tex, std::size_t chunk, std::uint8_t* dst, std::size_t dstBytes);
```
Regras (do spec da Vidvox, confirmadas com o `hap.h` do FFmpeg): cabeçalho de secção de 4 bytes (tamanho em 3 bytes little-endian + tipo) ou de 8 (quando os 3 primeiros são zero, o tamanho vem nos bytes 5 a 8); nibble alto do tipo `A_` sem compressão, `B_` Snappy, `C_` "ver instruções de descodificação"; nibble baixo `B` = BC1, `E` = BC3, `F` = YCoCg BC3, `1` = BC4; `0x0D` = várias imagens (uma, ou YCoCg + BC4 com as mesmas dimensões). Instruções (tipo `0x01`, seguido logo dos dados): tabela de compressores `0x02` (um byte por chunk, `0x0A` sem compressão, `0x0B` Snappy), tabela de tamanhos `0x03` (4 bytes little-endian por chunk), tabela de offsets `0x04` (opcional; sem ela os chunks são seguidos). `0x02` exige `0x03`, todas com a mesma contagem. Os nibbles baixos de BC7 e BC6 dão `ok=false` com "unsupported HAP variant".

- [ ] **Passo 1: escrever `testHapFormat` (RED).** Ajudantes no teste: um construtor de secções (cabeçalho de 4 ou 8 bytes) e um "codificador" Snappy só de literais. Casos válidos: `A_`+BC1 de 64×64 (`hapTextureBytes == 2048`); `B_`+BC3 (`4096`); `C_` com 4 chunks Snappy, com e sem tabela de offsets (o resultado é igual, `dstOffset` cumulativos); `C_` com compressores mistos (um chunk sem compressão); cabeçalho estendido de 8 bytes; `0x0D` com YcocgDxt5 + Rgtc1 de 64×64 (2 texturas, `bytes` 4096 e 2048); `hapTextureBytes(Dxt1, 62, 46) == 8*16*12` (arredonda para 64×48). Inválidos (cada um `ok=false` e `error` não vazio): pacote vazio; secção maior que o pacote; tamanho zero sem cabeçalho estendido; tabela `0x02` sem `0x03`; contagens diferentes; mais de `kHapMaxChunks`; offset de chunk fora do pacote; soma dos `dstSize` diferente de `bytes`; Snappy cujo comprimento declarado ≠ o esperado; `0x0D` com dimensões incoerentes ou combinação não permitida (BC4 + BC4); nibble de BC7. Ida e volta: para cada válido, `hapDecodeChunk` em todos os chunks reproduz a textura original. Ruído: 20000 pacotes aleatórios e 5000 mutações de válidos; quando `ok`, todos os intervalos `src` estão dentro do pacote e `sum(dstSize) == bytes`.
- [ ] **Passo 2: ver falhar.** Alvo `smartplayer_core_tests`. Expected: erro de compilação (`parseHapFrame` não declarado).
- [ ] **Passo 3: implementar** `hap_format.cpp`. Contas de tamanhos em 64 bits com verificação de excesso; nunca confiar num tamanho antes de o comparar com o que resta do pacote.
- [ ] **Passo 4: ver passar** (`bt.cmd` fica para o fim da tarefa 3). Expected: `smartplayer_core_tests` com 0 falhas.

---

### Tarefa 3: Texturas BC e shader HAP no renderer

**Ficheiros:**
- Modificar: `src/engine/video_decoder.h` (campos novos no `VideoFrame`), `src/engine/video_convert.h/.cpp`, `src/engine/renderer.h/.cpp`
- Testar: `tests/playback_tests.cpp` (`testHapSolidColours`, `testHapVisibleSize`)

**Interfaces:**
- Consome: `HapTexFormat` (Tarefa 2).
- Produz:
```cpp
// VideoFrame: enum class Kind { Bgra, Planar, D3d11, Hap };
HapTexFormat hapFormat[2]; int hapCount = 0;           // Kind::Hap: 1 textura, ou 2 (YCoCg + alpha BC4)
std::vector<std::uint8_t> hap[2];                      // blocos BC, com as dimensões arredondadas a múltiplos de 4
// width/height = dimensões visíveis
bool VideoConvert::convertHap(const VideoFrame& frame, ID3D11RenderTargetView* target);  // mesmas regras de estado que convertPlanar
bool Renderer::hapDirectAvailable() const;  // dispositivo real (não WARP) que cria e amostra BC1, BC3 e BC4
```
`uploadFrame` aceita `Kind::Hap` (alvo BGRA do tamanho **visível**). O shader (`kHapConvertShader`): modo 0 devolve `float4(rgb, a)` do BC amostrado (BC1 dá alpha 1); modo 1 (YCoCg, HAP Q) calcula `s = z*(255/8)+1`, `Co = (x-0.50196)/s`, `Cg = (y-0.50196)/s`, `Y = w`, `rgb = (Y+Co-Cg, Y+Cg, Y-Co-Cg)` e alpha 1, ou o `.r` da segunda textura BC4 quando existe. UV com escala visível/arredondado (como o `hwp` da fase B), com amostragem por ponto e *clamp*. Texturas BC (`DXGI_FORMAT_BC1/BC3/BC4_UNORM`) recriadas só quando o tamanho ou o formato mudam, carregadas com `UpdateSubresource` (`rowPitch = blocos por linha * bytes do bloco`).

- [ ] **Passo 1: escrever os testes (RED).** `testHapSolidColours` (canvas 64×48, sem ficheiros): blocos sintéticos montados no teste. BC1 de uma só cor (`color0 = color1` = RGB565 com r5=25, g6=25, b5=6; índices 0): saída ≈ (206, 101, 49), alpha 255, tolerância 2. BC3 com alpha: bloco de alpha `a0=a1=128` + o mesmo bloco de cor: alpha 128 ±1. YCoCg: o teste converte (206,101,49) para YCoCg com a transformada direta (`Co=(R-B)/2+128`, `Cg=(-R+2G-B)/4+128`, `Y=(R+2G+B)/4`, escala 1) e põe-nos em R, G, A de um BC3 de uma só cor: saída (206,101,49) ±3. HAP Q Alpha: o mesmo mais um BC4 de uma só cor `a0=a1=64`: alpha 64 ±1. `testHapVisibleSize`: textura codificada 64×48 e visível 62×46, cada coluna de blocos com a sua cor sólida (16 cores diferentes): o píxel 0 tem a cor do bloco 0 e o píxel 61 a do bloco 15 (não esticada), sem diferença maior que 2; um frame com `hapCount=0` ou buffers curtos devolve `false` sem estragar o estado (o `uploadFrame` seguinte com um frame bom funciona).
- [ ] **Passo 2: ver falhar.** Alvo `smartplayer_playback_tests`. Expected: erro de compilação (`VideoFrame::Kind::Hap` não existe).
- [ ] **Passo 3: implementar** `convertHap`, o shader, `hapDirectAvailable()` (`CheckFormatSupport` com `D3D11_FORMAT_SUPPORT_TEXTURE2D | D3D11_FORMAT_SUPPORT_SHADER_SAMPLE`; falso em WARP) e a rota em `uploadFrame`. Um dispositivo perdido faz o `uploadFrame` devolver `false` como já acontece (F10); não há tratamento novo.
- [ ] **Passo 4: ver passar.** Expected: `smartplayer_playback_tests` com 0 falhas e 0 avisos.

---

### Tarefa 4: `HapDecoder` (pacote → blocos BC) e fixtures

**Ficheiros:**
- Criar: `src/engine/hap_decoder.h`, `src/engine/hap_decoder.cpp` (acrescentar a `src/playback/CMakeLists.txt`)
- Modificar: `scripts/make-codec-fixtures.ps1`
- Testar: `tests/playback_tests.cpp` (`testHapDecoderFixtures`, `testHapDecoderThreadsIdentical`, `testHapDecoderRejects`)

**Interfaces:**
- Consome: `parseHapFrame`, `hapDecodeChunk`, `HapTexture` (Tarefa 2); `VideoFrame::Kind::Hap` (Tarefa 3).
- Produz:
```cpp
inline constexpr int kHapMaxWorkers = 4;
class HapDecoder {
public:
    explicit HapDecoder(int workers);          // workers <= 1: tudo na thread de quem chama; senão min(workers, kHapMaxWorkers) threads com prioridade abaixo do normal
    ~HapDecoder();                             // espera que acabem os chunks em curso e junta as threads
    // Enche out.hapFormat/hapCount/hap[] (reaproveita os buffers já alocados em `out`). false com `error` se o pacote for inválido
    // ou for uma variante que não tocamos direto. Só usa as threads com 2 ou mais chunks.
    bool decode(const std::uint8_t* packet, std::size_t size, int width, int height, VideoFrame& out, std::string* error);
};
```

- [ ] **Passo 1: fixtures.** Em `scripts/make-codec-fixtures.ps1` acrescentar `hap_chunks.mov` (`-c:v hap -format hap_alpha -chunks 4 -compressor snappy`) e `hap_none.mov` (`-c:v hap -format hap -compressor none`), com o mesmo `$tiny` dos outros, e juntá-los à lista final do script. Gerar só estes dois com comandos `ffmpeg` diretos (não reexecutar o script todo). Se a build do FFmpeg não aceitar as opções, ledger com o que se fez em vez disso. Expected: dois ficheiros em `tests/fixtures/`, com menos de 50 KB cada.
- [ ] **Passo 2: escrever os testes (RED).** Ajudante de teste: ler os pacotes de um ficheiro com `libavformat` (só o fluxo de vídeo). `testHapDecoderFixtures`: para `hap.mov`, `hap_alpha.mov`, `hap_q.mov`, `hap_chunks.mov`, `hap_none.mov`, todos os pacotes descodificam; `hapFormat[0]` é `Dxt1`, `Dxt5`, `YcocgDxt5`, `Dxt5`, `Dxt1` respetivamente; `hap[0].size() == hapTextureBytes(...)` para 64×64. `testHapDecoderThreadsIdentical`: os pacotes de `hap_chunks.mov` com `HapDecoder(1)` e `HapDecoder(4)` dão buffers idênticos byte a byte. `testHapDecoderRejects`: um pacote cortado a metade e um pacote com 200 posições diferentes alteradas (uma de cada vez) nunca estoiram: cada resultado é `false` com `error` ou `true` com o tamanho certo. Um `HapDecoder(4)` destruído logo a seguir a `decode` de um pacote de 4 chunks não bloqueia mais de 200 ms.
- [ ] **Passo 3: ver falhar.** Alvo `smartplayer_playback_tests`. Expected: erro de compilação (`HapDecoder` não declarado).
- [ ] **Passo 4: implementar** `hap_decoder.cpp`: `parseHapFrame`, buffers com `hapTextureBytes`, e `hapDecodeChunk` repartido pelas threads (um contador atómico de chunks por tratar, cada thread vai buscar o seguinte; quem chama também trabalha e espera pelo fim).
- [ ] **Passo 5: ver passar.** Expected: `smartplayer_playback_tests` com 0 falhas e 0 avisos.

---

### Tarefa 5: Caminho direto no `VideoDecoder`

**Ficheiros:**
- Modificar: `src/engine/video_decoder.h/.cpp`
- Testar: `tests/playback_tests.cpp` (`testHapMatchesFfmpeg`, `testHapStream`, `testHapFallback`, `testHapBrokenFile`, `testHapBusyDecoderRetiredFast`; ajuda: `firstFrameWith` passa a aceitar `gpuDirect`)

**Interfaces:**
- Consome: `HapDecoder` (Tarefa 4), `Kind::Hap` e `uploadFrame` (Tarefa 3).
- Produz:
```cpp
enum class DecodePath { Software, Hardware, Gpu };   // Gpu = HAP direto
// último parâmetro novo, por omissão false: só liga o caminho direto com DecodeMode::Auto
VideoDecoder(std::string utf8Path, DecodeRange range, double startTime, DecodeMode mode = DecodeMode::Auto,
             ID3D11Device* device = nullptr, bool gpuDirect = false);
```
Regras: o caminho direto liga-se se `mode == Auto`, `gpuDirect`, `codec_id == AV_CODEC_ID_HAP` e a etiqueta é `Hap1`, `Hap5`, `HapY` ou `HapM`. O `avcodec` abre na mesma (fica sem uso até ser preciso). Cada pacote HAP vai para `HapDecoder::decode` (workers = `min(4, núcleos/2)`); se falhar, esse pacote segue pelo `avcodec` (mesma lógica de tempos, In/Out, seek e fila: extrair de `emitFrame` o que é comum e deixar só o enchimento do frame diferente). Depois de `kHapDirectMaxErrors` falhas seguidas, o resto do ficheiro vai pelo FFmpeg (`fellBackToSoftware()`, `log::warn` uma vez). `path()` é `Gpu` enquanto o último frame foi direto. As medições (`DecoderStats`) contam o mesmo tempo de trabalho por frame. Os frames `Kind::Hap` reaproveitam os buffers por `recycle`. Variável de ambiente `SMARTPLAYER_TEST_FORCE_HAP_FAIL=1` faz falhar todos os pacotes diretos (só para testar, como a do hardware).

- [ ] **Passo 1: escrever os testes (RED).** `testHapMatchesFfmpeg` (com GPU): para `hap.mov`, `hap_alpha.mov`, `hap_q.mov`, `hap_chunks.mov`, `hap_none.mov`: o 1.º frame com `Auto` e `gpuDirect` tem `path() == Gpu` e `kind == Hap`; renderizado, compara com o 1.º frame de `SoftwareOnly` (FFmpeg → BGRA) incluindo o canal alpha: média ≤ 1,0 e fração de píxeis com diferença > 8 ≤ 0,2 %. Se falhar, **diagnosticar a causa** (matriz YCoCg, ordem dos canais, arredondamento) antes de pensar em afrouxar o limite. `testHapStream`: 3 passagens de `hap_q.mov` por `streamAll` com direto: mesmo número de frames que 3× a referência, `Ended`, `path == Gpu`, `!fellBack`. `testHapFallback`: com `SMARTPLAYER_TEST_FORCE_HAP_FAIL=1` toca o mesmo número de frames, `path == Software`, `fellBackToSoftware()`, e o 1.º frame renderizado ≈ o da referência (média ≤ 0,5). `testHapBrokenFile`: `hap_q.mov` cortado a 1500 bytes acaba em `Error` ou `Ended` em menos de 3 s, sem bloquear. `testHapBusyDecoderRetiredFast`: um `hap_chunks.mov` em loop infinito, com frames a ser lidos durante 300 ms, vai para `retireAsync` e a chamada volta em < 50 ms. Seek: `startTime` a meio de `hap_q.mov` dá um 1.º frame com `time >= startTime - 1 frame`.
- [ ] **Passo 2: ver falhar.** Alvo `smartplayer_playback_tests`. Expected: erro de compilação (`DecodePath::Gpu` não existe).
- [ ] **Passo 3: implementar** como descrito. Com `gpuDirect = false` ou `SoftwareOnly` o comportamento tem de ficar **exatamente** como na fase B (os testes de 228 verificações continuam a passar).
- [ ] **Passo 4: ver passar** (`cmd /c H:\Tools\bt.cmd`). Expected: `BUILD_EXIT=0`, `TEST_EXIT=0`, 0 avisos.

---

### Tarefa 6: Política, estado e veredito (liga o caminho G)

**Ficheiros:**
- Modificar: `src/core/include/smartplayer/core/playback_policy.h`, `src/core/playback_policy.cpp` (`choosePlaybackPath`), `src/core/verdict.cpp` (`currentEngineTiers`), `src/engine/cue_player.cpp`, `docs/API.md`
- Testar: `tests/core_tests.cpp` (`testPlaybackPolicy`, `testVerdict`), `tests/ui_tests.cpp` (só por `ctest`)

**Interfaces:**
- Consome: `DecodePath::Gpu` (Tarefa 5), `Renderer::hapDirectAvailable()` (Tarefa 3).
- Produz: `choosePlaybackPath` devolve `Tier::Gpu` (com `tryHardware = false`) para `hap`, `hap_alpha`, `hap_q` e `hap_q_alpha` quando `!softwareRenderer && !deviceLost`; com WARP ou dispositivo perdido, `Tier::Software`; `hap_r`, `hap_hdr` e `hap_alpha_only` nunca dão `Gpu`. `currentEngineTiers()` passa a `gpu = true`. `CuePlayer` passa `renderer_.hapDirectAvailable()` como `gpuDirect` e `PlaybackStats::path` pode ser `"gpu"` (o campo da API `cue.playback.path` passa a ter três valores, aditivo).

- [ ] **Passo 1: escrever os testes (RED).** Em `testPlaybackPolicy`: a tabela de `choosePlaybackPath` com as quatro variantes HAP em condições normais → `Gpu`; as mesmas com `softwareRenderer` → `Software`; com `deviceLost` → `Software`; as três variantes não suportadas → `Software`. Em `testVerdict`: `currentEngineTiers().gpu == true`; um `hap_q` com teste de descodificação bom, no contexto por omissão, dá `tier == Tier::Gpu` e verde; `hap_r` continua vermelho com `UnsupportedVariant`; um H.264 continua a dar `Hardware`.
- [ ] **Passo 2: ver falhar.** Alvo `smartplayer_core_tests`. Expected: falhas nas asserções novas (a política devolve `Software` para HAP).
- [ ] **Passo 3: implementar** a política, o `currentEngineTiers`, a passagem de `gpuDirect` no `CuePlayer` e o texto de `stats().path` (`"gpu"` quando `video->path() == DecodePath::Gpu`). Atualizar `docs/API.md` (`path`: `"gpu"` = HAP direto).
- [ ] **Passo 4: ver passar** (`cmd /c H:\Tools\bt.cmd`). Expected: `BUILD_EXIT=0`, `TEST_EXIT=0`, ctest 4/4, 0 avisos.
- [ ] **Passo 5: verificação à mão no motor real** (`H:\Tools\fase_b_t6_manual.ps1` como modelo, com um projeto `fase_c_` de 4 cues: `hap.mov`, `hap_alpha.mov`, `hap_q.mov`, `hap_chunks.mov`, em loop): `cue.playback.path == "gpu"` em todas e `pixelFormat` coerente; com `SMARTPLAYER_TEST_FORCE_HAP_FAIL=1` todas tocam com `path == "software"` e `fellBack == true`; o pré-carregamento continua a adotar (`[pré-carregada]` no log).

---

### Tarefa 7: Documentação e verificação final

**Ficheiros:**
- Modificar: `docs/MEDIA.md`, `docs/ARCHITECTURE.md`, `docs/ROADMAP.md`, `docs/FAILURE-MODES.md`

- [ ] **Passo 1: documentação.** `MEDIA.md`: o caminho G (G de GPU direta: que variantes, o que se poupa e o que **não** se poupa, ver chamada 3), a diferença de ±1 a 2 níveis em relação ao FFmpeg, o plano B por pacote, constantes "a validar", e nos limites conhecidos o que ficou por medir. `ARCHITECTURE.md`: acrescentar o `HapDecoder` e o `Kind::Hap` à secção "Reprodução: caminhos e conversão de cor". `ROADMAP.md`: marcar "HAP / HAP Q descodificado na GPU". `FAILURE-MODES.md`: **F55** (pacote HAP com Snappy ou secções inválidas: esse pacote cai para o FFmpeg; testado com ruído e com a falha forçada), **F56** (variante HAP que não tocamos, ou dimensões incoerentes entre as duas imagens do HAP Q Alpha: nunca se toca mal; veredito "não suportado" ou FFmpeg), **F57** (a placa não amostra BC ou o dispositivo é WARP/perdido: sem caminho direto, F10 para a perda).
- [ ] **Passo 2: verificação final.** `cmd /c H:\Tools\bt.cmd` (0 avisos, tudo a passar), `node --test` em `companion-module-smartplayer` (15/15). Medição honesta de CPU: gerar à mão, **fora de `tests/fixtures`**, um HAP de 1280×720 e 2 s a partir de `h264_hd.mp4` (`ffmpeg ... -c:v hap -format hap`); tocar 5 s no motor real pelo caminho direto e depois com `SMARTPLAYER_TEST_FORCE_HAP_FAIL=1`, e escrever no ledger e na resposta final o tempo de CPU do motor nos dois casos **e** que o clip é pequeno (não prova o ganho em 4K). Se o utilizador tiver um HAP real grande, tocar uns segundos também.
- [ ] **Passo 3: ledger e entrega.** O que não se verificou (NVIDIA e Intel, HAP Q Alpha só com frames sintéticos porque o codificador desta build não o gera, ganho de CPU em 4K) vai para a resposta final, tal como os rulings.

---

## Verificação da fase

Fecha com: compilação sem avisos, todos os testes (`core`, `ui`, `media`, `playback`) a passar, Companion 15/15, verificação à mão no motor real (HAP a `path == "gpu"`, plano B forçado, pré-carregamento) e F55 a F57 escritos. **Não verificado em hardware real:** NVIDIA e Intel (só há a AMD W6800); o BC é padrão em D3D11, mas qualquer particularidade de driver só aparece lá. **Não verificável aqui:** HAP Q Alpha com um ficheiro real (o codificador desta build não o gera): só com frames montados à mão.
