#pragma once
// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2019 The MMapper Authors
// Author: Nils Schimmelmann <nschimme@gmail.com> (Jahara)

#include "../global/Signal2.h"
#include "../mpi/RemoteSessionId.h"
#include "AbstractTelnet.h"
#include "NewEnviron.h"
#include "mumeproto/MsspTime.h"

#include <QByteArray>
#include <QObject>

struct NODISCARD MudTelnetOutputs
{
    virtual ~MudTelnetOutputs();

public:
    void onAnalyzeMudStream(const RawBytes &bytes, const bool goAhead, const MudPlaces &places)
    {
        virt_onAnalyzeMudStream(bytes, goAhead, places);
    }
    void onSendToSocket(const TelnetIacBytes &bytes) { virt_onSendToSocket(bytes); }
    NODISCARD bool wantsUnpacked() { return virt_wantsUnpacked(); }
    void onUnpacked(const TelnetIacBytes &bytes, const int64_t at) { virt_onUnpacked(bytes, at); }
    void onRelayEchoMode(const bool echo) { virt_onRelayEchoMode(echo); }
    void onRelayGmcpFromMudToUser(const GmcpMessage &msg) { virt_onRelayGmcpFromMudToUser(msg); }
    void onSendMSSPToUser(const TelnetMsspBytes &bytes) { virt_onSendMSSPToUser(bytes); }
    void onRelayNewEnvironFromMudToUser(const TelnetNewEnvironBytes &bytes)
    {
        virt_onRelayNewEnvironFromMudToUser(bytes);
    }
    void onSendGameTimeToClock(const MsspTime &time) { virt_onSendGameTimeToClock(time); }
    void onTryCharLogin() { virt_onTryCharLogin(); }
    void onMumeClientError(const QString &errmsg) { virt_onMumeClientError(errmsg); }

private:
    virtual void virt_onAnalyzeMudStream(const RawBytes &, bool goAhead, const MudPlaces &) = 0;
    virtual void virt_onSendToSocket(const TelnetIacBytes &) = 0;
    NODISCARD virtual bool virt_wantsUnpacked() = 0;
    virtual void virt_onUnpacked(const TelnetIacBytes &, int64_t at) = 0;
    virtual void virt_onRelayEchoMode(bool) = 0;
    virtual void virt_onRelayGmcpFromMudToUser(const GmcpMessage &) = 0;
    virtual void virt_onSendMSSPToUser(const TelnetMsspBytes &) = 0;
    virtual void virt_onRelayNewEnvironFromMudToUser(const TelnetNewEnvironBytes &) = 0;
    virtual void virt_onSendGameTimeToClock(const MsspTime &) = 0;
    virtual void virt_onTryCharLogin() = 0;
    virtual void virt_onMumeClientError(const QString &errmsg) = 0;
};

class NODISCARD MudTelnet final : public AbstractTelnet
{
private:
    MudTelnetOutputs &m_outputs;
    /** modules for GMCP */
    GmcpModuleSet m_gmcp;
    QString m_lineBuffer;
    bool m_receivedExternalDiscordHello = false;
    /** NEW-ENVIRON variables last reported by the user's client */
    std::vector<new_environ::Variable> m_userEnviron;

public:
    explicit MudTelnet(MudTelnetOutputs &outputs);
    ~MudTelnet() final = default;

private:
    void virt_sendToMapper(const RawBytes &data, bool goAhead) final;
    void virt_receiveEchoMode(bool toggle) final;
    void virt_receiveGmcpMessage(const GmcpMessage &) final;
    void virt_receiveMudServerStatus(const TelnetMsspBytes &) final;
    void virt_receiveNewEnviron(const TelnetNewEnvironBytes &) final;
    void virt_onNewEnvironEnabled() final;
    void virt_onGmcpEnabled() final;
    void virt_sendRawData(const TelnetIacBytes &data) final;
    NODISCARD bool virt_wantsUnpacked() const final;
    void virt_receiveUnpacked(const TelnetIacBytes &data, int64_t at) final;

private:
    void receiveGmcpModule(const GmcpModule &, bool);
    void resetGmcpModules();
    void parseMudServerStatus(const TelnetMsspBytes &);
    void submitOneLine(const QString &s);

private:
    void sendCoreSupports();

public:
    void onDisconnected();

public:
    void onAnalyzeMudStream(const TelnetIacBytes &);
    void onSubmitGmcpMumeClient(const GmcpMessage &);
    void onSendToMud(const QString &);
    void onRelayNaws(int, int);
    void onRelayTermType(const TelnetTermTypeBytes &);
    void onRelayNewEnviron(const TelnetNewEnvironBytes &);
    void onGmcpToMud(const GmcpMessage &);
    /// True once MUME has turned GMCP on for this connection.
    NODISCARD bool isGmcpOn() const;
    void onLoginCredentials(const QString &, const QString &);
};
