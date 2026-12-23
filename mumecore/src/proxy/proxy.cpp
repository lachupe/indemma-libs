// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2019 The MMapper Authors
// Author: Ulf Hermann <ulfonk_mennhar@gmx.de> (Alve)
// Author: Marek Krejza <krejza@gmail.com> (Caligor)
// Author: Nils Schimmelmann <nschimme@gmail.com> (Jahara)

#include "proxy.h"

#include "../configuration/configuration.h"
#include "../global/CoreTimer.h"
#include "../global/IgnoredInput.h"
#include "../global/LineUtils.h"
#include "../global/MakeQPointer.h"
#include "../global/SendToUser.h"
#include "../global/Version.h"
#include "../global/io.h"
#include "../mpi/mpifilter.h"
#include "../parser/abstractparser.h"
#include "../parser/mumexmlparser.h"
#include "AbstractSocket.h"
#include "MudSocket.h"
#include "MudTelnet.h"
#include "PromptNewlines.h"
#include "UserTelnet.h"
#include "connectionlistener.h"
#include "mumeproto/gameobserver.h"
#include "mumeproto/mumeclock.h"
#include "telnetfilter.h"

#include <cassert>
#include <memory>
#include <stdexcept>
#include <tuple>

#include <QByteArray>
#include <QMessageLogContext>
#include <QObject>
#include <QScopedPointer>

using mmqt::makeQPointer;

namespace { // anonymous

// If this is true, then "Error: xxx", "Hint: xxx", or "Status: xxx" is shown
// otherwise if false, then just only "xxx" is shown.
const volatile bool g_prefixMessagesToUser = true;
const volatile bool g_showVersionInWelcomeMessage = IS_DEBUG_BUILD;
//
constexpr const auto whiteOnCyan = getRawAnsi(AnsiColor16Enum::white, AnsiColor16Enum::cyan);

} // namespace

struct NODISCARD Proxy::UserSocketOutputs
{
public:
    virtual ~UserSocketOutputs();

public:
    void onDisconnected() { virt_onDisconnected(); }
    void onReadyRead() { virt_onReadyRead(); }

private:
    virtual void virt_onDisconnected() = 0;
    virtual void virt_onReadyRead() = 0;
};

Proxy::UserSocketOutputs::~UserSocketOutputs() = default;

using AbstractSocketGetter = std::function<AbstractSocket *()>;

class NODISCARD Proxy::UserSocket final : public QObject
{
private:
    // Indirect getter so getSocket() re-evaluates m_userSocket on every call, allowing
    // disconnectFromHost/sendToSocket to handle a null socket gracefully after teardown.
    AbstractSocketGetter m_get_socket;
    Proxy::UserSocketOutputs &m_outputs;

public:
    explicit UserSocket(AbstractSocketGetter get_socket, QObject *parent, UserSocketOutputs &outputs)
        : QObject(parent)
        , m_get_socket{std::move(get_socket)}
        , m_outputs{outputs}
    {
        QObject::connect(getSocket(), &AbstractSocket::sig_disconnected, this, [this]() {
            m_outputs.onDisconnected();
        });
        QObject::connect(getSocket(), &QIODevice::readyRead, this, [this]() {
            m_outputs.onReadyRead();
        });
    }
    ~UserSocket() final;

private:
    NODISCARD AbstractSocket *getSocket() { return m_get_socket(); }

public:
    void disconnectFromHost()
    {
        auto *const pSocket = getSocket();
        if (pSocket == nullptr) {
            qWarning() << "tried to disconnect from a non-existent user socket";
            return;
        }
        auto &socket = deref(pSocket);
        socket.flush();
        socket.disconnectFromHost();
    }
    void sendToSocket(const TelnetIacBytes &bytes)
    {
        auto *const pSocket = getSocket();
        if (pSocket == nullptr) {
            qWarning() << "tried to send bytes to non-existent user socket";
            return;
        }
        auto &socket = deref(pSocket);
        if (!socket.isConnected()) {
            qWarning() << "tried to send bytes to closed user socket";
            return;
        }
        socket.write(bytes.getQByteArray());
    }
};

Proxy::UserSocket::~UserSocket()
{
    disconnectFromHost();
}

QPointer<Proxy> Proxy::allocInit(MumeClock &mc,
                                 GameObserver &go,
                                 std::unique_ptr<AbstractSocket> userSocket,
                                 ConnectionListener &listener)
{
    auto proxy = makeQPointer<Proxy>(Badge<Proxy>{}, mc, go, std::move(userSocket), listener);
    deref(proxy).init();
    return proxy;
}

Proxy::Proxy(Badge<Proxy>,
             MumeClock &mc,
             GameObserver &go,
             std::unique_ptr<AbstractSocket> userSocket,
             ConnectionListener &listener)
    : QObject(&listener)
    , m_mumeClock(mc)
    , m_gameObserver(go)
    , m_listener{listener}
    , m_userSocket{std::move(userSocket)}
{
    //
}

Proxy::~Proxy()
{
    // This can happen as a result of the user hitting Alt-F4 to close the MMapper window.
    sendNewlineToUser();
    sendStatusToUser("MMapper proxy is shutting down.");

    {
        qDebug() << "disconnecting mud socket...";
        getMudSocket().disconnectFromHost();
    }

    {
        qDebug() << "disconnecting user socket...";
        getUserSocket().disconnectFromHost();
    }

    destroyPipelineObjects();
}

void Proxy::destroyPipelineObjects()
{
    qDebug() << "disconnecting proxy";
    getPipeline().apis.sendToUserLifetime.reset();
    getPipeline().mud.mudSocket.reset();
    getPipeline().user.userSocket.reset();
    m_pipeline.reset();
}

void Proxy::allocPipelineObjects()
{
    if (m_pipeline != nullptr) {
        std::abort();
    }

    m_pipeline = std::make_unique<Pipeline>();

    // Two main paths:
    // UserSocket -> UserTelnet -> UserTelnetFilter -> (User)Parser
    // MudSocket -> MudTelnet -> MudTelnetFilter -> (Mud)Parser, and MUME.Client to the MpiFilter
    //
    // Technically MudTelnetFilter 100% required for MpiFilter, because its protocol
    // is based on newlines, and it's sensitive to the difference between "\n" and "\r\n",
    // but UserTelnetFilter is just a buffer for Parser.
    //
    // TODO: refactor the Parser into UserParser and MudParser.
    // The distinction is already partly in place for AbstractParser (User)
    //   vs the XmlParser (Mud) which is being converted from Xml to Gmcp.

    allocUserSocket();
    allocMudSocket();

    allocUserTelnet();
    allocMudTelnet();

    allocMpiFilter();
    allocMpiFilterToMud();

    allocParser();

    auto &lifetime = getPipeline().apis.sendToUserLifetime.emplace();
    global::registerSendToUser(lifetime, [this](const QString &str) {
        //
        sendToUser(SendToUserSourceEnum::FromMMapper, str);
        sendPromptToUser();
    });
}

void Proxy::allocUserSocket()
{
    // The only reason this class exist is for symmetry with the other output interfaces;
    // the Proxy::UserSocket class could just call these directly without using a virtual interface.
    struct NODISCARD LocalUserSocketOutputs final : public UserSocketOutputs
    {
    private:
        Proxy &m_proxy;

    public:
        explicit LocalUserSocketOutputs(Proxy &proxy)
            : m_proxy{proxy}
        {}

    private:
        NODISCARD Proxy &getProxy() { return m_proxy; }

    private:
        void virt_onDisconnected() final
        {
            qDebug() << "user socket disconnected";
            getProxy().userTerminatedConnection();
        }
        void virt_onReadyRead() final { getProxy().processUserStream(); }
    };

    auto &pipe = getPipeline();
    auto &out = pipe.outputs.user.userSocketOutputs = std::make_unique<LocalUserSocketOutputs>(
        *this);
    pipe.user.userSocket
        = std::make_unique<UserSocket>([this]() -> AbstractSocket * { return m_userSocket.get(); },
                                       this,
                                       deref(out));
}

void Proxy::allocMudSocket()
{
    struct NODISCARD LocalMumeSocketOutputs final : public MumeSocketOutputs
    {
    private:
        Proxy &m_proxy;

    public:
        explicit LocalMumeSocketOutputs(Proxy &proxy)
            : m_proxy{proxy}
        {}

    private:
        NODISCARD Proxy &getProxy() { return m_proxy; }
        NODISCARD MudTelnet &getMudTelnet() { return getProxy().getMudTelnet(); }
        NODISCARD MumeXmlParser &getMudParser() { return getProxy().getMudParser(); }
        NODISCARD UserTelnet &getUserTelnet() { return getProxy().getUserTelnet(); }
        NODISCARD GameObserver &getGameObserver() { return getProxy().getGameObserver(); }

    private:
        void virt_onConnected() final
        {
            qDebug() << "mud socket connected";
            getProxy().allocMudTelnetFilter();
            // It's a historical accident that GameObserver is first. It should probably be last.
            getGameObserver().observeConnected();
            getUserTelnet().onConnected();
            getProxy().onMudConnected();
        }

        void virt_onSocketWarning(const AnsiWarningMessage &warning) final
        {
            getProxy().sendWarningToUser(warning);
        }

        void virt_onSocketError(const QString &msg) final
        {
            getMudTelnet().onDisconnected();
            getMudParser().onReset();
            getProxy().onMudError(msg);
        }

        void virt_onSocketStatus(const QString &msg) final
        {
            getProxy().sendStatusToUser(msg.toUtf8().toStdString());
        }

        void virt_onDisconnected() final
        {
            qDebug() << "mud socket disconnected";
            getMudTelnet().onDisconnected();
            getMudParser().onReset();
            getProxy().mudTerminatedConnection();
        }

        void virt_onProcessMudStream(const TelnetIacBytes &bytes) final
        {
            getMudTelnet().onAnalyzeMudStream(bytes);
        }

        void virt_onLog(const QString &msg) final
        {
            // Historically this has said "Proxy", even though it's from the MudSocket.
            getProxy().log(msg);
        }
    };

    auto &pipe = getPipeline();
    auto &out = pipe.outputs.mud.mudSocketOutputs = std::make_unique<LocalMumeSocketOutputs>(*this);
    auto &outputs = deref(out);
    pipe.mud.mudSocket = m_listener.createMudSocket(this, outputs);
}

void Proxy::allocUserTelnet()
{
    struct NODISCARD LocalUserTelnetOutputs final : public UserTelnetOutputs
    {
    private:
        Proxy &m_proxy;

    public:
        explicit LocalUserTelnetOutputs(Proxy &proxy)
            : m_proxy{proxy}
        {}

    private:
        NODISCARD Proxy &getProxy() { return m_proxy; }
        NODISCARD MudTelnet &getMudTelnet() { return getProxy().getMudTelnet(); }
        NODISCARD TelnetLineFilter &getUserTelnetFilter()
        {
            return getProxy().getUserTelnetFilter();
        }
        NODISCARD UserSocket &getUserSocket() { return getProxy().getUserSocket(); }

    private:
        void virt_onAnalyzeUserStream(const RawBytes &rawBytes, const bool goAhead) final
        {
            // inbound (from user)
            getUserTelnetFilter().receive(rawBytes, goAhead);
        }

        void virt_onSendToSocket(const TelnetIacBytes &bytes) final
        {
            // outbound (to user)
            getUserSocket().sendToSocket(bytes);
        }
        void virt_onRelayGmcpFromUserToMud(const GmcpMessage &gmcp) final
        {
            if (gmcp.isCorePing()) {
                // The player's own ping: its answer is the player's (LinkPing).
                getProxy().m_listener.linkPing().noteUserPing();
            }
            // forwarded (to mud)
            getMudTelnet().onGmcpToMud(gmcp);
        }

        void virt_onRelayNawsFromUserToMud(int w, int h) final
        {
            // forwarded (to mud)
            getMudTelnet().onRelayNaws(w, h);
        }
        void virt_onRelayTermTypeFromUserToMud(const TelnetTermTypeBytes &bytes) final
        {
            // forwarded (to mud)
            getMudTelnet().onRelayTermType(bytes);
        }
        void virt_onRelayNewEnvironFromUserToMud(const TelnetNewEnvironBytes &bytes) final
        {
            // forwarded (to mud)
            getMudTelnet().onRelayNewEnviron(bytes);
        }
    };

    auto &pipe = getPipeline();
    auto &out = pipe.outputs.user.userTelnetOutputs = std::make_unique<LocalUserTelnetOutputs>(
        *this);
    pipe.user.userTelnet = std::make_unique<UserTelnet>(deref(out));

    // Telnet -> LineFilter -> Parser
    //
    // note: backspaces are not processed here, because the line filter is really just a buffer
    // so entire user commands are sent at once to the parser. Handling backspaces requires
    // knowledge of the position within the line, so they're processed in the parser.
    pipe.user.userTelnetFilter
        = std::make_unique<TelnetLineFilter>(TelnetLineFilter::OptionBackspacesEnum::No,
                                             [this](const TelnetData &data) {
                                                 getUserParser().slot_parseNewUserInput(data);
                                             });
}

void Proxy::allocMudTelnet()
{
    struct NODISCARD LocalMudTelnetOutputs final : public MudTelnetOutputs
    {
    private:
        Proxy &m_proxy;

    public:
        explicit LocalMudTelnetOutputs(Proxy &proxy)
            : m_proxy{proxy}
        {}

    private:
        NODISCARD Proxy &getProxy() { return m_proxy; }
        NODISCARD TelnetLineFilter &getMudTelnetFilter() { return getProxy().getMudTelnetFilter(); }
        NODISCARD UserTelnet &getUserTelnet() { return getProxy().getUserTelnet(); }
        NODISCARD MumeXmlParser &getMudParser() { return getProxy().getMudParser(); }
        NODISCARD MumeClock &getMumeClock() { return getProxy().getMumeClock(); }
        NODISCARD GameObserver &getGameObserver() { return getProxy().getGameObserver(); }

    private:
        void virt_onAnalyzeMudStream(const RawBytes &bytes,
                                     bool goAhead,
                                     const MudPlaces &places) final
        {
            // inbound (from mud)
            getMudTelnetFilter().receive(bytes, goAhead, places);
        }

        void virt_onSendToSocket(const TelnetIacBytes &bytes) final
        {
            // outbound (to mud)
            getProxy().onSendToMudSocket(bytes);
        }

        NODISCARD bool virt_wantsUnpacked() final
        {
            return getProxy().getMudSocket().wantsUnpacked();
        }

        void virt_onUnpacked(const TelnetIacBytes &bytes, const int64_t at) final
        {
            getProxy().getMudSocket().noteUnpacked(bytes, at);
        }

        void virt_onRelayEchoMode(const bool echo) final
        {
            // forwarded (to user)
            getUserTelnet().onRelayEchoMode(echo);

            // observers
            getGameObserver().observeToggledEchoMode(echo);
        }

        void virt_onRelayGmcpFromMudToUser(const GmcpMessage &msg) final
        {
            const bool isMumeClient = msg.isMumeClientView() || msg.isMumeClientEdit()
                                      || msg.isMumeClientCancelEdit() || msg.isMumeClientError()
                                      || msg.isMumeClientWrite() || msg.isMumeClientXml();

            // MUME's answer to MMapper's own Core.Ping (MMapper.Input.Ping) is MMapper's: the
            // player's client did not ask for it (Indemma FEAT.466).
            const bool isOwnPingAnswer = msg.isCorePing()
                                         && getProxy().m_listener.linkPing().claimAnswer();

            if (!isMumeClient && !isOwnPingAnswer) {
                // forwarded (to user)
                getUserTelnet().onGmcpToUser(msg);
            } else if (msg.isMumeClientView() || msg.isMumeClientEdit()) {
                // Upstream hands these to MainWindow's RemoteEdit; the core has none, so they go
                // to the MpiFilter (the viewer claim, the cancelled edit) as before.
                if (const auto doc = msg.getJsonDocument()) {
                    if (const auto obj = doc->getObject()) {
                        const QString title = obj->getString("title").value_or(
                            msg.isMumeClientView() ? "View text..." : "Edit text...");
                        const QString text = obj->getString("text").value_or("");
                        if (msg.isMumeClientView()) {
                            getProxy().getMpiFilterFromMud().receiveMpiView(title, text);
                        } else if (const auto id = obj->getInt("id")) {
                            getProxy().getMpiFilterFromMud().receiveMpiEdit(RemoteSessionId{*id},
                                                                            title,
                                                                            text);
                        }
                    }
                }
            }

            getMudParser().slot_parseGmcpInput(msg);
            getGameObserver().observeSentToUserGmcp(msg);
        }

        void virt_onSendGameTimeToClock(const MsspTime &msspTime) final
        {
            // special parsing of game time (from mud)
            getMumeClock().parseMSSP(msspTime);
        }

        void virt_onSendMSSPToUser(const TelnetMsspBytes &bytes) final
        {
            // forwarded (to user)
            getUserTelnet().onSendMSSPToUser(bytes);
        }

        void virt_onRelayNewEnvironFromMudToUser(const TelnetNewEnvironBytes &bytes) final
        {
            // forwarded (to user)
            getUserTelnet().onRelayNewEnvironRequest(bytes);
        }

        void virt_onTryCharLogin() final
        {
            const auto &account = getConfig().account;
            if (account.rememberLogin && !account.accountName.isEmpty() && account.accountPassword) {
                // held in memory for this run (MMapper.Session.RememberLogin)
                getProxy().getMudTelnet().onLoginCredentials(account.accountName, account.password);
            }
        }

        void virt_onMumeClientError(const QString &errmsg) final
        {
            qInfo() << errmsg;
            getProxy().sendToUser(SendToUserSourceEnum::FromMMapper,
                                  QString("MUME.Client protocol error: %1").arg(errmsg));
        }
    };

    auto &pipe = getPipeline();
    auto &out = pipe.outputs.mud.mudTelnetOutputs = std::make_unique<LocalMudTelnetOutputs>(*this);
    pipe.mud.mudTelnet = std::make_unique<MudTelnet>(deref(out));
    allocMudTelnetFilter();
}

void Proxy::allocMudTelnetFilter()
{
    // Telnet -> LineFilter -> Parser
    //
    // note: backspaces are processed here for "twiddlers" displayed as 1-letter prompts
    // overwritten by backspace to simulate a rotating bar.
    getPipeline().mud.mudTelnetFilter
        = std::make_unique<TelnetLineFilter>(TelnetLineFilter::OptionBackspacesEnum::Yes,
                                             [this](const TelnetData &data) {
                                                 getMudParser().slot_parseNewMudInput(data);
                                             });
}

void Proxy::allocParser()
{
    struct NODISCARD LocalParserOutputs final : public AbstractParserOutputs
    {
    private:
        Proxy &m_proxy;
        QString m_lastPrompt;
        PromptNewlines m_newlines;

    public:
        explicit LocalParserOutputs(Proxy &proxy)
            : m_proxy{proxy}
        {}

    private:
        NODISCARD Proxy &getProxy() { return m_proxy; }
        NODISCARD MudTelnet &getMudTelnet() { return getProxy().getMudTelnet(); }
        NODISCARD UserTelnet &getUserTelnet() { return getProxy().getUserTelnet(); }
        NODISCARD GameObserver &getGameObserver() { return getProxy().getGameObserver(); }

    private:
        void virt_onSendToMud(const QString &s) final
        {
            m_newlines.clearPrompt();
            getMudTelnet().onSendToMud(s);

            if (getMudTelnet().getEchoMode()) {
                getGameObserver().observeSentToMud(s);
            }
        }

        // FIXME: This function is way too complicated, and the special newline/prompt handling
        // may also need to be done at a different point in the pipeline.
        void virt_onSendToUser(const SendToUserSourceEnum source,
                               const QString &s,
                               const bool goAhead) final
        {
            bool isTwiddler = false;
            bool isPrompt = false;

            switch (source) {
            case SendToUserSourceEnum::NoLongerPrompted:
                assert(s.isEmpty());
                m_newlines.clearPrompt();
                return;
            case SendToUserSourceEnum::DuplicatePrompt:
            case SendToUserSourceEnum::SimulatedPrompt:
                isPrompt = true;
                break;
            case SendToUserSourceEnum::FromMud:
                if (s.isEmpty()) {
                    break;
                }
                isTwiddler = s.back() == char_consts::C_BACKSPACE;
                isPrompt = s.back() != char_consts::C_NEWLINE && !isTwiddler;
                if (isPrompt) {
                    m_newlines.notePrompt();
                }
                break;
            case SendToUserSourceEnum::SimulatedOutput:
            case SendToUserSourceEnum::FromMMapper:
                break;
            }

            if (!goAhead && s.isEmpty()) {
                return;
            }

            if (isPrompt && m_newlines.wasPrompt() && m_lastPrompt == s) {
                return;
            }

            // A go-ahead with no text before it (s empty) has no last character.
            const bool endsInNewline = !s.isEmpty() && s.back() == char_consts::C_NEWLINE;
            if (!s.isEmpty() && (goAhead != (isPrompt || isTwiddler) || goAhead != !endsInNewline)) {
                // Text whose go-ahead and line end disagree (a broken or hostile stream): sent on
                // as it is, counted (these were asserts; Indemma FIX.823).
                ignored_input::note("MUME text whose go-ahead and line end disagree");
            }

            // The text after a prompt, or a prompt at the end of a line, starts on a line of its
            // own (PromptNewlines; tests/TestProxy.cpp).
            const bool isMissingNewline = m_newlines.isMissingNewline(isPrompt, isTwiddler, s);
            const bool overwritesPrompt = m_newlines.overwritesPrompt(isPrompt, s, m_lastPrompt);
            if (isMissingNewline) {
                // add the missing newline.
                if (!overwritesPrompt) {
                    getUserTelnet().onSendToUser(string_consts::S_NEWLINE, false);
                }
                // Observers have no line to overwrite, so they get the newline in either case.
                getGameObserver().observeSentToUserTerminal(SendToUserSourceEnum::FromMMapper,
                                                            string_consts::S_NEWLINE,
                                                            false);
            }
            getUserTelnet().onSendToUser(s, goAhead);
            getGameObserver().observeSentToUserTerminal(source, s, goAhead);

            switch (source) {
            case SendToUserSourceEnum::FromMud:
            case SendToUserSourceEnum::DuplicatePrompt:
            case SendToUserSourceEnum::SimulatedPrompt:
            case SendToUserSourceEnum::SimulatedOutput:
            case SendToUserSourceEnum::FromMMapper:
            case SendToUserSourceEnum::NoLongerPrompted:
                break;
            }

            m_newlines.sent(isPrompt, isTwiddler, s);
            if (m_newlines.wasPrompt()) {
                m_lastPrompt = s;
            }
        }

        void virt_onLog(const QString &mod, const QString &msg) final
        {
            getProxy().m_listener.log(mod, msg);
        }
    };

    auto &pipe = getPipeline();
    auto &out = pipe.outputs.parserXmlOutputs = std::make_unique<LocalParserOutputs>(*this);

    auto &parserCommon = pipe.common.parserCommonData;
    parserCommon = std::make_unique<ParserCommonData>();

    pipe.mud.mudParser = std::make_unique<MumeXmlParser>(m_mumeClock,
                                                         m_gameObserver,
                                                         this,
                                                         deref(out),
                                                         deref(parserCommon));
    pipe.user.userParser = std::make_unique<AbstractParser>(m_mumeClock,
                                                            this,
                                                            deref(out),
                                                            deref(parserCommon));
}

void Proxy::allocMpiFilter()
{
    struct NODISCARD LocalMpiFilterOutputs final : public MpiFilterOutputs
    {
    private:
        Proxy &m_proxy;

    public:
        explicit LocalMpiFilterOutputs(Proxy &proxy)
            : m_proxy{proxy}
        {}

    private:
        NODISCARD Proxy &getProxy() { return m_proxy; }
        NODISCARD MumeXmlParser &getMudParser() { return getProxy().getMudParser(); }

    private:
        void notifyUser(const std::string_view article,
                        const std::string_view what,
                        const QString &title)
        {
            const auto color = whiteOnCyan;
            auto aos = getProxy().getSendToUserAnsiOstream();
            if (g_prefixMessagesToUser) {
                aos.writeWithColor(color.withBold(), "Info");
                aos.writeWithColor(color, ": ");
            }
            aos.writeWithColor(color, "MMapper has no ");
            aos.writeWithColor(color, article);
            aos.writeWithColor(color, " ");
            aos.writeWithColor(color.withBold(), what);
            aos.writeWithColor(color, " for the window with title \"");
            aos.writeWithColor(color.withBold(), mmqt::toStdStringUtf8(title));
            aos.writeWithColor(color, "\"");
            aos.write("\n");
        }

    private:
        void virt_onEditMessage(const RemoteSessionId id,
                                const QString &title,
                                const QString &body) final
        {
            // MMapper's core has no editor: the edit is cancelled, and MUME keeps the text.
            std::ignore = body;
            notifyUser("an", "Editor", title);
            getProxy().getMpiFilterToMud().cancelRemoteEdit(id);
        }
        void virt_onViewMessage(const QString &title, const QString &body) final
        {
            // Both of MUME's routes for a viewed text (GMCP MUME.Client.View and MPI) end here.
            // While the driving frontend has claimed the viewer, the text goes to it as
            // MMapper.View.Text instead, and MMapper opens no window of its own.
            GameObserver &observer = getProxy().getGameObserver();
            if (observer.isViewerClaimed()) {
                observer.observeViewText(ViewText{title, body});
                return;
            }
            // No window to open: the text goes to the terminal instead.
            getProxy().sendToUser(SendToUserSourceEnum::FromMMapper,
                                  QString("%1\n%2\n").arg(title, body));
        }
        void virt_onParseNewMudInput(const TelnetData &data) final
        {
            getMudParser().slot_parseNewMudInput(data);
        }
    };

    auto &pipe = getPipeline();
    auto &out = pipe.outputs.mud.mpiFilterOutputs = std::make_unique<LocalMpiFilterOutputs>(*this);
    pipe.mud.mpiFilterFromMud = std::make_unique<MpiFilter>(deref(out));
}

void Proxy::allocMpiFilterToMud()
{
    struct NODISCARD LocalMpiFilterToMud final : public MpiFilterToMud
    {
    private:
        Proxy &m_proxy;

    public:
        explicit LocalMpiFilterToMud(Proxy &proxy)
            : m_proxy{proxy}
        {}

    private:
        void virt_submitGmcp(const GmcpMessage &gmcpMessage) final
        {
            m_proxy.getMudTelnet().onSubmitGmcpMumeClient(gmcpMessage);
        }
    };

    auto &pipe = getPipeline();
    pipe.mud.mpiFilterToMud = std::make_unique<LocalMpiFilterToMud>(*this);
}

void Proxy::init()
{
    allocPipelineObjects();

    log("Connection to client established ...");
    sendWelcomeToUser();

    connectToMud();
}

bool Proxy::sendOwnGmcpToMud(const GmcpMessage &msg)
{
    if (!isConnected() || !getMudTelnet().isGmcpOn()) {
        return false;
    }
    getMudTelnet().onGmcpToMud(msg);
    return true;
}

void Proxy::sendToMud(const QString &s)
{
    // REVISIT: this bypasses game observer, but it also appears to be unused.
    getMudTelnet().onSendToMud(s);
}

void Proxy::sendToUser(const SendToUserSourceEnum source, const QString &s)
{
    // FIXME: this is layered incorrectly
    getUserParser().sendToUser(source, s);
}

void Proxy::onMudConnected()
{
    m_serverState = ServerStateEnum::Connected;

    log("Connection to server established ...");

    // Pings out on an earlier connection are never answered on this one.
    m_listener.linkPing().reset();

    // Reset clock precision to its lowest level
    m_mumeClock.setPrecision(MumeClockPrecisionEnum::UNSET);
}

void Proxy::onMudError(const QString &errorStr)
{
    m_serverState = ServerStateEnum::Error;

    getUserTelnet().onRelayEchoMode(true);

    qWarning() << "Mud socket error" << errorStr;
    log(errorStr);
    getGameObserver().observeDisconnected();

    sendNewlineToUser();
    sendErrorToUser(mmqt::toStdStringUtf8(errorStr));

    if (!getConfig().connection.proxyConnectionStatus) {
        sendPromptToUser();
        m_serverState = ServerStateEnum::Offline;
    } else {
        // Terminate connection
        core_timers::deleteLater(this);
    }
}

void Proxy::userTerminatedConnection()
{
    log("User terminated connection ...");
    getMudParser().onReset();
    core_timers::deleteLater(this);
}

void Proxy::mudTerminatedConnection()
{
    if (!isConnected()) {
        return;
    }

    m_serverState = ServerStateEnum::Disconnected;

    getUserTelnet().onRelayEchoMode(true);

    log("Mud terminated connection ...");
    getGameObserver().observeDisconnected();

    sendNewlineToUser();
    sendStatusToUser("MUME closed the connection.");

    if (!getConfig().connection.proxyConnectionStatus) {
        sendPromptToUser();
    } else {
        // Terminate connection
        core_timers::deleteLater(this);
    }
}

void Proxy::processUserStream()
{
    auto &userSocket = deref(m_userSocket);

    // REVISIT: check return value?
    std::ignore = io::readAllAvailable(userSocket, m_buffer, [this](const QByteArray &byteArray) {
        assert(!byteArray.isEmpty());
        getUserTelnet().onAnalyzeUserStream(TelnetIacBytes{byteArray});
    });
}

void Proxy::onSendToMudSocket(const TelnetIacBytes &bytes)
{
    auto &mudSocket = getMudSocket();
    if (!mudSocket.isConnectedOrConnecting()) {
        sendStatusToUser("MMapper is not connected to MUME.");
        sendPromptToUser();
        return;
    }

    mudSocket.sendToMud(bytes);
}

bool Proxy::isConnected() const
{
    return m_serverState == ServerStateEnum::Connected;
}

void Proxy::connectToMud()
{
    switch (m_serverState) {
    case ServerStateEnum::Connecting:
        sendErrorToUser("You're still connecting.");
        break;

    case ServerStateEnum::Connected:
        sendErrorToUser("You're already connected.");
        break;

    case ServerStateEnum::Disconnecting:
        sendErrorToUser("You're still disconnecting.");
        break;

    case ServerStateEnum::Initialized:
    case ServerStateEnum::Offline:
    case ServerStateEnum::Disconnected:
    case ServerStateEnum::Error: {
        sendStatusToUser("Connecting...");
        m_serverState = ServerStateEnum::Connecting;
        getMudSocket().connectToHost();
        break;
    }
    }
}

auto Proxy::getSendToUserAnsiOstream() -> AnsiHelper
{
    return AnsiHelper{m_lifetime, [this](const std::string &s) -> void {
                          sendToUser(SendToUserSourceEnum::FromMMapper, mmqt::toQStringUtf8(s));
                      }};
}

void Proxy::sendWelcomeToUser()
{
    const auto color = whiteOnCyan;
    auto aos = getSendToUserAnsiOstream();
    aos.writeWithColor(color.withBold(), "Welcome to MMapper!");
    if (g_showVersionInWelcomeMessage) {
        aos.writeWithColor(color, " (version ");
        aos.writeWithColor(color, getMMapperVersion());
        aos.writeWithColor(color, ")");
    }
    aos.write("\n");
}

void Proxy::sendWarningToUser(const AnsiWarningMessage &warning)
{
    const auto color = getRawAnsi(warning.fg, warning.bg);
    auto aos = getSendToUserAnsiOstream();
    aos.writeWithColor(color.withBold(), mmqt::toStdStringUtf8(warning.title));
    aos.writeWithColor(color, ": ");
    aos.writeWithColor(color, mmqt::toStdStringUtf8(warning.msg));
    aos.write("\n");
}

void Proxy::sendErrorToUser(const std::string_view msg)
{
    // REVISIT: historically the error message sent by the socket was white on cyan,
    // but the encryption warnings were white on red,
    // so these errors should probably also white on red?
    const volatile bool useRed = true;
    const auto color = useRed ? getRawAnsi(AnsiColor16Enum::white, AnsiColor16Enum::red)
                              : whiteOnCyan;

    auto aos = getSendToUserAnsiOstream();
    if (g_prefixMessagesToUser) {
        aos.writeWithColor(color.withBold(), "Error");
        aos.writeWithColor(color, ": ");
    }
    aos.writeWithColor(color, msg);
    aos.write("\n");
}

void Proxy::sendStatusToUser(const std::string_view msg)
{
    const auto color = whiteOnCyan;
    auto aos = getSendToUserAnsiOstream();
    if (g_prefixMessagesToUser) {
        aos.writeWithColor(color.withBold(), "Status");
        aos.writeWithColor(color, ": ");
    }
    aos.writeWithColor(color, msg);
    aos.write("\n");
}

void Proxy::sendNewlineToUser()
{
    // TODO: find a way to avoid sending extra newlines when we assume a prompt exists,
    // and also find a way to re-send the prompt if we overwrite it.
    sendToUser(SendToUserSourceEnum::FromMMapper, "\n");
}

void Proxy::sendPromptToUser()
{
    // REVISIT: which one should this go to?
    getUserParser().sendPromptToUser();
}

void Proxy::log(const QString &msg)
{
    m_listener.log("Proxy", msg);
}
