# Codecs e playout robusto: perfil da máquina, descodificação na GPU e "Otimizar vídeo"

Estado: **proposta para aprovação do utilizador** (conversa de 2026-11-23). O utilizador já aprovou a direção (híbrido com FFmpeg como base, certos codecs descodificados na GPU, ferramenta que ajuda a otimizar o vídeo para a máquina) e a ordem de trabalho (secção "Fases"). Os pormenores abaixo são decisões minhas e vêm marcados com **(decisão minha)**; os números marcados "a validar" são pontos de partida, a calibrar com medições antes de serem lei.

## Intenção

Um playout de shows tem de tocar **qualquer ficheiro que lhe ponham à frente** (MP4, MOV, HAP, ProRes incluindo 4:4:4, NotchLC, HEVC, vídeos descarregados da web, WAV e MP3) **sem engasgar, em qualquer PC** que cumpra requisitos mínimos, e a ferramenta tem de **ajudar a montar o show**: dizer, ficheiro a ficheiro, se aquela máquina o aguenta e, se não aguentar, convertê-lo para o melhor formato para essa máquina. Referência de produto: o "Otimizar" do Watchout, o HAP do Pixera/Resolume/Millumin e a facilidade do vMix com ficheiros variados.

Exemplo real que motiva: um show com 80 clips, cada um no seu formato (jingles e vídeos de festa privada, MP4, MOV, HAP, ProRes 4:4:4, WAV, MP3, vídeos do YouTube) que o vMix aguentou. O Smart Player tem de fazer pelo menos isso, e fazê-lo melhor nos ecrãs grandes.

Regra de honestidade do utilizador: **"se temos 3 ovos, apresentamos 3 ovos, nunca mais que isso"**. A ferramenta nunca inventa qualidade (sem upscale, sem prometer o que o ficheiro não tem) e diz sempre o que se perde numa conversão.

## Situação atual (verificada no código)

- `VideoDecoder` (`src/engine/video_decoder.*`): FFmpeg só em software, `thread_count = 0`; **cada frame passa por `sws_scale` para BGRA na CPU** (`VideoFrame::bgra`, `std::vector`), fila de 3 frames, depois `Renderer::upload` copia para uma textura D3D11. Num canvas de 10752×1920 isso são ~82 MB por frame, vezes a fila.
- `CuePlayer`: dois slots (`cur_` e `prev_`, para crossfade); os descodificadores abrem quando a cue começa; **não há pré-carregamento da cue seguinte**.
- Sem aceleração por hardware, sem caminho especial para HAP, sem análise dos ficheiros antes do show (só `F14`, ficheiros em falta, no roadmap).
- A build do FFmpeg (n9.0.2, partilhada, `third_party/ffmpeg`) já inclui: descodificadores ProRes, DNxHD/HR, **NotchLC**, **HAP**, CineForm, H.264, HEVC, AV1, VP8/VP9, MJPEG, FFV1, MagicYUV, JPEG 2000, EXR, DPX e outros; aceleradores `d3d11va`, `d3d12va`, `cuda`, `qsv`, `amf`, `vulkan`; codificadores **`hap`**, `h264_amf`/`hevc_amf`, `h264_nvenc`/`hevc_nvenc`, `h264_qsv`/`hevc_qsv`, `libopenh264`, `prores_ks`, `dnxhd`, `mjpeg`, `aac`, `pcm_s16le`, `libmp3lame`; `libsnappy` ativo. **Não há codificador NotchLC** (nem DXV, que é do Resolume) e não há x264/x265.
- O `ROADMAP.md` já tem na Fase 3: descodificação por hardware sem cópia para a CPU, HAP na GPU e pré-carregamento da cue seguinte. Este documento detalha-os e acrescenta o perfil da máquina e o otimizador.
- PC de desenvolvimento: i7-3770 (2012, 8 threads) com AMD Radeon PRO W6800. Caso útil para "CPU fraca, GPU forte", mas **não representa NVIDIA nem Intel**.

## Objetivos

1. **Perfil da máquina**: o que a GPU descodifica por hardware (por codec, perfil, bits, croma e resolução máxima), CPU, RAM, VRAM e **velocidade real do disco** onde estão os media. Gravado em JSON e exportável.
2. **Análise de ficheiros**: codec, perfil, formato de pixel, resolução, fps (e se é variável), entrelaçado, alpha, débito, tipo de compressão (só intra-frame ou entre frames), cor (matriz, gama, HDR), áudio.
3. **Veredito por ficheiro e por máquina**: verde, amarelo ou vermelho, com a razão em linguagem simples, baseado também num **teste de descodificação real** de alguns segundos.
4. **Três caminhos de reprodução** escolhidos por ficheiro: GPU direta (HAP), hardware de vídeo (H.264/HEVC/AV1/VP9) e software multi-thread (o resto), todos com **conversão de cor no shader** em vez de `sws_scale`.
5. **Pré-carregamento** da cue seguinte (e de mais, dentro de um orçamento) para o GO ser imediato.
6. **"Otimizar vídeo"**: converte, só o que for preciso e com consentimento, para o melhor formato para a máquina escolhida, **sem tocar nos originais**.
7. **Nunca engasgar o show**: falhas de hardware de vídeo caem em software sozinhas; a conversão nunca rouba recursos ao output.
8. **Verificar ficheiros enviados por clientes**: largar um ficheiro (p. ex. um NotchLC que o cliente diz "não ter player que o corra") e obter um relatório: abre ou não, codec, resolução, fps, alpha, débito, e se esta máquina o toca bem. É o mesmo analisador e o mesmo veredito, usados fora do show. (pedido do utilizador)

## Não-objetivos (por agora)

- Descodificar NotchLC na GPU (o FFmpeg faz-o em CPU; avaliar depois com medições e uma amostra do utilizador), HAP R (BC7) e HAP HDR (BC6), DXV, ProRes por GPU (existe um acelerador Vulkan no FFmpeg recente; avaliar depois).
- Tone mapping de HDR e dithering para canvas de 10 bit (o canvas é 8 bit; uma fonte de 10 bit reduz-se no shader; avaliar banding depois).
- Layers com alpha real e blend modes (já fora de âmbito no roadmap): aqui só se garante que o alpha **chega** à textura.
- Decifrar ou contornar proteções de ficheiros descarregados.
- Alterar a GUI para além do mínimo da fase D (o aspeto visual combina-se com o utilizador, como nas outras fases).

## Anti-objetivos (seria falha mesmo que funcionasse)

- A conversão ou a análise afetarem o output durante um show.
- Alterar, substituir ou apagar um ficheiro original.
- Converter sem o utilizador ver e aceitar a proposta, ou perder alpha, resolução ou fps sem avisar.
- Um erro de descodificação (hardware, ficheiro corrompido) parar o show ou o motor.
- Prometer "verde" por estimativa sem teste real num ficheiro duvidoso.

## Constrangimentos

- C++20, Windows, motor sem Qt; lógica pura no núcleo portátil (`smartplayer_core`, testado em Linux e Windows); o que usa FFmpeg ou D3D11 fica em módulos próprios. Tolerância zero a avisos do compilador.
- Comandos e estado continuam a passar pela `CommandQueue` e pelo render loop; nada aqui bloqueia o render loop (abrir, sondar e converter correm noutras threads ou processos).
- Licenças: FFmpeg só como biblioteca partilhada (LGPL), sem x264/x265. Bibliotecas novas só com licença permissiva (BSD/MIT/Apache) e copiadas para `third_party/` com o ficheiro de licença.
- Os originais dos outros projetos (VIDEOHOST PLAYER, Smart Play Cue) não se alteram.
- Textos visíveis em português e inglês (interface PT/EN do Studio); API em inglês.

## Abordagens consideradas

- **A. Tocar tudo ao vivo, sem converter** (modelo vMix/Resolume-com-qualquer-ficheiro). Simples, mas num PC fraco os ficheiros pesados engasgam e o operador só descobre em palco. Rejeitada como única via; fica como o comportamento quando o veredito é verde.
- **B. Tudo convertido para HAP à entrada** (modelo Watchout). Robusto, mas obriga a esperar pela conversão, ocupa muito disco (a Dataton cita ProRes de 2 GB por minuto a passar a ~8 GB em HAP) e converte também o que não precisava (jingles pequenos em H.264).
- **C. Híbrido** (**escolhida pelo utilizador**): perfil da máquina + análise + veredito; toca direto o que a máquina aguenta (com hardware de vídeo ou GPU); "Otimizar vídeo" converte só o que não aguenta. Custa mais peças (perfil, veredito, otimizador), mas é a única que serve ao mesmo tempo o show de festa com 80 ficheiros variados e o canvas de 10752×1920.
- Motor de reprodução alternativo ao FFmpeg (Media Foundation, GStreamer, libVLC/mpv, SDKs de fabricantes): **rejeitado**; nenhum abre tudo o que o utilizador pede (ProRes, NotchLC, HAP) com o controlo de frames de que o playout precisa, e os SDKs prendem a uma marca. O FFmpeg continua a ser a base; o HAP é a exceção, tratado por nós (secção 4).

## Desenho

### 1. Perfil da máquina (`MachineProfile`)

Estrutura portátil (núcleo) + sondagem Windows (módulo próprio). Campos: GPUs (nome, fabricante, VRAM, a que o motor usa), **capacidades de descodificação por hardware** (lista de combinações codec/perfil/bits/croma com resolução máxima verificada), codificadores de hardware disponíveis (AMF/NVENC/QSV, para o otimizador), CPU (modelo, núcleos), RAM, **débito sequencial medido do disco** na pasta de media, versão do driver e do FFmpeg. Guardado em `%LOCALAPPDATA%\SmartPlayer\machine_profile.json`, refeito quando muda o driver ou a pedido.

- **Descodificação por hardware: sondagem real** com `ID3D11VideoDevice` (perfis suportados e formatos) e uma abertura de teste do descodificador para confirmar o tamanho máximo; nunca se assume pela marca ou pela geração da placa. (decisão minha)
- **Disco**: leitura sequencial sem cache do Windows de um bloco de tamanho limitado (p. ex. 256 MB) na pasta de media; o resultado fica no perfil. (decisão minha)
- **Exportar e importar** o perfil: montar o show num PC e otimizar para o PC do show. Em "Otimizar", o alvo é "esta máquina" ou "perfil importado". (decisão minha)
- A sondagem corre fora do render loop e com tempo limite; se falhar, o perfil marca a capacidade como "desconhecida" (trata-se como não suportada, nunca como suportada).

### 2. Análise de ficheiros (`MediaInfo`)

Módulo novo (`src/media/`, usa libavformat/libavcodec, ligado ao motor e ao otimizador). Lê cabeçalhos e uma amostra curta de pacotes (sem descodificar o ficheiro inteiro). Dá: contentor, codec e perfil, formato de pixel (bits, croma, alpha), resolução, fps nominal e médio (diferentes ⇒ **fps variável**), campos (entrelaçado), débito médio e de pico da amostra, se é só intra-frame (todas as frames são chave), espaço de cor/gama/intervalo (limited/full) e se é HDR (PQ/HLG), pistas de áudio, duração, rotação, se é imagem fixa. Tudo o que não se consegue ler fica "desconhecido" e conta contra o veredito.

### 3. Caminhos de reprodução

Uma interface única de "fonte de vídeo" que devolve ao `CuePlayer` um frame **já na GPU** (um conjunto de texturas mais o seu formato), em vez do `VideoFrame::bgra`. O `Renderer` escolhe o pixel shader pelo formato. O caminho antigo (BGRA na CPU) fica **apenas** para formatos de pixel que os shaders novos não cubram (RGB planar, paleta), para que continue a tocar tudo. (decisão minha)

- **Caminho G, GPU direta (HAP)**: ver secção 4.
- **Caminho H, hardware de vídeo**: H.264, HEVC, AV1 e VP9 via `d3d11va` do FFmpeg, no **mesmo dispositivo D3D11 do renderer** (criado com suporte de vídeo e proteção multi-thread), com os frames NV12/P010 a ficarem na GPU. Cópia para uma textura própria para libertar a superfície do descodificador logo; o shader converte YUV para RGB. Só se escolhe se a sondagem (secção 1) confirmou aquele perfil e tamanho. Limite de sessões simultâneas vindo da sondagem (as GPUs têm limites).
- **Caminho S, software multi-thread**: ProRes (todos os perfis, incluindo 4444 com alpha), DNxHD/HR, CineForm, NotchLC, MJPEG, FFV1 e tudo o resto. O FFmpeg descodifica para planos YUV(A) de 8, 10 ou 16 bit; os planos sobem para texturas R8/R16 e o **shader** faz a conversão (sem `sws_scale`). Poupa a conversão e a cópia de 4 bytes por pixel.
- **Conversão de cor no shader** (todos os caminhos): matriz BT.601/709/2020 e intervalo limited/full lidos das etiquetas do ficheiro; se faltarem, BT.709 a partir de 720 linhas para cima, 601 abaixo. (decisão minha)
- **Plano B automático**: se o caminho H falhar a abrir ou a meio (driver, perfil não suportado), a cue reabre no caminho S no tempo em que ia, regista-se no log e conta nas estatísticas. Se o caminho G falhar por perda do dispositivo, aplica-se o tratamento de perda de GPU já previsto (F10).
- **Vigilância**: um descodificador sem frame novo durante N períodos de frame quando devia estar a tocar é tratado como bloqueado: regista, tenta uma vez o caminho S, e o ecrã mantém o último frame. Nunca bloqueia o render loop; a destruição continua a ser assíncrona (`retireAsync`). (decisão minha)

### 4. HAP direto para a GPU

O HAP (HAP, HAP Alpha, HAP Q, HAP Q Alpha) guarda cada frame como textura já comprimida (DXT/BC) dentro de uma camada Snappy: só o Snappy precisa de CPU. Fazemos nós: demux com libavformat, leitura do cabeçalho de secção e das "decode instructions" (chunks) conforme a especificação aberta da Vidvox, **descompressão Snappy por chunk em várias threads**, e envio do bloco BC1/BC3/BC4 diretamente para uma textura D3D11 comprimida (`DXGI_FORMAT_BC1/BC3/BC4`). HAP Q usa YCoCg em DXT5 (shader próprio); HAP Q Alpha usa uma segunda textura BC4 para o alpha. Fica de fora a conversão intermédia para RGBA que o descodificador do FFmpeg faz, e com ela o grosso da CPU e da memória (num canvas de 10752×1920 um frame HAP em BC1 ocupa uns 10 MB, contra ~82 MB em BGRA).

- Biblioteca Snappy: usar a implementação BSD da Google ou a que vem com o código de referência da Vidvox, copiada para `third_party/` com licença; a escolha final é do implementador, desde que a licença seja permissiva. (decisão minha)
- Variantes HAP R (BC7) e HAP HDR (BC6): o ficheiro é detetado e recebe o veredito "usar o caminho S / não suportado nesta versão"; não se tenta tocar mal.

### 5. Veredito (verde, amarelo, vermelho)

Função pura no núcleo: `verdict(MachineProfile, MediaInfo, contexto) -> Verdict` onde o contexto é o tamanho do canvas do projeto, o número de descodificadores abertos ao mesmo tempo (hoje 2 durante um crossfade, mais os pré-carregados) e o resultado do **teste de descodificação real** (corre o caminho que seria usado, dois ou três segundos em pontos diferentes do ficheiro, e mede o fator de velocidade face ao tempo real). O veredito traz o motivo e a sugestão ("converter para HAP"). Regras iniciais (**a validar com medições**; decisão minha):

- **Vermelho**: nenhum caminho abre o ficheiro; ou o fator real é < 1,2×; ou o débito pedido ao disco é mais de metade do medido; ou a resolução excede o limite da GPU (16384 em D3D11) ou do descodificador de hardware sem alternativa.
- **Amarelo**: fator real entre 1,2× e 2×; ou fps variável; ou entrelaçado (enquanto o deinterlace do roadmap Fase 2 não existir); ou HDR (mostra-se sem tone mapping); ou perfil de hardware "desconhecido" que cai em software.
- **Verde**: fator real ≥ 2× com os descodificadores em simultâneo previstos, disco com folga, sem avisos.

Ficheiros só de áudio e imagens fixas são sempre verdes, salvo erro de leitura. O resultado do teste real fica guardado com a identidade do ficheiro (tamanho, data) e do perfil, para não se repetir sem necessidade.

### 6. Pré-carregamento e orçamento

O `CuePlayer` passa a manter, além de `cur_` e `prev_`, um pequeno conjunto de **cues prontas** (a seguinte e, se o orçamento deixar, a seguinte a essa) abertas e paradas no primeiro frame, respeitando `gotoCue` e `loopPlaylist` ("a seguir" já existe no projeto). O orçamento (número máximo de descodificadores abertos, VRAM, sessões de hardware) vem do perfil e do tamanho do canvas, com um teto fixo; ao ultrapassá-lo, descartam-se as mais afastadas. Um salto para uma cue não pré-carregada abre-a a frio e mostra o primeiro frame o mais depressa possível. Memória sempre limitada. (decisão minha)

### 7. "Otimizar vídeo"

**Onde corre**: um **processo à parte** (`smartplayer-optimizer`), lançado pelo Studio, com prioridade abaixo do normal, que se **recusa a trabalhar enquanto o motor estiver a tocar em modo show** (a menos que o utilizador o force, com aviso). Assim nunca rouba CPU/GPU/disco ao output. (decisão minha)

**Fluxo na interface**: o utilizador abre a lista de media do show e vê, por ficheiro, o estado (cor), os dados do ficheiro e o veredito. O botão "Otimizar vídeo" mostra uma **tabela de propostas** (ficheiro, formato atual, formato proposto, tamanho estimado, tempo estimado, o que se perde, se houver) que o utilizador pode alterar ficheiro a ficheiro antes de aceitar. Mostra também o alvo ("esta máquina" ou perfil importado). O aspeto visual combina-se com o utilizador na fase D.

**Regras de escolha do formato** (função pura no núcleo, testada; decisão minha, a validar):

1. Já verde e sem problema, ou imagem/áudio: **não converte** (ex.: jingles pequenos em H.264 num PC com hardware de vídeo).
2. Precisa de alpha: só alvos com alpha (**HAP Alpha**; HAP Q Alpha só se o codificador da build o fizer); nunca H.264/HEVC. Se o alvo for um HAP sem alpha, **avisa que a transparência se perde**.
3. Canvas grande, resolução alta (≥ 4K), muitas camadas ou fonte que já deu vermelho/amarelo em software: **HAP** (modo "Equilibrado") ou **HAP Q** (modo "Qualidade", por defeito para fontes de 10 bit ou 4:2:2/4:4:4).
4. Disco lento para o débito do HAP (medido no perfil): H.264 **só com frames chave** (uma por frame) codificado por hardware (`h264_amf`, `h264_nvenc` ou `h264_qsv`) ou, sem codificador de hardware, `libopenh264`; só se a máquina descodificar esse perfil por hardware. (a validar)
5. Fonte com fps variável (típico de vídeos da web): converte para fps constante igual ao fps médio; nunca muda o fps de outro modo.
6. **Nunca faz upscale**; resolução e fps ficam como na fonte. Reduzir a resolução é uma opção **explícita** do utilizador, nunca automática. As larguras que não sejam múltiplas de 4 (exigência do DXT) tratam-se sem deformar a imagem.
7. Áudio: mantém-se (PCM no HAP). Ficheiros só de áudio não se mexem.

**Produção do ficheiro**: FFmpeg como biblioteca; descodifica (com hardware quando possível) e codifica; para HAP usa o codificador `hap` (a confirmar na build que variantes e que opções de chunks e Snappy expõe) com **chunks proporcionais aos núcleos da máquina alvo** para a descodificação multi-thread. Escreve num ficheiro temporário e só no fim renomeia (atómico); suporta cancelar e retomar; verifica espaço livre (estimado + 20%) antes de começar; no fim confirma que o ficheiro abre e tem a duração esperada.

**Onde ficam e como se ligam**: numa pasta `optimized` dentro da pasta do projeto (decisão do utilizador), com nome `<nome>.<hash>.<alvo>.mov` e um ficheiro ao lado com a identidade da fonte (tamanho, data, hash), o formato, as opções, a versão da ferramenta e o perfil para o qual foi feita. A cue guarda o caminho original (`Cue::path`, como hoje) e passa a poder apontar a versão otimizada; o motor usa a otimizada **só se a identidade da fonte e o ficheiro baterem certo**, e senão cai no original com um aviso. Os originais não se tocam. O Studio mostra "otimizado para outra máquina" quando o perfil não coincide.

### 8. Robustez e observabilidade

- Novos modos de falha no `FAILURE-MODES.md` (numeração a seguir ao F49): hardware de vídeo falha a meio; ficheiro otimizado corrompido ou desatualizado; disco demasiado lento; conversão a competir com um show; perfil da máquina desatualizado.
- O estado do motor passa a incluir, por cue no ar: caminho em uso (G/H/S), formato, frames atrasados ou descartados e tempo de descodificação (média e pior 1%). Alterações **aditivas** à API (`API.md`), sem partir clientes atuais.
- A verificação pré-show do roadmap (`--selftest`) passa a incluir o veredito de todo o show, com código de saída e relatório; a página Espetáculo mostra a contagem de amarelos e vermelhos.

### 9. Requisitos de PC (proposta inicial, a validar com medições)

A aplicação **calcula** o que a máquina aguenta; esta tabela é só orientação para quem compra ou prepara um PC. (decisão minha)

| Nível | Para quê | GPU | CPU | RAM | Disco |
|---|---|---|---|---|---|
| Mínimo | HD, uma saída, um vídeo de cada vez, crossfades simples | D3D11 (11_0), descodificação H.264 por hardware | 4 núcleos | 8 GB | SSD SATA |
| Recomendado | 4K, crossfades, HAP | dedicada, 6 GB de VRAM ou mais | 8 núcleos | 16 GB | NVMe |
| Canvas grande (p. ex. 10752×1920) | LED walls, várias saídas | dedicada, 12 GB de VRAM ou mais | 8 núcleos ou mais | 32 GB | NVMe rápido, preferencialmente dedicado aos media |

## Fases (ordem aprovada)

Cada fase fecha com compilação sem avisos e testes a passar, e entrega valor por si.

- **A. Perfil da máquina, análise de ficheiros e veredito.** Núcleo (`MachineProfile`, `MediaInfo`, `Verdict`, regras do otimizador como funções puras e testadas), sondagem Windows, módulo `src/media/`, teste de descodificação real, relatório de veredito (linha de comandos `--probe-machine` / `--analyze` e uma vista simples no Studio). **Não altera a reprodução.**
- **B. Caminhos de reprodução e pré-carregamento.** Interface de fonte de vídeo, shaders YUV, caminho H (D3D11VA), caminho S sem `sws_scale`, plano B automático, vigilância, pré-carregamento e orçamento, estado na API.
- **C. HAP direto para a GPU.** Demux, Snappy por chunks, texturas BC, shaders HAP Q e alpha.
- **D. "Otimizar vídeo".** Processo `smartplayer-optimizer`, produção de ficheiros, cache e identidade da fonte, interface (com o utilizador), perfil exportável/importável.

Extras depois, por prioridade e medições: NotchLC na GPU, HAP R, ProRes por Vulkan, tone mapping de HDR.

## Testes

- **Núcleo (Linux e Windows):** `verdict` e a escolha do formato com tabelas de casos (cada regra das secções 5 e 7, incluindo alpha, fps variável, disco lento, perfil desconhecido); `MachineProfile` e `MediaInfo` serialização/leitura; função de orçamento do pré-carregamento.
- **Ficheiros de teste (fixtures):** clips minúsculos (poucos KB, 64×64) por codec em `tests/fixtures/`: H.264, HEVC, AV1, VP9, ProRes 422 e 4444 com alpha, DNxHR, MJPEG, HAP, HAP Alpha, HAP Q, MP4 com fps variável, WAV, MP3. Gerados por um script (`scripts/make-codec-fixtures.ps1`) com a build do FFmpeg; **NotchLC não se consegue gerar na nossa build: precisamos de uma amostra curta, que o utilizador obtém com o plugin gratuito da Notch ou pedindo ao cliente**; o mesmo vale para qualquer codec que a build só codifique por hardware (AV1, VP9, HEVC): o script usa o codificador de software disponível (p. ex. `libkvazaar` para HEVC) e, onde não houver nenhum, o teste fica marcado como "sem amostra" em vez de passar em falso. Lição desta sessão: **nunca gerar clips 4K sintéticos em teste** (uma geração desse tipo esgotou recursos no PC de desenvolvimento e o Windows assinalou uma fuga de memória no fmpeg.exe).
- **Windows (motor):** cada fixture em cada caminho que a suporte, comparando o primeiro frame com a referência em software (tolerância pequena) para validar matrizes e intervalos; fallback H→S forçado; ficheiro corrompido; descodificador bloqueado (simulado).
- **Hardware real:** por agora só este PC (AMD W6800). Não há PC NVIDIA nem Intel ligado, por isso os caminhos NVDEC e Quick Sync ficam **"não verificados em hardware real"**: a sondagem (secção 1) continua a ser a fonte de verdade, o veredito é conservador onde a capacidade é desconhecida, e a calibração dos limiares para essas marcas fica para quando houver acesso. Os limiares calibram-se com a W6800 e sobem de exigência, não descem, se uma máquina nova os contrariar. Os testes de medição são limitados em duração, memória e número de threads.

## O que fica para o implementador

- Detalhes de D3D11VA (tamanho do pool, `BindFlags`, ordem de cópia), formato exato das texturas por formato de pixel, organização dos shaders.
- Escolha da implementação Snappy e da estrutura do módulo HAP.
- Formato exato do JSON do perfil e do ficheiro de identidade da otimização; nomes de ficheiros e de opções da linha de comandos.
- Calibração dos limiares do veredito, do orçamento de pré-carregamento e dos chunks do HAP com medições.
- Que variantes HAP o codificador `hap` da nossa build gera e com que opções.

## Decisões em aberto (precisam do utilizador ou de medições)

- Uma amostra de NotchLC (e, se houver, de HAP R) para testes: o utilizador tratará disso instalando o codec da Notch.
- **Validar o descodificador NotchLC do FFmpeg** (feito por terceiros, a partir de amostras) contra o resultado do plugin oficial da Notch, com ficheiros reais (cor, alpha, 4:4:4). Se houver diferenças, o relatório de cliente (objetivo 8) deve dizê-lo.
- PCs NVIDIA e Intel para calibrar e validar: **sem acesso por agora**; ver "Hardware real" nos testes.
- O aspeto visual da lista de media e do diálogo "Otimizar vídeo" (fase D).
