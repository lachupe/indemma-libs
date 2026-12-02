// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2019 The MMapper Authors
// Author: Ulf Hermann <ulfonk_mennhar@gmx.de> (Alve)
// Author: Marek Krejza <krejza@gmail.com> (Caligor)
// Author: Nils Schimmelmann <nschimme@gmail.com> (Jahara)

#include "connectionlistener.h"

#include "../configuration/configuration.h"
#include "../global/AnsiOstream.h"
#include "../global/Charset.h"
#include "../global/CoreTimer.h"
#include "../global/MakeQPointer.h"
#include "../global/TextUtils.h"
#include "MudSocket.h"
#include "proxy.h"

#include <memory>
#include <sstream>
#include <stdexcept>

ConnectionListener::ConnectionListener(MumeClock &mc, GameObserver &go, QObject *const parent)
    : QObject(parent)
    , m_mumeClock{mc}
    , m_gameOberver{go}
    , m_linkPing{mumeproto::hostTimerFactory<CoreTimer>(), []() { return core_timers::now(); }}
{
    m_linkPing.setSendToMud([this](const GmcpMessage &msg) {
        Proxy *const proxy = m_proxy;
        return proxy != nullptr && proxy->sendOwnGmcpToMud(msg);
    });
}

ConnectionListener::~ConnectionListener()
{
    // Note: We're the owner of the proxy, so we're allowed to delete it.
    // Deleting the proxy here somehow prevents the proxy's destructor from triggering
    // use-after-free undefined behavior when the proxy tries to send a goodbye message
    // to the user.
    //
    // Another option would be to make m_proxy an owning pointer (e.g. unique_ptr or QScopedPointer),
    // and then make sure it's declared last so it'll be deleted first, and then make this dtor
    // a default dtor again.
    if (Proxy *const pProxy = m_proxy) {
        MMLOG() << "ConnectionListener is deleting the proxy...";
        delete pProxy;
    }
}

std::unique_ptr<MudSocket> ConnectionListener::createMudSocket(QObject *const parent,
                                                               MumeSocketOutputs &outputs)
{
    if (!m_mudSocketFactory) {
        throw std::runtime_error("ConnectionListener has no MUME socket factory");
    }
    return m_mudSocketFactory(parent, outputs);
}

void ConnectionListener::startClient(std::unique_ptr<AbstractSocket> socket)
{
    if (m_proxy == nullptr) {
        log("New connection: accepted.");
        m_proxy = Proxy::allocInit(m_mumeClock, m_gameOberver, std::move(socket), *this);
        connect(m_proxy, &QObject::destroyed, this, &ConnectionListener::sig_clientDisconnected);
    } else {
        log("New connection: rejected.");
        const auto msg = std::invoke([]() -> QByteArray {
            constexpr const auto whiteOnRed = getRawAnsi(AnsiColor16Enum::white,
                                                         AnsiColor16Enum::red);
            std::stringstream oss;
            AnsiOstream aos{oss};
            aos.writeWithColor(whiteOnRed, "You can't connect to MMapper more than once!\n");
            aos.write("\n");
            aos.writeWithColor(whiteOnRed, "Please close the existing connection.\n");
            return mmqt::toQByteArrayUtf8(oss.str());
        });

        socket->write(msg);
        socket->flush();
        socket->disconnectFromHost();
    }
}
