#include "api_server.h"

#include <winsock2.h>
#include <ws2tcpip.h>

#include "smartplayer/core/api_codec.h"
#include "smartplayer/core/api_state.h"
#include "smartplayer/core/log.h"
#include "smartplayer/core/protocol.h"

#include <algorithm>
#include <chrono>
#include <future>
#include <vector>

namespace smartplayer {
namespace {

using Clock = std::chrono::steady_clock;
using namespace std::chrono_literals;

// Limites (ver docs/API.md): a API nunca pode atrapalhar o show.
constexpr std::size_t kMaxClients = 16;
constexpr std::size_t kMaxOutBacklog = 256 * 1024;  // cliente que nao le: fechado
constexpr auto kHandshakeTimeout = 5s;
constexpr auto kPingInterval = 5s;                  // ping WebSocket: quem nao responde (cabo arrancado, app parada) e fechado
constexpr auto kPongTimeout = 20s;
constexpr auto kStuckTimeout = 10s;                 // por enviar e sem o cliente aceitar nada: fechado
constexpr int kSendBufferBytes = 32 * 1024;         // buffer de envio pequeno: sem auto-ajuste, o cliente lento nota-se cedo
constexpr int kMaxCommandsPerSecond = 50;
constexpr std::size_t kMaxPendingPerClient = 32;
constexpr auto kReplyTimeout = 5s;
constexpr auto kMinPushInterval = 30ms;
constexpr auto kListenRetry = 5s;

struct Pending {
    std::future<std::string> reply;
    std::string request;
    Clock::time_point since;
};

struct Client {
    SOCKET sock = INVALID_SOCKET;
    Clock::time_point connected;
    bool ws = false;
    bool closeAfterFlush = false;
    bool dead = false;
    std::string in;                 // bytes do pedido HTTP (antes do upgrade)
    api::WsParser parser;
    std::string out;                // por enviar
    std::uint64_t stateSeq = 0;
    std::uint64_t playlistVer = 0;
    Clock::time_point lastPush{};
    Clock::time_point lastRecv{};     // ultima vez que o cliente enviou algo (pong incluido)
    Clock::time_point lastPing{};
    Clock::time_point lastProgress{}; // ultima vez que o cliente aceitou bytes (ou nao havia nada por enviar)
    Clock::time_point windowStart{};
    int windowCount = 0;
    std::vector<Pending> pending;
};

// O que a thread de rede ve numa iteracao: a configuracao aplicada e as copias do estado.
struct View {
    const ApiConfig& cfg;
    const std::string& state;
    const std::string& playlist;
    std::uint64_t stateSeq;
    std::uint64_t playlistVer;
    CommandQueue& commands;
};

std::string wsError(const std::string& requestLine, const std::string& message) {
    return api::wsEncodeText(apiReply(requestLine, protocol::errorResponse(message)));
}

SOCKET openListener(const ApiConfig& cfg, std::string& err) {
    SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (s == INVALID_SOCKET) {
        err = "socket falhou (" + std::to_string(WSAGetLastError()) + ")";
        return INVALID_SOCKET;
    }
    const BOOL on = TRUE;
    // Ninguem mais pode "roubar" a porta enquanto o motor a tem.
    setsockopt(s, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, reinterpret_cast<const char*>(&on), sizeof on);
    sockaddr_in a{};
    a.sin_family = AF_INET;
    a.sin_port = htons(static_cast<u_short>(cfg.port));
    if (InetPtonA(AF_INET, cfg.bind.c_str(), &a.sin_addr) != 1) {
        err = "endereço de rede inválido: " + cfg.bind;
        closesocket(s);
        return INVALID_SOCKET;
    }
    if (::bind(s, reinterpret_cast<sockaddr*>(&a), sizeof a) == SOCKET_ERROR) {
        err = "bind falhou (" + std::to_string(WSAGetLastError()) + ")";
        closesocket(s);
        return INVALID_SOCKET;
    }
    if (::listen(s, 16) == SOCKET_ERROR) {
        err = "listen falhou (" + std::to_string(WSAGetLastError()) + ")";
        closesocket(s);
        return INVALID_SOCKET;
    }
    u_long nb = 1;
    ioctlsocket(s, FIONBIO, &nb);
    return s;
}

void respondAndClose(Client& c, int status, const std::string& contentType, const std::string& body) {
    c.out += api::httpResponse(status, contentType, body);
    c.closeAfterFlush = true;
}

void sendInitial(Client& c, const View& v) {
    if (!v.playlist.empty()) c.out += api::wsEncodeText(v.playlist);
    if (!v.state.empty()) c.out += api::wsEncodeText(v.state);
    c.playlistVer = v.playlistVer;
    c.stateSeq = v.stateSeq;
    c.lastPush = Clock::now();
}

void route(Client& c, const api::HttpRequest& req, const View& v) {
    // Com token: so quem o tem. Sem token: so IP/localhost e, num browser, a mesma origem (ver requestTrusted).
    if (!v.cfg.token.empty()) {
        if (!api::tokenMatches(v.cfg.token, api::extractToken(req))) {
            respondAndClose(c, 401, "text/plain", "token em falta ou errado");
            return;
        }
    } else if (!api::requestTrusted(req)) {
        respondAndClose(c, 403, "text/plain", "pedido recusado (sem token so e aceite de um cliente local ou da mesma origem)");
        return;
    }
    const bool upgrade = api::isWebSocketUpgrade(req);
    if (req.path == "/api/v1/state" && !upgrade) {
        respondAndClose(c, 200, "application/json",
                        v.state.empty() ? std::string(R"({"type":"state","engine":{"starting":true}})") : v.state);
    } else if (req.path == "/api/v1/ws" && upgrade) {
        c.out += api::wsHandshakeResponse(req.headers.at("sec-websocket-key"));
        c.ws = true;
        sendInitial(c, v);
    } else {
        respondAndClose(c, 404, "text/plain", "nao encontrado");
    }
}

void handleCommand(Client& c, const std::string& line, const View& v) {
    const auto now = Clock::now();
    if (now - c.windowStart >= 1s) {
        c.windowStart = now;
        c.windowCount = 0;
    }
    if (++c.windowCount > kMaxCommandsPerSecond) {
        c.out += wsError(line, "demasiados comandos");
        return;
    }
    const std::string name = apiCommandName(line);
    if (name.empty()) {
        c.out += wsError(line, "pedido inválido (esperado JSON com \"cmd\")");
    } else if (!apiCommandAllowed(name)) {
        c.out += wsError(line, "comando não permitido");
    } else if (c.pending.size() >= kMaxPendingPerClient) {
        c.out += wsError(line, "demasiados pedidos pendentes");
    } else {
        c.pending.push_back({v.commands.push(line), line, now});
    }
}

void handleWsBytes(Client& c, const char* data, std::size_t n, const View& v) {
    c.parser.feed(data, n);
    for (int i = 0; i < 64 && !c.closeAfterFlush; ++i) {
        api::WsMessage m;
        const auto st = c.parser.next(m);
        if (st == api::WsParser::Status::NeedMore) break;
        if (st == api::WsParser::Status::Error) {
            c.out += api::wsEncodeClose(1002);
            c.closeAfterFlush = true;
            break;
        }
        switch (m.type) {
        case api::WsMessage::Text: handleCommand(c, m.payload, v); break;
        case api::WsMessage::Ping: c.out += api::wsEncodePong(m.payload); break;
        case api::WsMessage::Pong: break;
        case api::WsMessage::Close:
            c.out += api::wsEncodeClose(1000);
            c.closeAfterFlush = true;
            break;
        }
    }
}

void handleHttpBytes(Client& c, const char* data, std::size_t n, const View& v) {
    c.in.append(data, n);
    api::HttpRequest req;
    switch (api::parseHttpRequest(c.in, req)) {
    case api::HttpParse::Incomplete: return;
    case api::HttpParse::Bad: respondAndClose(c, 400, "text/plain", "pedido inválido"); return;
    case api::HttpParse::Ok: break;
    }
    const auto end = c.in.find("\r\n\r\n");
    const std::string rest = end == std::string::npos ? std::string() : c.in.substr(end + 4);
    c.in.clear();
    route(c, req, v);
    if (c.ws && !rest.empty()) handleWsBytes(c, rest.data(), rest.size(), v);
}

void readClient(Client& c, const View& v) {
    char buf[4096];
    const int n = recv(c.sock, buf, static_cast<int>(sizeof buf), 0);
    if (n == 0) {
        c.dead = true;
        return;
    }
    if (n < 0) {
        if (WSAGetLastError() != WSAEWOULDBLOCK) c.dead = true;
        return;
    }
    c.lastRecv = Clock::now();
    if (c.closeAfterFlush) return; // ja a fechar: ignora o resto
    if (c.ws) handleWsBytes(c, buf, static_cast<std::size_t>(n), v);
    else handleHttpBytes(c, buf, static_cast<std::size_t>(n), v);
}

void collectReplies(Client& c) {
    const auto now = Clock::now();
    for (std::size_t i = 0; i < c.pending.size();) {
        Pending& p = c.pending[i];
        if (p.reply.wait_for(0s) == std::future_status::ready) {
            std::string resp;
            try {
                resp = p.reply.get();
            } catch (...) {
                resp = protocol::errorResponse("erro interno");
            }
            c.out += api::wsEncodeText(apiReply(p.request, resp));
            c.pending.erase(c.pending.begin() + static_cast<std::ptrdiff_t>(i));
        } else if (now - p.since > kReplyTimeout) {
            c.out += wsError(p.request, "motor ocupado (timeout)");
            c.pending.erase(c.pending.begin() + static_cast<std::ptrdiff_t>(i));
        } else {
            ++i;
        }
    }
}

void pushState(Client& c, const View& v) {
    if (!c.ws || c.closeAfterFlush) return;
    if (c.out.size() > kMaxOutBacklog) { // nao le: fecha (nunca acumula sem limite)
        c.dead = true;
        return;
    }
    const auto now = Clock::now();
    if (now - c.lastRecv > kPongTimeout) { // nao responde aos pings
        c.dead = true;
        return;
    }
    if (now - c.lastPing >= kPingInterval) {
        c.out += api::wsEncodePing(std::string());
        c.lastPing = now;
    }
    if (c.playlistVer != v.playlistVer && !v.playlist.empty()) {
        c.out += api::wsEncodeText(v.playlist);
        c.playlistVer = v.playlistVer;
    }
    if (c.stateSeq != v.stateSeq && !v.state.empty() && now - c.lastPush >= kMinPushInterval) {
        c.out += api::wsEncodeText(v.state);
        c.stateSeq = v.stateSeq;
        c.lastPush = now;
    }
}

void flush(Client& c) {
    const auto now = Clock::now();
    if (c.out.empty()) c.lastProgress = now;
    while (!c.out.empty()) {
        const int len = static_cast<int>(std::min<std::size_t>(c.out.size(), 64 * 1024));
        const int n = send(c.sock, c.out.data(), len, 0);
        if (n > 0) {
            c.out.erase(0, static_cast<std::size_t>(n));
            c.lastProgress = now;
        } else {
            if (n == SOCKET_ERROR && WSAGetLastError() != WSAEWOULDBLOCK) c.dead = true;
            break;
        }
    }
    if (c.closeAfterFlush && c.out.empty()) c.dead = true;
    if (!c.out.empty() && now - c.lastProgress > kStuckTimeout) c.dead = true; // cliente parado
}

void closeClient(Client& c) {
    if (c.sock != INVALID_SOCKET) {
        shutdown(c.sock, SD_SEND);
        closesocket(c.sock);
        c.sock = INVALID_SOCKET;
    }
}

} // namespace

ApiServer::ApiServer(CommandQueue& commands) : commands_(commands) {}

ApiServer::~ApiServer() { stop(); }

void ApiServer::configure(const ApiConfig& cfg) {
    {
        std::lock_guard lock(mutex_);
        cfg_ = cfg;
        ++cfgVersion_;
    }
    if (!thread_.joinable() && !stop_) thread_ = std::thread([this] { run(); });
}

void ApiServer::publish(std::string stateJson, std::string playlistJson, std::uint64_t playlistVersion) {
    std::lock_guard lock(mutex_);
    state_ = std::move(stateJson);
    ++stateSeq_;
    if (playlistVersion != playlistVersion_) {
        playlist_ = std::move(playlistJson);
        playlistVersion_ = playlistVersion;
    }
}

void ApiServer::stop() {
    stop_ = true;
    if (thread_.joinable()) thread_.join();
}

void ApiServer::run() {
    WSADATA wsa;
    if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) {
        log::error("API: WSAStartup falhou; a API de rede fica desligada");
        return;
    }
    SOCKET listener = INVALID_SOCKET;
    ApiConfig applied;
    bool haveApplied = false;
    std::uint64_t appliedVersion = 0;
    Clock::time_point nextListen{};
    bool failLogged = false;
    std::vector<Client> clients;
    std::string stateCopy, playlistCopy;
    std::uint64_t stateSeq = 0, playlistVer = 0;

    const auto closeAll = [&] {
        for (auto& c : clients) closeClient(c);
        clients.clear();
    };
    const auto closeListener = [&] {
        if (listener != INVALID_SOCKET) closesocket(listener);
        listener = INVALID_SOCKET;
    };

    while (!stop_) {
        try {
            const auto now = Clock::now();
            ApiConfig cfg;
            std::uint64_t cv = 0;
            {
                std::lock_guard lock(mutex_);
                cfg = cfg_;
                cv = cfgVersion_;
                if (stateSeq_ != stateSeq) {
                    stateCopy = state_;
                    stateSeq = stateSeq_;
                }
                if (playlistVersion_ != playlistVer) {
                    playlistCopy = playlist_;
                    playlistVer = playlistVersion_;
                }
            }
            if (cv != appliedVersion) {
                appliedVersion = cv;
                const bool rebind = !haveApplied || cfg.enabled != applied.enabled || cfg.port != applied.port || cfg.bind != applied.bind;
                const bool tokenChanged = haveApplied && cfg.token != applied.token;
                if (rebind || tokenChanged) closeAll(); // quem estava ligado tem de voltar a autenticar-se
                if (rebind) {
                    closeListener();
                    nextListen = now;
                    failLogged = false;
                }
                applied = cfg;
                haveApplied = true;
                log::info(std::string("API: configuração ") + (applied.enabled ? "ativa em " + applied.bind + ":" + std::to_string(applied.port) +
                                                                                     (applied.token.empty() ? " (sem token)" : " (com token)")
                                                                               : std::string("desligada")));
            }
            if (listener == INVALID_SOCKET && applied.enabled && now >= nextListen) {
                std::string err;
                listener = openListener(applied, err);
                if (listener == INVALID_SOCKET) {
                    nextListen = now + kListenRetry;
                    if (!failLogged) {
                        log::warn("API: não consegui abrir " + applied.bind + ":" + std::to_string(applied.port) + " (" + err +
                                  "); volto a tentar de 5 em 5 s. O playback não é afetado.");
                        failLogged = true;
                    }
                } else {
                    failLogged = false;
                    log::info("API: a ouvir em " + applied.bind + ":" + std::to_string(applied.port));
                }
            }

            const View view{applied, stateCopy, playlistCopy, stateSeq, playlistVer, commands_};

            std::vector<WSAPOLLFD> fds;
            if (listener != INVALID_SOCKET) fds.push_back({listener, POLLRDNORM, 0});
            const std::size_t offset = fds.size();
            const std::size_t nClients = clients.size();
            for (const auto& c : clients) fds.push_back({c.sock, POLLRDNORM, 0});
            if (fds.empty()) {
                Sleep(20);
            } else if (WSAPoll(fds.data(), static_cast<ULONG>(fds.size()), 20) == SOCKET_ERROR) {
                log::warn("API: WSAPoll falhou (" + std::to_string(WSAGetLastError()) + ")");
                Sleep(50);
                continue;
            }

            if (offset == 1 && (fds[0].revents & (POLLERR | POLLHUP | POLLNVAL))) {
                closeListener();
                nextListen = now + kListenRetry;
            } else if (offset == 1 && (fds[0].revents & POLLRDNORM)) {
                for (int i = 0; i < 8; ++i) {
                    SOCKET cs = accept(listener, nullptr, nullptr);
                    if (cs == INVALID_SOCKET) break;
                    if (clients.size() >= kMaxClients) {
                        closesocket(cs);
                        continue;
                    }
                    u_long nb = 1;
                    ioctlsocket(cs, FIONBIO, &nb);
                    const BOOL nd = TRUE;
                    setsockopt(cs, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char*>(&nd), sizeof nd);
                    const int sb = kSendBufferBytes;
                    setsockopt(cs, SOL_SOCKET, SO_SNDBUF, reinterpret_cast<const char*>(&sb), sizeof sb);
                    Client c;
                    c.sock = cs;
                    c.connected = now;
                    c.windowStart = now;
                    c.lastProgress = now;
                    c.lastRecv = now;
                    c.lastPing = now;
                    clients.push_back(std::move(c));
                }
            }

            for (std::size_t i = 0; i < nClients && !fds.empty(); ++i) {
                Client& c = clients[i];
                try {
                    if (fds[offset + i].revents & (POLLRDNORM | POLLHUP | POLLERR | POLLNVAL)) readClient(c, view);
                } catch (...) {
                    c.dead = true;
                }
            }
            for (auto& c : clients) {
                try {
                    if (!c.dead) collectReplies(c);
                    if (!c.dead) pushState(c, view);
                    if (!c.dead && !c.ws && !c.closeAfterFlush && now - c.connected > kHandshakeTimeout) c.dead = true;
                    if (!c.dead) flush(c);
                } catch (...) {
                    c.dead = true;
                }
            }
            for (auto it = clients.begin(); it != clients.end();) {
                if (it->dead) {
                    closeClient(*it);
                    it = clients.erase(it);
                } else {
                    ++it;
                }
            }
        } catch (const std::exception& e) {
            log::error(std::string("API: erro na thread de rede: ") + e.what());
            closeAll();
            Sleep(200);
        } catch (...) {
            log::error("API: erro desconhecido na thread de rede");
            closeAll();
            Sleep(200);
        }
    }
    closeAll();
    closeListener();
    WSACleanup();
}

} // namespace smartplayer
