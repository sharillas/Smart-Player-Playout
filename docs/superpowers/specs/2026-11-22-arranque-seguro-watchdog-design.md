# Arranque seguro e vigilância do watchdog (F30 + F04)

Estado: rascunho para aprovação. Data: 2026-11-22. Fase 1 do `ROADMAP.md`.

## Intenção

O output do show nunca pode cair e nunca pode mostrar a coisa errada em palco. Hoje, se o PC reiniciar ou o watchdog morrer, o Smart Player fica parado ou sem vigilância. Este desenho fecha esses dois buracos do catálogo de falhas:

- **F30**: reinício do PC ou corte de energia.
- **F04**: crash do próprio watchdog.

## Objetivos

1. Depois de um reinício do PC, o Smart Player arranca sozinho no início de sessão e carrega o projeto.
2. Depois de uma sessão que acabou mal, a saída fica em **estado seguro** (preto) até o operador dar "go". Esta política é configurável nas definições: *estado seguro* (predefinição) ou *retoma automática*.
3. Se o watchdog morrer, volta a arrancar em no máximo 60 s e passa a vigiar o motor que já está a tocar, sem o reiniciar nem interromper o vídeo.
4. O motor corre sempre com prioridade alta, sem estrangulamento de energia.
5. Há um guia e um script reversível para preparar o PC do show: Windows Update sem reinícios surpresa, energia, antivírus.
6. Sair do programa de propósito (Sair, fechar a janela, Parar motor) fecha também o motor e o watchdog e apaga o estado do show. O crash do Studio continua a não parar o show (F03).
7. Depois de uma saída intencional, a tarefa agendada não volta a lançar o watchdog até ao próximo início de sessão.

## Não-objetivos

- Serviço do Windows (corre fora do ambiente de trabalho e não pode mostrar vídeo).
- Prioridade Realtime (pode deixar rato, teclado e o próprio watchdog sem tempo de CPU).
- A app alterar o Windows por si própria. As alterações ao sistema só acontecem com o script corrido pelo utilizador como administrador.
- Controlo remoto de reinício do PC.

## Anti-objetivos (falhar mesmo que "funcione")

- Um ciclo de reinícios que põe conteúdo errado no ecrã.
- Um watchdog novo que mata ou duplica um motor saudável.
- Dois watchdogs ou dois motores ao mesmo tempo.
- Um Sair que deixa o motor a tocar sem ninguém no comando, ou uma tarefa agendada que ressuscita o programa um minuto depois de o operador o fechar.

## Restrições

- A tarefa agendada tem de funcionar para o utilizador normal, sem administrador.
- A lógica de decisão do arranque fica no núcleo portável, com testes unitários (Linux ASan/UBSan e Windows).
- Crash ou bloqueio do **motor** (F01/F02) mantém a retoma imediata na mesma cue. O estado seguro só se aplica a sessões que acabaram mal com o watchdog também parado.

## Abordagens consideradas

1. **Tarefa agendada do Windows (escolhida).** Uma tarefa por utilizador, com dois gatilhos: início de sessão e repetição de 1 em 1 minuto. A política "ignorar nova instância" evita duplicados, e o mutex do watchdog também. Prós: o Windows vigia, sem código novo no motor, sem administrador. Contra: até 60 s sem vigilância (a saída continua a tocar).
2. **Vigilância mútua (rejeitada).** O motor relança o watchdog. Recuperação em 1 a 2 s, mas põe mais código no processo mais crítico, e o arranque no logon continua a precisar da tarefa.
3. **Serviço do Windows (descartada).** Sessão 0, sem acesso ao ecrã.

Decisão do utilizador: abordagem 1, com estado seguro por predefinição e configurável.

## Desenho

### 1. Detetar uma sessão que acabou mal
`show_state.json` só é apagado numa paragem intencional (`clearShowState`). Quando o watchdog arranca com `--startup`, a sessão anterior acabou mal se o ficheiro existir **e** não houver motor vivo (o bloco de heartbeat não tem um `enginePid` em execução).

A decisão é uma função pura no núcleo:

```
decideStartup(estadoRecuperável, motorVivo, política, origem{Manual|Logon|Guarda}, marcaDeSaídaIntencional)
    -> { Normal | Adotar | RetomarAuto | EstadoSeguro | FicarParado }
```

### 2. Política de arranque
- Definição em `startup/policy`: `safe` (predefinição) ou `resume`.
- O Studio grava `%LOCALAPPDATA%\SmartPlayer\startup.json` (escrita atómica do núcleo), porque o watchdog e o motor não usam Qt.
- **safe**: o motor arranca com `--recover --hold`. Carrega o projeto, posiciona a cue no ponto gravado, em pausa, com saída preta. O estado publicado inclui `awaitingGo`.
- O Studio mostra uma faixa: "Show interrompido. Retomar a cue X em mm:ss?" com os botões **Retomar** e **Descartar**. O botão Retomar corresponde a um comando novo no protocolo. Qualquer "go" normal do operador (UI ou OSC) também termina o estado seguro.
- **resume**: comportamento atual do `--recover`.

### 3. Watchdog que adota o motor
No arranque, se o heartbeat tiver o `magic` certo e o `enginePid` estiver vivo (`OpenProcess`), o watchdog **adota**: espera por esse processo e aplica a mesma vigilância de bloqueio. Só relança quando o motor sair. Hoje o caminho `kExitAlreadyRunning` apenas repete a tentativa de 3 em 3 s sem vigiar.

### 4. Tarefas agendadas
Duas tarefas por utilizador, criadas pelo Studio (definição "Arrancar com o Windows") ou pelo instalador, via `schtasks`, sem administrador:
- **Smart Player (início de sessão):** gatilho de início de sessão com atraso de 15 s. Ação: `smartplayer-watchdog.exe --startup --logon`. Apaga a marca de saída intencional e arranca sempre.
- **Smart Player (guarda):** gatilho de tempo repetido de 1 em 1 minuto, instâncias novas ignoradas. Ação: `smartplayer-watchdog.exe --startup`. Se a marca de saída intencional existir, termina sem fazer nada; senão relança o watchdog (e adota o motor vivo).
- Ambas são removidas ao desligar a definição ou ao desinstalar. Se o Studio também for para arrancar sozinho, tem a sua própria entrada no início de sessão.

### 5. Prioridade
- Motor: `HIGH_PRIORITY_CLASS` por predefinição (a definição `priority` já existe, hoje `above_normal`) e desligar `PROCESS_POWER_THROTTLING` do motor e do watchdog.
- Watchdog: `ABOVE_NORMAL_PRIORITY_CLASS`.
- Nunca Realtime.

### 6. Modo show do PC (`docs/SHOW-PC.md` e `scripts/show-mode.ps1`)
O script exige administrador, tem `-Enable`, `-Disable` e `-Status`, e guarda os valores anteriores para reverter. Opções:
- **Windows Update**: sem reinício automático com sessão iniciada, descarregar mas não instalar sem aviso. Um parâmetro `-DisableUpdates` mais agressivo para quem o quiser, com o aviso de que deixa o PC sem correções de segurança até ser reativado.
- **Energia**: plano de alto desempenho, sem suspensão, sem desligar o ecrã, sem hibernação nem arranque rápido.
- **Antivírus**: exclusão da pasta do Smart Player e dos ficheiros de média.
- **Ecrã de bloqueio e proteção de ecrã** desligados.
- O guia documenta, sem script, o que não é do software: arranque automático do PC após falha de energia (BIOS "Restore on AC Power Loss") e início de sessão automático do Windows.

### 7. Sair de propósito
- "Sair" (menu, atalho ou fechar a janela) e "Parar motor" pedem confirmação ("O show e o motor vão parar"), escrevem a marca `stopped_on_purpose` em `%LOCALAPPDATA%\SmartPlayer\` **antes** de enviar `Shutdown` ao motor, esperam até 5 s que o motor saia e só então fecham.
- O motor sai com `kExitRequested`, o watchdog termina e o `show_state.json` é apagado. Por isso o arranque seguinte é normal, não estado seguro.
- Arrancar o Studio ou o watchdog à mão, ou o início de sessão (`--logon`), apaga a marca.
- Crash ou morte forçada do Studio não escreve a marca: o show continua e a tarefa guarda mantém o watchdog vivo (F03).
- Substitui a mensagem atual "O motor e o show continuam a correr" ao fechar.

## Verificação
- Testes unitários do `decideStartup` e do `startup.json` (política em falta, JSON corrompido, valores desconhecidos).
- Manual no Windows: matar o watchdog durante a reprodução e confirmar que volta em no máximo 60 s, adota o motor e o vídeo não pisca. Reiniciar o PC e confirmar saída preta com a faixa de retoma, nas duas políticas.
- O harness automático de falhas (itens seguintes da Fase 1) vai automatizar estes cenários.

## Chamadas minhas (a rever)
- O estado seguro é preto, não mira de teste.
- Atraso de 15 s no logon e repetição de 1 min.
- Reinício por crash do motor mantém retoma imediata.
- O script de modo show nunca é executado por mim: só o utilizador, como administrador.
- Sair fecha sempre o motor, sem opção de o deixar a tocar (pedido do utilizador); só o crash do Studio deixa o show a correr.
- A tarefa agendada divide-se em duas (início de sessão e guarda de 1 min) para a saída intencional não ser desfeita.

## Deixado ao construtor
Nomes exatos dos ficheiros e campos, texto da faixa, desenho do comando de retoma no protocolo, e como o instalador cria a tarefa.
