<p align="center"><img src="assets/logo/smartplayer-logo.png" alt="Smart Player" width="160"></p>

# Smart Player

[![License: MIT](https://img.shields.io/badge/License-MIT-yellow.svg)](LICENSE)

**PT** · Player de vídeo para espetáculos ao vivo (playlist de cues), em Windows. Feito para **nunca deixar o ecrã cair**: o motor de playback corre num processo próprio, é vigiado por um watchdog e retoma o show automaticamente se alguma coisa falhar.

**EN** · Show playback software (cue playlist) for live events on Windows. Built so that **the output never drops**: playback runs in its own process, is supervised by a watchdog and automatically resumes the show if anything fails.

> **Estado / Status:** 0.1.0, em desenvolvimento. Layers (composição com alpha) estão **fora de âmbito** por agora. Atualizações automáticas **desligadas** até existir um repositório de releases (`src/studio/app_info.h`). O que está feito, o que falta e o que ainda não foi validado em hardware real: [docs/ROADMAP.md](docs/ROADMAP.md) e [docs/MEDIA.md](docs/MEDIA.md). / 0.1.0, work in progress. Layers (alpha compositing) are **out of scope** for now. Automatic updates are **off** until a releases repository exists.

---

## Screenshots

O Studio com uma playlist de cues em reprodução: lista de cues, pré-visualização, medidores de áudio, forma de onda e Inspector. / The Studio playing a cue list: cue list, preview, audio meters, waveform and inspector.

![Studio](docs/screenshots/studio-main.png)

| Verificar ficheiro / Check file | Saídas / Outputs |
|---|---|
| ![Verificar ficheiro](docs/screenshots/studio-check-file.png) | ![Saídas](docs/screenshots/studio-outputs.png) |

Os clips das capturas são padrões de teste gerados com o FFmpeg (não fazem parte do repositório). / The clips in the screenshots are FFmpeg-generated test patterns (not part of the repository).

## Componentes / Components

| Executável | PT | EN |
|---|---|---|
| `smartplayer-studio.exe` | Interface (Qt 6): playlist de cues, preview, forma de onda, Inspector, API de rede (tempo restante e controlo), Show Mode | UI (Qt 6): cue playlist, preview, waveform, inspector, network API (time remaining and control), Show Mode |
| `smartplayer-watchdog.exe` | Mantém o motor vivo: relança-o após crash ou bloqueio | Keeps the engine alive: relaunches it after a crash or hang |
| `smartplayer-engine.exe` | Motor sem interface: FFmpeg + Direct3D 11 + WASAPI, saídas em ecrã inteiro e NDI | Headless engine: FFmpeg + Direct3D 11 + WASAPI, fullscreen and NDI outputs |
| `smartplayer-optimizer.exe` | Converte um ficheiro de vídeo de cada vez para HAP ou H.264 só com frames-chave (lançado pelo Studio, nunca altera o original) | Converts one video file at a time to HAP or all-intra H.264 (launched by the Studio, never changes the original) |

Se o Studio **crashar**, o show continua. Sair **de propósito** (Sair, fechar a janela, *Parar motor*) fecha também o motor e o watchdog. / If the Studio **crashes**, the show keeps playing. Quitting **on purpose** also stops the engine and the watchdog.

## Reprodução / Playback

- **Software, hardware ou GPU:** o motor escolhe o caminho por ficheiro. H.264, HEVC, VP9 e AV1 podem ser descodificados pela placa gráfica (D3D11VA), sem cópia para a CPU, com a conversão de cor feita na placa; tudo o resto, e qualquer falha do hardware, segue pelo FFmpeg em software, automaticamente e sem parar a cue. / The engine picks a path per file: GPU hardware decode (D3D11VA) for H.264, HEVC, VP9 and AV1 with colour conversion on the GPU; everything else, and any hardware failure, falls back to FFmpeg software decoding automatically.
- **Verificar ficheiro:** um botão que testa se um ficheiro vai tocar bem **neste** computador e responde com um veredito claro (verde, amarelo ou vermelho) e o caminho que vai ser usado. Nada é alterado nem convertido. / A button that checks whether a file will play well on **this** computer and answers with a clear verdict and the path that will be used. Nothing is changed or converted.
- **Otimizar vídeo:** converte os vídeos que este computador (ou outro, por perfil exportado) não toca bem, mostra o tamanho, o tempo e o que se perde, verifica a cópia antes de a usar e o show só a toca enquanto bater com o original. / Converts the videos this computer (or another one, via an exported profile) cannot play smoothly, shows size, time and what is lost, verifies the copy before using it, and the show plays it only while it matches the original.
- **Pré-carregamento** das duas cues seguintes e vigilância de descodificadores bloqueados (com plano B para software). / Preload of the next two cues and stall detection with a software fallback.
- Estatísticas de reprodução por cue na API (`cue.playback`). / Per-cue playback statistics in the API.

**Honestidade sobre o estado / Honest status:** a descodificação por hardware só foi verificada numa AMD Radeon PRO W6800; NVIDIA e Intel **ainda não foram testadas**. o HAP direto para a placa gráfica e o "Otimizar vídeo" também só foram verificados nessa máquina, com clips minúsculos. Detalhes e limites conhecidos em [docs/MEDIA.md](docs/MEDIA.md). / Hardware decoding has only been verified on an AMD Radeon PRO W6800; NVIDIA and Intel are **not tested yet**. Direct-to-GPU HAP and "Optimize video" have also only been verified on that machine, with tiny clips.

## Estabilidade / Stability

- Motor e interface em processos separados / Engine and UI in separate processes
- Watchdog com heartbeat: crash **ou** bloqueio → reinício com `--recover`, mesmo cue e posição / Heartbeat watchdog: crash **or** hang → restart with `--recover`, same cue and position
- Estado do show gravado de forma atómica 2×/s / Show state saved atomically twice per second
- Frame hold: se a descodificação atrasar, fica o último frame / If decoding stalls, the last frame stays up
- Ficheiros corrompidos dão erro na cue, não crash / Corrupted files error the cue, never crash
- Fallback para renderização por software (WARP) se a GPU falhar / Software rendering fallback if the GPU fails
- Sem protetor de ecrã, suspensão ou caixas de erro do Windows / No screensaver, sleep or Windows error dialogs
- Minidumps em `%LOCALAPPDATA%\SmartPlayer\crashes`, logs em `%LOCALAPPDATA%\SmartPlayer\logs`
- Show Mode: bloqueia edição e paragem do motor / locks editing and engine shutdown
- Arranque com o Windows (tarefas agendadas, sem administrador): depois de um reinício o motor espera pelo teu go (saída a preto) ou retoma sozinho, à escolha; o watchdog também é vigiado / Start with Windows (scheduled tasks, no admin): after a PC restart the engine waits for your go (black output) or resumes by itself, your choice; the watchdog is supervised too
- Preparar o PC (Windows Update, energia, antivírus): [docs/SHOW-PC.md](docs/SHOW-PC.md)

O catálogo completo do que pode falhar e do que o sistema deve fazer está em [docs/FAILURE-MODES.md](docs/FAILURE-MODES.md).

## Controlo remoto / Remote control

O motor expõe uma API HTTP/WebSocket (estado, tempo restante e controlo), isolada do playback, descrita em [docs/API.md](docs/API.md). Há um módulo próprio para o [Bitfocus Companion](companion-module-smartplayer/) que a usa. / The engine exposes an HTTP/WebSocket API (state, time remaining and control), isolated from playback, described in [docs/API.md](docs/API.md). A dedicated Bitfocus Companion module is included.

## Compilar / Build

Requisitos / Requirements: Windows 10/11 x64, Visual Studio 2022, CMake ≥ 3.24, Qt 6.8 (msvc2022_64).

```powershell
powershell -ExecutionPolicy Bypass -File scripts/fetch-deps.ps1   # FFmpeg (LGPL, shared)
cmake -S . -B build -G "Visual Studio 17 2022" -A x64 -DCMAKE_PREFIX_PATH=C:/Qt/6.8.3/msvc2022_64
cmake --build build --config Release
ctest --test-dir build -C Release
```

Os executáveis ficam em `build/bin`. O núcleo (`src/core`) e os testes compilam também em Linux (`-DSMARTPLAYER_BUILD_STUDIO=OFF`). / Executables end up in `build/bin`. The core and its tests also build on Linux.

Os testes do Qt (`smartplayer_ui_tests`) devem ser corridos através do `ctest`, não diretamente. / Run the Qt tests through `ctest`, not directly.

## Origem / Origin

O Smart Player nasce da junção do melhor de dois projetos internos da equipa, sem alterar nenhum deles: a arquitetura de três processos, o núcleo testado e o instalador vêm do VIDEOHOST PLAYER; o ícone e as funcionalidades a portar (routing por cue, overlay de confiança, `--selftest`, backups rotativos, etc.) vêm do Smart Play Cue. Ver [docs/ROADMAP.md](docs/ROADMAP.md).

## Documentação / Docs

- [Arquitetura / Architecture](docs/ARCHITECTURE.md)
- [Media: veredito, caminhos de reprodução e limites / Media: verdicts, playback paths and limits](docs/MEDIA.md)
- [API](docs/API.md)
- [Falhas e comportamento esperado / Failure modes](docs/FAILURE-MODES.md)
- [Preparar o PC de show / Show PC setup](docs/SHOW-PC.md)
- [Roadmap](docs/ROADMAP.md)
- [Componentes de terceiros / Third-party notices](NOTICE.md)

## Licença / License

Distribuído sob a [licença MIT](LICENSE). Copyright (c) 2026 Smartchoice. Os componentes de terceiros mantêm as suas próprias licenças, ver [NOTICE.md](NOTICE.md). / Released under the [MIT License](LICENSE). Third-party components keep their own licenses, see [NOTICE.md](NOTICE.md).
