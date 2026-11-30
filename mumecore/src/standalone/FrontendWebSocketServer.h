#pragma once
// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 The MMapper Authors

#include "../global/macros.h"

#include <memory>
#include <vector>

#include <QObject>
#include <QString>

class FrontendServer;
class QWebSocket;
class QWebSocketServer;

/// The standalone program's frontend WebSocket: each connection is one FrontendPeer of the core's
/// FrontendServer, and each text frame one `Package.Name <optional json>` message.
class NODISCARD_QOBJECT FrontendWebSocketServer final : public QObject
{
    Q_OBJECT

private:
    class Peer;

    FrontendServer &m_frontend;
    QWebSocketServer *m_server = nullptr;
    std::vector<std::unique_ptr<Peer>> m_peers;

public:
    explicit FrontendWebSocketServer(FrontendServer &frontend, QObject *parent);
    ~FrontendWebSocketServer() final;

public:
    /// Binds to the loopback interface. Returns false and logs on failure.
    ///
    /// Loopback only, deliberately: a frontend sees everything the player sees, so this is
    /// not something to expose to a network without authentication first.
    NODISCARD bool listen(quint16 port);
    NODISCARD bool isListening() const;

private:
    void onNewConnection();
    void onDisconnected(QWebSocket *socket);
    void log(const QString &msg);
};
