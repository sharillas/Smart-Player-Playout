#pragma once
// Analise de um ficheiro de media com o FFmpeg (spec codecs, seccao 2): so le cabecalhos e uma
// amostra curta de pacotes. Nunca descodifica o ficheiro e nunca o altera.
#include "smartplayer/core/media_model.h"

#include <string>

namespace smartplayer {

// Nunca lanca e nunca demora mais de ~10 s (limite por callback de interrupcao). Se o ficheiro nao
// abre ou nao e media, devolve ok=false com a mensagem em `error`. O caminho e UTF-8.
MediaFileInfo analyzeFile(const std::string& utf8Path, double sampleSeconds = 2.0);

// Versao do FFmpeg ligada (para o perfil da maquina).
std::string ffmpegVersionString();

} // namespace smartplayer
