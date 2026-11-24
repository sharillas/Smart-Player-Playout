# Redesenho da interface do Smart Player — desenho

Estado: proposta, à espera de aprovação · 2026-11-23
Projeto: `H:\Smart-Player` (Studio, Qt 6.8.3 Widgets). O motor, o watchdog e a API não mudam, salvo o que está na secção 6.

## 1. Intenção

O operador usa o Smart Player ao vivo, muitas vezes com pouca luz e sem tempo para procurar nada. Hoje a interface é o tema escuro Fusion de série, com o layout clássico do HostPlayer, e por isso não tem identidade nem hierarquia. O objetivo é uma interface que mande visualmente e se opere sem pensar, e que não se pareça com o HostPlayer nem com o Smart Play Cue.

Critério de sucesso: o operador percebe em 1 segundo o que toca, quanto falta e o que vem a seguir; as ações de palco (fade out, loop, manter) estão sempre visíveis e à mão; e o utilizador diz "uau".

## 2. Objetivos, não-objetivos, anti-objetivos

Objetivos
- Dois modos: Preparar (editar) e Espetáculo (operar).
- Tempo restante como elemento dominante, com cor por estado.
- Medidores de áudio verticais à direita, como num aparelho de hardware.
- Ações imediatas e comportamento no fim do cue sempre visíveis no modo Espetáculo.
- Um sistema visual único (cores, tipografia, espaçamentos) usado por toda a aplicação.

Não-objetivos
- Reescrever o Studio em Qt Quick (QML).
- Mudar o motor, o watchdog, o protocolo do pipe ou o formato do projeto, além de 6.
- Mostrar no ecrã repetições N× do loop (só loop infinito).
- Faixa do espetáculo inteiro no topo (proposta A do mockup): fica como ideia para depois.

Anti-objetivos (falha mesmo que funcione)
- Decoração que custe legibilidade ou atenção (brilhos, animações sem informação).
- Qualquer mudança que ponha em risco o que está no ar: o Studio nunca pode atrasar nem parar a reprodução.
- Controlos de edição ao alcance de um clique acidental durante o show.

## 3. Restrições

- Não se mexe nos repositórios originais (`H:\Smart-Play-Cue`, etc.). Só se lêem para referência.
- C++20, Qt 6.8.3 Widgets, CMake+Ninja, MSVC. Sem novas dependências pesadas.
- Mantêm-se os atalhos existentes. Mantêm-se as traduções: tudo o que for texto novo entra em `smartplayer_studio_pt_PT.ts` e passa `python scripts\translations.py --check`.
- Ecrã mínimo suportado: 1280×720; o layout escala a partir daí. Texto e botões legíveis em HiDPI.
- Sem commits até o utilizador pedir.

## 4. Abordagens consideradas

- A. Qt Widgets com tema próprio e componentes desenhados à mão (QPainter). Mantém tudo o que existe, risco mínimo, faz cartões, medidores e animações de 60 fps. Não faz desfocagens nem shaders. **Escolhida.**
- B. Reescrever o Studio em Qt Quick (QML). Máxima fluidez, mas obriga a reescrever a janela principal (~89 KB), reintegrar o preview e revalidar tudo. Rejeitada: custo e risco altos para um ganho que não é o gargalo.
- C. Híbrido, casca em Widgets e ecrã Espetáculo em QML. Dois sistemas de interface para manter. Rejeitada.

Direções visuais mostradas em mockups: A "Palco" (número gigante em cartão), B "Regia" (faixa de tempo a toda a largura, playlist lateral, monitor grande), e B revista (B com medidores, forma de onda e as duas filas de ações). **Escolhida: B revista**, conforme o utilizador.

Os tokens do tema ficam num único sítio, para uma eventual passagem a QML não obrigar a refazer o desenho.

## 5. Desenho decidido

### 5.1 Dois modos

- Preparar: editar a playlist e os cues (inspector, forma de onda, importar, ordenar).
- Espetáculo: operar. Nada de arrastar, apagar nem editar propriedades dos cues. As ações da secção 5.5 continuam disponíveis, porque são operação.
- O modo Espetáculo é o "Show Mode" que já existe: o Studio e o motor partilham o mesmo estado (`set_show_mode`) e o Studio já bloqueia a edição nesse estado. Preparar é estar fora do Show Mode. Passa a haver um ecrã próprio para cada um.
- A alternância usa o `setShowMode` atual (com a confirmação de saída que já existe) e ganha uma tecla (proposta: `F9`) e um botão. Mudar de modo não pára nem altera o que está no ar.

### 5.2 Modo Espetáculo — layout (de cima para baixo)

1. Faixa de tempo restante, toda a largura (~84 px): preenche-se como barra de progresso (da esquerda para a direita, conforme o tempo decorrido), nome e número do cue à esquerda, tempo restante grande à direita (`mm:ss` com décimas em corpo menor, dígitos de largura fixa). Cor por estado, usando os limites de aviso e perigo que já existem em "Tempo restante": verde a tocar, âmbar no aviso, vermelho no perigo. Só no vermelho a faixa pulsa suavemente (1 Hz). Sem cue a tocar: faixa neutra com "Pronto".
2. Fila central em três colunas: playlist (~170 px) | monitor PROGRAMA (usa o `preview_widget` existente) | medidores de áudio (~92 px).
   - Playlist compacta: número, nome (truncado com reticências), ícones do comportamento no fim; linha a tocar com barra de acento à esquerda; próximo cue marcado "próx."; faz scroll para manter visíveis o que toca e o próximo.
3. Forma de onda do cue a tocar, com cabeça de leitura e marcas de In/Out. No modo Espetáculo, saltar clicando na onda exige duplo clique (um clique acidental não salta o vídeo).
4. Fila de baixo em duas colunas: à esquerda as ações (5.5); à direita um cartão "A seguir" pequeno (miniatura, nome, duração), o botão GO grande e os botões Pausa e Stop.
5. Linha de estado: Motor, saída (ecrã e resolução), áudio e fps, com ponto verde, âmbar ou vermelho. O Watchdog, a API e as frames perdidos não existem hoje no estado do motor e ficam para depois (exigem campos novos). O motor desligado mostra "Motor offline" e a faixa de tempo e os medidores ficam a cinzento.

### 5.3 Estados do tempo

| Estado | Faixa de tempo | Origem |
|---|---|---|
| Parado, sem cue | neutra, "Pronto" | `cue.state = stopped` |
| A tocar | verde | `playing` |
| Aviso | âmbar | restante ≤ limite de aviso |
| Perigo | vermelho, pulsa | restante ≤ limite de perigo |
| Em pausa | neutra com o tempo congelado | `paused` |
| A carregar | neutra, "A carregar…" | `loading` |
| À espera de GO | neutra, GO realçado | `awaitingGo` |

### 5.4 Medidores de áudio (hardware)

- Duas colunas (L e R) de 30 segmentos de 2 dB, de -60 a 0 dBFS; verde até -18, âmbar até -6, vermelho acima. Escala em dB à esquerda (0, -6, -12, -18, -30, -60). Marcador de pico que fica ~1 s e depois desce.
- Fonte: o motor já publica `levelL` e `levelR` (pico recente, 0..1); o Studio converte para dB (`20·log10`). Sem cue a tocar, ambos descem a zero. Áudio mono ou sem áudio: as duas colunas iguais, ou a zero.
- A conversão, o pico e a queda são lógica pura, testada à parte do desenho.

### 5.5 Ações visíveis e prontas a usar

Duas filas separadas, para ninguém confundir uma ação imediata com uma propriedade do cue.

**Agora** (executam ao toque, sobre o cue que está a tocar):
- Fade out (duração padrão 3 s, configurável nas Preferências).
- Fade out e manter: o áudio faz fade out e a imagem fica parada no frame em que estava (confirmado pelo utilizador como "manter no último frame").
- GOTO 30 s / 20 s / 10 s (já existe: `seek_remaining`).

**No fim deste cue** (escolha única, fica gravada no cue): Seguir (padrão) · Loop ∞ · Manter último frame · Limpar para preto · Ir para… (escolhe o cue).
- É um grupo exclusivo: escolher uma opção desativa a anterior, e tocar na opção ativa volta a "Seguir". Pedido do utilizador: o loop só se desativa quando se escolhe outra opção.
- Mapeamento para o cue (campos que o motor já tem): Seguir → tudo por omissão; Loop ∞ → `playCount = 0`; Manter último frame → `pauseAtEnd`; Limpar para preto → `clearAtEnd`; Ir para… → `gotoCue`. A interface guarda exatamente uma e repõe as outras ao valor por omissão.
- Projeto antigo com várias opções em simultâneo: a interface mostra a de maior precedência (Loop > Manter > Limpar > Ir para) e só reescreve o cue quando o utilizador mudar a escolha. O motor continua a tratar o ficheiro como antes.
- As escolhas aplicam-se ao cue a tocar ao vivo, e valem também para a próxima vez que o cue tocar. No Show Mode a edição está bloqueada, por isso estas escolhas têm um caminho próprio que só altera o comportamento no fim do cue que está a tocar; o resto do cue continua bloqueado.
- Os ícones Loop, Manter, Limpar e Ir para da playlist (que hoje são independentes) passam a usar a mesma regra de escolha única, para o Preparar e o Espetáculo nunca discordarem.

### 5.6 Modo Preparar

Mesma linguagem visual. A direção (a detalhar na fase 3): playlist em linhas largas com miniatura, nome, duração e ícones; inspector à direita agrupado por tema (Tempo, Áudio, Imagem, Fim do cue); forma de onda grande em baixo com In/Out editáveis. O inventário completo das opções técnicas de cada cue (trim, velocidade, volume, normalização, geometria, crossfade, miniatura, notas, cor) e o que fica no inspector faz-se no início da fase 3, com o utilizador.

### 5.7 Linguagem visual (tokens)

- Fundo quase preto azulado (`#0b0e14`), painéis (`#131822`), contornos de 1 px (`#232b3a`). Um só acento: ciano (`#38bdf8`), proposto. Verde, âmbar e vermelho só para estados e sempre com texto ou forma além da cor.
- Texto em 4 tamanhos; dígitos de largura fixa nos tempos; cantos de 6 a 8 px; espaçamento em múltiplos de 4 px.
- Movimento só onde informa: progresso a 60 fps, transições de 150 a 200 ms entre estados, pulso no perigo. Nada decorativo.
- Implementação: um `Theme` central (cores, tamanhos, fontes, QSS base) mais componentes próprios: faixa de tempo, medidor, botão de ação (com estado ativo), cartão do cue, linha da playlist.

## 6. Alterações ao motor e ao Studio (ligação)

Já existe e não muda: as opções de fim do cue (manter, limpar, ir para) e o loop já se aplicam ao vivo. O Studio grava o projeto e envia `load_project`, e o `CuePlayer::updateCue` atualiza o cue no ar.

Novo ou a verificar:

1. Loop ao vivo: `updateCue` já aplica `playCount` ao vivo, mas reabrindo os descodificadores e continuando do mesmo ponto. Verificar com um ficheiro real se ligar e desligar o loop causa falha audível ou visual; se causar, resolver na fase 2 (mudar o número de passagens nos descodificadores sem reabrir).
2. Comando ao vivo `fade_out` (`time`, segundos): usa o `CuePlayer::stop(segundos)` que já existe.
3. Comando ao vivo `fade_out_hold` (`time`, segundos): novo `CuePlayer::fadeOutAndHold`. O áudio faz fade out, a imagem congela, e no fim o estado passa a `ended` (igual ao "manter no último frame"), com o GO seguinte a avançar.
4. O Studio lê o estado do motor de 250 em 250 ms (4 Hz), pouco para medidores com ar de hardware. Enquanto houver um cue a tocar, passa a ler a cada ~50 ms.

Os comandos novos entram também na lista de comandos permitidos da API (`docs/API.md`). As ações correspondentes no módulo Companion são opcionais e ficam para o fim.

## 7. Fases

1. Base: `Theme`, componentes e tema da aplicação, sem mudar comportamento.
2. Modo Espetáculo completo (secções 5.2 a 5.5) e as alterações ao motor da secção 6.
3. Modo Preparar (inclui o inventário técnico dos cues).
4. Diálogos (Preferências, Saídas, etc.) com o novo tema.

Cada fase deixa a aplicação a funcionar. A fase 2 é a que dá o "uau" e vem primeiro depois da base.

## 8. Verificação

- Lógica pura (dB, pico, estado e cor do tempo, exclusividade e mapeamento das opções de fim, precedência em projetos antigos) com testes automáticos em `tests/`, também na build Linux com ASan/UBSan.
- Motor: a curva do fade out e manter é código do núcleo com testes automáticos; o loop ao vivo e o `fade_out_hold` verificam-se no motor real, através da API.
- Interface: renderização fora do ecrã (`QT_QPA_PLATFORM=offscreen`, `grab()`) para garantir que os ecrãs constroem sem avisos e nos tamanhos 1280×720 e 1920×1080; a aparência final é validada pelo utilizador no PC de show, com o motor real.
- Casos a cobrir: lista vazia; nomes de cue muito longos; motor offline ou a reiniciar; áudio mono ou sem áudio; cue mais curto que o fade; ligar o loop quando a passagem já está no fim; mudar de modo a meio de um cue; HiDPI.

## 9. Escolhas minhas (a confirmar) e deixado ao construtor

Escolhas minhas
- Tecla `F9` para alternar de modo.
- Fade out padrão de 3 s, configurável.
- "Fade out e manter" = áudio em fade out e imagem parada no frame atual (não vai a preto).
- Duplo clique para saltar na forma de onda no modo Espetáculo.
- Cor de acento ciano `#38bdf8` e a paleta da secção 5.7 (a cor da marca SmartChoice pode substituí-la, é só um token).
- Escala dos medidores de -60 a 0 dBFS com segmentos de 2 dB.
- Opção "Seguir" como padrão do grupo "No fim deste cue".

Deixado ao construtor
- Tipo de letra (um tipo de letra incluído na aplicação ou o do sistema), desde que os dígitos tenham largura fixa.
- Estrutura interna das classes e nomes, seguindo o padrão do código existente.
- Como animar o pulso e as transições dentro dos limites da secção 5.7.
