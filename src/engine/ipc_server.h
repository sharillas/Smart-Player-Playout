#pragma once
// Servidor de comandos num named pipe local (\\.\pipe\smartplayer-engine).
// Corre numa thread própria; os comandos são executados no render loop
// (thread principal) através de uma fila, por isso nenhum estado do motor é
// partilhado entre threads.

#include <windows.h>

#include "command_queue.h"

#include <string>
#include <thread>

namespace smartplayer {

class IpcServer {
public:
    explicit IpcServer(CommandQueue& commands);
    ~IpcServer();

    bool start(const char* pipeName);
    void stop();

private:
    void run();
    void serveClient(HANDLE pipe);
    bool writeAll(HANDLE pipe, const std::string& data);

    std::wstring pipePath_;
    HANDLE stopEvent_ = nullptr;
    std::thread thread_;
    CommandQueue& commands_;
};

} // namespace smartplayer
