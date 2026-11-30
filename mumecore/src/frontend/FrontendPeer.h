#pragma once
// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 The MMapper Authors

#include "../global/macros.h"

#include <QString>

/// One frontend as FrontendServer sees it: whatever carries its frames. In the standalone
/// mmapper-core that is a WebSocket (FrontendWebSocketServer); in a program that embeds the core
/// it is the program itself (MumeCore), with no transport at all. Each frame is one
/// `Package.Name <optional json>` message, either way.
class NODISCARD FrontendPeer
{
public:
    virtual ~FrontendPeer();

public:
    /// One frame to this frontend.
    void sendFrame(const QString &frame) { virt_sendFrame(frame); }
    /// Asks the transport to drop this frontend (an oversized frame); it then calls
    /// FrontendServer::removePeer(), if it can drop it at all.
    void closePeer() { virt_closePeer(); }

private:
    virtual void virt_sendFrame(const QString &frame) = 0;
    virtual void virt_closePeer() = 0;
};
