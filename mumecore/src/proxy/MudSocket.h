#pragma once
// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 The MMapper Authors

// The proxy's connection to MUME, as an interface: the core has no network of its own. The
// standalone mmapper-core gives the proxy MumeFallbackSocket (TLS, WebSocket, plain telnet,
// mumesocket.h); a program that embeds the core opens the connection itself and feeds it
// (HostMudSocket, core/MumeCore.h). The two structs below were mumesocket.h's.

#include "../global/AnsiTextUtils.h"
#include "../global/macros.h"
#include "TaggedBytes.h"

#include <QObject>
#include <QString>

struct NODISCARD AnsiWarningMessage final
{
    AnsiColor16Enum fg = AnsiColor16Enum::white;
    AnsiColor16Enum bg = AnsiColor16Enum::red;
    QString title;
    QString msg;
};

struct NODISCARD MumeSocketOutputs
{
public:
    virtual ~MumeSocketOutputs();

public:
    void onConnected() { virt_onConnected(); }
    void onDisconnected() { virt_onDisconnected(); }
    void onSocketWarning(const AnsiWarningMessage &msg) { virt_onSocketWarning(msg); }
    void onSocketError(const QString &msg) { virt_onSocketError(msg); }
    void onSocketStatus(const QString &msg) { virt_onSocketStatus(msg); }
    void onProcessMudStream(const TelnetIacBytes &bytes) { virt_onProcessMudStream(bytes); }
    void onLog(const QString &msg) { virt_onLog(msg); }

private:
    virtual void virt_onConnected() = 0;
    virtual void virt_onDisconnected() = 0;
    virtual void virt_onSocketWarning(const AnsiWarningMessage &) = 0;
    virtual void virt_onSocketError(const QString & /*errorString*/) = 0;
    virtual void virt_onSocketStatus(const QString & /*statusString*/) = 0;
    virtual void virt_onProcessMudStream(const TelnetIacBytes & /*buffer*/) = 0;
    virtual void virt_onLog(const QString &) = 0;
};

/// What the proxy asks of its connection to MUME; what comes back goes to MumeSocketOutputs.
class NODISCARD_QOBJECT MudSocket : public QObject
{
    Q_OBJECT

public:
    explicit MudSocket(QObject *parent)
        : QObject(parent)
    {}
    ~MudSocket() override;

public:
    void connectToHost() { virt_connectToHost(); }
    void disconnectFromHost() { virt_disconnectFromHost(); }
    void sendToMud(const TelnetIacBytes &bytes) { virt_sendToMud(bytes); }
    /// What MUME sent, after MCCP and before telnet is read: for a host that shows the stream.
    NODISCARD bool wantsUnpacked() const { return virt_wantsUnpacked(); }
    void noteUnpacked(const TelnetIacBytes &bytes, const int64_t at)
    {
        virt_noteUnpacked(bytes, at);
    }
    NODISCARD bool isConnectedOrConnecting() const { return virt_isConnectedOrConnecting(); }

private:
    virtual void virt_connectToHost() = 0;
    virtual void virt_disconnectFromHost() = 0;
    virtual void virt_sendToMud(const TelnetIacBytes &bytes) = 0;
    NODISCARD virtual bool virt_wantsUnpacked() const { return false; }
    virtual void virt_noteUnpacked(const TelnetIacBytes &, int64_t /*at*/) {}
    NODISCARD virtual bool virt_isConnectedOrConnecting() const = 0;
};
