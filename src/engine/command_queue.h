#pragma once
// Fila de comandos partilhada pelo pipe do Studio e pela API de rede.
// As threads de rede fazem push; o render loop (thread principal) faz drain e executa tudo,
// por isso nenhum estado do motor e partilhado entre threads.

#include "smartplayer/core/protocol.h"

#include <deque>
#include <functional>
#include <future>
#include <mutex>
#include <string>
#include <vector>

namespace smartplayer {

class CommandQueue {
public:
    // Thread de rede: mete uma linha JSON na fila; o future traz a resposta (ou erro).
    std::future<std::string> push(std::string line) {
        std::vector<std::string> one;
        one.push_back(std::move(line));
        return std::move(pushBatch(std::move(one)).front());
    }

    // Varias linhas de uma vez (um so lock): o motor executa-as no mesmo frame, em vez de uma por
    // frame (acumulava atraso ao arrastar pontos de warp ou faders).
    std::vector<std::future<std::string>> pushBatch(std::vector<std::string> lines) {
        std::vector<std::future<std::string>> futures;
        std::lock_guard lock(mutex_);
        for (auto& l : lines) {
            Request r;
            r.line = std::move(l);
            futures.push_back(r.reply.get_future());
            queue_.push_back(std::move(r));
        }
        return futures;
    }

    // Render loop: executa todos os pedidos pendentes; uma excecao num pedido vira resposta de erro.
    void drain(const std::function<std::string(const std::string&)>& handler) {
        std::deque<Request> work;
        {
            std::lock_guard lock(mutex_);
            work.swap(queue_);
        }
        for (auto& r : work) {
            try {
                r.reply.set_value(handler(r.line));
            } catch (const std::exception& e) {
                try { r.reply.set_value(protocol::errorResponse(std::string("erro interno: ") + e.what())); } catch (...) {}
            } catch (...) {
                try { r.reply.set_value(protocol::errorResponse("erro interno")); } catch (...) {}
            }
        }
    }

    std::size_t pending() const {
        std::lock_guard lock(mutex_);
        return queue_.size();
    }

private:
    struct Request {
        std::string line;
        std::promise<std::string> reply;
    };
    mutable std::mutex mutex_;
    std::deque<Request> queue_;
};

} // namespace smartplayer
