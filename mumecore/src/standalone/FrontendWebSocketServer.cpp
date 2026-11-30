// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 The MMapper Authors

#include "FrontendWebSocketServer.h"

#include "../frontend/FrontendPeer.h"
#include "../frontend/FrontendServer.h"
#include "../global/utils.h"

#include <QDebug>
#include <QHostAddress>
#include <QWebSocket>
#include <QWebSocketServer>

class NODISCARD FrontendWebSocketServer::Peer final : public FrontendPeer
{
public:
    QWebSocket *const socket;

public:
    explicit Peer(QWebSocket *const s)
        : socket{s}
    {}

private:
    void virt_sendFrame(const QString &frame) final { socket->sendTextMessage(frame); }
    void virt_closePeer() final { socket->close(); }
};

FrontendWebSocketServer::FrontendWebSocketServer(FrontendServer &frontend, QObject *const parent)
    : QObject{parent}
    , m_frontend{frontend}
{}

FrontendWebSocketServer::~FrontendWebSocketServer()
{
    for (const auto &peer : m_peers) {
        peer->socket->disconnect(this);
        m_frontend.removePeer(*peer);
        peer->socket->close();
    }
    m_peers.clear();
}

void FrontendWebSocketServer::log(const QString &msg)
{
    qInfo() << "[frontend]" << msg;
}

bool FrontendWebSocketServer::listen(const quint16 port)
{
    if (m_server != nullptr) {
        return m_server->isListening();
    }

    m_server = new QWebSocketServer(QStringLiteral("MMapper Frontend"),
                                    QWebSocketServer::NonSecureMode,
                                    this);

    if (!m_server->listen(QHostAddress::LocalHost, port)) {
        log(QString("Failed to listen on 127.0.0.1:%1 (%2)").arg(port).arg(m_server->errorString()));
        delete m_server;
        m_server = nullptr;
        return false;
    }

    connect(m_server,
            &QWebSocketServer::newConnection,
            this,
            &FrontendWebSocketServer::onNewConnection);
    log(QString("Listening on ws://127.0.0.1:%1").arg(m_server->serverPort()));
    return true;
}

bool FrontendWebSocketServer::isListening() const
{
    return m_server != nullptr && m_server->isListening();
}

void FrontendWebSocketServer::onNewConnection()
{
    while (m_server != nullptr && m_server->hasPendingConnections()) {
        QWebSocket *const socket = m_server->nextPendingConnection();
        if (socket == nullptr) {
            continue;
        }
        m_peers.push_back(std::make_unique<Peer>(socket));
        Peer &peer = *m_peers.back();
        connect(socket, &QWebSocket::textMessageReceived, this, [this, &peer](const QString &s) {
            m_frontend.receiveFrame(peer, s);
        });
        connect(socket, &QWebSocket::disconnected, this, [this, socket]() {
            onDisconnected(socket);
        });
        m_frontend.addPeer(peer);
    }
}

void FrontendWebSocketServer::onDisconnected(QWebSocket *const socket)
{
    const auto it = std::find_if(m_peers.begin(), m_peers.end(), [socket](const auto &peer) {
        return peer->socket == socket;
    });
    if (it == m_peers.end()) {
        return;
    }
    m_frontend.removePeer(**it);
    m_peers.erase(it);
    socket->deleteLater();
}
