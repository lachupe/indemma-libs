// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2019 The MMapper Authors
// Author: Ulf Hermann <ulfonk_mennhar@gmx.de> (Alve)
// Author: Marek Krejza <krejza@gmail.com> (Caligor)
// Author: Nils Schimmelmann <nschimme@gmail.com> (Jahara)

#include "ProxyPortServer.h"

#include "../configuration/configuration.h"
#include "../global/MakeQPointer.h"
#include "../global/TextUtils.h"
#include "../proxy/TcpSocket.h"
#include "../proxy/connectionlistener.h"

#include <memory>
#include <stdexcept>

#include <QHostAddress>

ProxyPortTcpServer::ProxyPortTcpServer(QObject *const parent)
    : QTcpServer(parent)
{}

ProxyPortTcpServer::~ProxyPortTcpServer() = default;

void ProxyPortTcpServer::incomingConnection(qintptr socketDescriptor)
{
    emit signal_incomingConnection(socketDescriptor);
}

ProxyPortServer::ProxyPortServer(ConnectionListener &listener, QObject *const parent)
    : QObject(parent)
    , m_listener{listener}
{}

ProxyPortServer::~ProxyPortServer() = default;

void ProxyPortServer::log(const QString &msg)
{
    m_listener.log("Listener", msg);
}

void ProxyPortServer::listen()
{
    if constexpr (CURRENT_PLATFORM == PlatformEnum::Wasm) {
        return;
    }
    const auto &settings = getConfig().connection;
    const auto hostAdress = settings.proxyListensOnAnyInterface ? QHostAddress::Any
                                                                : QHostAddress::LocalHost;
    const auto port = settings.localPort;

    const auto createServer = [this]() {
        auto server = mmqt::makeQPointer<ProxyPortTcpServer>(this);
        server->setMaxPendingConnections(1);
        connect(server, &ProxyPortTcpServer::acceptError, this, [this, server]() {
            log(QString("Encountered an error: %1").arg(server->errorString()));
        });
        connect(server,
                &ProxyPortTcpServer::signal_incomingConnection,
                this,
                &ProxyPortServer::onIncomingConnection);
        return server;
    };

    // Construct the first server
    m_servers.emplace_back(createServer());
    auto &server = m_servers.back();
    if (!server->listen(hostAdress, port)) {
        throw std::runtime_error(mmqt::toStdStringUtf8(server->errorString()));
    }

    // Construct a second server for localhost IPv6 if we're only listening on localhost IPv4
    if (!settings.proxyListensOnAnyInterface) {
        m_servers.emplace_back(createServer());
        auto &serverIPv6 = m_servers.back();
        if (!serverIPv6->listen(QHostAddress::LocalHostIPv6, port)) {
            throw std::runtime_error(mmqt::toStdStringUtf8(serverIPv6->errorString()));
        }
    }
}

void ProxyPortServer::onIncomingConnection(qintptr socketDescriptor)
{
    auto socket = std::make_unique<TcpSocket>(socketDescriptor, &m_listener);
    emit m_listener.sig_clientSuccessfullyConnected();
    m_listener.startClient(std::move(socket));
}
