#pragma once
// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 The MMapper Authors

#include "global/RuleOf5.h"
#include "global/Signal2.h"
#include "global/macros.h"
#include "mumeproto/GmcpMessage.h"
#include "mumeproto/Host.h"
#include "mumeproto/HostTimer.h"
#include "mumeproto/gameobserver.h"
#include "mumeproto/mumemoment.h"
#include "mumetext/CharAffects.h"
#include "mumetext/CharNeeds.h"
#include "mumetext/LoginLines.h"

#include <cstdint>
#include <memory>
#include <optional>

class FrontendReplayState;
class MumeClock;
struct GroundState;
struct ItemBlock;
struct RoomContentsSnapshot;

namespace mumeproto {

/// What the publishers need of the build's frontend server: its transport (every connected
/// frontend, each with its subscriptions and terminal filter) and what is still the build's own
/// until steps 5d and 5e (MMapper.Session.State per connection, LoginMemory).
class NODISCARD PublisherTarget
{
public:
    virtual ~PublisherTarget();

    /// Keeps `msg` for replay as its package's policy says, and sends it to every frontend that
    /// subscribes to it.
    virtual void publish(const GmcpMessage &msg) = 0;
    /// Sends `msg` to every frontend that subscribes to it, keeping nothing.
    virtual void broadcast(const GmcpMessage &msg) = 0;
    /// MMapper.Terminal.Output, to each frontend as its filter has it.
    virtual void publishTerminal(const TerminalOutput &out) = 0;
    /// MMapper.Terminal.Hidden, an event: to the frontends it concerns (wantsTerminalHidden()).
    virtual void publishTerminalHidden(const TerminalHidden &hidden) = 0;
    /// MMapper.Session.State, to each frontend with its own `role`.
    virtual void publishSessionState() = 0;
    /// MUME accepted the login: what LoginMemory held is remembered, if it was asked for.
    virtual void rememberAccepted() = 0;
};

/// How each of MMapper's packages reaches the frontends, one copy for both builds (FEAT.423 step
/// 5c): one registration per package, binding the GameObserver signal that carries what the readers
/// found to the builder that makes the message, and the connection, game and login state that
/// MMapper.Session.State and the replay follow. What a late frontend is told of a package is its
/// row in FrontendReplayPolicy.cpp, applied by PublisherTarget::publish().
///
/// The room a package names is the host's (FrontendHost::currentRoom()). The build connects what
/// it does on the same signals before start(), so that it runs first (Signal2 calls in the order
/// connected): ImportantLog and LoginMemory (step 5d), and the core's position sync.
class NODISCARD FrontendPublishers final
{
private:
    GameObserver &m_observer;
    FrontendHost &m_host;
    PublisherTarget &m_target;
    FrontendReplayState &m_replay;

    /// The effects on the player's character, published whole as MMapper.Char.Affects at
    /// each change and replayed through the cache; forgotten with it.
    CharAffectsTracker m_charAffects;
    /// Hunger and thirst as the lines last said them (MMapper.Char.Needs).
    CharNeedsTracker m_charNeeds;
    /// Fires when the bleeding kept in m_charAffects would end for lack of bleed lines.
    std::unique_ptr<HostTimer> m_bleedTimer;

    bool m_upstreamConnected = false;
    bool m_echo = true;
    /// The login prompt MUME waits at, MMapper.Session.State's `login`; NONE for none.
    LoginPrompt m_loginPrompt;

    /// The game clock, for MMapper.Time.State. Null until setClock(); the moments themselves
    /// arrive on GameObserver::sig2_tick, but only the clock knows how far to trust them.
    MumeClock *m_clock = nullptr;
    /// What the last MMapper.Time.State said: frontends run their own clock from it, so it is
    /// only sent again when theirs would now be wrong. The message itself is held by m_replay.
    int64_t m_timeStateMinutes = 0;
    int64_t m_timeStateSentAt = 0;
    int m_timeStateHour = -1;
    int m_timeStatePrecision = -2;

    Signal2Lifetime m_lifetime;

public:
    FrontendPublishers(GameObserver &observer,
                       FrontendHost &host,
                       PublisherTarget &target,
                       FrontendReplayState &replay,
                       const HostTimerFactory &timers);
    ~FrontendPublishers();
    DELETE_CTORS_AND_ASSIGN_OPS(FrontendPublishers);

public:
    /// Connects every publisher to the observer. Called once, after the build connected its own.
    void start();

public:
    NODISCARD bool upstreamConnected() const { return m_upstreamConnected; }
    NODISCARD bool echo() const { return m_echo; }
    NODISCARD const LoginPrompt &loginPrompt() const { return m_loginPrompt; }

public:
    /// Publishes MMapper.Map.Position for `room`, the room the player moved to.
    void publishPosition(const HostRoom &room);
    /// MMapper.Map.Position of the host's current room, for the replay; nullopt where there is none.
    NODISCARD std::optional<GmcpMessage> currentPosition() const;

    /// Publishes MMapper.Weather.Ground for `ground`, naming the host's current room, and keeps it
    /// for replay. Driven by GameObserver::sig2_groundChanged.
    void onGroundChanged(const GroundState &ground);
    /// Publishes MMapper.Room.Contents for `contents`, naming the host's current room, and keeps it
    /// for replay. Driven by GameObserver::sig2_roomContents.
    void onRoomContents(const RoomContentsSnapshot &contents);
    /// Publishes the MMapper.Char package for one listing: Equipment, Inventory or Container.
    /// The player's own equipment and inventory, and each container, are kept for replay; a look
    /// at someone else is not. Driven by GameObserver::sig2_itemBlock.
    void onItemBlock(const ItemBlock &block);

    /// Gives MMapper.Time.State its source of confidence. Without a clock the moments on
    /// GameObserver::sig2_tick are still published, as precision "unset".
    void setClock(MumeClock &clock) { m_clock = &clock; }
    /// Publishes MMapper.Time.State for `moment` if a frontend's own running clock would now
    /// be wrong: the hour or the precision changed, or the clock was set again. Called for
    /// every tick.
    void onClockTick(const MumeMoment &moment, int64_t nowSecs);

private:
    template<typename Event>
    void bindPublisher(Signal2<Event> &signal, GmcpMessage (*build)(const Event &));
    /// Every GameObserver signal that becomes a package, and the few that do more.
    void registerPublishers();
    /// The connection, game and login state MMapper.Session.State and the replay follow.
    void registerSessionHandlers();
    void publishCharAffects();
};

} // namespace mumeproto
