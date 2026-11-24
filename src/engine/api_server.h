#pragma once
// API de rede do motor (HTTP + WebSocket): estado, tempo restante e controlo.
// Corre numa thread propria e isolada: so ve uma COPIA do estado (publicada pelo render loop) e os
// comandos vao para a mesma fila do pipe, executada no render loop. Nunca toca no playback: porta
// ocupada, clientes lentos, lixo na rede ou excecoes nao afetam o show (ver docs/API.md).

#include "command_queue.h"
#include "smartplayer/core/engine_config.h"

#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>
#include <thread>

namespace smartplayer {

class ApiServer {
public:
    explicit ApiServer(CommandQueue& commands);
    ~ApiServer();
    ApiServer(const ApiServer&) = delete;
    ApiServer& operator=(const ApiServer&) = delete;

    // (Re)configura o servidor: a primeira chamada arranca a thread. Chamar com a mesma configuracao
    // e inofensivo (nao desliga ninguem). Barato; chamado pela thread principal.
    void configure(const ApiConfig& cfg);

    // Render loop: publica o estado (JSON pronto). `playlistJson` so e lido quando `playlistVersion` mudou.
    void publish(std::string stateJson, std::string playlistJson, std::uint64_t playlistVersion);

    void stop();

private:
    void run();

    CommandQueue& commands_;
    std::thread thread_;
    std::atomic<bool> stop_{false};

    std::mutex mutex_; // protege tudo o que se segue (copias partilhadas com a thread)
    ApiConfig cfg_;
    std::uint64_t cfgVersion_ = 0;
    std::string state_;
    std::string playlist_;
    std::uint64_t stateSeq_ = 0;
    std::uint64_t playlistVersion_ = 0;
};

} // namespace smartplayer
