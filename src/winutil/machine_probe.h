#pragma once
// Sondagem da maquina no Windows (spec codecs, seccao 1): placas graficas e o que descodificam em
// hardware, CPU, RAM e velocidade de leitura do disco dos ficheiros. So le; o unico ficheiro que
// escreve e um temporario de 256 MB na pasta de media, que apaga logo.
#include "smartplayer/core/media_model.h"

#include <filesystem>

namespace smartplayer {

struct ProbeOptions {
    std::filesystem::path mediaDir; // pasta onde medir o disco; vazia = nao medir
    bool testDisk = true;
};

// Nunca lanca. O que falhar fica "desconhecido": hwProbeOk=false e lista vazia (nunca "suportado"),
// diskReadMBps=0 (nao medido). Nao preenche hwEncoders nem ffmpegVersion (isso e do chamador que liga o FFmpeg).
MachineProfile probeMachine(const ProbeOptions& options = {});

// So a velocidade de leitura do disco da pasta (MB/s); 0 se nao der para medir. Escreve e apaga um
// temporario de ate 256 MB nessa pasta. Nunca lanca.
double probeDiskReadMBps(const std::filesystem::path& dir);

} // namespace smartplayer
