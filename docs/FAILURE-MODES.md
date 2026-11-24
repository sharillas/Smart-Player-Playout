# Catálogo de falhas / Failure modes

Documento vivo: lista o que pode correr mal num show ao vivo e o que o Smart Player **deve** fazer em cada caso. É a especificação de fiabilidade e a base do plano de testes (harness de falhas, ver `ROADMAP.md`, Fase 1).

Estados: **Herdado** = já existe no código vindo do VIDEOHOST PLAYER (ver `ARCHITECTURE.md`), ainda por validar no harness · **Portar** = existe no Smart Play Cue e falta aqui · **Por fazer** = não existe em nenhum dos dois · **Por verificar** = não sabemos ainda.

Uma falha só passa a "Coberto" quando houver um teste automático que a provoca e confirma o comportamento esperado.

## Processos

| ID | Falha | Comportamento esperado | Estado |
|---|---|---|---|
| F01 | Crash do motor | Watchdog relança com `--recover`, mesma cue e posição | Herdado |
| F02 | Motor bloqueado (hang) | Heartbeat parado 4 s → o watchdog termina e relança | Herdado |
| F03 | Crash ou fecho do Studio | O show continua; o Studio volta a adotar o show a correr | Herdado |
| F04 | Crash do watchdog | Alguém tem de o relançar (o motor sozinho não se vigia) | Feito: a tarefa agendada "Smart Player Guard" (de minuto a minuto, `IgnoreNew`) corre `smartplayer-watchdog --startup`; se o motor ainda vive, o novo watchdog adota-o (mesmo PID, o vídeo não pisca) |
| F05 | Dois motores ao mesmo tempo | O segundo sai com o código 10 e tenta de novo em 3 s | Herdado |
| F06 | Motor a falhar em ciclo | Backoff de 5 s entre tentativas, nunca desiste | Herdado |

## GPU, vídeo e ficheiros

| ID | Falha | Comportamento esperado | Estado |
|---|---|---|---|
| F10 | Driver/GPU perdido (TDR) | Recuperar sem o público notar. O motor sai com o código 4 e é relançado; o Smart Play Cue recriava o dispositivo D3D11 sem reiniciar | Herdado (reinício) / Portar (recriar sem reiniciar) |
| F11 | GPU indisponível | Renderização por software (WARP) | Herdado |
| F12 | Ficheiro corrompido ou ilegível | Erro na cue, nunca crash; o show segue | Herdado |
| F13 | Descodificação atrasada (disco lento, unidade de rede) | Frame hold: fica o último frame | Herdado (testar com I/O lento) |
| F14 | Ficheiro em falta na playlist | Avisar **antes** do show (verificação pré-show) e nunca bloquear em palco | Por fazer |
| F15 | Frames de vsync perdidos | Contador visível e enviado por OSC | Portar |
| F16 | Ficheiro "que acaba logo" | Nada avança antes de 250 ms (evita disparar cues em cadeia) | Herdado |

## Áudio e saídas

| ID | Falha | Comportamento esperado | Estado |
|---|---|---|---|
| F20 | Placa de som removida ou a falhar | O vídeo nunca espera pelo som; o áudio tenta reabrir de segundo a segundo | Herdado |
| F21 | Monitor ou projetor desligado | Abre uma pré-visualização e volta ao ecrã quando ele reaparece | Herdado |
| F22 | Windows reordena os ecrãs | A saída segue o nome do dispositivo (`\\.\DISPLAY2`), não a ordem | Herdado |
| F23 | Runtime NDI em falta | A saída NDI fica em erro; o resto continua | Herdado |
| F24 | Protetor de ecrã, suspensão, caixas de erro do Windows | Bloqueados | Herdado |

## Sistema e dados

| ID | Falha | Comportamento esperado | Estado |
|---|---|---|---|
| F30 | Reinício do PC ou corte de energia | Arrancar sozinho no início de sessão e retomar o estado do show | Feito: tarefa "Smart Player Logon" (15 s depois do início de sessão). Por omissão arranca em estado seguro (saída a preto, faixa Retomar/Descartar no Studio); configurável para retoma automática. Sair de propósito grava uma marca e o Guard não ressuscita nada. BIOS e início de sessão automático: [SHOW-PC.md](SHOW-PC.md) |
| F31 | Corte durante uma gravação | Ficheiros gravados de forma atómica; nunca ficam a meio | Herdado |
| F32 | Projeto corrompido | Cair automaticamente numa cópia de segurança; backups rotativos com data (5 cópias) | Portar |
| F33 | Falta de memória ou fuga | Filas limitadas; ensaio de 72 h a medir memória | Herdado (testar) |
| F34 | Disco cheio por logs | Rotação e limite de tamanho dos logs | Por verificar |
| F35 | Relógio do sistema muda (NTP, hora de verão) | A reprodução não pode saltar nem encravar | Por verificar |
| F36 | Atualização ou instalador a meio do show | Nunca atualizar com o Show Mode ligado (atualizações desligadas por agora) | Herdado |

## Operador e controlo externo

| ID | Falha | Comportamento esperado | Estado |
|---|---|---|---|
| F40 | Fecho acidental da saída (Alt+F4, Escape) | A saída ignora Alt+F4; o Smart Play Cue exige Ctrl+Shift+Esc para fechar | Herdado (Alt+F4) / Portar (Ctrl+Shift+Esc) |
| F41 | Edição acidental em direto | Show Mode bloqueia edição e paragem do motor | Herdado |
| F42 | OSC malformado ou em excesso | Descodificação testada com dados aleatórios; só aceita o IP do Companion | Herdado |
| F43 | GO no último cue ou cue inexistente | Aviso, nunca estado inválido | Por verificar |
| F44 | Cliente da API lento, bloqueado ou malicioso (muitas ligações, pedidos enormes, frames inválidos, comandos em excesso) | Limites por ligação (16 clientes, cabeçalho 8 KB/5 s, mensagem 64 KB, fila 256 KB, 50 cmd/s, ping/pong 20 s); a rede corre noutra thread, o playback nunca espera por ela | Parcial: codec testado com dados aleatórios; fuzz e cliente lento verificados à mão (fps constante) |
| F45 | Porta da API ocupada, ou `engine_config.json` com `api` em falta/corrompido | O motor arranca na mesma e volta a tentar a cada 5 s; a configuração cai nas omissões seguras (127.0.0.1:8088, sem token) | Parcial: leitura da configuração testada; porta ocupada verificada à mão |
| F46 | O Studio morre ou fecha | Motor e API não são afetados: Companion e janelas externas mantêm o controlo do show | Verificado à mão (Studio morto, show a ser controlado pela API) |
| F47 | Página web ou programa não autorizado a tentar controlar a API | Com token: 401 sem ele; sem token: só `Host` IP/localhost e `Origin` igual ao `Host`; lista branca de comandos (carregar projeto, parar o motor e definir configurações não passam pela rede) | Parcial: token, confiança e lista branca testados no núcleo; 401/403 verificados à mão |
| F48 | O PC só tem um ecrã (ou o monitor externo é desligado a meio do show), ou a saída está configurada no ecrã principal: uma saída Display ia ocupar o ecrã do operador | O motor nunca ocupa o único ecrã nem o principal do Windows: abre uma janela pequena e normal (640×360, canto do ecrã, sem erro) e passa a ecrã inteiro sozinho quando um segundo ecrã for ligado (verifica a cada 2 s e em `WM_DISPLAYCHANGE`) | Regra testada no núcleo (`decideOutputPlacement`); janela verificada à mão com `SMARTPLAYER_SIMULATE_DISPLAYS=1` e com a saída no ecrã principal de 2 ecrãs (656×399 no canto, `ok: true`); desligar um monitor a quente por verificar |
| F49 | O operador precisa de largar tudo (cue errada no ar, fade preso, test card esquecido) sem esperar por fades | `panic` (botão de um clique, API, OSC): para sem fade nem crossfade, saída preta, test card e estado seguro desligados, estado gravado sem cue; o show recomeça do zero | Teste de protocolo e API; verificado contra o motor real |

| F50 | O perfil da máquina guardado está desatualizado (placa, driver ou FFmpeg mudaram) e o veredito fica errado | O perfil só é usado se tiver a mesma versão do FFmpeg, menos de 30 dias e for legível; senão volta a ser medido e gravado (atómico). Uma sondagem que falha deixa tudo "desconhecido", nunca "suportado" | Testado no núcleo (perfil velho, outra versão, lixo e forçado); mudança de driver sem mudar o FFmpeg só é apanhada ao fim de 30 dias |
| F51 | Dizer "verde" sem ter descodificado nada (teste em falta, falhado ou lento) | Sem teste real de descodificação nunca há verde (exceto imagens fixas e áudio); o teste mede a pior de 3 amostras, tem limite de 20 s e corre em segundo plano com prioridade mínima | Testado com clips de vários codecs e ficheiros partidos; o NotchLC real de 16 GB dá vermelho (0,47x) nesta máquina |
| F52 | O hardware de vídeo falha ao abrir ou a meio (driver, sessões esgotadas, formato que a placa não faz) | Tenta-se sempre o hardware primeiro; qualquer recusa, erro ou frame que não se converte reabre o descodificador em software no último tempo entregue e a cue segue (`fellBack` na API, aviso no log). Só 4:2:0 de 8 e 10 bits vai para hardware | Testado com a falha forçada (`SMARTPLAYER_TEST_FORCE_HW_FAIL=1`) no descodificador e à mão no motor real (todas as cues tocam, incluindo as pré-carregadas); NVIDIA e Intel por verificar |
| F53 | Um descodificador bloqueia (o ficheiro deixa de dar frames) com a cue a tocar | O ecrã mantém o último frame; passado `max(1 s, 20 frames)` sem frame novo reabre-se **uma vez** em software no tempo atual (`stalled`); um segundo bloqueio só se regista. Nunca bloqueia o render loop | Só a lógica pura (`StallWatch`) está testada; **não houve um bloqueio real nem simulado no motor** |
| F54 | Pré-carregamento com a cue alterada ou removida (ou outro ponto de arranque) | A cópia pré-carregada só se adota se cue, ficheiro, In, Out, passagens, velocidade e ponto de arranque coincidirem (`adoptDecision`); senão descarta-se e abre a frio. Uma cue apagada ou fora das 2 seguintes é descartada | Testado a tabela de decisão no núcleo e à mão: apagar a cue pré-carregada e tocar a seguinte toca sem erro |
| F55 | Um pacote HAP com Snappy, secções ou tamanhos inválidos (ficheiro estragado, ou uma variante que o caminho direto não lê) | Esse pacote passa ao descodificador do FFmpeg, sem reabrir nem mexer no tempo; depois de 5 falhas seguidas o resto do ficheiro segue pelo FFmpeg (`fellBack`, aviso no log). Nenhum dado do pacote escolhe um tamanho de memória sem limite (1 GiB por pacote Snappy, 1024 chunks, 16384 px) | Testado com ruído aleatório e 200 pacotes alterados byte a byte (nunca rebenta, nunca bloqueia), com um ficheiro de miolo estragado e com a falha forçada (`SMARTPLAYER_TEST_FORCE_HAP_FAIL=1`) no descodificador e à mão no motor real (as 4 cues tocam em software com `fellBack`) |
| F56 | Uma variante HAP que não tocamos (HAP R, HDR, só-alpha) ou o HAP Q Alpha (de duas imagens) | O veredito diz "não suportado" para HAP R, HDR e só-alpha; o HAP Q Alpha não usa o caminho direto (o parser recusa-o) e segue o FFmpeg em software, com o teste real a decidir o veredito. Nunca se toca mal | Testado no núcleo (parser e política); **o HAP Q Alpha nunca foi tocado com um ficheiro real** (o codificador desta build não o gera) |
| F57 | A placa não amostra BC1/BC3, o renderizador é por software (WARP) ou o dispositivo perdeu-se | Sem caminho direto: o HAP toca pelo FFmpeg em software (`Renderer::hapDirectAvailable()` é falso em WARP; o `CuePlayer` também não o liga com o dispositivo perdido; a perda em si é a F10) | Testado a política no núcleo; WARP e placas sem BC só verificados pela lógica, **não numa máquina real** |
| F58 | A cópia otimizada está corrompida, desatualizada (o original mudou), em falta ou foi trocada | `playablePath` só a usa se existir com o tamanho da identidade e a fonte tiver o mesmo tamanho e hash (início e fim); senão toca o **original**, regista um aviso uma vez por cue e a API diz `cue.playback.optimized = "stale"`. Uma conversão nunca deixa um nome final sem passar a verificação (reabre, pacotes, duração, 1.º frame) e usa `.part` até lá | Testado no núcleo (`resolveOptimized` e `playablePath`, todos os casos), na conversão (reutilização, cancelamento, sem `.part`) e à mão no motor real (válida, fonte editada, cópia apagada). **A reconfirmação da fonte no fim da conversão não tem teste.** Uma cópia com o mesmo tamanho mas o miolo estragado só se apanha pelo plano B do descodificador (F52, F53, F55)** |
| F59 | Uma conversão a competir com um espetáculo (CPU, disco) | O otimizador recusa-se em Show Mode com o motor vivo (`show_state.json` com menos de 5 s; saída 2) e a janela só abre em modo Preparar; uma conversão de cada vez, prioridade abaixo do normal e metade dos núcleos. **Fora do Show Mode corre**, por isso pode tirar CPU a uma cue que esteja a tocar enquanto se prepara | A recusa (saída 2) e o `--force` estão testados no processo real; **o mutex (saída 5) não tem teste e o impacto numa cue a tocar nunca foi medido** |
| F60 | Disco cheio ou lento durante a conversão | Só começa com espaço livre >= estimativa x 1,2 (a janela explica e bloqueia o botão); se o disco enche a meio, a conversão falha, apaga o `.part` e o original fica intacto; o `.part` de uma conversão morta apaga-se no arranque do otimizador seguinte. Disco lento só alonga o tempo | Testado com espaço livre simulado e com um `.part` antigo; **um disco realmente cheio nunca foi provocado** |

## Verificação pré-show

Antes de um show o operador deve poder correr uma verificação automática que toca cada cue, confirma ficheiros, saídas e áudio, e devolve um relatório com código de saída. O Smart Play Cue já tem isto (`--selftest`): **Portar**.

## Como se testa (harness de falhas)

Para cada linha "Herdado" ou "Portar", um teste automático que provoca a falha (matar o motor, bloquear o motor, desligar um ecrã, remover a placa de som, corromper um ficheiro, reiniciar o PC) e confirma o comportamento esperado, mais um ensaio contínuo de 72 h. Ver `ROADMAP.md`, Fase 1.
