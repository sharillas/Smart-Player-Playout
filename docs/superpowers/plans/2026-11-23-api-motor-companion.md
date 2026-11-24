# API do motor e módulo Companion "Smart Player" - Plano de implementação

> **Para quem executa:** REQUIRED SUB-SKILL: superpowers:executing-plans (execução nativa, tarefa a tarefa, no mesmo PC). Os passos usam caixas `- [ ]`. **Sem commits** (regra deste repositório: só quando o utilizador pedir; nunca com co-autor Claude). `BUILD+TEST` = `cmd /c "call H:\Tools\msvc\setup_x64.bat >nul 2>&1 && cd /d H:\Smart-Player\build && C:\Users\smartvideodesktop01\AppData\Roaming\python\Python312\Scripts\ninja.exe > b.log 2>&1 && C:\Users\smartvideodesktop01\AppData\Roaming\python\Python312\site-packages\cmake\data\bin\ctest.exe --output-on-failure > ct.log 2>&1"` e ler o fim de `b.log` e `ct.log`. Edições de ficheiros com scripts Python que preservam UTF-8 e fins de linha (ver `H:\Tools\t5.py` como modelo).

**Objetivo:** o motor serve uma API de rede (estado, tempo restante e controlo) que sobrevive ao Studio, e existe um módulo Companion próprio "Smart Player" que a usa.

**Arquitetura:** o protocolo de rede (HTTP, WebSocket, SHA-1/base64, token) e os JSON de estado vivem no núcleo portável e são testados; o `ApiServer` do motor (Winsock, thread própria) só move bytes e usa a mesma fila de comandos do pipe, executada no render loop; o Studio perde o countdown em ecrã e passa a configurar a API; o módulo Companion é JavaScript ESM com o `WebSocket` nativo do Node 22.

**Tecnologia:** C++20, Winsock2, nlohmann_json (já no núcleo), Qt 6.8 (Studio), Node 22 e `@companion-module/base ~1.14.0`.

**Spec:** `docs/superpowers/specs/2026-11-23-api-motor-companion-design.md`

## Restrições globais

- O render loop nunca espera pela rede; nenhum estado do motor é partilhado entre threads (só a cópia JSON publicada e a fila de comandos).
- Lista branca da API: `ping`, `get_status`, `play`, `transport`, `seek`, `seek_remaining`, `set_show_mode`, `set_test_card`, `resume_show`, `discard_resume`. `reload_api` só pelo pipe.
- Omissões seguras: `api.enabled=true`, `port=8088`, `bind="127.0.0.1"`, `token=""`; porta fora de 1024..65535 volta a 8088; `bind` e `token` limitados a 64 e 128 caracteres.
- Limites: 16 ligações; cabeçalhos HTTP ≤8 KB e ≤5 s; mensagem WebSocket ≤64 KB; saída por cliente ≤256 KB (excedeu: fecha); ≤50 comandos/s por ligação.
- Nomes visíveis ao utilizador em PT e EN (`tr()` + `python scripts/translations.py` e `--check`). Não alterar os repositórios originais.

## Review Focus

1. Cliente WebSocket que liga e não lê (buffer de saída cheio) não pode abrandar nem bloquear o render loop; é fechado. (Task 5)
2. Porta 8088 ocupada ou `bind` a um IP que não existe: o motor arranca na mesma, regista no log e volta a tentar. (Task 5)
3. Pedido HTTP malformado, gigante ou lento, frame WebSocket com tamanho absurdo ou dados aleatórios: fecha a ligação, nunca crasha. (Tasks 1 e 5)
4. Token errado ou em falta → 401; `shutdown`, `restart`, `load_project`, `set_settings` e `reload_api` por WebSocket → `ok:false`. (Tasks 3 e 6)
5. Studio fechado ou morto: a API continua a responder e a controlar. (Task 6)
6. `engine_config.json` sem `api`, com `api` corrompido ou com a porta 0: omissões seguras, nunca a API aberta à rede. (Task 2)

---

## Task 1: Protocolo de rede portátil (HTTP, WebSocket, SHA-1, base64, token)

**Files:** Create `src/core/include/smartplayer/core/api_codec.h`, `src/core/api_codec.cpp` (acrescentar ao `src/core/CMakeLists.txt`); Test `tests/core_tests.cpp`.

**Interfaces - Produces** (`namespace smartplayer::api`):
```cpp
std::string sha1(const std::string& data);                 // 20 bytes em bruto
std::string base64Encode(const std::string& bytes);
std::string wsAcceptKey(const std::string& clientKey);     // base64(sha1(key + "258EAFA5-E914-47DA-95CA-C5AB0DC85B11"))
struct HttpRequest { std::string method, path, query; std::map<std::string, std::string> headers; /* nomes em minúsculas */ };
enum class HttpParse { Incomplete, Bad, Ok };
HttpParse parseHttpRequest(const std::string& buffer, HttpRequest& out); // Ok quando há "\r\n\r\n"; Bad se >8192 bytes sem fim, método != GET, ou linha inicial inválida
std::string queryParam(const std::string& query, const std::string& name); // percent-decoded, "" se não existir
bool isWebSocketUpgrade(const HttpRequest&);               // Upgrade: websocket + Connection contém upgrade + Sec-WebSocket-Key
std::string extractToken(const HttpRequest&);              // "Authorization: Bearer X" ou ?token=X
bool tokenMatches(const std::string& expected, const std::string& given); // expected vazio => true; tempo constante
std::string httpResponse(int status, const std::string& contentType, const std::string& body); // com Content-Length e "Connection: close"
std::string wsHandshakeResponse(const std::string& clientKey);
std::string wsEncodeText(const std::string& payload);      // frame de servidor (sem máscara), FIN=1
std::string wsEncodeClose(std::uint16_t code);
std::string wsEncodePong(const std::string& payload);
struct WsMessage { enum Type { Text, Close, Ping, Pong } type = Text; std::string payload; };
class WsParser {                                           // frames de cliente (com máscara); junta fragmentos
public:
    enum class Status { NeedMore, Message, Error };
    void feed(const char* data, std::size_t size);
    Status next(WsMessage& out);                           // Error: frame sem máscara, tamanho >65536, opcode binário/inválido, controlo fragmentado
};
```

- [ ] **Step 1: Escrever os testes que falham** - `static void testApiCodec()` em `tests/core_tests.cpp`, chamado em `main` depois de `testEnginePriority()`: `base64Encode("Man")=="TWFu"`, `"Ma"=="TWE="`, `""==""`; `sha1("abc")` em hex é `a9993e364706816aba3e25717850c26c9cd0d89d`; `wsAcceptKey("dGhlIHNhbXBsZSBub25jZQ==")=="s3pPLMBiTxaQ9kYGzzhZRbK+xOo="` (RFC 6455); `parseHttpRequest("GET /api/v1/state?token=a%20b HTTP/1.1\r\nHost: x\r\nAuthorization: Bearer T1\r\n\r\n")` é `Ok` com `path=="/api/v1/state"`, `queryParam(query,"token")=="a b"`, `extractToken`=="T1" (e com `?token=Q2` sem cabeçalho =="Q2"); metade do pedido → `Incomplete`; `"POST / HTTP/1.1\r\n\r\n"` → `Bad`; 9000 bytes sem `\r\n\r\n` → `Bad`; pedido de upgrade válido → `isWebSocketUpgrade`; `tokenMatches("", "x")` true, `("abc","abc")` true, `("abc","abd")` false, `("abc","ab")` false; `httpResponse(401, "text/plain", "no")` contém `401`, `Content-Length: 2` e `Connection: close`; `wsEncodeText` de 5, 200 e 70000 bytes tem cabeçalhos de 2, 4 e 10 bytes; `WsParser` aceita um frame de texto mascarado "hi" (construído no teste com a máscara 0x01020304), junta dois fragmentos (FIN=0 + continuação), devolve `Ping`/`Close`, dá `Error` a um frame sem máscara, a um de 70000 bytes e a um opcode 0x2; alimentar 5000 sequências de bytes aleatórias (semente fixa) nunca crasha nem fica em ciclo.
- [ ] **Step 2: Compilar e ver falhar** - `BUILD+TEST` → erro C1083 (`api_codec.h` não existe).
- [ ] **Step 3: Implementar** `api_codec.h/.cpp` (SHA-1 e base64 próprios, sem dependências; `tokenMatches` percorre sempre `max(len)` bytes). Acrescentar `api_codec.cpp` ao CMake do núcleo.
- [ ] **Step 4: Compilar e passar** - `BUILD+TEST` → `100% tests passed`, 0 falhas.

---

## Task 2: Configuração da API em `engine_config.json`

**Files:** Modify `src/core/include/smartplayer/core/engine_config.h`, `src/core/engine_config.cpp`, `tests/core_tests.cpp` (`testEngineConfig`).

**Interfaces - Produces:** `struct ApiConfig { bool enabled = true; int port = 8088; std::string bind = "127.0.0.1"; std::string token; bool operator==(const ApiConfig&) const = default; };` e `EngineConfig::api` (membro `ApiConfig api;`). O JSON usa `{"gpu":"...","api":{"enabled":true,"port":8088,"bind":"127.0.0.1","token":""}}`.

- [ ] **Step 1: Escrever os testes que falham** em `testEngineConfig()`: `EngineConfig{}.api` tem as omissões; JSON só com `gpu` → omissões; `api` corrompido (`"api":5`, `"api":{"port":"x"}`) → omissões; `port:0`, `port:70000` e `port:80` → 8088; `bind` de 200 caracteres e `token` de 300 são cortados a 64 e 128; `enabled:false` é respeitado; ida e volta `engineConfigFromJson(engineConfigToJson(c)) == c` com `api` não omissivo; `gpu` continua a funcionar.
- [ ] **Step 2: Compilar e ver falhar** - `BUILD+TEST` → erro (`api` não existe).
- [ ] **Step 3: Implementar** o parsing tolerante e a escrita de `api` (o `operator==` de `EngineConfig` passa a comparar também `api`).
- [ ] **Step 4: Compilar e passar** - `BUILD+TEST` → `100% tests passed`.

---

## Task 3: JSON de estado, playlist e comandos permitidos

**Files:** Create `src/core/include/smartplayer/core/api_state.h`, `src/core/api_state.cpp` (acrescentar ao CMake do núcleo); Test `tests/core_tests.cpp`.

**Interfaces - Consumes:** `computeCountdown`, `countdownJson` (`countdown.h`), `protocol::EngineStatus`, `Project`.
**Interfaces - Produces** (`namespace smartplayer`):
```cpp
std::string apiStateJson(const protocol::EngineStatus& s, const Project& p, long long serverTimeMs);
   // {"type":"state","serverTimeMs":..,"engine":{version,uptime,fps,showMode,testCard,awaitingGo,resumeCueId,resumeTime,recovered},
   //  "project":"nome","cue":{index,id,label,name,state,error,elapsed,remaining,duration,pass,infinite,next:{index,id,label,name}|null},
   //  "countdown":{...countdownJson...},"outputs":[{id,ok,type,detail,error}]}
std::string apiPlaylistJson(const Project& p);   // {"type":"playlist","project":"..","cues":[{index,id,label,name,duration,loops}]}
std::string apiCommandName(const std::string& jsonLine);   // valor de "cmd", "" se inválido
bool apiCommandAllowed(const std::string& name);           // lista branca das Restrições globais
std::string apiReply(const std::string& requestLine, const std::string& engineResponseLine);
   // {"type":"reply","id":<do pedido, se houver>, ...campos da resposta do motor (ok, error, ...)}
```
(`duration` de uma cue = a da passagem, 0 se desconhecida; `next` vem de `status.nextCue`.)

- [ ] **Step 1: Escrever os testes que falham** - `testApiState()`: com um projeto de 3 cues e um `EngineStatus` a tocar a cue 1 (remaining 12.5, elapsed 3, nextCue 2): `apiStateJson` é JSON válido com `type=="state"`, `cue.index==1`, `cue.remaining==12.5`, `cue.next.index==2`, `countdown.text=="00:13"`, `serverTimeMs` igual ao passado; sem cue no ar (`cue=-1`): `cue.index==-1`, `cue.next==null`, e não crasha; nomes com aspas, `\n` e UTF-8 inválido produzem JSON válido; `apiPlaylistJson` lista as 3 cues na ordem; `apiCommandName(R"({"cmd":"play","cue":2})")=="play"`, `""` para lixo/sem `cmd`/`cmd` não-string; `apiCommandAllowed` é true para as 10 permitidas e false para `shutdown`, `restart`, `load_project`, `set_settings`, `reload_api`, `list_displays`, `""` e `"PLAY"`; `apiReply(R"({"id":7,"cmd":"play"})", R"({"ok":true})")` tem `id==7`, `type=="reply"`, `ok==true`; sem `id` no pedido, a resposta não leva `id`; `ok:false` e `error` passam.
- [ ] **Step 2: Compilar e ver falhar** - `BUILD+TEST` → erro (`api_state.h` não existe).
- [ ] **Step 3: Implementar** com `nlohmann::json` (`dump` com `error_handler_t::replace`) e reutilizando `computeCountdown`/`countdownJson`.
- [ ] **Step 4: Compilar e passar** - `BUILD+TEST` → `100% tests passed`.

---

## Task 4: Fila de comandos partilhada

**Files:** Create `src/engine/command_queue.h`; Modify `src/engine/ipc_server.h`, `src/engine/ipc_server.cpp`, `src/engine/engine_app.h`, `src/engine/engine_app.cpp`.

**Interfaces - Produces:**
```cpp
class CommandQueue {                       // thread-safe
public:
    std::future<std::string> push(std::string line);                         // chamado por threads de rede
    void drain(const std::function<std::string(const std::string&)>& handler); // só no render loop
    std::size_t pending() const;
};
```
`IpcServer` passa a receber um `CommandQueue&` no construtor (já não tem fila própria); `EngineApp` tem `CommandQueue commands_` (declarado **antes** de `ipc_`) e chama `commands_.drain(...)` onde chamava `ipc_.drain(...)`. Comportamento do pipe inalterado.

- [ ] **Step 1: Verificação de base.** Fechar tudo, `H:\Tools\studio_test.ps1` → os 4 passos como em 2026-11-22 (processos, marca, kill).
- [ ] **Step 2: Refatorar** sem mudar comportamento (a lógica de `push`/`drain` é a que está hoje em `IpcServer::serveClient`/`drain`).
- [ ] **Step 3: Compilar** - `BUILD+TEST` → 0 erros, 0 avisos, `100% tests passed`.
- [ ] **Step 4: Repetir** `H:\Tools\studio_test.ps1` e `H:\Tools\hold_test.ps1` → mesmos resultados do passo 1 (pipe, estado seguro, retoma).

---

## Task 5: `ApiServer` - `GET /api/v1/state` e fluxo WebSocket de estado

**Files:** Create `src/engine/api_server.h`, `src/engine/api_server.cpp`; Modify `src/engine/CMakeLists.txt` (`ws2_32`), `src/engine/engine_app.h/.cpp`, `src/core/include/smartplayer/core/protocol.h`/`protocol.cpp` (`CommandType::ReloadApi`, JSON `reload_api`), `tests/core_tests.cpp` (ida e volta do novo comando).

**Interfaces - Consumes:** Tasks 1, 2, 3 e 4; `loadEngineConfig(paths::engineConfigFile())`.
**Interfaces - Produces:**
```cpp
class ApiServer {
public:
    explicit ApiServer(CommandQueue& commands);
    ~ApiServer();
    void configure(const ApiConfig& cfg);                     // (re)liga o listener; seguro de chamar várias vezes
    void publish(std::string stateJson, std::string playlistJson, std::uint64_t playlistVersion); // render loop, barato
    void stop();
};
```
`EngineApp` ganha `ApiServer api_{commands_}`; no arranque `api_.configure(loadEngineConfig(...).api)`; no loop, depois de `renderFrame()`, a ~20 Hz (e logo que `cue`/`state`/`awaitingGo` mudem) chama `api_.publish(apiStateJson(buildStatus(), project_, epochMs), apiPlaylistJson(project_), playlistVersion_)` (`playlistVersion_` sobe quando `loadProject` muda a lista); `case CommandType::ReloadApi:` relê o ficheiro e chama `api_.configure(...)`. `api_.stop()` antes de `ipc_.stop()`.

Comportamento: aceita HTTP/WS descritos na spec; `GET /api/v1/state` → 200 JSON (a última cópia; `{"type":"state","engine":{"starting":true}}` se ainda não há); WS: 101, envia logo `playlist` e `state`, depois `state` a ≤10 Hz com mudanças imediatas, responde a `Ping` com `Pong`, fecha em `Close`; token errado → 401; 404 para o resto; limites das Restrições globais; `listen` falhado → log e nova tentativa a cada 5 s; erros por ligação dentro de `try/catch`.

- [ ] **Step 1: Teste que falha (núcleo)**: em `testProtocol`, `ReloadApi` faz ida e volta (`serializeCommand`/`parseCommand`) e `{"cmd":"reload_api"}` é aceite. `BUILD+TEST` → falha.
- [ ] **Step 2: Implementar** `ReloadApi` no protocolo e `ApiServer`/ligação ao `EngineApp` (Winsock não bloqueante com `WSAPoll`; um `std::thread`; `closesocket` e `WSACleanup` na paragem). `BUILD+TEST` → 0 erros, 0 avisos, `100% tests passed`.
- [ ] **Step 3: Verificação manual** com o motor a correr um projeto de teste (`H:\Tools\mkproj.ps1`) e o Studio **fechado**: `curl.exe -s http://127.0.0.1:8088/api/v1/state` → JSON com `cue.state`; `node H:\Tools\api_ws_test.mjs` (escrever: liga a `ws://127.0.0.1:8088/api/v1/ws`, imprime `playlist` e 5 mensagens `state`) → a `remaining` desce; com token no `engine_config.json` → `curl` sem token dá 401 e com `?token=` dá 200; `Test-NetConnection` de outro endereço (`bind` por omissão) → recusado.
- [ ] **Step 4: Robustez (Review Focus 1-3).** Ocupar a porta 8088 antes de arrancar o motor (`[System.Net.Sockets.TcpListener]`) → o motor arranca e regista a tentativa no log; libertar a porta → a API sobe em ≤5 s. Abrir um cliente que faz o handshake WS e não lê (script `H:\Tools\api_slow.mjs`) com o vídeo a tocar 60 s → `fps` do `get_status` mantém-se e o cliente é fechado. Enviar lixo (`H:\Tools\api_fuzz.mjs`: 200 ligações com bytes aleatórios, pedidos de 1 MB, frames gigantes) → o motor continua a tocar sem erros no `engine.log`.

---

## Task 6: Comandos pela API e recarga da configuração

**Files:** Modify `src/engine/api_server.cpp`, `src/engine/engine_app.cpp` (se preciso).

**Interfaces - Consumes:** `apiCommandName`, `apiCommandAllowed`, `apiReply` (Task 3), `CommandQueue::push` (Task 4).

- [ ] **Step 1: Escrever o guião** `H:\Tools\api_cmd_test.mjs`: liga ao WS e verifica por ordem: `{"id":1,"cmd":"ping"}` → `ok:true,id:1`; `play` cue 0 → `ok:true` e o estado passa a `playing`; `transport pause` → `paused`; `transport stop`; `seek_remaining` 5 → `remaining≈5`; `set_test_card` on/off; `set_show_mode` on e off; `{"cmd":"shutdown"}`, `restart`, `load_project`, `set_settings`, `reload_api`, `list_displays`, texto que não é JSON e JSON sem `cmd` → `ok:false` (e o motor continua vivo, mesmo PID); 100 `ping` seguidos em <1 s → as que passam de 50/s dão `ok:false,"error":"demasiados comandos"`.
- [ ] **Step 2: Correr e ver falhar** (comandos ainda por ligar) → o guião falha em `play`.
- [ ] **Step 3: Implementar** o encaminhamento: mensagem de texto do cliente → `apiCommandName` → se não permitido, responder `ok:false,"error":"comando não permitido"` sem tocar na fila; senão `commands_.push(line)` e, quando a resposta chega, enviar `apiReply(...)`; limite de 50/s por ligação com janela de 1 s; no máximo 32 pedidos pendentes por ligação.
- [ ] **Step 4: Correr o guião** → tudo como descrito. Repetir **com o Studio morto** (`Stop-Process` do Studio) e `play`/`transport` pela API: o show continua e responde (Review Focus 5).
- [ ] **Step 5: `BUILD+TEST`** → `100% tests passed`; `H:\Tools\hold_test.ps1` e `H:\Tools\studio_test.ps1` → sem regressões.

---

## Task 7: Studio - sai o countdown em ecrã, entra a configuração da API

**Files:** Modify `src/studio/main_window.h/.cpp`, `src/studio/settings_dialog.h/.cpp`, `src/studio/prefs.h`, `src/studio/CMakeLists.txt`, `src/studio/translations/smartplayer_studio_pt_PT.ts`; Delete `src/studio/countdown_server.cpp/.h`, `src/studio/countdown_view.cpp/.h`, `src/studio/web/countdown.html`.

- [ ] **Step 1: Remover** `CountdownServer`, `CountdownWindow`/`CountdownView`, as ações "Countdown window" (Ctrl+T) e "Countdown on the network...", o duplo clique do preview que abria a janela, `webLabel_`, `applyCountdownServer`, `showCountdownWebInfo`, o recurso `web/countdown.html` e as chaves `countdown/webEnabled`, `countdown/webPort`, `countdown/bindAddress` (o OSC já tem a sua chave `osc/bindAddress` e a sua combo; não mexer). Ficam `computeCountdown`/`advanceCountdown` (preview e lista) e `countdown/warnSeconds`/`dangerSeconds` (cores). O separador "Countdown" das definições passa a "Tempo restante" (só os limites laranja e vermelho; texto atualizado) e o atalho Ctrl+T sai da tabela de atalhos. `BUILD+TEST` → 0 erros, 0 avisos.
- [ ] **Step 2: Bloco "API do motor"** no separador "Rede": caixa ligar/desligar, combo de placa (reutilizar `nicCombo`; valores `127.0.0.1` por omissão, "Todas as placas" = `0.0.0.0`), porta (1024..65535), token (campo de texto), nota com os URLs `http://IP:porta/api/v1/state` e `ws://IP:porta/api/v1/ws` e o aviso "Qualquer pessoa na rede com o token controla o show". Em `apply()`: carregar `EngineConfig`, trocar `api`, `saveEngineConfig`; se o motor está ligado enviar `ReloadApi` (comando novo, sem resposta relevante); erro de gravação → aviso. O estado inicial do bloco vem de `loadEngineConfig`.
- [ ] **Step 3: Traduções**: `python scripts\translations.py`, preencher as novas frases em PT no `.ts` (script Python como em `H:\Tools\t5b.py`), `python scripts\translations.py --check` → "Traduções PT completas".
- [ ] **Step 4: Verificação manual**: abrir o Studio, Definições > Rede: ligar a API em "Todas as placas" com token; Aplicar → `curl` de outro PC (ou pelo IP local) sem token dá 401 e com token dá 200; mudar a porta para 8099 → a 8088 deixa de responder e a 8099 responde, sem reiniciar o motor nem interromper o vídeo; desligar → deixa de responder. Procurar por `countdown` no menu Janela: não há janela nem "na rede".
- [ ] **Step 5: `BUILD+TEST`** → `100% tests passed`.

---

## Task 8: Módulo Companion "Smart Player"

**Files:** Create `companion-module-smartplayer/package.json`, `companion/manifest.json`, `main.js`, `actions.js`, `feedbacks.js`, `variables.js`, `presets.js`, `README.md`, `scripts/smoke.mjs`, `.gitignore` (`node_modules`, `*.tgz`), `tests/model.test.mjs`.

**Interfaces - Produces:** `main.js` exporta a classe da instância (`@companion-module/base` `InstanceBase`); `model.js` (puro, sem Companion) exporta `applyMessage(state, msg)`, `interpolatedRemaining(state, nowMs)`, `formatTime(seconds)` (`mm:ss`, arredonda para cima, `h:mm:ss` a partir de 1 h) e `buildCommand(name, args)`; os testes usam `node --test`.

- [ ] **Step 1: Escrever os testes que falham** - `tests/model.test.mjs` (`node --test`): `formatTime(0.2)=="00:01"`, `(65)=="01:05"`, `(3725)=="1:02:05"`, `(-3)=="00:00"`; `interpolatedRemaining` desce com o tempo só quando `cue.state=="playing"` e nunca fica negativa; `applyMessage` com `playlist` e `state` preenche o estado e as variáveis (`cue_id`, `next_cue_name`, `connected`); mensagem inválida é ignorada; `buildCommand("play",{cue:2})` dá `{"cmd":"play","cue":2}`. Correr `node --test` → falha (módulo em falta).
- [ ] **Step 2: Implementar** `model.js` e fazer passar `node --test` (0 falhas).
- [ ] **Step 3: Implementar o módulo** conforme a spec: config (host, porta, token), ligação com `WebSocket` global e reconexão com recuo 1→10 s, estados `Ok`/`Connecting`/`ConnectionFailure`, ações (tocar cue por lista da playlist, seguinte, anterior, pausa, retomar, alternar, parar, ir para faltar N s, Show Mode ligar/desligar/alternar, cartão de teste, retomar show, descartar posição), variáveis (`time_remaining`, `time_remaining_s`, `time_elapsed`, `time_duration`, `cue_id`, `cue_label`, `cue_name`, `next_cue_name`, `state`, `show_mode`, `awaiting_go`, `project`, `connected`), feedbacks (estado a tocar/pausa/parado, cue ativa, tempo abaixo de N s - aviso e perigo, Show Mode, à espera de go, cartão de teste, ligado), presets em quatro categorias; atualização local das variáveis de tempo a 10 Hz; `manifest.json` com `id` `smartplayer`, `name` "Smartchoice: Smart Player", `products` `["Smart Player"]`, runtime `node22`.
- [ ] **Step 4: `scripts/smoke.mjs`**: liga ao motor e imprime a playlist e o estado. Com o motor a tocar (Task 5): `node companion-module-smartplayer\scripts\smoke.mjs 127.0.0.1 8088` → mostra o `remaining` a descer.
- [ ] **Step 5: Empacotar**: `npm install` e `npm run package` na pasta do módulo → gera `smartplayer-<versão>.tgz` sem erros; `npm run check` (se existir) sem avisos.
- [ ] **Step 6: Teste no Companion.** O utilizador importa o `.tgz`, cria uma ligação "Smart Player" (127.0.0.1:8088) e confirma variáveis, feedbacks e uma ação (tocar cue); fecha o Studio e confirma que o botão ainda controla o show. (Passo do utilizador.)

---

## Task 9: Documentação e verificação final

**Files:** Modify `docs/ARCHITECTURE.md` (secção Countdown → API do motor + módulo Companion), `docs/FAILURE-MODES.md` (nova linha: falha da API não afeta o playback; Studio morto não tira o controlo), `docs/ROADMAP.md`, `README.md`, `docs/SHOW-PC.md` (firewall: a porta 8088 só se escolheres "Todas as placas"); Create `docs/API.md` (endpoints, mensagens, lista branca, exemplos `curl` e JavaScript de uma janela externa que mostra `remaining` com interpolação).

- [ ] **Step 1: Atualizar e escrever** os ficheiros acima (PT).
- [ ] **Step 2: Compilação limpa de raiz** com `H:\Tools\clean_build.cmd` + `windeployqt` → 0 erros, 0 avisos de compilador, `100% tests passed`.
- [ ] **Step 3: Cenário completo no PC**: Studio aberto, show a tocar, Companion (ou `smoke.mjs`) ligado → fechar o Studio de propósito (motor fecha: API para, esperado) e depois repetir com o Studio **morto**: API e controlo continuam; matar o motor: o watchdog relança, o `smoke.mjs` reconecta sozinho; reboot simulado (`--startup --logon` com política segura): `awaitingGo` aparece na API e `resume_show` pela API retoma.
- [ ] **Step 4: Linux**: copiar `src/core`, `tests` e os CMake para o contentor e correr o build do núcleo com ASan/UBSan e `-Wall -Wextra` → `100% tests passed`, 0 avisos.
- [ ] **Step 5: Revisão final** (auto-revisão, como no plano anterior) contra o Review Focus e relatório com "Rulings I made" e "Deferred minors".

---

## Auto-revisão do plano

- **Cobertura da spec:** API no motor (Tasks 3-6), limites e segurança (Tasks 1, 2, 5, 6), `reload_api` (Tasks 5 e 7), Studio sem countdown em ecrã e com a configuração da API (Task 7), módulo Companion (Task 8), verificação e docs (Task 9).
- **Tipos:** `ApiConfig`/`EngineConfig::api` (Task 2) são usados em 5 e 7; `CommandQueue` (Task 4) em 5 e 6; `apiStateJson`/`apiPlaylistJson`/`apiCommandAllowed`/`apiReply` (Task 3) em 5 e 6; `api::*` (Task 1) em 5.
- **Proporção:** os passos dão os nomes, as assinaturas e os valores que a spec fixa; os corpos ficam ao implementador.
