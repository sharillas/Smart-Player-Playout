# Componentes de terceiros / Third-party notices

O Smart Player usa os seguintes componentes. / Smart Player uses the following components.

| Componente / Component | Licença / License | Utilização / Usage |
|---|---|---|
| [FFmpeg](https://ffmpeg.org/) | LGPL | Descodificação de vídeo e áudio; ligação dinâmica (DLLs separadas, obtidas por `scripts/fetch-deps.ps1`) / Video and audio decoding; dynamic linking (separate DLLs) |
| [Qt 6](https://www.qt.io/) | LGPL v3 | Interface do Studio; ligação dinâmica / Studio UI; dynamic linking |
| [nlohmann/json](https://github.com/nlohmann/json) | MIT | JSON do projeto e do protocolo / Project and protocol JSON |
| NDI® runtime (NDI Tools) | Licença própria da Vizrt NDI AB | Saída NDI; carregado em tempo de execução, **não** distribuído com o Smart Player / NDI output; loaded at run time, **not** bundled |
| [Inno Setup](https://jrsoftware.org/isinfo.php) | Licença Inno Setup | Só para gerar o instalador / Installer build only |

NDI® é uma marca registada da Vizrt NDI AB. / NDI® is a registered trademark of Vizrt NDI AB.

O Smart Player em si é distribuído sob a licença MIT: ver [LICENSE](LICENSE). / Smart Player itself is released under the MIT License: see [LICENSE](LICENSE).
