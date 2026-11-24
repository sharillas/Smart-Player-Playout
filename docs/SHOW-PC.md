# Preparar o PC para shows

O Smart Player trata do que é software: arranca sozinho com o PC, levanta o motor se ele desaparecer
e, depois de um reinício, espera pelo teu "go" (ou retoma sozinho, se escolheres assim em
*Definições > Geral > Depois de um reinício do PC*). Para o Windows não se meter no caminho
há um script reversível, e duas coisas que só tu podes fazer (BIOS e início de sessão automático).

## 1. O script `scripts\show-mode.ps1`

Ver o estado atual (não altera nada, não precisa de administrador):

```powershell
powershell -ExecutionPolicy Bypass -File scripts\show-mode.ps1 -Status
```

Ativar (PowerShell **como administrador**; cola o caminho completo do script se não estiveres na pasta dele):

```powershell
powershell -ExecutionPolicy Bypass -File scripts\show-mode.ps1 -Enable -MediaFolder D:\Shows
```

Repor tudo como estava:

```powershell
powershell -ExecutionPolicy Bypass -File scripts\show-mode.ps1 -Disable
```

O `-Enable` guarda os valores anteriores em `%ProgramData%\SmartPlayer\show-mode-backup.json`; o
`-Disable` usa esse ficheiro e apaga-o. Com o modo show ativo, `-Enable` recusa-se a correr outra vez
(para nunca perder os valores originais).

### O que muda e porquê

| Ponto | O que faz | Porquê |
|---|---|---|
| Windows Update | Política "não reiniciar com sessão iniciada" e "avisar antes de descarregar/instalar" | O Windows deixa de reiniciar o PC a meio de um show |
| Energia | Cria um plano próprio "Smart Player Show" (cópia de Alto desempenho) sem suspensão, sem desligar o ecrã nem os discos; desliga a hibernação e o arranque rápido | O PC e os ecrãs nunca adormecem; o plano que já tinhas fica intacto e volta no `-Disable` |
| Protetor de ecrã e bloqueio | Desliga o protetor e o bloqueio por inatividade | Nada cobre as saídas durante o show |
| Antivírus (Defender) | Exclui a pasta do Smart Player e a de media (`-MediaFolder`) da análise | A análise de um vídeo grande a meio do show pode fazer perder fotogramas |

**`-DisableUpdates`** (opcional, com `-Enable`) desliga mesmo o Windows Update: política `NoAutoUpdate`
e serviço `wuauserv` desativado. **O PC deixa de receber correções de segurança** até correres
`-Disable`. O script pede para escreveres `SIM`. Usa-o só num PC de show que fica fora da rede, ou
durante a temporada, e repõe depois.

O script só corre quando o chamas e não muda nada fora desta lista; o `-Status` mostra cada ponto.

## 2. O que o software não pode fazer por ti

### BIOS: ligar sozinho depois de falha de energia

Na BIOS/UEFI procura *Restore on AC Power Loss* (ou *AC Back*, *Power On After Power Failure*) e põe
em **Power On**. Sem isto, depois de um corte de luz o PC fica desligado à espera de alguém carregar
no botão. O nome e o sítio mudam de marca para marca.

### Início de sessão automático do Windows

O Smart Player arranca ao iniciar sessão (tarefa agendada "Smart Player Logon"). Para o PC chegar
sozinho a esse ponto depois de um reinício, ativa o início de sessão automático:
`Win+R` > `netplwiz` > desmarca *Os utilizadores têm de introduzir o nome e a palavra-passe* > OK
e escreve a palavra-passe da conta.

> **Aviso:** com o início de sessão automático, quem ligar o PC fica logo com acesso à conta. Usa-o
> numa conta só de show, num PC que está num sítio controlado.

## 3. Arranque automático do Smart Player

*Definições > Geral > Arrancar com o Windows* cria duas tarefas agendadas **sem administrador**:

- **Smart Player Logon**: 15 segundos depois de iniciares sessão arranca o watchdog.
- **Smart Player Guard**: de minuto a minuto confirma que o watchdog está vivo e levanta-o se não estiver.
  Nunca abre uma segunda cópia (`IgnoreNew`).

Se saíres do Smart Player de propósito (Sair, fechar a janela, *Parar motor*), o motor e o watchdog
fecham e o Guard **não** os levanta; no próximo início de sessão arrancam outra vez. Se o Studio
falhar (crash), o show continua a tocar.

Para ver as tarefas: `schtasks /Query /TN "Smart Player Guard" /V /FO LIST`.

## 4. Firewall e API do motor

A API do motor (`API.md`) escuta por omissão na porta **8088**, **só em 127.0.0.1**: nesse caso não é preciso mexer na firewall (o Companion no mesmo PC liga-se sem problemas).

Se o Companion ou um monitor de palco estão **noutro PC**, escolha em Preferências → Rede a placa de rede (ou "Todas as placas"), **defina um token** e permita a porta 8088 (TCP) na firewall do Windows só para a rede privada. Quem souber o token controla o show; não exponha a API à internet.
