#pragma once
// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 The MMapper Authors

#include "../global/macros.h"
#include "../proxy/MudSocket.h"

#include <optional>
#include <string>

#include <QByteArray>
#include <QString>

/// MUME's bytes kept for the program, and the place of the first of them.
struct NODISCARD KeptFromMud final
{
    std::string bytes;
    int64_t at = 0;
};

/// The proxy's connection to MUME when the program that embeds the core owns the real one
/// (MumeCore): what the proxy sends is queued for the program, and the program reports what
/// happens to its stream.
class NODISCARD_QOBJECT HostMudSocket final : public MudSocket
{
    Q_OBJECT

private:
    enum class NODISCARD StateEnum { Unconnected, Connecting, Connected };

    MumeSocketOutputs &m_outputs;
    std::string &m_toMud;
    std::optional<KeptFromMud> &m_fromMud;
    bool &m_closeRequested;
    StateEnum m_state = StateEnum::Unconnected;

public:
    explicit HostMudSocket(QObject *parent,
                           MumeSocketOutputs &outputs,
                           std::string &toMud,
                           std::optional<KeptFromMud> &fromMud,
                           bool &closeRequested);
    ~HostMudSocket() final;

public:
    /// The program's stream opened. Also after a disconnect: a fresh connection, as upstream's
    /// reconnect did it on the same proxy.
    void hostConnected();
    void hostDisconnected();
    void hostFailed(const QString &reason);
    void hostData(const QByteArray &bytes);

private:
    void virt_connectToHost() final;
    void virt_disconnectFromHost() final;
    void virt_sendToMud(const TelnetIacBytes &bytes) final;
    NODISCARD bool virt_wantsUnpacked() const final { return m_fromMud.has_value(); }
    void virt_noteUnpacked(const TelnetIacBytes &bytes, int64_t at) final;
    NODISCARD bool virt_isConnectedOrConnecting() const final;
};
