// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 The MMapper Authors

#include "HostMudSocket.h"

HostMudSocket::HostMudSocket(QObject *const parent,
                             MumeSocketOutputs &outputs,
                             std::string &toMud,
                             std::optional<KeptFromMud> &fromMud,
                             bool &closeRequested)
    : MudSocket(parent)
    , m_outputs{outputs}
    , m_toMud{toMud}
    , m_fromMud{fromMud}
    , m_closeRequested{closeRequested}
{}

HostMudSocket::~HostMudSocket() = default;

void HostMudSocket::hostConnected()
{
    if (m_state == StateEnum::Connected) {
        return;
    }
    m_state = StateEnum::Connected;
    m_outputs.onLog("Connection to MUME opened by the host program.");
    m_outputs.onConnected();
}

void HostMudSocket::hostDisconnected()
{
    if (m_state == StateEnum::Unconnected) {
        return;
    }
    m_state = StateEnum::Unconnected;
    m_toMud.clear();
    m_outputs.onDisconnected();
}

void HostMudSocket::hostFailed(const QString &reason)
{
    m_state = StateEnum::Unconnected;
    m_toMud.clear();
    m_outputs.onSocketError(reason);
}

void HostMudSocket::hostData(const QByteArray &bytes)
{
    if (m_state != StateEnum::Connected) {
        // Bytes mean the stream is open, whether or not the program said so first.
        hostConnected();
    }
    m_outputs.onProcessMudStream(TelnetIacBytes{bytes});
}

void HostMudSocket::virt_connectToHost()
{
    // The program opens the stream and says so with MumeCore::connected().
    if (m_state == StateEnum::Unconnected) {
        m_state = StateEnum::Connecting;
    }
}

void HostMudSocket::virt_disconnectFromHost()
{
    if (m_state == StateEnum::Unconnected) {
        return;
    }
    m_state = StateEnum::Unconnected;
    m_toMud.clear();
    m_closeRequested = true;
}

void HostMudSocket::virt_sendToMud(const TelnetIacBytes &bytes)
{
    const QByteArray &raw = bytes.getQByteArray();
    m_toMud.append(raw.constData(), static_cast<size_t>(raw.size()));
}

void HostMudSocket::virt_noteUnpacked(const TelnetIacBytes &bytes, const int64_t at)
{
    if (m_fromMud) {
        const QByteArray &raw = bytes.getQByteArray();
        if (m_fromMud->bytes.empty()) {
            m_fromMud->at = at;
        }
        m_fromMud->bytes.append(raw.constData(), static_cast<size_t>(raw.size()));
    }
}

bool HostMudSocket::virt_isConnectedOrConnecting() const
{
    return m_state != StateEnum::Unconnected;
}
