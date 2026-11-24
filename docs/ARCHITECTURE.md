# Arquitetura do Smart Player

```
┌──────────────────┐   named pipe (JSON por linha)   ┌───────────────────┐
│  smartplayer-studio   │ ──────────────────────────────▶ │   smartplayer-engine   │──▶ Output 1 (monitor 1)
│  (Qt 6, edição)  │ ◀────────────────────────────── │ (FFmpeg + D3D11)  │──▶ Output 2 (monitor 2)
└──────────────────┘                                 └───────────────────┘
        │ lança (startDetached)                         ▲   │ heartbeat (memória partilhada)
        ▼                                               │   ▼ show_state.json (2×/s, atómico)
┌──────────────────┐   lança / relança --recover       │
│ smartplayer-watchdog  │ ──────────────────────────────────┘
└──────────────────┘
```

## Processos

**Studio** (`src/studio`): interface. Mantém o projeto em memória; a cada alteração escreve uma cópia ao vivo (`%LOCALAPPDATA%\SmartPlayer\live\live.smartplayer`) e envia `load_project` ao motor. O ficheiro do utilizador só muda ao *Guardar*. Se o Studio arrancar com um show já a correr, adota esse show em vez de o substituir.

**Watchdog** (`src/watchdog`): lança o motor e vigia-o.
- Motor sai com código ≠ 0 ou crasha → relança com `--recover`.
- Heartbeat parado durante 4 s (com 20 s de tolerância no arranque) → `TerminateProcess` + relança.
- Motor sai com `0` e estado `StoppingOnPurpose` → o watchdog termina também.
- Mais de 5 arranques num minuto → espera 5 s entre tentativas, mas nunca desiste.

**Optimizer** (`src/optimizer`): processo de linha de comandos que converte UM ficheiro de cada vez (fase D, botão **Optimize video...**). Prioridade abaixo do normal, mutex `Local\SMARTPLAYER_Optimizer`, recusa-se em Show Mode com o motor vivo (`show_state.json` com menos de 5 s) e escreve uma linha JSON por evento no stdout. Nunca altera o original. Ver `MEDIA.md`.

**Motor** (`src/engine`): sem interface. Desde a 0.7.0 é um **player de playlist** (estilo Mitti).
- `VideoDecoder`: uma thread por cue, FFmpeg, fila limitada a 3 frames, zona In..Out repetida N vezes (`DecodeRange`), interrupt callback para parar mesmo a meio de uma leitura bloqueada, erros → estado `Error` (nunca excepção para fora). Ficheiros só de áudio → `NoVideo` (imagem preta).
- `AudioDecoder`: abre o mesmo ficheiro à parte (um problema no som nunca pára a imagem), converte para float estéreo 48 kHz com a velocidade aplicada (reamostragem), fila limitada a ~1 s com o tempo de media de cada bloco.
- `AudioOutput`: WASAPI partilhado, thread "Pro Audio", mistura a cue no ar e a anterior (crossfade) com rampas de ganho por período, medidores L/R. Placa desligada → tenta reabrir de segundo a segundo; o vídeo nunca espera pelo som.
- `MediaClock`: relógio de cada cue (tempo de media = base + tempo real × velocidade, pausa). Imagem e som leem o mesmo relógio: o som alinha-se lendo o bloco do tempo pedido (salta/insere silêncio se o desvio passar de 30 ms).
- `CuePlayer`: cue no ar + anterior durante o crossfade/fade para preto. Fade in/out (por tempo da cue), crossfade (tempo real), pausa no início/fim, saltos (`seek`, `seek_remaining` pela API/OSC). O relógio só arranca no 1.º frame. Sem frame novo → fica o último (frame hold). Descodificadores retirados são destruídos no `reaper` (outra thread).
- Fim de cue (`EngineApp::handleCueEnd`): pausa no fim → fica no último frame; apagar no fim → preto; senão "ir para" ou a cue seguinte (respeita "repetir a playlist"). Proteção: nada avança antes de 250 ms (ficheiros estragados que "acabam" logo).
- `Renderer`: D3D11, um canvas com a resolução do projeto; a imagem da cue é desenhada com ajuste/escala/posição. Fallback para WARP.
- `OutputWindow`: janela sem bordas por monitor, sem cursor, ignora Alt+F4, bloqueia protetor de ecrã; o canvas aparece com a proporção certa (barras pretas); se o monitor faltar abre uma pré-visualização e volta ao sítio quando o monitor reaparece.
- `IpcServer`: named pipe local (`PIPE_REJECT_REMOTE_CLIENTS`), comandos executados no render loop através de uma fila.
- Recuperação: `show_state.json` tem projeto, Show Mode, test card, cue no ar, tempo de cue e pausa.

**Núcleo** (`src/core`): portátil, sem Windows nem Qt, testado em Linux com ASan/UBSan e em Windows. Projeto (parser tolerante, converte projetos 0.6), protocolo, medidor de loudness (BS.1770 / EBU R128), countdown, escrita atómica, log, estado do show.

## Projeto (formato 2)

`cues`: id estável (`Q1`...), ID visível, nome, ficheiro, cor, notas, In/Out, velocidade (25–400 %), repetições (0 = infinito), pausa no início/fim, apagar no fim, fade in/out, crossfade, "ir para", mute, volume (dB), normalização (LUFS e pico medidos pelo Studio) e geometria (ajuste, escala, X/Y). `outputs`: ecrã, janela ou NDI. Também: resolução, repetir a playlist, volume geral.

Ganho de áudio de uma cue = volume + normalização (alvo − LUFS medidos, ±20 dB, limitado para o pico não passar de −1 dBFS) + volume geral, vezes os fades.

## Saídas

| Tipo | Como funciona |
|---|---|
| Ecrã | Janela sem bordas no ecrã escolhido. O ecrã é identificado pelo nome de dispositivo (`\\.\DISPLAY2`), não pela ordem, por isso não salta para outro ecrã se o Windows reordenar. Nome do monitor via DisplayConfig (EDID), placa via DXGI. |
| Janela | Janela normal redimensionável (testes, monitorização). |
| NDI | O canvas em resolução total é copiado da GPU de forma assíncrona e enviado numa thread própria com caixa de correio de 1 frame. O runtime NDI (NDI Tools) é carregado em tempo de execução; sem ele, a saída fica em erro e o resto continua. |
| Blackmagic | Em desenvolvimento (SDK DeckLink). |

**O ecrã do operador nunca é a saída.** Com um só ecrã (ou nenhum), ou se a saída estiver configurada no ecrã principal do Windows (o do operador, mesmo havendo mais ecrãs), uma saída Display abre numa janela pequena e normal, sem erro, e passa a ecrã inteiro sozinha quando um segundo ecrã livre for ligado (`src/core/output_placement.*`). `SMARTPLAYER_SIMULATE_DISPLAYS=<n>` faz o Smart Player ver só os primeiros n ecrãs (diagnóstico).

O Studio pede a lista de ecrãs ao motor (`list_displays`); se o motor estiver desligado usa os ecrãs vistos pelo Qt.

## Preview (Workspace)

O motor reduz o canvas para no máximo 960×540, copia-o para a CPU de forma assíncrona (anel de 3 texturas staging, `D3D11_MAP_FLAG_DO_NOT_WAIT`, nunca espera pela GPU) e escreve-o a ~30 fps no bloco partilhado `Local\SMARTPLAYER_Preview` (`src/core/include/smartplayer/core/preview.h`). A sincronização é um seqlock: o motor nunca espera pelo Studio; o Studio descarta cópias apanhadas a meio. É exatamente a imagem que sai para os outputs.

## Studio (estilo Mitti)

Barra de transporte (play/pausa, parar, anterior/seguinte, repetir playlist, **PANIC**, caixa central com a duração fixa da cue e o nome do ficheiro, volume geral e medidor), playlist (miniatura, número/ID, cor, Start/TRT, ícones de comportamento clicáveis, arrastar ficheiros e reordenar), preview com o tempo restante (aviso/perigo em amarelo/vermelho), forma de onda (In/Out arrastáveis, clicar para saltar) e Inspector. A análise das media (`MediaCache`) corre em threads de fundo: miniatura/info num pool de 2 threads; forma de onda + loudness numa thread de prioridade baixa (nunca rouba CPU ao show).

## Interface: duas páginas (Preparar / Espetáculo)

O Studio tem uma `QStackedWidget`: **Preparar** (a edição de sempre) e **Espetáculo** (`ShowView`, ligada ao Show Mode do motor; F9 ou Ctrl+L, botão no canto da barra de menus). A página Espetáculo só serve para operar: faixa de tempo (verde / amarelo / vermelho a pulsar, sem aviso em loop infinito), playlist, PROGRAMA, medidores L/R estilo hardware, forma de onda (só salta com duplo clique), linha "Agora" (Fade out, Fade out e manter), linha "No fim deste cue" (Seguir, Loop ∞, Manter último frame, Limpar para preto, Ir para…; escolha única) e cartão A SEGUIR com GO / Pausa / Stop e o botão **PANIC** (um só clique, sem confirmação; a API e o OSC também disparam logo). O PANIC pára tudo sem fade, deixa a saída preta, desliga o test card, termina o estado seguro e grava o estado sem cue (um reinício não retoma nada); no Studio a seleção e o "a seguir" voltam à primeira cue. Os botões de transporte têm cor por função (play verde, stop amarelo, anterior/seguinte azul, loop laranja, ícones claros). O diálogo Saídas lista os ecrãs externos com ON/OFF. O menu **Saídas** mostra o Test card com check enquanto está ligado e, ao abrir, a lista dos ecrãs ligados (id, resolução, placa gráfica, quem é o ecrã do operador) e das saídas do projeto, com check nas que estão ativas (`buildOutputsOverview`, lógica pura no core). Os GOTO 30/20/10 já não têm botões nem atalhos: ficam só pela API/OSC.

- `src/studio/ui/` → biblioteca estática `smartplayer_ui`: tema (`theme.h`, tokens de cor e fontes), componentes pintados (`StageButton`, `HardwareMeter`, `TimeBand`, `EndBehaviorBar`, `StageActionsBar`, `ShowPlaylist`) e `show_mapping` (estado do motor → dados de ecrã). Testada em modo offscreen (`tests/ui_tests.cpp`).
- A lógica pura vive no núcleo portável `smartplayer_core` (`meter`, `time_state`, `cue_end`, `hold_fade`) e tem testes em `tests/core_tests.cpp`.
- Comandos novos do motor e da API: `fade_out` e `fade_out_hold` (`time` em segundos, por omissão 3, 0–60). *Fade out e manter* baixa o áudio e deixa a imagem parada no frame atual. O tempo rápido é uma preferência (`show/quickFadeSeconds`).
- O Show Mode continua a bloquear a edição; o único caminho de escrita no Espetáculo é o comportamento no fim do cue que está no ar.

## Atualizações

> Estado: desligadas até existir um repositório de releases do Smart Player (`kUpdateRepo` está vazio em `src/studio/app_info.h`).

1. Ao arrancar, de 30 em 30 minutos (opção nas Definições) ou em *Ajuda → Procurar atualizações*, o Studio lê `api.github.com/repos/<kUpdateRepo>/releases` e junta as novidades de todas as versões mais recentes do que a instalada. A janela "Nova versão disponível" abre sozinha uma vez por versão, nunca em Show Mode nem com uma cue no ar (fica o aviso no rodapé). As notas de cada release são a mensagem do commit da versão (a CI escreve-as).
2. Se a tag (`vX.Y.Z`) for mais recente que a versão instalada, mostra as notas e oferece *Atualizar agora / Mais tarde / Ignorar esta versão*.
3. Descarrega `SmartPlayer-Setup-X.Y.Z.exe` (só HTTPS, só domínios do GitHub) e compara o SHA-256 com o `digest` da release ou com `SmartPlayer-Setup-X.Y.Z.exe.sha256`. Sem hash confirmado não instala.
4. Pede ao motor um `shutdown` limpo, lança o instalador em modo silencioso com `/RELAUNCH=1` e fecha. O instalador pára watchdog/motor/Studio, substitui os ficheiros e reabre o Studio.
5. Nunca atualiza com o Show Mode ligado.

O instalador é por utilizador (`%LOCALAPPDATA%\Programs\SmartPlayer`), por isso as atualizações não pedem permissões de administrador. Os dados (`%LOCALAPPDATA%\SmartPlayer`) nunca são apagados.

## Códigos de saída do motor

| Código | Significado | Watchdog |
|---|---|---|
| 0 | shutdown pedido | termina |
| 3 | demasiados erros seguidos no render loop | relança com recuperação |
| 4 | GPU/driver perdido | relança com recuperação |
| 5 | falha a iniciar | relança (com backoff) |
| 6 | reinício pedido (`restart`, ex. outra placa gráfica) | relança já com recuperação |
| 10 | já existe outro motor | tenta outra vez em 3 s |
| outro | crash (minidump escrito) | relança com recuperação |

## Protocolo

Ver `src/core/include/smartplayer/core/protocol.h`. Uma mensagem JSON por linha, um pedido → uma resposta.

## Regras do projeto

1. Nada no caminho do render pode lançar excepções para fora nem bloquear (I/O e descodificação vivem noutras threads).
2. Memória limitada: filas de frames com tamanho fixo.
3. Ficheiros sempre gravados de forma atómica.
4. Interface em PT e EN: qualquer texto novo no Studio usa `tr()` e é traduzido em `translations/smartplayer_studio_pt_PT.ts`.

## Placa gráfica

O Studio grava a escolha em `%LOCALAPPDATA%\SmartPlayer\engine_config.json` (`engine_config.h`); o motor lê-a ao arrancar e cria o dispositivo D3D11 nessa placa (`gpus.h`: vazio = a de alto desempenho via `IDXGIFactory6`). Se não existir, usa a de alto desempenho e avisa. Mudar de placa = comando `restart` (o motor grava o estado e sai com o código 6; o watchdog relança com `--recover`).

## Media (verificação de ficheiros)

Biblioteca `smartplayer_media` (`src/media`, FFmpeg, sem Qt): `analyzeFile`, `runDecodeTest` e `checkFile`. O Studio chama-a pelo botão **Check file...** numa tarefa em segundo plano (uma de cada vez, prioridade mínima), por uma ponte permanente (`CheckBridge`) para nunca falar com uma janela já fechada. A sondagem da máquina é só Windows (`src/winutil/machine_probe`). Tudo o que decide (veredito, proposta) vive no núcleo e é puro. Ver `MEDIA.md`.

A conversão (`runOptimize`, `src/media/optimize_run`) corre no processo `smartplayer-optimizer`, lançado pelo Studio (`OptimizeDialog`, por `QProcess`, um ficheiro de cada vez, cancelamento por stdin); a análise antes dela corre numa tarefa em segundo plano com uma ponte própria (`OptimizeBridge`). O motor só **toca** a cópia: `CuePlayer` usa `playablePath(path, optimizedPath)` (núcleo), que devolve o original sempre que a identidade da cópia não bate com a fonte de agora.

## Reprodução: caminhos e conversão de cor

`CuePlayer` (`src/engine`) tem a cue no ar, a anterior (durante um crossfade) e as **pré-carregadas** (`ready_`). Cada uma tem um
`VideoDecoder` (thread própria, fila de 3 frames) e um `AudioDecoder`, e um relógio comum (`MediaClock`).

- `VideoDecoder` entrega `VideoFrame` de quatro tipos: `Bgra` (cópia convertida pelo `sws_scale`, só para o que não tem plano),
  `Planar` (o `AVFrame` clonado; a placa converte), `D3d11` (textura de hardware NV12 / P010 e índice) e `Hap` (blocos BC1/BC3
  já descomprimidos do Snappy, para a placa descodificar). `hw_decode.cpp` abre
  o D3D11VA sobre o dispositivo do renderer (com `ID3D11Multithread` protegido) e trata do plano B.
- **HAP direto (fase C):** o Snappy e a análise das secções e chunks do HAP (`snappy.*`, `hap_format.*`) são lógica pura no
  núcleo. `HapDecoder` (`src/engine/hap_decoder.*`) transforma um pacote em blocos BC, repartindo os chunks por um pequeno
  conjunto de threads. `VideoDecoder` (com `gpuDirect`, que o `CuePlayer` liga com `Renderer::hapDirectAvailable()`) usa-o pacote
  a pacote e, se um pacote falha, entrega-o ao `avcodec` do FFmpeg, que fica aberto sem uso (`DecodePath::Gpu`, `"gpu"` na API).
- `Renderer::uploadFrame` converte para uma textura BGRA **por cue** com o shader de `video_convert` (matriz, gama, croma,
  planar, semiplanar ou os blocos BC do HAP, com YCoCg no HAP Q). Depois `drawLayer`, efeitos e saídas veem sempre BGRA, como antes da fase B.
- A política (limites, vigilância `StallWatch`, `planPreload`, `adoptDecision`, `choosePlaybackPath`) vive no núcleo, em
  `playback_policy.h`, sem Windows nem Qt, e tem os testes em `core_tests.cpp`. `EngineApp::updatePreload()` calcula as 2 cues
  seguintes quando o projeto ou a cue no ar mudam e entrega-as a `CuePlayer::setPreloadOrder`.
- O estado do motor leva as medições (`EngineStatus::playPath`, `framesLate`, ...), que a API publica em `cue.playback`.

Ver `MEDIA.md` (comportamento e limites) e `FAILURE-MODES.md` (F52 a F57).

## OSC (Companion)

O Studio (não o motor) escuta OSC em UDP (porta 51000, só na placa escolhida, desligado por omissão) e fala o protocolo do Mitti (`/mitti/...`), para o módulo "Imimot Mitti" do Companion funcionar com os seus presets. O estado (cue no ar, tempo que falta, play/pausa, nomes das cues) vai para o IP do Companion (porta 51001) 10×/s, só quando muda. Descodificação OSC no núcleo (`osc.h`, testada com dados aleatórios).

## Tempo restante e API do motor

`computeCountdown()` (núcleo, testado) conta o que falta à cue no ar (todas as repetições; em loop infinito, a
passagem atual). O Studio interpola entre estados (`advanceCountdown`) e mostra-o no preview e na lista. O Studio
já não tem janela de countdown nem página web: o tempo restante para o exterior vem da **API do motor**.

A API (`src/engine/api_server.*`) corre numa thread de rede isolada dentro do motor (Winsock, `WSAPoll`, `SO_EXCLUSIVEADDRUSE`) e só move bytes; toda a lógica de protocolo é portátil e testada no núcleo (`api_codec.*`: HTTP, WebSocket RFC 6455, SHA-1/base64, token e confiança do pedido; `api_state.*`: JSON de estado e playlist, lista branca, respostas). Os comandos da rede entram na mesma `CommandQueue` do pipe e são executados pela thread de renderização entre dois frames, por isso a rede nunca bloqueia a reprodução. O estado é publicado como uma cópia JSON (10 Hz a tocar, 2 Hz parado, logo após um comando). Configuração em `engine_config.json` (`api`: ativa, porta 8088, placa `127.0.0.1`, token); o Studio grava-a e envia `reload_api` (só pelo pipe) para o motor a reaplicar sem reiniciar. Segurança, mensagens, comandos e limites: `API.md`.

## Módulo Companion "Smart Player"

`companion-module-smartplayer/` (JS ESM, `@companion-module/base` 1.14, runtime node22) liga-se à API por WebSocket nativo, com reconexão 1 s → 10 s. O modelo (`model.js`, puro e testado com `node --test`) aplica as mensagens, calcula as variáveis e interpola o tempo a 10 Hz entre mensagens. Fica independente do Studio: se o Studio fechar, o Companion continua a controlar o show. O `.tgz` faz-se com `npm run package` (`build-pack.ps1`: raiz `package/` e dependências embutidas, como exige o Companion).
