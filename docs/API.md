# API do motor

O **motor** (`smartplayer-engine.exe`) serve uma API de rede para mostrar o estado e o **tempo restante** da cue no ar
e para controlar o show. Corre numa thread própria, isolada da reprodução: um cliente lento ou mal-comportado nunca
atrasa o vídeo, e continua a funcionar se o Studio fechar ou morrer. Quem a usa: o módulo Companion
(`companion-module-smartplayer/`) e qualquer janela externa (por exemplo um monitor de palco com o tempo restante).

## Ligar e proteger

| | Omissão | Onde se muda |
|---|---|---|
| Ligada | sim | Preferências → Rede → "Ligar a API do motor" |
| Porta | 8088 | Preferências → Rede → "Porta (API)" (1024–65535) |
| Placa de rede | `127.0.0.1` (só este PC) | Preferências → Rede → "Placa de rede (API)": só este PC, todas as placas ou uma placa |
| Token | vazio | Preferências → Rede → "Token" (até 128 caracteres; o botão "Gerar" cria um) |

As alterações aplicam-se logo, sem parar o vídeo. A configuração vive em `%LOCALAPPDATA%\SmartPlayer\engine_config.json`
(bloco `"api"`: `enabled`, `port`, `bind`, `token`); um ficheiro em falta ou corrompido cai nas omissões acima.

- **Com token**: cada pedido tem de o trazer, como cabeçalho `Authorization: Bearer <token>` ou como `?token=<token>`
  no endereço (necessário no WebSocket de um browser). Sem ele, ou errado: `401`. A comparação é em tempo constante.
- **Sem token**: o motor só aceita pedidos cujo `Host` seja um IP ou `localhost` e cujo `Origin` (se existir) seja igual ao
  `Host`; senão `403`. Isto impede que uma página web aberta no PC (ou um ataque de DNS rebinding) controle o show.
- **Quem souber o token (ou, sem token, quem estiver na rede escolhida) controla o show.** Se escolher "Todas as
  placas" ou uma placa, use sempre um token e permita a porta na firewall (ver `SHOW-PC.md`).
- Não há CORS: um `fetch()` vindo de outra origem é bloqueado pelo browser. Páginas web devem usar o **WebSocket**.

## Endpoints

### `GET /api/v1/state`

Devolve uma mensagem `state` em JSON (ver abaixo). Qualquer outro caminho: `404`. Só se aceita `GET`.

### WebSocket `/api/v1/ws`

Ao ligar, o servidor envia uma mensagem `playlist` e uma `state`. Depois envia `state` a **10 vezes por segundo**
a tocar, **2 vezes por segundo** parado, e logo a seguir a qualquer comando que mude o estado. A `playlist` volta
a ser enviada quando o projeto muda.

### Mensagem `state`

```json
{
  "type": "state",
  "serverTimeMs": 1732340000000,
  "engine": { "version": "…", "uptime": 812.4, "fps": 59.9, "showMode": false, "testCard": false,
              "awaitingGo": false, "resumeCueId": "", "resumeTime": 0, "recovered": false },
  "project": "Show Teste",
  "cue": { "index": 1, "id": "A2", "label": "2", "name": "Video B", "state": "playing", "error": "",
           "elapsed": 2.0, "remaining": 10.5, "duration": 12.5, "pass": 1, "infinite": false,
           "next": { "index": 2, "id": "A3", "label": "3", "name": "Final" },
           "playback": { "path": "hardware", "pixelFormat": "yuv420p", "framesLate": 0, "framesDropped": 0,
                         "decodeMsAvg": 1.2, "decodeMsWorst": 3.4, "fellBack": false, "stalled": false, "optimized": "" } },
  "countdown": { },
  "outputs": [ { "id": "…", "ok": true, "type": "…", "detail": "…", "error": "" } ]
}
```

- `cue.state`: `playing`, `paused`, `stopped` ou `loading` (a cue está a abrir). `cue.index` é `-1` e `cue.next` é `null` quando não há cue.
- `cue.remaining`, `cue.elapsed`, `cue.duration`: segundos **da passagem atual** (em cue com repetições, a repetição em curso).
  `infinite` é `true` em loop infinito (o tempo restante é o da passagem; não há "fim").
- `cue.playback` (aditivo da fase B; **só existe com cue no ar**, clientes antigos podem ignorá-lo): como a cue
  está a ser descodificada e quanto custa.
  - `path`: `"hardware"` (descodificação de vídeo na placa gráfica), `"gpu"` (HAP direto, aditivo da fase C: o
    processador só descomprime o Snappy e a placa gráfica descodifica os blocos BC) ou `"software"` (no
    processador); `""` enquanto o ficheiro ainda está a abrir.
  - `pixelFormat`: formato dos pixels do ficheiro (`yuv420p`, `yuv422p10le`, ...; `hap`, `hap_alpha` ou `hap_q` quando
    `path` é `"gpu"`); `""` enquanto abre.
  - `framesLate`: frames mostrados com mais de 2 frames de atraso; `framesDropped`: frames saltados porque o
    relógio já ia à frente. Os dois contam desde que a cue começou e **só aparecem a subir se a máquina não
    acompanha o ficheiro**.
  - `decodeMsAvg` / `decodeMsWorst`: tempo de descodificação por frame, em milissegundos (média e pior das últimas
    100 amostras). Quando o `decodeMsWorst` se aproxima da duração de um frame (16,7 ms a 60 fps), o ficheiro está
    perto do limite desta máquina.
  - `fellBack`: `true` se o hardware (ou, em HAP, o caminho `gpu`) falhou e a cue está a tocar em software; `stalled`: `true`
    se o descodificador bloqueou nesta cue (o ecrã manteve o último frame e o motor tentou outra vez em software).
  - `optimized` (aditivo da fase D): `""` = a cue toca o ficheiro original (não tem versão otimizada); `"used"` = toca a
    versão otimizada pelo "Otimizar vídeo"; `"stale"` = a cue tem versão otimizada mas ela está desatualizada (o original
    mudou) ou em falta/alterada, por isso **toca o original** e o motor regista um aviso uma vez. Valores desconhecidos
    devem ser tratados como `""`.
- `countdown`: o mesmo contador que o Studio usa no preview (todas as repetições somadas), com os campos
  `active, cue, cueNumber, duration, elapsed, label, loops, media, mode, next, project`.
- `serverTimeMs` permite a um cliente medir o atraso; para mostrar o tempo restante basta interpolar (ver exemplo).

### Mensagem `playlist`

```json
{ "type": "playlist", "project": "Show Teste",
  "cues": [ { "index": 0, "id": "A1", "label": "1", "name": "Abertura", "duration": 30.0, "loops": false } ] }
```

`duration` é `0` quando a cue vai até ao fim do ficheiro (sem ponto de saída definido).

### Comandos (cliente → motor)

Uma mensagem de texto JSON por comando, com um `id` à escolha (número ou texto até 64 caracteres) que volta na resposta:

```json
{ "id": 7, "cmd": "play", "cue": 2 }
```

| `cmd` | Argumentos | Efeito |
|---|---|---|
| `ping` | | responde `ok` |
| `get_status` | | responde com o estado do motor |
| `play` | `cue` (índice), `paused` (bool), `cut` (bool) | toca a cue; `paused` deixa-a pronta no 1.º frame; `cut` sem crossfade |
| `transport` | `action`: `pause`, `resume`, `toggle`, `stop` | pausa, retoma, alterna ou pára (preto) |
| `seek` | `time` (s) | salta para esse tempo da cue no ar |
| `seek_remaining` | `time` (s) | salta para o ponto em que faltam `time` segundos |
| `fade_out` | `time` (s, 0 a 60, por omissão 3) | para o cue no ar com fade out (som e imagem a preto) |
| `fade_out_hold` | `time` (s, 0 a 60, por omissão 3) | fade out do som e imagem parada no frame atual; o cue fica em `ended` e o `transport` seguinte avança |
| `set_show_mode` | `on` (bool) | liga/desliga o Modo Espetáculo |
| `set_test_card` | `on` (bool) | liga/desliga o cartão de teste |
| `resume_show` | | retoma o show depois de um reinício do PC (`awaitingGo`) |
| `discard_resume` | | descarta a posição guardada |
| `panic` | | **PANIC**: pára tudo já (sem fade), saída preta, test card desligado, estado seguro terminado e posição esquecida; o show recomeça do zero (o próximo `play`/GO toca a cue pedida, sem retomar nada). Funciona também em Show Mode |

**Lista branca:** só estes comandos funcionam pela rede. Tudo o resto (carregar projeto, parar o motor, mudar
definições, recarregar a API…) é recusado com `ok:false`: fica reservado ao Studio, pelo pipe local.

Resposta, sempre com o mesmo `id`:

```json
{ "type": "reply", "id": 7, "ok": true }
{ "type": "reply", "id": 7, "ok": false, "error": "comando não permitido" }
```

### Limites

16 clientes ao mesmo tempo · cabeçalho HTTP até 8 KB e 5 s para o completar · mensagem WebSocket até 64 KB (os frames
dos clientes têm de vir mascarados) · fila de saída por cliente até 256 KB · 50 comandos por segundo e 32 pendentes por
ligação · resposta do motor em 5 s · o servidor envia *ping* a cada 5 s e fecha a ligação se o cliente não der sinal
(dados ou *pong*) em 20 s. Ligações que passam os limites são fechadas; o resto do show nem dá por isso.

Se a porta estiver ocupada, o motor arranca na mesma e tenta de novo a cada 5 s.

## Exemplos

### curl

```
curl http://127.0.0.1:8088/api/v1/state
curl -H "Authorization: Bearer O_MEU_TOKEN" http://192.168.1.20:8088/api/v1/state
```

### Node.js 22+ (sem dependências)

```js
const ws = new WebSocket('ws://127.0.0.1:8088/api/v1/ws') // + '?token=O_MEU_TOKEN' se houver token
ws.onmessage = (e) => { const m = JSON.parse(e.data); if (m.type === 'state') console.log(m.cue.state, m.cue.remaining) }
ws.onopen = () => ws.send(JSON.stringify({ id: 1, cmd: 'play', cue: 0 }))
```

### Janela externa com o tempo restante (página HTML)

Guarde como `tempo-restante.html` e abra no browser do monitor de palco. O tempo desce localmente entre mensagens
(`performance.now()`), por isso fica suave e não "salta" mesmo que a rede falhe por instantes.

```html
<!doctype html><meta charset="utf-8"><title>Tempo restante</title>
<style>body{margin:0;background:#000;color:#fff;font:bold 18vw/1 system-ui;display:grid;place-items:center;height:100vh}
.warn{color:#f90}.danger{color:#f33}</style>
<div id="t">--:--</div>
<script>
const HOST = '127.0.0.1:8088', TOKEN = '' // com token: coloque-o aqui
let rem = 0, playing = false, infinite = false, at = 0
const fmt = (s) => { s = Math.ceil(Math.max(0, s)); const h = Math.floor(s / 3600), m = Math.floor(s % 3600 / 60)
  return (h ? h + ':' + String(m).padStart(2, '0') : String(m).padStart(2, '0')) + ':' + String(s % 60).padStart(2, '0') }
function connect() {
  const ws = new WebSocket(`ws://${HOST}/api/v1/ws` + (TOKEN ? '?token=' + encodeURIComponent(TOKEN) : ''))
  ws.onmessage = (e) => { const m = JSON.parse(e.data); if (m.type !== 'state') return
    rem = m.cue.remaining; playing = m.cue.state === 'playing'; infinite = m.cue.infinite; at = performance.now() }
  ws.onclose = () => setTimeout(connect, 1000)
}
connect()
setInterval(() => { const r = playing ? Math.max(0, rem - (performance.now() - at) / 1000) : rem
  const el = document.getElementById('t'); el.textContent = infinite ? '--:--' : fmt(r)
  el.className = playing && !infinite ? (r < 10 ? 'danger' : r < 30 ? 'warn' : '') : '' }, 100)
</script>
```

Uma página aberta de um ficheiro (`file://`) envia `Origin: null` e, **sem token, o motor recusa-a** (403). Para uma
janela externa em HTML use sempre um token (o WebSocket de um browser não tem CORS). Aplicações nativas
(Node, Python, C#…) não enviam `Origin` e funcionam sem token a partir do próprio PC.

### Teste rápido

```
node companion-module-smartplayer/scripts/smoke.mjs 127.0.0.1 8088 [token]
```
