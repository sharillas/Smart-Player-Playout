# Roadmap

O Smart Player junta o melhor de dois projetos internos, sem alterar nenhum deles: a base técnica (arquitetura de três processos, núcleo testado, instalador) vem do **VIDEOHOST PLAYER**; o ícone e as funcionalidades a portar vêm do **Smart Play Cue**. Prioridade número 1: o output nunca pode cair.

## Fase 0: base (feita)
- [x] Código de partida: VIDEOHOST PLAYER 0.11.0, com nome, ícone (do Smart Play Cue) e créditos do Smart Player
- [x] Nomes internos próprios (`smartplayer-*`, pipes, memória partilhada, `%LOCALAPPDATA%\SmartPlayer`, `.smartplayer`): podem coexistir com o VIDEOHOST PLAYER no mesmo PC
- [x] Instalador com AppId novo (não atualiza nem desinstala o VIDEOHOST PLAYER)
- [x] Atualizações automáticas desligadas (`kUpdateRepo` vazio) para não apontar para repositórios de outros projetos
- [x] Testes do núcleo a passar em Linux com ASan/UBSan após a renomeação
- [x] Compilação completa em Windows (motor + Studio + watchdog) em Release com MSVC 14.44, Qt 6.8.3 e FFmpeg 9.0, sem erros; teste do núcleo a passar. Instalador (Inno Setup) por gerar

## Fase 1: fiabilidade primeiro
- [ ] Catálogo de falhas (`FAILURE-MODES.md`) revisto pela equipa
- [ ] Harness de falhas automático: matar/bloquear o motor, desligar ecrã, remover placa de som, ficheiro corrompido, reinício do PC
- [ ] Ensaio contínuo de 72 h com medição de memória, CPU e frames perdidos
- [x] Arranque automático no início de sessão com estado seguro ou retoma (F30) e vigilância do próprio watchdog (F04): tarefas agendadas Logon e Guard, adoção do motor, prioridade alta do motor, script "modo show" do PC ([SHOW-PC.md](SHOW-PC.md))
- [ ] Backups rotativos do projeto com data e recuperação automática de projeto corrompido (do Smart Play Cue, F32)
- [ ] Verificação pré-show `--selftest` com código de saída e relatório (do Smart Play Cue)
- [ ] Verificação de ficheiros em falta antes do show (F14)
- [ ] Contador de frames perdidos (vsync) no rodapé e por OSC (do Smart Play Cue, F15)

## Fase 2: paridade com o Smart Play Cue (sem layers)
- [ ] Routing de cada cue para um ecrã específico
- [ ] Overlay de confiança no palco (cue atual + tempo restante)
- [ ] Deinterlace automático para conteúdo 1080i
- [ ] Modo kiosk por linha de comandos (abrir projeto, saída e arranque automático)
- [ ] Recriar o dispositivo D3D11 após perda de GPU sem reiniciar o motor (F10)
- [ ] Saída fechada só com Ctrl+Shift+Esc (F40)
- [x] API do motor (estado, tempo restante e controlo por HTTP/WebSocket, isolada do playback) e módulo Companion próprio "Smart Player" (`companion-module-smartplayer/`, ver `API.md`); falta só importar o `.tgz` no Companion e confirmar num show de teste
- [ ] Controlo OSC: manter o protocolo do Mitti e, se fizer falta, o namespace `/stageplayout/...` do Smart Play Cue (o módulo Companion novo já usa a API do motor)
- [x] Redesenho da interface, fases 1–2 (spec `docs/superpowers/specs/2026-11-23-gui-redesign-design.md`): tema escuro com tokens, página **Espetáculo** (faixa de tempo por cores, PROGRAMA, medidores estilo hardware, fade out / fade out e manter, "No fim deste cue" com escolha única, cartão A SEGUIR + GO/Pausa/Stop); Qt Widgets mantém-se. Falta: fase 3 (Preparar: inventário das opções técnicas de cada cue, com o utilizador) e fase 4 (diálogos) e os acertos visuais depois de ver o Espetáculo em palco

## Fase 3: desempenho
- [x] Fase A dos codecs: perfil da máquina, análise, teste de descodificação, veredito e botão **Check file...** (ver `MEDIA.md`)
- [x] Descodificação por hardware (D3D11VA, H.264 e HEVC 4:2:0, 8 bits verificado e 10 bits só com texturas sintéticas) sem cópia para a CPU, cor na placa e plano B automático (fase B; verificado só na AMD W6800, NVDEC/Intel por validar)
- [x] HAP / HAP Q descodificado na GPU (fase C: HAP, HAP Alpha e HAP Q; plano B por pacote para o FFmpeg; verificado só na AMD W6800, NVIDIA e Intel por validar; HAP Q Alpha fora de âmbito)
- [x] Pré-carregamento das 2 cues seguintes (fase B)
- [x] Fase D dos codecs: **Optimize video...** converte para HAP ou H.264 só com frames-chave, com verificação, cópia ligada à cue e o motor a tocá-la só se bater com a fonte (ver `MEDIA.md`); testada com clips minúsculos na AMD W6800, **não com ficheiros grandes**

## Fase 4: saídas e controlo
- [ ] Saída Blackmagic DeckLink / UltraStudio (precisa do SDK Blackmagic)
- [ ] Saída Spout
- [ ] MIDI, DMX/Art-Net, timecode LTC/MTC

## Fora de âmbito por agora
- Layers (composição com alpha real e blend modes), HAP Alpha como overlay: reavaliar depois da Fase 2
- Mapping, warp e soft-edge (removidos do VIDEOHOST PLAYER na 0.7.0)

## Decisões em aberto
- Repositório de releases/atualizações do Smart Player (até lá, `kUpdateRepo` fica vazio)
- Nome e localização do repositório Git
- Se a interface continua em Qt/C++ ou muda de tecnologia (o motor é independente dela)
