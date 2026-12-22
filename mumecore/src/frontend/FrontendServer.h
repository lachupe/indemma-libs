#pragma once
// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 The MMapper Authors

#include "../global/CoreTimer.h"
#include "../global/Signal2.h"
#include "../global/macros.h"
#include "../map/roomid.h"
#include "FrontendPeer.h"
#include "FrontendSession.h"
#include "FrontendSync.h"
#include "mumeproto/CommandRunner.h"
#include "mumeproto/FrontendMessages.h"
#include "mumeproto/FrontendPublishers.h"
#include "mumeproto/FrontendReplayState.h"
#include "mumeproto/FrontendSubscriptions.h"
#include "mumeproto/GmcpMessage.h"
#include "mumeproto/Host.h"
#include "mumeproto/ImportantLog.h"
#include "mumeproto/LoginMemory.h"
#include "mumeproto/RoomPosition.h"
#include "mumeproto/mumemoment.h"
#include "mumetext/LoginLines.h"

#include <cstdint>
#include <list>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

#include <QObject>
#include <QString>

class ConnectionListener;
class GameObserver;
struct GroundState;
struct ItemBlock;
class MumeClock;
struct RoomContentsSnapshot;

/// Publishes MMapper's session to frontends, whatever carries their frames (FrontendPeer): the
/// standalone program's WebSocket server (FrontendWebSocketServer) or a program that embeds the
/// core (MumeCore). It has no transport, socket or event loop of its own; its timers are
/// CoreTimers.
///
/// Any number of frontends may watch a session. At most one may drive it, because MMapper
/// accepts a single downstream client: the first frontend to connect while that slot is
/// free takes it and may send input, and every other frontend observes. A frontend that
/// connects while a telnet or built-in client already owns the session observes too. Each
/// frontend is told which it is, in MMapper.Session.State's `role`.
///
/// Frontends speak the same GMCP dialect a telnet client would, minus telnet framing: each
/// WebSocket text frame is one `Package.Name <optional json>` message. A frontend announces
/// what it wants with Core.Supports.Set and receives only those modules, exactly as
/// UserTelnet already does for telnet clients.
///
/// Everything MUME sends is relayed verbatim under its own package name, except Core and
/// MUME.Client, which are never relayed (FrontendSubscriptions::isRelayable). MMapper's own
/// additions live under MMapper.Combat, MMapper.Char, MMapper.Map, MMapper.Room, MMapper.Session,
/// MMapper.Terminal, MMapper.Time, MMapper.Weather, MMapper.Xml, MMapper.Link and MMapper.Log (the prioritised
/// Log, ImportantLog: MMapper.Log.SetRule and .DeleteRule from the driving frontend only, Explain
/// from any). The one package a frontend
/// sends besides Core.Hello and Core.Supports are MMapper.Input.Command, MMapper.Input.Quiet,
/// MMapper.Session.RememberLogin and MMapper.Trade.Request and .Cancel, and only the driving
/// frontend may send them. RememberLogin {"remember": bool} asks MMapper to keep the login it
/// relays as its own auto-login (LoginMemory; kept in memory for this run only). A trade
/// request is run by CommandRunner, which holds the conversation with MUME and publishes
/// MMapper.Trade.Operation; so is a quiet command, one line whose reply goes to the frontend as
/// MMapper.Input.Reply and not to the terminal. MUME's viewer is claimed while the driving
/// frontend subscribes to MMapper.View.
///
/// Any frontend, driving or not, may send MMapper.Input.Ping (payload `{}`, ignored): MMapper sends
/// GMCP Core.Ping to MUME, its average round trip so far as the body, unless a ping of its own is
/// already out, and answers every frontend subscribed to MMapper.Link with MMapper.Link.Ping
/// `{"rttMs": n}` when MUME answers, or `{"lost": true}` after 8 s (mumeproto::LinkPing). Without a
/// connection to MUME nothing is sent and nothing answered. MUME's answer never reaches the
/// player's own telnet client; a Core.Ping the player's client sends is relayed as before.
///
/// Any frontend, driving or not, may send MMapper.Terminal.Filter to be spared parts of its own
/// MMapper.Terminal.Output (a room's description): kept per connection, and of no effect on any
/// other frontend, on MMapper's own client or on a telnet client. What was kept from a terminal
/// is told in MMapper.Terminal.Hidden.
///
/// Subscribing brings a frontend up to date: its MMapper.Session.State, then the state MUME
/// has described so far (see FrontendReplayCache), the game clock and the last position MUME
/// reported. Events -- terminal output, XML elements, combat events -- are not replayed. The
/// session state is sent again whenever it changes.
///
/// A request that cannot be acted on is answered with MMapper.Session.Error rather than by
/// closing the connection, so that a misbehaving frontend can be debugged. Its `code` is one
/// of "malformed" (the frame names no package), "invalid-supports" (a Core.Supports payload
/// that is missing or is not an array; entries in the array that are not strings are skipped
/// instead), "unsupported" (a package frontends may not send),
/// "read-only" (input from a frontend that is observing), "invalid-command" (an
/// MMapper.Input.Command without a `text` string), "invalid-trade" (an MMapper.Trade.Request
/// or .Cancel without an `id` string), "invalid-quiet" (an MMapper.Input.Quiet without one) and
/// "invalid-filter" (an MMapper.Terminal.Filter that is no object of booleans), "invalid-remember"
/// (an MMapper.Session.RememberLogin without a boolean `remember`).
/// Like every package it only reaches a
/// frontend subscribed to its module, MMapper.Session. Only an oversized frame closes the
/// connection.
///
/// It is mumeproto's host (mumeproto::FrontendHost): it has no map, so the room is what MUME said
/// at the last room display, with the position sync's answer. The packages themselves are
/// mumeproto's (FrontendPublishers, the builders).
class NODISCARD_QOBJECT FrontendServer final : public QObject,
                                               public mumeproto::FrontendHost,
                                               private mumeproto::PublisherTarget
{
    Q_OBJECT

private:
    struct NODISCARD Client final
    {
        FrontendPeer *socket = nullptr;
        FrontendSubscriptions subscriptions;
        QString name;
        /// What this frontend asked to be spared in its terminal output: nothing, to begin with.
        frontend_messages::TerminalFilter filter;
    };

private:
    GameObserver &m_observer;
    ConnectionListener &m_listener;
    std::vector<Client> m_clients;

    /// Attached only while a frontend is driving the session.
    FrontendSession m_session;
    /// The frontend holding m_session, or null when none is driving.
    FrontendPeer *m_driver = nullptr;

    /// The built-in core's position sync over the host's map (FEAT.414); idle until loaded.
    FrontendSync m_sync;
    CommandList m_commands;
    CommandRunner m_runner;
    /// The prioritised Log (MMapper.Log): ranks MUME's lines and keeps the user's rules.
    ImportantLog m_importantLog;

    /// What a frontend that connects mid-session is told: the state MUME has described, with
    /// every change since folded in, and the snapshots built here (time, ground, room contents,
    /// items). One owner, one policy row per package (FrontendReplayPolicy.cpp).
    FrontendReplayState m_replay;
    /// Every package from the observer (mumeproto): the connection, game and login state, the
    /// effects, the clock, and the room this host names.
    mumeproto::FrontendPublishers m_publishers;

    /// MMapper.Session.RememberLogin: the login relayed while it was asked for, held until MUME
    /// accepts it and then kept in memory as MMapper's auto-login for this run.
    LoginMemory m_loginMemory;
    /// The user's Log rules as last kept (saveUserRules()), MMapper's format; empty for none.
    QByteArray m_userRules;

    /// Where MUME said the player is at the last room display, with the sync's answer then: the
    /// room MMapper.Map.Position named, replayed to a frontend that subscribes later, and the room
    /// of the packages that follow (MMapper.Weather.Ground, MMapper.Room.Contents). None until the
    /// first room display of a character.
    std::optional<mumeproto::HostRoom> m_room;

    Signal2Lifetime m_lifetime;

public:
    explicit FrontendServer(GameObserver &observer, ConnectionListener &listener, QObject *parent);
    ~FrontendServer() final;

public:
    /// A frontend joins: it is offered the session at once, and drives it if it is free.
    void addPeer(FrontendPeer &peer);
    /// A frontend left (its connection closed); it must not be used after this.
    void removePeer(FrontendPeer &peer);
    /// One frame from a frontend, `Package.Name <optional json>`.
    void receiveFrame(FrontendPeer &peer, const QString &frame);
    /// True while `peer` drives the session.
    NODISCARD bool isDriving(const FrontendPeer &peer) const { return m_driver == &peer; }

    NODISCARD size_t clientCount() const { return m_clients.size(); }

public:
    /// Publishes MMapper.Map.Position for where MUME says the player is, and keeps it for replay.
    /// Driven by GameObserver::sig2_roomPosition; public so tests can drive it.
    void onRoomPosition(const RoomPosition &position);

public:
    /// The host's map for the position sync (FrontendSync's file); false with `error` set.
    NODISCARD bool loadSyncMap(const QString &path, QString &error);
    NODISCARD const FrontendSync &sync() const { return m_sync; }

    /// mumeproto::FrontendPublishers' own, public so that tests can drive them.
    void onGroundChanged(const GroundState &ground) { m_publishers.onGroundChanged(ground); }
    void onRoomContents(const RoomContentsSnapshot &contents)
    {
        m_publishers.onRoomContents(contents);
    }
    void onItemBlock(const ItemBlock &block) { m_publishers.onItemBlock(block); }
    void setClock(MumeClock &clock) { m_publishers.setClock(clock); }
    void onClockTick(const MumeMoment &moment, const int64_t nowSecs)
    {
        m_publishers.onClockTick(moment, nowSecs);
    }

public:
    /// mumeproto::FrontendHost: the room MUME said the player is in. No map, so no map identity.
    NODISCARD std::optional<mumeproto::HostRoom> currentRoom() const final { return m_room; }
    /// mumeproto::FrontendHost: the auto-login in the configuration, in memory for this run (the
    /// core writes no settings); a pass phrase can always be kept there.
    NODISCARD mumeproto::HostAccount account() const final;
    NODISCARD bool keychainAvailable() const final { return true; }
    void saveAccount(const mumeproto::HostAccount &account, std::optional<QString> passPhrase) final;
    /// mumeproto::FrontendHost: the user's Log rules, in memory for this run (the game keeps
    /// them, and sends them again at each start).
    NODISCARD mumeproto::HostUserRules loadUserRules() final;
    NODISCARD bool saveUserRules(const QJsonObject &json, QString *error) final;

signals:
    void sig_log(const QString &mod, const QString &msg);
    /// A frontend connected or disconnected; `count` is how many are attached now.
    void sig_clientCountChanged(int count);

private:
    NODISCARD Client *findClient(FrontendPeer *socket);
    /// mumeproto::PublisherTarget: keeps `msg` for replay as its package's policy says, and sends
    /// it to every frontend that subscribes to it.
    void publish(const GmcpMessage &msg) final;
    /// Sends `msg` to every frontend that subscribes to it, keeping nothing.
    void broadcast(const GmcpMessage &msg) final;
    /// What this build does on the observer's signals besides mumeproto's packages: the Log, the
    /// login held for remembering, the position and its sync. Connected before
    /// FrontendPublishers::start().
    void registerOwnHandlers();
    void forgetCharacter();
    static void sendTo(Client &client, const GmcpMessage &msg);
    void replayTo(Client &client);
    /// Gives the session to `client` if nothing else owns it. Returns true if it now drives.
    NODISCARD bool tryTakeSession(const Client &client);
    /// Gives the session to the longest-waiting frontend if it is free and none holds it.
    void offerSession();
    void releaseSession();
    NODISCARD GmcpMessage sessionStateFor(const Client &client) const;
    void handleInput(Client &client, const GmcpMessage &msg);
    void handleCommandDrop(Client &client, const GmcpMessage &msg);
    /// MMapper.Trade.Request and .Cancel.
    void handleTrade(Client &client, const GmcpMessage &msg);
    /// MMapper.Input.Quiet.
    void handleQuiet(Client &client, const GmcpMessage &msg);
    /// MMapper.Terminal.Filter.
    void handleFilter(Client &client, const GmcpMessage &msg);
    /// MMapper.Session.RememberLogin.
    void handleRememberLogin(Client &client, const GmcpMessage &msg);
    /// MMapper.Log.SetRule, .DeleteRule and .Explain.
    void handleLog(Client &client, const GmcpMessage &msg);
    /// MUME accepted the login: what LoginMemory held becomes the auto-login, if it was asked for.
    void rememberAccepted() final;
    /// MMapper.Terminal.Output, to each frontend as its filter has it.
    void publishTerminal(const TerminalOutput &out) final;
    /// MMapper.Terminal.Hidden, to the frontends its filter concerns.
    void publishTerminalHidden(const TerminalHidden &hidden) final;
    /// What CommandRunner is told of the session with a request.
    NODISCARD CommandRunner::Context tradeContext() const;
    /// Works out again whether the driving frontend claims MUME's viewer (claimsViewer()).
    void updateViewerClaim();
    void publishSessionState() final;
    void log(const QString &msg);
};
