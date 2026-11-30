#pragma once
// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 The MMapper Authors

#include "../global/macros.h"
#include "../proxy/MudSocket.h"
#include "../proxy/mumesocket.h"

/// The standalone program's connection to MUME: upstream's MumeFallbackSocket (TLS, then
/// WebSocket, then plain telnet if allowed) behind the core's MudSocket interface.
class NODISCARD_QOBJECT NetworkMudSocket final : public MudSocket
{
    Q_OBJECT

private:
    MumeFallbackSocket m_socket;

public:
    explicit NetworkMudSocket(QObject *const parent, MumeSocketOutputs &outputs)
        : MudSocket(parent)
        , m_socket{this, outputs}
    {}
    ~NetworkMudSocket() final;

private:
    void virt_connectToHost() final { m_socket.connectToHost(); }
    void virt_disconnectFromHost() final { m_socket.disconnectFromHost(); }
    void virt_sendToMud(const TelnetIacBytes &bytes) final { m_socket.sendToMud(bytes); }
    NODISCARD bool virt_isConnectedOrConnecting() const final
    {
        return m_socket.isConnectedOrConnecting();
    }
};
