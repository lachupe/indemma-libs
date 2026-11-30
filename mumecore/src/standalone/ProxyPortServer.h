#pragma once
// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2019 The MMapper Authors
// Author: Ulf Hermann <ulfonk_mennhar@gmx.de> (Alve)
// Author: Marek Krejza <krejza@gmail.com> (Caligor)
// Author: Nils Schimmelmann <nschimme@gmail.com> (Jahara)

// The telnet proxy port of the standalone mmapper-core: the TCP half of upstream's
// ConnectionListener (proxy/connectionlistener.*), which in the core keeps only the session slot.

#include "../global/macros.h"

#include <vector>

#include <QPointer>
#include <QString>
#include <QTcpServer>

class ConnectionListener;

class NODISCARD_QOBJECT ProxyPortTcpServer final : public QTcpServer
{
    Q_OBJECT

public:
    explicit ProxyPortTcpServer(QObject *parent);
    ~ProxyPortTcpServer() final;

protected:
    void incomingConnection(qintptr socketDescriptor) override;

signals:
    void signal_incomingConnection(qintptr socketDescriptor);
};

class NODISCARD_QOBJECT ProxyPortServer final : public QObject
{
    Q_OBJECT

private:
    ConnectionListener &m_listener;
    using ServerList = std::vector<QPointer<ProxyPortTcpServer>>;
    ServerList m_servers;

public:
    explicit ProxyPortServer(ConnectionListener &listener, QObject *parent);
    ~ProxyPortServer() final;

public:
    /// Binds the proxy port (the settings' local port). Throws on failure.
    void listen();

private:
    void log(const QString &msg);
    void onIncomingConnection(qintptr socketDescriptor);
};
