# API do motor (estado, tempo restante e controlo) e módulo Companion "Smart Player"

Estado: desenho aprovado pelo utilizador na conversa de 2026-11-23 ("siga a opção B"); os pormenores abaixo são decisões minhas, marcadas como tal.

## Intenção

O utilizador não quer o countdown como funcionalidade com ecrã próprio. Quer **uma API** que dê o tempo restante da cue no ar (e o resto do estado), para (1) uma janela externa que o mostre e (2) um **módulo Companion próprio, "Smart Player"**, com o nome do produto. Quem controla o show (Companion, janela externa) tem de continuar a funcionar mesmo que o Studio feche ou crashe: o show nunca pode falhar.

## Objetivos

- API de rede **no motor**, versão 1: snapshot por HTTP e fluxo de estado + comandos por WebSocket.
- Módulo Companion novo (`companion-module-smartplayer`), com ações, feedbacks, variáveis e presets.
- O Studio perde a janela de countdown, a página web do countdown e o servidor HTTP do countdown (`CountdownServer`).
- O núcleo portável (HTTP/WebSocket, JSON de estado, configuração) é testado em Linux e Windows.

## Não-objetivos

- A janela externa em si (só a API que a alimenta; fica um exemplo mínimo na documentação).
- TLS, mDNS/descoberta, autenticação por utilizador.
- Alterar a GUI do Studio (projeto separado) e o OSC do Mitti, que ficam como estão.
- Mexer nos repositórios originais; o módulo do Smart Play Cue só serve de leitura.

## Anti-objetivos (seria falha mesmo que funcionasse)

- Qualquer falha da API (porta ocupada, cliente lento, pacote malformado, exceção) a afetar o playback.
- Expor por rede comandos destrutivos (`shutdown`, `restart`, `load_project`, `set_settings`, `reload_api`).
- A API aberta à rede local por omissão.

## Constrangimentos

- Motor: C++20, Windows, sem Qt; os comandos executam-se só no render loop (`IpcServer::drain`); nenhum estado do motor é partilhado entre threads. A API segue o mesmo padrão.
- O named pipe do motor só aceita **1 cliente** (o Studio): por isso a API é um servidor de rede próprio, não um segundo cliente do pipe.
- Módulo Companion: JavaScript ESM, runtime `node22`, `@companion-module/base ~1.14.0` (como o do Smart Play Cue); WebSocket nativo do Node 22 (`WebSocket` global), sem dependências extra.
- Nomes e textos visíveis em português (interface PT/EN do Studio); a API usa nomes em inglês.

## Abordagens consideradas

- **A. API no Studio** (como o countdown de hoje). Reaproveita código, mas morre com o Studio e o Companion perde o controlo num crash. Rejeitada.
- **B. API no motor, thread isolada** (escolhida pelo utilizador). O estado vem de uma cópia publicada pelo render loop; os comandos entram pela mesma fila do pipe. Custa rede dentro do processo crítico, mitigado por limites e isolamento.
- **C. Processo próprio** que fala com o motor. Máximo isolamento, mas mais uma peça para o watchdog vigiar e o pipe só tem 1 cliente. Fica como plano B se a B se mostrar arriscada.

## Desenho

### 1. Servidor da API (motor)

`ApiServer` (Winsock, `src/engine/api_server.*`) numa thread própria, sockets não bloqueantes com `select`/`WSAPoll`. Só o **protocolo** (parsing HTTP, handshake e frames WebSocket, SHA-1 e base64, comparação do token) vive no núcleo portável, para ser testado: `src/core/.../api_http.h` e `api_ws.h` (nomes à escolha do implementador).

**Estado:** o render loop publica uma cópia (texto JSON pronto + número de versão) a ~20 Hz e sempre que algo muda (cue, estado, projeto). A thread de rede só lê essa cópia (mutex curto). **Comandos:** a thread de rede põe a linha JSON numa fila e o render loop executa-a no mesmo `drain`; a resposta volta pela fila (`std::promise`, como no `IpcServer`). A fila e o `drain` passam a ser partilhados pelo pipe e pela API (extrair de `IpcServer`).

**Limites (decisão minha):** máx. 16 ligações; handshake HTTP em ≤5 s e ≤8 KB; mensagem WebSocket ≤64 KB; buffer de saída por cliente ≤256 KB (cliente lento é fechado); comandos ≤50/s por ligação (excesso é descartado com `ok:false`); `try/catch` por ligação; se o `listen` falhar, regista no log e tenta de novo a cada 5 s; um erro na API nunca propaga para o render loop.

**Endpoints:**
- `GET /api/v1/state` → JSON do estado (abaixo).
- `GET /api/v1/ws` → WebSocket.
- Tudo o resto → 404. Só `GET` e o upgrade; sem corpo, sem escrita por HTTP.

**WebSocket (JSON, uma mensagem por frame de texto):**
- servidor → cliente, ao ligar e depois em cada mudança: `{"type":"playlist", "project":"...", "cues":[{"index":0,"id":"Q1","label":"INTRO","name":"...","duration":12.3,"loops":false}, ...]}` (só quando o projeto/cues mudam) e `{"type":"state", ...}` (estado, a ~10 Hz durante o play e imediatamente em mudanças).
- cliente → servidor: `{"id":7,"cmd":"play","cue":2}` → `{"type":"reply","id":7,"ok":true}` ou `{"type":"reply","id":7,"ok":false,"error":"..."}`. `id` opcional (devolvido tal como veio).
- **Lista branca de comandos** (os do protocolo do motor, mesmos nomes e campos): `ping`, `get_status`, `play`, `transport`, `seek`, `seek_remaining`, `set_show_mode`, `set_test_card`, `resume_show`, `discard_resume`. Qualquer outro → `ok:false,"error":"comando não permitido"`.

**Estado (`/api/v1/state` e mensagens `state`):** `serverTimeMs` (epoch, ms) e:
- `engine`: `version`, `uptime`, `fps`, `showMode`, `testCard`, `awaitingGo`, `resumeCueId`, `resumeTime`, `recovered`;
- `project`: nome;
- `cue`: `index` (−1 = nada), `id`, `label`, `name`, `state` (`stopped|loading|playing|paused|ended|error`), `error`, `elapsed`, `remaining`, `duration` (de uma passagem), `pass`, `infinite`, `next` (`{index,id,label,name}` ou `null`);
- `countdown`: o objeto que `countdownJson()` já produz hoje (`active`, `running`, `loops`, `remaining`, `duration`, `elapsed`, `text`, `cueNumber`, `label`, `cue`, `next`, `media`, `mode`, `state`, `project`), para quem já o usava;
- `outputs`: `[{id,ok,type,detail,error}]`.

**Tempo suave:** o cliente interpola `remaining -= (agora − serverTimeMs)/1000` enquanto `state=="playing"` (e usa o relógio do servidor só como referência); o motor não envia a 60 Hz.

**Segurança:** configuração em `%LOCALAPPDATA%\SmartPlayer\engine_config.json`, campo `api`: `enabled` (por omissão **true**), `port` (8088), `bind` (por omissão `"127.0.0.1"`; `"0.0.0.0"` = todas as placas, ou o IP de uma placa), `token` (vazio = sem token). Com token, todos os pedidos exigem `Authorization: Bearer <token>` ou `?token=<token>`; falha → `401`, comparação em tempo constante. A porta nunca é aberta à rede sem o utilizador a escolher no Studio.

**Recarregar sem reiniciar:** novo comando só do pipe, `reload_api`: o motor volta a ler o `engine_config.json` e religa o listener (sem tocar no playback). O Studio grava o ficheiro e envia `reload_api`; se o Studio não estiver, o motor lê o ficheiro ao arrancar.

### 2. Studio

- Remover `CountdownServer`, `CountdownWindow`/`CountdownView`, a ação Ctrl+T, o recurso `web/countdown.html` e as preferências do countdown que só serviam a janela/página. O que o Studio mostra no preview e na lista (tempos) continua a usar `computeCountdown`/`advanceCountdown` do núcleo.
- Separador "Rede": o bloco "Countdown na rede" passa a **"API do motor"**: ligar/desligar, placa de rede (a mesma combo do OSC), porta, token, e os URLs resultantes (`http://IP:porta/api/v1/state`, `ws://IP:porta/api/v1/ws`). Gravar escreve `engine_config.json` e envia `reload_api`; sem motor ligado, só grava.
- O OSC do Mitti fica.

### 3. Módulo Companion "Smart Player"

Pasta `companion-module-smartplayer/` na raiz do repositório. Manifest: `id` `smartplayer`, nome "Smartchoice: Smart Player", `products` `["Smart Player"]`, `runtime` `node22`. Estrutura: `main.js` (instância, ligação), `actions.js`, `feedbacks.js`, `variables.js`, `presets.js`, `package.json`, `companion/manifest.json`, `README.md` (PT), `scripts/smoke.mjs` (liga ao motor e imprime o estado, para teste manual).

- **Configuração:** host, porta (8088), token (opcional).
- **Ligação:** WebSocket nativo; reconexão com recuo (1 s → 10 s); estado `ok`/`connecting`/`connection_failure` visível no Companion; ao reconectar volta a pedir tudo (o servidor reenvia `playlist` e `state`).
- **Ações:** tocar cue (escolha na lista vinda da playlist, por índice), tocar a seguinte, tocar a anterior, pausa/retomar/alternar/parar, ir para faltar N segundos (`seek_remaining`), Show Mode (ligar/desligar/alternar), cartão de teste, retomar show, descartar posição.
- **Variáveis:** `time_remaining` (`mm:ss`), `time_remaining_s`, `time_elapsed`, `time_duration`, `cue_id`, `cue_label`, `cue_name`, `next_cue_name`, `state`, `show_mode`, `awaiting_go`, `project`, `connected`. As de tempo são atualizadas ~10×/s localmente por interpolação.
- **Feedbacks (booleanos):** estado (a tocar/pausa/parado), cue ativa (por índice), tempo restante abaixo de N segundos (aviso) e abaixo de M (perigo), Show Mode ligado, à espera de go, cartão de teste ligado, ligado ao motor.
- **Presets:** por categorias (Cues, Transporte, Tempo restante, Show Mode), com cores do feedback de aviso/perigo (laranja/vermelho).

## O que fica ao implementador

Nomes de ficheiros e classes no motor e no núcleo; tamanhos de buffer dentro dos limites acima; formato exato dos números (segundos com 3 casas); a escolha entre `select` e `WSAPoll`; estilo e ícones dos presets.

## Verificação

- Núcleo (Linux + Windows, ASan/UBSan): vetores de teste SHA-1/base64 (RFC 6455: a chave `dGhlIHNhbXBsZSBub25jZQ==` dá `s3pPLMBiTxaQ9kYGzzhZRbK+xOo=`), frames WebSocket (codificar/descodificar, mascarados, fragmentados, tamanhos limite, dados aleatórios sem crash), parsing HTTP (pedidos malformados, demasiado longos), lista branca de comandos, token (incluindo comprimentos diferentes), JSON de estado, `engine_config.json` com `api` em falta/corrompido (cai nas omissões seguras).
- Motor (manual, Windows): `curl` ao `/api/v1/state`; `scripts/smoke.mjs`; `play`/`transport` por WebSocket com o Studio fechado; matar o Studio e confirmar que a API continua; encher a ligação com um cliente lento e ver o playback intacto; porta ocupada → motor arranca na mesma.
- Módulo: `npm run package` gera o `.tgz`; carregar no Companion e confirmar as variáveis, os feedbacks e as ações num show de teste.
