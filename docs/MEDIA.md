# Media: analisar, verificar e otimizar ficheiros

Princípio: **"se temos 3 ovos apresentamos 3 ovos, nunca mais que isso"**. O Smart Player nunca promete qualidade que o
ficheiro não tem: não há upscale, não se inventa cor nem resolução, e uma otimização só muda o formato, nunca o conteúdo
(o único ajuste é o frame rate variável passar a constante, igual ao médio).

Estado: **fases A, B, C e D feitas** (A: perfil da máquina, análise, teste de descodificação, veredito e proposta; B: o motor
descodifica por hardware, converte a cor na placa gráfica e pré-carrega as cues seguintes; C: o HAP, HAP Alpha e HAP Q vão
diretos para a placa gráfica; D: o botão **Optimize video...** converte para HAP ou H.264 só com frames-chave os
ficheiros que a máquina não toca bem).

## Como o operador usa

No Studio, ao lado de "Outputs...", o botão **Check file...** (só em modo Preparar: o teste usa CPU). Larga-se um ficheiro
na janela ou escolhe-se com "Choose file...". Ao fim de uns segundos a janela mostra:

- **Semáforo**: verde (pronto a tocar), amarelo (toca, mas confirmar primeiro), vermelho (não é seguro usar assim);
- o ficheiro (codec, resolução, profundidade e croma, alpha, fps, débito, duração);
- este computador (placa gráfica, processador, memória, velocidade do disco, descodificadores por hardware);
- o teste de reprodução (velocidade real medida) e os motivos do veredito;
- o formato otimizado sugerido, com os avisos do que se perderia (para converter, ver **Otimizar vídeo** abaixo).

Não há linha de comandos. Nada é alterado no ficheiro.

## Otimizar vídeo (fase D)

No Studio, ao lado de **Check file...**, o botão **Optimize video...** (só em modo Preparar: a conversão usa CPU e disco). Se o
projeto ainda não foi gravado, pede para o gravar: as cópias ficam na pasta `optimized`, ao lado do ficheiro `.smartplayer`.
A janela:

- lista as cues com ficheiro, analisa-as em segundo plano (o mesmo teste do Check file) e mostra o formato atual, o formato
  proposto, o tamanho e o tempo estimados e o que se perderia;
- **Optimize for:** este computador, ou o perfil importado de outro computador (*Export this computer's profile...* grava o
  perfil para levar). Com um perfil importado a proposta é só um palpite: o teste de descodificação real é desta máquina;
- o formato muda-se por linha: deixar como está, HAP, HAP com alfa, HAP Q ou H.264 só com frames-chave. Vem marcado só o que
  precisa de conversão e ainda não está otimizado; "otimizado para outro computador" e "cópia desatualizada ou em falta"
  aparecem nas notas;
- **Optimize selected** converte um ficheiro de cada vez, com progresso e **Cancel conversion**. Cada cópia concluída liga-se
  logo à cue (`optimized` no projeto) e o projeto grava-se.

Regras da conversão (`src/media/optimize_run.*`):

- **Nunca altera o original.** Escreve num `.part` e só no fim passa ao nome `<nome>.<8 hex>.<formato>.mov`, mais
  `<ficheiro>.json` com a identidade: tamanho e hash (FNV-1a 64) do início e do fim da fonte, formato, opções, versão do
  programa, chave da máquina e tamanho da saída. Se já existe uma cópia com a mesma identidade não se converte outra vez.
- **Verificação antes do nome final:** reabre a cópia e confirma codec, variante e dimensões; número de pacotes igual ao de
  frames escritos; duração a ±2 frames; no H.264, só frames-chave; o 1.º frame não pode diferir do original em mais de 40/255
  de erro médio (só apanha cor trocada ou imagem partida); e volta a confirmar que a fonte não mudou durante a conversão.
  Se falha, apaga-se o `.part`.
- **"3 ovos"**: não há upscale, a resolução e o fps não mudam (o fps variável passa a constante, igual ao médio). O HAP exige
  largura e altura múltiplas de 4 (H.264: de 2): completa-se por repetição do último pixel e a saída pode ficar 1 a 3 px
  maior (`outWidth`/`outHeight`). **A rotação do ficheiro não é aplicada.**
- **Áudio:** copia-se quando o contentor MOV o aceita sem recodificar (PCM, AAC com configuração, MP2, MP3, AC-3, E-AC-3,
  ALAC); senão passa a PCM de 16 bits.
- **Espaço:** só começa com espaço livre ≥ tamanho estimado x 1,2 (a estimativa é por excesso: não conta a compressão Snappy
  do HAP). HAP Q com alfa não se gera (a build não o suporta). O H.264 só com frames-chave usa o `h264_amf`, `h264_nvenc` ou
  `h264_qsv` do perfil se existir; senão `libopenh264`, cujo débito não é controlável.

No motor, `Cue::optimizedPath` (`"optimized"` no JSON do projeto): `playablePath()` só devolve a cópia se a identidade bater
certo com a fonte de agora (tamanho e hash) e o ficheiro tiver o tamanho gravado; senão toca o **original**, regista um aviso
uma vez por cue e a API diz `cue.playback.optimized = "stale"` (`"used"` quando toca a cópia, `""` quando não há cópia). Vídeo,
áudio e o plano B para software usam o mesmo ficheiro.

**Processo `smartplayer-optimizer.exe`** (`src/optimizer`): uma conversão de cada vez (mutex `Local\SMARTPLAYER_Optimizer`),
com prioridade abaixo do normal e metade dos núcleos. Recusa-se em Show Mode com o motor vivo (`show_state.json` escrito há
menos de 5 s) a menos de `--force`, que a janela nunca usa. stdout: uma linha JSON por evento (`started`, `progress`, `done`,
`error`, `cancelled`). Saída: `0` ok, `2` recusado em Show Mode, `3` erro ou argumentos errados, `4` cancelado, `5` já há uma
conversão. Com `--stdin-control`, a linha `cancel` ou o fecho do stdin cancelam (o Studio ao morrer cancela a conversão).

## Módulos

| Onde | O quê |
|---|---|
| `src/core/media_model.*` | `MediaFileInfo`, `MachineProfile`, `GpuProfile`, `HwDecodeCap` e o JSON tolerante (lixo nunca lança) |
| `src/core/verdict.*` | `computeVerdict`: verde/amarelo/vermelho e motivos (`ReasonCode`). Lógica pura |
| `src/core/optimize_plan.*` | `chooseOptimizeTarget`: HAP, HAP Alpha, HAP Q ou H.264 intra, com avisos. Só decide |
| `src/media/analyze.*` | `analyzeFile`: cabeçalhos e uma amostra curta de pacotes (FFmpeg); nunca descodifica nem altera |
| `src/media/decode_test.*` | `runDecodeTest`: descodifica amostras curtas e mede quantas vezes mais depressa que o tempo real |
| `src/media/check_service.*` | `loadOrProbeMachine` e `checkFile`: junta tudo, com o perfil da máquina em cache |
| `src/winutil/machine_probe.*` | `probeMachine`: GPUs, descodificação D3D11 por perfil e tamanho, CPU, RAM, disco |
| `src/studio/check_file_dialog.*` | Janela (arrastar e largar, trabalho em segundo plano com prioridade mínima) |
| `src/studio/ui/check_report.*` | Texto do relatório (testado sem janela) |
| `src/core/optimized_media.*` | Identidade da cópia otimizada (`fingerprintFile`, JSON, nomes, `machineKey`) e `resolveOptimized` / `playablePath` |
| `src/core/optimize_rules.*` | Regras puras da fase D: chunks HAP, estimativa de espaço e tempo, quando é seguro converter, perfil importado, escolha do codificador H.264 |
| `src/media/optimize_run.*` | `runOptimize`: a conversão (FFmpeg), com verificação e cancelamento |
| `src/optimizer/main.cpp` | `smartplayer-optimizer.exe`: processo de linha de comandos (eventos JSON no stdout) |
| `src/studio/optimize_dialog.*` | Janela **Optimize video...** (análise em segundo plano, lança o otimizador, progresso e cancelamento) |

## Regras do veredito

Limiares "a validar" (calibrar em mais máquinas): vermelho abaixo de **1,2x** o tempo real, verde a partir de **2,0x**,
textura máxima **16384 px**, disco vermelho quando o ficheiro precisa de mais de **metade** do débito medido (por
descodificador em simultâneo), e sem medida de disco avisa a partir de **100 Mbps**.

- **Nunca há verde sem um teste real de descodificação** nesta máquina (exceto imagens fixas e ficheiros só de áudio).
- O veredito só conta com os caminhos que o motor **tem hoje** (`currentEngineTiers()`: software e hardware desde a fase B,
  GPU direta para o HAP desde a fase C). O "Check file" já não diz "(o leitor ainda não os usa)".
- Tamanhos de hardware só se anunciam se a placa criou mesmo o descodificador nesse tamanho.

## Reprodução: caminhos e cor (fases B e C)

O motor tem três caminhos de descodificação. Para vídeo normal **tenta sempre o hardware primeiro**; o perfil da máquina só
serve de palpite para o veredito, nunca para recusar (a rede de segurança é o plano B automático). O HAP usa o caminho G:

- **Caminho S (software):** o FFmpeg descodifica no processador e entrega planos YUV (`VideoFrame::Kind::Planar`); a placa
  gráfica converte para cor. Formatos sem plano (RGB com alpha, etc.) ainda passam pelo `sws_scale` (`Kind::Bgra`).
- **Caminho H (hardware):** D3D11VA sobre o **mesmo dispositivo D3D11 do renderer** (sem cópia para a CPU). Só 4:2:0 de 8 e
  10 bits (NV12 / P010); tudo o resto abre em software. Copia-se o frame para uma textura própria (a do descodificador volta
  logo para o conjunto do FFmpeg) e o shader lê-a.
- **Caminho G (GPU direta, fase C):** só para HAP, HAP Alpha e HAP Q (etiquetas `Hap1`, `Hap5`, `HapY`), em modo automático e
  quando a placa amostra BC1 e BC3 (nunca em WARP nem com o dispositivo perdido). O FFmpeg só faz o demux; o `HapDecoder`
  descomprime o Snappy por chunks (com até `min(4, núcleos/2)` threads de ajuda, prioridade abaixo do normal, só quando o frame
  tem 2 ou mais chunks) e entrega os blocos BC (`VideoFrame::Kind::Hap`); a placa descodifica o BC (e, no HAP Q, converte o
  YCoCg) para a textura BGRA da cue. **O que se poupa:** o descodificador do FFmpeg, a conversão para RGBA na CPU e memória na
  fila de frames (um frame BC1 é 8x mais pequeno que BGRA e BC3 4x). **O que não se poupa:** o Snappy continua a correr na CPU,
  a leitura do disco é a mesma e a textura por cue continua BGRA, como nos outros caminhos. A imagem pode diferir do FFmpeg em
  +-1 a 2 níveis (arredondamentos do BC na placa); nos 5 ficheiros de teste o erro médio ficou em 0,22 de 255 ou menos e nenhum
  canal passou de 8 de diferença. HAP R, HAP HDR e só-alpha continuam "não suportados" no veredito; o HAP Q Alpha fica fora
  desta fase e segue o FFmpeg em software, com o teste real a decidir.
- **Plano B do caminho G (F55):** se um pacote falha (Snappy, secções ou tamanhos inválidos), esse pacote passa ao `avcodec` do
  FFmpeg (o HAP é intra: um pacote é um frame, por isso não se reabre nem se mexe no tempo); depois de 5 falhas seguidas
  (`kHapDirectMaxErrors`) o resto do ficheiro segue pelo FFmpeg e fica registado (`fellBack`, aviso no log).
  `SMARTPLAYER_TEST_FORCE_HAP_FAIL=1` força a falha (só para testar). Na API, `cue.playback.path` é `"gpu"` e `pixelFormat` é
  `hap`, `hap_alpha` ou `hap_q`.
- **Cor:** a conversão YUV para BGRA faz-se num shader, por cue, para uma textura BGRA própria; `drawLayer`, efeitos e saídas
  não mudam. Matriz: a que o ficheiro declara; sem etiqueta, **BT.709 a partir de 720 linhas e BT.601 abaixo**; `yuvj*` e
  etiqueta "full" = gama completa; posição do croma "left" por omissão. **Mudança de comportamento da fase B:** antes o
  caminho de software usava sempre a matriz por omissão do `swscale` (BT.601); um HD sem etiqueta passa a sair com a matriz
  certa (BT.709), por isso a cor muda um pouco, para o que o ficheiro quer.
- **Plano B (F52):** se o hardware recusa abrir, falha a meio ou o frame não se converte, o descodificador reabre em
  software **no último tempo entregue** e a cue segue; fica registado (`fellBack`, aviso no log). `SMARTPLAYER_TEST_FORCE_HW_FAIL=1`
  força a recusa (só para testar).
- **Vigilância (F53):** a cue a tocar sem frame novo durante `max(1 s, 20 frames)` conta como bloqueada: o ecrã fica no
  último frame, o descodificador é reaberto **uma vez** em software no tempo atual e marca-se `stalled`; um segundo bloqueio
  só se regista. Nunca bloqueia o render loop.
- **Pré-carregamento (F54):** quando há cue no ar, as **2 seguintes** (respeita "ir para" e a lista em loop, sem repetir a
  do ar) ficam abertas e paradas no 1.º frame (vídeo e áudio, com o som fora do `AudioOutput`). O GO adota-as se a cue, o
  ficheiro, In, Out, passagens, velocidade e ponto de arranque forem iguais; senão descarta-as e abre a frio. No motor real,
  o GO de uma cue pré-carregada fica em `playing` na 1.ª leitura (60 a 83 ms) contra 160 a 280 ms a frio.
- **Medições** (API `cue.playback`, ver `API.md`): caminho, formato, frames atrasados e saltados, tempo de descodificação
  médio e pior das últimas 100 amostras. O 1.º frame depois de abrir não conta (é o custo de abrir o contexto).

Constantes **a validar** noutras máquinas (`playback_policy.h`): 4 descodificadores abertos, 2 cues à frente, 4 sessões de
hardware, bloqueio = 1 s e 20 frames. Caminho G: no máximo 4 threads de ajuda (`kHapMaxWorkers`), 5 falhas seguidas
(`kHapDirectMaxErrors`), 1024 chunks, 16384 px e 1 GiB por pacote Snappy.

## Perfil da máquina

`%LOCALAPPDATA%\SmartPlayer\machine_profile.json` (`paths::machineProfileFile()`), gravado de forma atómica. Só tem hardware
(a velocidade de disco mede-se por ficheiro, na pasta dele, e só se o ficheiro tiver 25 Mbps ou mais; escreve e apaga um
temporário de até 256 MB). É usado se for da **mesma versão do FFmpeg** e com **menos de 30 dias**; senão é medido outra vez
(ver F50). Os codificadores por hardware (`h264_amf`, `hevc_amf`, `*_nvenc`, `*_qsv`) só entram na lista se abrirem de verdade.

## Limites conhecidos

- Testado só na AMD Radeon PRO W6800 (sem NVIDIA nem Intel por testar): o D3D11VA é genérico, mas qualquer particularidade
  de um driver só aparece lá; o plano B automático é a rede. Verificado em hardware: H.264 e HEVC de 8 bits. **P010 (10 bits)
  só com texturas sintéticas**, nunca com um ficheiro real descodificado por hardware.
- A poupança de CPU do hardware **não foi medida** (só há clips minúsculos nos testes).
- Caminho G medido só com um HAP de 1280x720, 10 fps e 2 s, gerado à mão fora do repositório, tocado em loop 5 s no motor
  real (AMD W6800). Tempo de descodificação por frame (`decodeMsAvg`): 0,55 a 0,62 ms pelo caminho G contra 3,1 a 3,7 ms pelo
  FFmpeg (2 medições de cada). CPU do motor: 0,3 % e 2,2 % de um núcleo pelo caminho G contra 2,8 % e 4,7 % pelo FFmpeg, mas
  com o motor parado a medir entre 0,3 % e 2,8 %: a diferença está dentro do ruído. **O clip é pequeno: não prova o ganho em
  4K nem a 50/60 fps**, onde o Snappy (que fica na CPU) passa a pesar.
- Caminho G testado só na AMD Radeon PRO W6800 (NVIDIA e Intel por testar; o BC1/BC3 é padrão em D3D11, mas qualquer
  particularidade de um driver só aparece lá). **HAP Q Alpha, fora de âmbito desta fase:** não usa o caminho G, e o codificador
  desta build nem gera ficheiros desse tipo para testar.
- No motor real, o reinício de um loop **em hardware** custa ~150 a 200 ms no 1.º frame depois do salto (em software ~1 ms).
  Sem frames perdidos num clip de 10 fps (a fila de 3 frames absorve); **não medido com 50/60 fps em loop**, onde seria uma
  paragem de imagem visível no ponto do loop.
- O caminho de bloqueio (F53) está testado só na lógica pura; **não houve um bloqueio real nem simulado** no motor.
- A cor e o alpha do NotchLC descodificado pelo FFmpeg estão por validar contra o plugin oficial da Notch.
- A build do FFmpeg não tem codificadores NotchLC, DXV, x264 nem x265, e o HAP só tem `hap`, `hap_alpha` e `hap_q`
  (por isso `hapQAlphaAvailable=false`).
- **Fase D (Optimize video):** testada com clips minúsculos e só na AMD Radeon PRO W6800; **nunca se converteu um ficheiro
  grande (4K, minutos)**, por isso o tempo e o tamanho estimados (bits por pixel fixos) são palpites por validar. A janela foi
  exercitada por um teste offscreen (análise e conversão reais), **não à mão numa sessão real**. A reconfirmação da fonte no
  fim da conversão e o mutex (saída 5) não têm teste.
- No motor real, a cópia HAP de um clip H.264 de 1280x720 tocou pelo caminho G (`decodeMsAvg` 0,17 ms contra 5,0 ms do original
  por hardware, 1 medição de cada, clip minúsculo): não prova ganho em 4K.
- Conversão: o `libopenh264` só com frames-chave não deixa controlar o débito (medir num ficheiro real); o áudio com início
  diferente do vídeo só fica sincronizado nos casos típicos; uma mudança de resolução a meio do ficheiro escala para o tamanho do
  1.º frame; a rotação não é aplicada.
- Amostras de teste: `scripts/make-codec-fixtures.ps1` gera clips minúsculos em `tests/fixtures/`. Os ficheiros reais do
  cliente (`tests/NotchLC/`, `tests/fixtures/client/`) não vão para o Git.
