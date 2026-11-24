#pragma once
// Pacote HAP -> blocos BC (DXT1/DXT5) prontos para a placa grafica. So descomprime o Snappy, por chunks, e
// reparte os chunks por um pequeno conjunto de threads. A placa faz o resto (BC e conversao de cor).
// Nunca lanca; um pacote invalido devolve false com uma frase em ingles.

#include "video_decoder.h"

#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace smartplayer {

// Maximo de threads de ajuda por descodificador (a validar).
inline constexpr int kHapMaxWorkers = 4;

class HapDecoder {
public:
    // workers <= 1: tudo na thread de quem chama. Senao, min(workers, kHapMaxWorkers) - 1 threads de ajuda com
    // prioridade abaixo do normal (quem chama tambem trabalha).
    explicit HapDecoder(int workers);
    ~HapDecoder(); // as threads estao paradas entre pacotes: junta-as de imediato
    HapDecoder(const HapDecoder&) = delete;
    HapDecoder& operator=(const HapDecoder&) = delete;

    // Enche out.kind/hapFormat/width/height/hap (reaproveita o buffer ja alocado em `out.hap`). Sincrono: quando
    // devolve, nenhuma thread usa `packet` nem `out`. So usa as threads com 2 ou mais chunks.
    bool decode(const std::uint8_t* packet, std::size_t size, int width, int height, VideoFrame& out, std::string* error);

private:
    struct Job {
        const std::uint8_t* packet = nullptr;
        std::size_t size = 0;
        const HapTexture* tex = nullptr;
        std::uint8_t* dst = nullptr;
        std::size_t dstBytes = 0;
        std::size_t total = 0;
    };
    void workerLoop();
    void runJob(const Job& job);

    std::vector<std::thread> threads_;
    std::mutex m_;
    std::condition_variable cvWork_;
    std::condition_variable cvDone_;
    bool stop_ = false;
    unsigned gen_ = 0; // muda com cada trabalho novo
    int active_ = 0;   // threads de ajuda dentro de runJob
    Job job_;
    std::atomic<std::size_t> next_{0};
    std::atomic<std::size_t> done_{0};
    std::atomic<bool> failed_{false};
};

} // namespace smartplayer
