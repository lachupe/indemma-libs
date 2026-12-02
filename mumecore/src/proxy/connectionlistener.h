#pragma once
// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2019 The MMapper Authors
// Author: Ulf Hermann <ulfonk_mennhar@gmx.de> (Alve)
// Author: Marek Krejza <krejza@gmail.com> (Caligor)
// Author: Nils Schimmelmann <nschimme@gmail.com> (Jahara)

#include "mumeproto/LinkPing.h"
#include "mumeproto/gameobserver.h"

#include <functional>
#include <memory>

#include <QPointer>
#include <QString>
#include <QtCore>
#include <QtGlobal>

class MudSocket;
class MumeClock;
class Proxy;
class QObject;
struct MumeSocketOutputs;

#include "AbstractSocket.h"

// The session slot: the one downstream client and its Proxy. It has no network of its own
// (MMapper's core is a library on Qt Core): the standalone mmapper-core accepts the telnet proxy
// port's clients (ProxyPortServer) and gives the proxy its MUME socket through the factory.

class NODISCARD_QOBJECT ConnectionListener final : public QObject
{
    Q_OBJECT

public:
    void startClient(std::unique_ptr<AbstractSocket> socket);
    /// True while a downstream client owns the session. MMapper accepts only one, so this
    /// says whether startClient() would be accepted or rejected.
    NODISCARD bool hasClient() const { return m_proxy != nullptr; }

private:
    MumeClock &m_mumeClock;
    GameObserver &m_gameOberver;
    QPointer<Proxy> m_proxy;
    /// MMapper's own Core.Ping (MMapper.Input.Ping): it outlives each session's Proxy, which
    /// hands it MUME's answers, and FrontendServer publishes what it measures.
    mumeproto::LinkPing m_linkPing;

public:
    explicit ConnectionListener(MumeClock &, GameObserver &, QObject *parent);
    ~ConnectionListener() final;

public:
    NODISCARD mumeproto::LinkPing &linkPing() { return m_linkPing; }

public:
    /// Makes the connection to MUME of each new Proxy: MumeFallbackSocket in the standalone
    /// program, HostMudSocket in a program that embeds the core.
    using MudSocketFactory
        = std::function<std::unique_ptr<MudSocket>(QObject *parent, MumeSocketOutputs &outputs)>;
    void setMudSocketFactory(MudSocketFactory factory) { m_mudSocketFactory = std::move(factory); }
    NODISCARD std::unique_ptr<MudSocket> createMudSocket(QObject *parent,
                                                         MumeSocketOutputs &outputs);
    /// The proxy's and the parser's log messages ("mod", "message"), on sig_log.
    void log(const QString &mod, const QString &msg) { emit sig_log(mod, msg); }

private:
    MudSocketFactory m_mudSocketFactory;

private:
    void log(const QString &msg) { log("Listener", msg); }

signals:
    void sig_log(const QString &, const QString &);
    void sig_clientSuccessfullyConnected();
    /// The session slot has been given up and startClient() would be accepted again.
    /// Emitted while the old session is still being destroyed, so act on it through a
    /// queued connection rather than inspecting hasClient() straight away.
    void sig_clientDisconnected();
};
