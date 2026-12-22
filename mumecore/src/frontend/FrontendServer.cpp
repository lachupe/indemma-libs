// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 The MMapper Authors

#include "FrontendServer.h"

#include "../configuration/configuration.h"
#include "../global/ConfigConsts.h"
#include "../global/TextUtils.h"
#include "../global/utils.h"
#include "../proxy/connectionlistener.h"
#include "FrontendHostRoom.h"
#include "mumeproto/FrontendMessages.h"
#include "mumeproto/TradeMessages.h"
#include "mumeproto/gameobserver.h"
#include "mumeproto/mumeclock.h"

#include <algorithm>
#include <cstdlib>
#include <optional>
#include <tuple>

#include <QDateTime>
#include <QDebug>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPointer>

namespace {

/// Largest frame we will parse. A frontend only ever sends short control messages, so
/// anything larger is either a bug or an attempt to exhaust memory.
constexpr const qint64 MAX_FRAME_BYTES = 64 * 1024;

NODISCARD CommandRequest playerRequest(const JsonObj &payload, const QString &text)
{
    static const QStringList senders{QStringLiteral("typed"),
                                     QStringLiteral("button"),
                                     QStringLiteral("alias"),
                                     QStringLiteral("action"),
                                     QStringLiteral("script"),
                                     QStringLiteral("dialog"),
                                     QStringLiteral("read")};
    CommandRequest request;
    request.text = text;
    request.id = payload.getString("id").value_or(QString{});
    if (request.id.size() > CommandList::MAX_ID_CHARS) {
        request.id.clear();
    }
    const QString sender = payload.getString("sender").value_or(QString{});
    request.sender = senders.contains(sender) ? sender : senders.front();
    request.source = payload.getString("source").value_or(QString{}).left(CommandList::MAX_ID_CHARS);
    return request;
}

} // namespace

FrontendPeer::~FrontendPeer() = default;

FrontendServer::FrontendServer(GameObserver &observer,
                               ConnectionListener &listener,
                               QObject *const parent)
    : QObject{parent}
    , m_observer{observer}
    , m_listener{listener}
    , m_commands{observer,
                 [this](const QString &line) { m_session.sendLine(line); },
                 [this](const GmcpMessage &msg) { publish(msg); },
                 {},
                 mumeproto::hostTimerFactory<CoreTimer>(),
                 [this]() { return m_session.isSending(); }}
    , m_runner{observer, m_commands, [this](const GmcpMessage &msg) { publish(msg); }}
    , m_importantLog{[this](const GmcpMessage &msg) { publish(msg); }, *this}
    , m_publishers{observer, *this, *this, m_replay}
    , m_loginMemory{*this}
{
    // The prioritised Log: the shipped rules. The user's rules come from the driving frontend
    // (MMapper.Log.SetRule) and last for this run only.
    m_importantLog.loadDefaults();
    m_importantLog.loadUserRules();
    log(QString("Log rules: %1 defaults").arg(m_importantLog.rules().defaultCount()));
    m_observer.sig2_lineFacts.connect(m_lifetime, [this](const LineFacts &facts) {
        m_importantLog.receiveFacts(facts);
    });
    m_observer.sig2_realPrompt.connect(m_lifetime, [this]() { m_importantLog.receivePrompt(); });

    // The viewer setting is in MMapper.Session.State.
    m_runner.setViewerChanged([this]() { publishSessionState(); });

    // This build's own handlers first, so that they run before mumeproto's on the same signal.
    registerOwnHandlers();
    // MMapper.Link.Ping: an event, for every frontend subscribed to MMapper.Link.
    // The listener may outlive this server (MainWindow deletes it first, the core last).
    m_listener.linkPing().setPublish(
        [self = QPointer<FrontendServer>{this}](const GmcpMessage &msg) {
            if (self != nullptr) {
                self->broadcast(msg);
            }
        });
    m_publishers.start();

    // Deferred on purpose: the signal is emitted while the old session is still being torn
    // down, so the slot only actually frees up once that has unwound (the next CoreTimer pass).
    connect(&m_listener, &ConnectionListener::sig_clientDisconnected, this, [this]() {
        CoreTimer::singleShot(0, this, [this]() { offerSession(); });
    });
}

FrontendServer::~FrontendServer()
{
    // The transports own their frontends and close them.
    m_clients.clear();
}

void FrontendServer::log(const QString &msg)
{
    // Also to the terminal: the frontend is driven by an external program, and its state
    // transitions are the first thing to check when that program misbehaves.
    qInfo() << "[frontend]" << msg;
    emit sig_log("Frontend", msg);
}

void FrontendServer::addPeer(FrontendPeer &peer)
{
    FrontendPeer *const socket = &peer;
    if (findClient(socket) != nullptr) {
        return;
    }
    m_clients.push_back(Client{socket, FrontendSubscriptions{}, QStringLiteral("unnamed")});
    // Offered the session straight away, so that a frontend used on its own is a
    // complete client rather than a viewer waiting for someone else to log in.
    const bool driving = tryTakeSession(m_clients.back());
    log(QString("Frontend connected, %1 (%2 total)")
            .arg(driving ? "driving" : "observing")
            .arg(m_clients.size()));
    emit sig_clientCountChanged(static_cast<int>(m_clients.size()));
}

void FrontendServer::removePeer(FrontendPeer &peer)
{
    FrontendPeer *const socket = &peer;
    if (findClient(socket) == nullptr) {
        return;
    }
    const bool wasDriving = m_driver == socket;
    if (wasDriving) {
        releaseSession();
    }
    utils::erase_if(m_clients, [socket](const Client &c) { return c.socket == socket; });
    updateViewerClaim();
    log(QString("Frontend disconnected (%1 remaining)").arg(m_clients.size()));
    emit sig_clientCountChanged(static_cast<int>(m_clients.size()));

    // The freed session is picked up by offerSession(), once the proxy teardown started by
    // releaseSession() has finished and ConnectionListener reports the slot free again.
}

void FrontendServer::offerSession()
{
    if (m_driver != nullptr || m_clients.empty()) {
        return;
    }
    log("Session slot freed; offering it to a waiting frontend");
    if (tryTakeSession(m_clients.front())) {
        publishSessionState();
    }
}

FrontendServer::Client *FrontendServer::findClient(FrontendPeer *const socket)
{
    const auto it = std::find_if(m_clients.begin(), m_clients.end(), [socket](const Client &c) {
        return c.socket == socket;
    });
    return (it == m_clients.end()) ? nullptr : &*it;
}

void FrontendServer::receiveFrame(FrontendPeer &peer, const QString &frame)
{
    FrontendPeer *const socket = &peer;
    Client *const client = findClient(socket);
    if (client == nullptr) {
        return;
    }

    const QByteArray raw = frame.toUtf8();
    if (raw.size() > MAX_FRAME_BYTES) {
        // Oversized framing is not a normal bad request; drop the connection.
        log(QString("Frontend sent %1 bytes; closing").arg(raw.size()));
        socket->closePeer();
        return;
    }

    const GmcpMessage msg = GmcpMessage::fromRawBytes(raw);
    if (msg.getName().getStdStringUtf8().empty()) {
        sendTo(*client, frontend_messages::makeError("malformed", "Could not parse message"));
        return;
    }

    if (msg.isCoreHello()) {
        if (const auto &optDoc = msg.getJsonDocument()) {
            if (const auto optObj = optDoc->getObject()) {
                client->name = optObj->getString("client").value_or(QStringLiteral("unnamed"));
            }
        }
        log(QString("Frontend identified as '%1'%2")
                .arg(client->name, m_driver == socket ? " (driving)" : ""));
        return;
    }

    if (client->subscriptions.applySupports(msg)) {
        updateViewerClaim();
        // Subscribing is what makes a frontend usable, so bring it up to date immediately
        // rather than making it wait for the next thing to happen in the game.
        replayTo(*client);
        return;
    }

    if (msg.isCoreSupportsSet() || msg.isCoreSupportsAdd() || msg.isCoreSupportsRemove()) {
        sendTo(*client,
               frontend_messages::makeError("invalid-supports",
                                            "Core.Supports payload must be an array"));
        return;
    }

    if (msg.isMMapperInputCommand()) {
        handleInput(*client, msg);
        return;
    }

    if (msg.isMMapperCommandDrop()) {
        handleCommandDrop(*client, msg);
        return;
    }

    if (msg.isMMapperInputQuiet()) {
        handleQuiet(*client, msg);
        return;
    }

    if (msg.isMMapperInputPing()) {
        // From any frontend, its payload ignored: Core.Ping goes to MUME unless one of ours is
        // out, and MMapper.Link.Ping answers every frontend (LinkPing).
        m_listener.linkPing().request();
        return;
    }

    if (msg.isMMapperTerminalFilter()) {
        handleFilter(*client, msg);
        return;
    }

    if (msg.isMMapperSessionRememberLogin()) {
        handleRememberLogin(*client, msg);
        return;
    }

    if (msg.isMMapperTradeRequest() || msg.isMMapperTradeCancel()) {
        handleTrade(*client, msg);
        return;
    }

    if (ImportantLog::handles(msg)) {
        handleLog(*client, msg);
        return;
    }

    sendTo(*client,
           frontend_messages::makeError("unsupported",
                                        QString("'%1' is not accepted by this endpoint")
                                            .arg(msg.getName().toQString())));
}

bool FrontendServer::tryTakeSession(const Client &client)
{
    if (m_driver != nullptr) {
        return m_driver == client.socket;
    }
    if (!m_session.attach(m_listener)) {
        return false; // A telnet or built-in client owns the session.
    }
    m_driver = client.socket;
    m_runner.setDriving(true);
    updateViewerClaim();
    log(QString("Frontend '%1' is driving the session").arg(client.name));
    return true;
}

void FrontendServer::releaseSession()
{
    if (m_driver == nullptr) {
        return;
    }
    m_driver = nullptr;
    // Whatever login was held for remembering was this frontend's.
    m_loginMemory.reset();
    // Nothing more can be sent for an operation; it stops where it is.
    m_runner.setDriving(false);
    updateViewerClaim();
    // Closing the session ends the MUME connection, exactly as closing a telnet client does.
    m_session.detach();
    log("Frontend released the session");
}

GmcpMessage FrontendServer::sessionStateFor(const Client &client) const
{
    return frontend_messages::makeSessionState(m_publishers.upstreamConnected(),
                                               mapIdentity(),
                                               m_publishers.echo(),
                                               m_driver != nullptr && m_driver == client.socket,
                                               m_observer.getGameState(),
                                               m_runner.viewerState(),
                                               m_publishers.loginPrompt(),
                                               m_loginMemory.rememberedAccount(),
                                               m_loginMemory.unavailableReason());
}

void FrontendServer::handleInput(Client &client, const GmcpMessage &msg)
{
    if (m_driver != client.socket) {
        sendTo(client,
               frontend_messages::makeError("read-only",
                                            "Another client owns the session; this "
                                            "connection may only observe it"));
        return;
    }
    const auto &optDoc = msg.getJsonDocument();
    const auto optObj = optDoc.has_value() ? optDoc->getObject() : std::nullopt;
    if (!optObj.has_value()) {
        sendTo(client,
               frontend_messages::makeError("invalid-command",
                                            "MMapper.Input.Command needs an object payload"));
        return;
    }
    const auto optText = optObj->getString("text");
    if (!optText.has_value()) {
        sendTo(client,
               frontend_messages::makeError("invalid-command",
                                            "MMapper.Input.Command needs a 'text' string"));
        return;
    }
    m_runner.beforePlayerLine();
    m_loginMemory.noteSent(m_publishers.loginPrompt().kind,
                           optText.value(),
                           m_publishers.loginPrompt().text);
    m_commands.submit(playerRequest(*optObj, optText.value()));
}

void FrontendServer::handleCommandDrop(Client &client, const GmcpMessage &msg)
{
    if (m_driver != client.socket) {
        sendTo(client,
               frontend_messages::makeError("read-only",
                                            "Another client owns the session; this "
                                            "connection may only observe it"));
        return;
    }
    const auto &optDoc = msg.getJsonDocument();
    const auto optObj = optDoc.has_value() ? optDoc->getObject() : std::nullopt;
    const QString id = optObj.has_value() ? optObj->getString("id").value_or(QString{}) : QString{};
    switch (m_commands.drop(id)) {
    case CommandList::DropEnum::TAKEN_BACK:
        break;
    case CommandList::DropEnum::STANDS:
        if (const auto state = m_commands.stateOf(id)) {
            sendTo(client, *state);
        }
        break;
    case CommandList::DropEnum::UNKNOWN:
        sendTo(client,
               frontend_messages::makeError("unknown-command",
                                            "No command with this 'id' is in the list"));
        break;
    }
}

void FrontendServer::handleRememberLogin(Client &client, const GmcpMessage &msg)
{
    if (m_driver != client.socket) {
        sendTo(client,
               frontend_messages::makeError("read-only",
                                            "Another client owns the session; this "
                                            "connection may only observe it"));
        return;
    }
    const std::optional<bool> remember = parseRememberLogin(msg);
    if (!remember.has_value()) {
        sendTo(client,
               frontend_messages::makeError("invalid-remember",
                                            "MMapper.Session.RememberLogin needs an object payload "
                                            "with a boolean 'remember'"));
        return;
    }
    // The core keeps a pass phrase in memory: remembering is never refused here.
    std::ignore = m_loginMemory.setRequested(*remember);
    if (!*remember) {
        publishSessionState();
    }
}

void FrontendServer::rememberAccepted()
{
    std::ignore = m_loginMemory.rememberAccepted();
}

mumeproto::HostAccount FrontendServer::account() const
{
    const auto &account = getConfig().account;
    return mumeproto::HostAccount{account.accountName,
                                  account.accountPassword,
                                  account.rememberLogin};
}

void FrontendServer::saveAccount(const mumeproto::HostAccount &kept,
                                 std::optional<QString> passPhrase)
{
    // Kept in memory for this run only: the core backend writes no settings.
    auto &account = setConfig().account;
    account.accountName = kept.name;
    account.rememberLogin = kept.rememberLogin;
    if (passPhrase.has_value()) {
        account.password = *passPhrase;
        account.accountPassword = kept.passwordStored;
        passPhrase->fill(QLatin1Char(' '));
        passPhrase->clear();
        log(QString("Remembered the login of account '%1' for this run").arg(account.accountName));
        publishSessionState();
    } else if (!kept.rememberLogin) {
        // No more auto-login, and the pass phrase held for it is forgotten.
        account.accountPassword = false;
        account.password.fill(QLatin1Char(' '));
        account.password.clear();
        log("The frontend turned MMapper's auto-login off");
    }
}

mumeproto::HostUserRules FrontendServer::loadUserRules()
{
    mumeproto::HostUserRules rules;
    rules.json = m_userRules;
    return rules;
}

bool FrontendServer::saveUserRules(const QJsonObject &json, QString *const /*error*/)
{
    m_userRules = QJsonDocument{json}.toJson(QJsonDocument::Compact);
    return true;
}

void FrontendServer::handleTrade(Client &client, const GmcpMessage &msg)
{
    const auto &optJson = msg.getJson();
    const QJsonDocument doc = optJson.has_value() ? QJsonDocument::fromJson(optJson->toQByteArray())
                                                  : QJsonDocument{};
    const QJsonObject payload = doc.object();
    const QJsonValue idValue = payload.value("id");
    const QString id = idValue.toString();
    if (!doc.isObject() || !idValue.isString() || id.isEmpty()
        || id.size() > CommandList::MAX_ID_CHARS) {
        sendTo(client,
               frontend_messages::makeError("invalid-trade",
                                            QString("'%1' needs an object payload with an 'id' "
                                                    "string")
                                                .arg(msg.getName().toQString())));
        return;
    }

    const bool driving = m_driver != nullptr && m_driver == client.socket;
    if (!driving) {
        // Told to the observer alone: the operations everyone sees are the driving frontend's.
        if (msg.isMMapperTradeRequest()) {
            TradeOperationState refused;
            refused.id = id;
            refused.action = payload.value("action").toString();
            refused.status = TradeStatusEnum::REFUSED;
            refused.reason = QStringLiteral("observing");
            sendTo(client, makeTradeOperation(refused));
        } else {
            sendTo(client,
                   frontend_messages::makeError("read-only",
                                                "Another client owns the session; this "
                                                "connection may only observe it"));
        }
        return;
    }

    if (msg.isMMapperTradeCancel()) {
        m_runner.cancel(id);
        return;
    }

    m_runner.request(payload, tradeContext());
}

CommandRunner::Context FrontendServer::tradeContext() const
{
    CommandRunner::Context context;
    context.driving = true;
    context.connected = m_publishers.upstreamConnected();
    context.echo = m_publishers.echo();
    context.game = m_observer.getGameState();
    return context;
}

void FrontendServer::handleQuiet(Client &client, const GmcpMessage &msg)
{
    const auto &optJson = msg.getJson();
    const QJsonDocument doc = optJson.has_value() ? QJsonDocument::fromJson(optJson->toQByteArray())
                                                  : QJsonDocument{};
    const QJsonObject payload = doc.object();
    const QJsonValue idValue = payload.value("id");
    const QString id = idValue.toString();
    if (!doc.isObject() || !idValue.isString() || id.isEmpty()
        || id.size() > CommandList::MAX_ID_CHARS) {
        sendTo(client,
               frontend_messages::makeError("invalid-quiet",
                                            "MMapper.Input.Quiet needs an object payload with "
                                            "an 'id' string"));
        return;
    }

    const bool driving = m_driver != nullptr && m_driver == client.socket;
    if (!driving) {
        // Told to the observer alone, like a trade request of its.
        QuietReplyState refused;
        refused.id = id;
        refused.text = payload.value("text").toString().left(CommandRunner::MAX_ARGUMENT_CHARS);
        refused.status = TradeStatusEnum::REFUSED;
        refused.reason = QStringLiteral("observing");
        sendTo(client, makeQuietReply(refused));
        return;
    }

    // The text itself is not logged here, as no input is.
    m_runner.requestQuiet(payload, tradeContext());
}

void FrontendServer::handleLog(Client &client, const GmcpMessage &msg)
{
    const bool driving = m_driver != nullptr && m_driver == client.socket;
    const ImportantLog::Reply reply = m_importantLog.handle(msg, driving);
    for (const GmcpMessage &one : reply.toClient) {
        sendTo(client, one);
    }
    if (reply.rulesChanged) {
        // State: every subscriber is told the rules as they stand now.
        publish(m_importantLog.rulesMessage());
    }
}

void FrontendServer::handleFilter(Client &client, const GmcpMessage &msg)
{
    // Its own terminal output only, so an observing frontend may ask as well.
    if (!frontend_messages::applyTerminalFilter(msg, client.filter)) {
        sendTo(client,
               frontend_messages::makeError("invalid-filter",
                                            "MMapper.Terminal.Filter needs an object payload "
                                            "whose values are booleans"));
        return;
    }
    // The filter as it stands now, so that the frontend knows it was taken.
    sendTo(client, frontend_messages::makeTerminalFilter(client.filter));
}

void FrontendServer::publishTerminal(const TerminalOutput &out)
{
    if (out.roomDescription.empty() && !out.stat) {
        publish(frontend_messages::makeTerminalOutput(out.source, out.text, out.goAhead));
        return;
    }
    // A chunk with a room's description in it, or a line of `stat`'s reply: whole for most, and
    // without what a frontend's filter spares it for the others.
    const GmcpMessage whole = frontend_messages::makeTerminalOutput(out.source,
                                                                    out.text,
                                                                    out.goAhead);
    for (Client &client : m_clients) {
        const bool spares = (client.filter.roomDescriptions && !out.roomDescription.empty())
                            || (client.filter.stat && out.stat);
        if (!spares) {
            sendTo(client, whole);
        } else if (const auto spared = frontend_messages::makeTerminalOutput(out, client.filter)) {
            sendTo(client, *spared);
        }
    }
}

void FrontendServer::updateViewerClaim()
{
    const bool claimed = std::any_of(m_clients.begin(), m_clients.end(), [this](const Client &c) {
        return claimsViewer(c.subscriptions, m_driver != nullptr && c.socket == m_driver);
    });
    if (claimed != m_observer.isViewerClaimed()) {
        log(claimed ? "The driving frontend claims MUME's viewer"
                    : "MUME's viewer is no longer claimed");
    }
    m_observer.setViewerClaimed(claimed);
}

void FrontendServer::publish(const GmcpMessage &msg)
{
    // What a late frontend is told of the package is its row in FrontendReplayPolicy.cpp.
    m_replay.remember(msg);
    broadcast(msg);
}

void FrontendServer::broadcast(const GmcpMessage &msg)
{
    for (Client &client : m_clients) {
        sendTo(client, msg);
    }
}

void FrontendServer::sendTo(Client &client, const GmcpMessage &msg)
{
    if (client.socket == nullptr || !client.subscriptions.wants(msg)) {
        return;
    }
    client.socket->sendFrame(QString::fromUtf8(msg.toRawBytes()));
}

void FrontendServer::replayTo(Client &client)
{
    sendTo(client, sessionStateFor(client));
    // The Log's rules are state too.
    sendTo(client, m_importantLog.rulesMessage());

    m_replay.replay([&client](const GmcpMessage &msg) { sendTo(client, msg); },
                    m_publishers.currentPosition(),
                    m_publishers.upstreamConnected());
    for (const GmcpMessage &msg : m_commands.states()) {
        sendTo(client, msg);
    }
}

void FrontendServer::publishSessionState()
{
    // Whatever was waiting to be announced goes out now, in this state.
    // Sent per connection rather than broadcast: `role` differs between clients.
    for (Client &client : m_clients) {
        sendTo(client, sessionStateFor(client));
    }
}

bool FrontendServer::loadSyncMap(const QString &path, QString &error)
{
    return m_sync.load(path, error);
}

void FrontendServer::onRoomPosition(const RoomPosition &position)
{
    // The sync's answer is worked out once per position: it moves the sync along.
    m_room = frontend_host::hostRoom(position, m_sync.onPosition(position));
    m_publishers.publishPosition(*m_room);
}

void FrontendServer::registerOwnHandlers()
{
    GameObserver &o = m_observer;
    // The Log's situation: race, hit points, group, who is in the room.
    o.sig2_sentToUserGmcp.connect(m_lifetime, [this](const GmcpMessage &msg) {
        m_importantLog.receiveGmcp(msg);
    });
    o.sig2_connected.connect(m_lifetime, [this]() {
        // A login held for remembering was the last connection's; so was the Log's state.
        m_loginMemory.reset();
        m_importantLog.reset();
        // The last connection's position names no room anyone stands in now.
        m_room.reset();
    });
    o.sig2_disconnected.connect(m_lifetime, [this]() {
        m_sync.reset();
        m_loginMemory.reset();
    });
    // A refused move: the step sent ahead first did not happen (the position sync's queue).
    o.sig2_charRefused.connect(m_lifetime, [this](const CharRefused &refused) {
        if (refused.action == QStringLiteral("move")) {
            m_sync.onRefused();
        }
    });
    // Where MUME says the player is, before the snapshots built from the same room display.
    o.sig2_roomPosition.connect(m_lifetime,
                                [this](const RoomPosition &position) { onRoomPosition(position); });
}

void FrontendServer::publishTerminalHidden(const TerminalHidden &hidden)
{
    const GmcpMessage msg = frontend_messages::makeTerminalHidden(hidden);
    for (Client &client : m_clients) {
        if (frontend_messages::wantsTerminalHidden(hidden, client.filter)) {
            sendTo(client, msg);
        }
    }
}
