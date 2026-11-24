# Smartchoice: Smart Player (módulo Bitfocus Companion)

Controla o **Smart Player** e mostra o **tempo restante** da cue no ar nos botões do Companion / Stream Deck.
Liga-se à **API do motor** (WebSocket), por isso continua a funcionar mesmo que a janela do Studio feche.

## Requisitos

- Smart Player com a **API do motor ligada** (Preferências → Rede → "Ligar a API do motor"). Por omissão a API
  está ligada, na porta **8088**, e só aceita ligações do próprio PC (127.0.0.1).
- Se o Companion corre **noutro PC**, escolha em Preferências → Rede a placa de rede da API (ou "Todas as placas")
  e **defina um token**: quem souber o token controla o show.

## Instalar no Companion

1. Gere o pacote: `npm install` e `npm run package` nesta pasta → `smartplayer-<versão>.tgz`
   (precisa de Node 22+ e de acesso ao npm; o pacote leva as dependências lá dentro).
2. No Companion: **Connections → Import module package** e escolha o `.tgz`.
3. Adicione a ligação **"Smartchoice: Smart Player"** e preencha:
   - **IP ou nome do PC**: `127.0.0.1` se o Companion está no mesmo PC;
   - **Porta da API**: `8088` (a mesma das Preferências do Smart Player);
   - **Token**: o mesmo das Preferências (vazio se não houver token).

O estado da ligação aparece no Companion: *OK*, *a ligar* ou *falha de ligação* (volta a tentar sozinho, de 1 s até 10 s
de intervalo). Ao reconectar, o motor reenvia a playlist e o estado.

## Variáveis

`$(<nome da ligação>:variável)`

| Variável | Conteúdo |
|---|---|
| `time_remaining` | tempo restante da cue no ar, `mm:ss` (`h:mm:ss` a partir de 1 h); `--:--` em loop infinito |
| `time_remaining_s` | tempo restante em segundos (uma casa decimal) |
| `time_elapsed`, `time_duration` | tempo decorrido e duração da cue (`mm:ss`) |
| `cue_id`, `cue_label`, `cue_name` | ID, número e nome da cue no ar |
| `next_cue_name` | nome da cue seguinte |
| `state` | `playing`, `paused`, `stopped` ou `loading` |
| `show_mode` | `1` se o Modo Espetáculo está ligado |
| `awaiting_go` | `1` se o motor espera pelo seu "go" depois de reiniciar o PC |
| `project` | nome do projeto |
| `connected` | `1` se está ligado ao motor |

Os tempos atualizam-se 10 vezes por segundo (calculados localmente entre mensagens do motor).

## Ações

Tocar cue (escolha na playlist), tocar a seguinte, tocar a anterior, pausa, retomar, alternar, parar,
ir para faltar N segundos, Modo Espetáculo (ligar/desligar/alternar), cartão de teste, retomar o show e
descartar a posição guardada.

## Feedbacks

Estado (a tocar / pausa / parado), cue no ar, tempo restante abaixo de N s (aviso, laranja) e de M s (perigo, vermelho),
Modo Espetáculo, à espera de go, cartão de teste e ligado ao motor.

## Presets

Quatro categorias: **Cues** (um botão por cue da playlist, até 48), **Transporte**, **Tempo restante** (com cores de
aviso a 30 s e de perigo a 10 s) e **Modo Espetáculo**. Nos botões dos presets o prefixo `smartplayer` das variáveis é
trocado pelo nome da sua ligação.

## Teste rápido sem o Companion

```
node scripts/smoke.mjs 127.0.0.1 8088 [token]
```

Imprime a playlist e o estado que o motor envia (o `remaining` desce com a cue a tocar).

## Testes

`npm test` corre os testes do modelo (tempo, variáveis, comandos) e a consistência de ações, feedbacks e presets.
