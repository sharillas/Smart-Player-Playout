#pragma once
// Ligação do Studio ao motor (QLocalSocket -> \\.\pipe\smartplayer-engine).
// Reconecta sozinho; se o motor não responder, a ligação é refeita.

#include "smartplayer/core/protocol.h"

#include <QElapsedTimer>
#include <QLocalSocket>
#include <QObject>
#include <QTimer>

#include <deque>
#include <map>
#include <optional>
#include <functional>

class EngineClient : public QObject {
    Q_OBJECT
public:
    using Callback = std::function<void(const smartplayer::protocol::ParsedResponse&)>;

    explicit EngineClient(QObject* parent = nullptr);

    bool isConnected() const;
    void send(const smartplayer::protocol::Command& command, Callback callback = {});
    // Controlos ao vivo (arrastar warp, faders, posição): no máximo um pedido em
    // curso por `key`; enquanto espera, só o valor mais recente é guardado.
    // Os valores intermédios são descartados, por isso o output nunca fica atrasado.
    void sendLatest(const QString& key, const smartplayer::protocol::Command& command);

    // Arranca o watchdog (que arranca o motor). Devolve false se não encontrar o executável.
    bool startEngine(const QString& projectPath);

    const smartplayer::protocol::EngineStatus& lastStatus() const { return status_; }
    bool hasStatus() const { return hasStatus_; }

signals:
    void connectionChanged(bool connected);
    void statusUpdated();

private:
    void tryConnect();
    void onReadyRead();
    void onDisconnected();
    void poll();

    struct Pending {
        Callback callback;
        qint64 sentAtMs = 0;
    };

    struct Coalesced {
        bool inFlight = false;
        std::optional<smartplayer::protocol::Command> next;
    };
    std::map<QString, Coalesced> coalesced_;

    QLocalSocket socket_;
    QByteArray buffer_;
    std::deque<Pending> pending_;
    QTimer pollTimer_;
    QTimer reconnectTimer_;
    QElapsedTimer clock_;
    bool statusInFlight_ = false;
    bool hasStatus_ = false;
    smartplayer::protocol::EngineStatus status_;
};
