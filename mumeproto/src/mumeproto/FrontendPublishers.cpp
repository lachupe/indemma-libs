// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 The MMapper Authors

// How each of MMapper's packages reaches the frontends: one registration per package, binding
// the GameObserver signal that carries what the readers found to the builder that makes the
// message. What a late frontend is told of the package is its row in FrontendReplayPolicy.cpp,
// applied by publish(), so a package that is plain state or a plain event is one line here and
// one row there. The packages that need more than that are below the table, each with its reason.

#include "mumeproto/FrontendPublishers.h"

#include "mumeproto/FrontendMessages.h"
#include "mumeproto/FrontendReplayState.h"
#include "mumeproto/FrontendSubscriptions.h"
#include "mumeproto/TradeMessages.h"
#include "mumeproto/gameobserver.h"
#include "mumeproto/mumeclock.h"
#include "mumetext/CharFollowers.h"
#include "mumetext/ItemLines.h"
#include "mumetext/RoomContents.h"
#include "mumetext/WeatherLines.h"

#include <algorithm>
#include <cstdlib>

#include <QDateTime>
#include <QUuid>

namespace mumeproto {

PublisherTarget::~PublisherTarget() = default;

FrontendPublishers::FrontendPublishers(GameObserver &observer,
                                       FrontendHost &host,
                                       PublisherTarget &target,
                                       FrontendReplayState &replay,
                                       const HostTimerFactory &timers)
    : m_observer{observer}
    , m_host{host}
    , m_target{target}
    , m_replay{replay}
{
    // The bleeding ends when MUME has been quiet about it for a while: checked when that time
    // comes (publishCharAffects() sets the timer), as well as at the player's next event.
    m_bleedTimer = timers([this]() {
        m_bleedTimer->stop(); // once
        if (m_charAffects.tick(QDateTime::currentSecsSinceEpoch())) {
            publishCharAffects();
        }
    });
}

FrontendPublishers::~FrontendPublishers() = default;

void FrontendPublishers::start()
{
    registerSessionHandlers();
    registerPublishers();
}

void FrontendPublishers::publishPosition(const HostRoom &room)
{
    m_target.publish(frontend_messages::makeMapPosition(room));
}

std::optional<GmcpMessage> FrontendPublishers::currentPosition() const
{
    if (const std::optional<HostRoom> room = m_host.currentRoom()) {
        return frontend_messages::makeMapPosition(*room);
    }
    return std::nullopt;
}

template<typename Event>
void FrontendPublishers::bindPublisher(Signal2<Event> &signal,
                                       GmcpMessage (*const build)(const Event &))
{
    signal.connect(m_lifetime,
                   [this, build](const Event &event) { m_target.publish(build(event)); });
}

void FrontendPublishers::registerPublishers()
{
    using namespace frontend_messages;
    GameObserver &o = m_observer;

    // Events: something that happened, or MUME's one reply to one command. Not replayed.
    bindPublisher(o.sig2_sentToUserXml, makeXmlElement);
    bindPublisher(o.sig2_weatherLine, makeWeatherEvent);
    bindPublisher(o.sig2_containerEvent, makeContainerEvent);
    bindPublisher(o.sig2_accountReply, makeAccountReply);
    bindPublisher(o.sig2_charImproved, makeCharImproved);
    bindPublisher(o.sig2_charConsider, makeCharConsider);
    bindPublisher(o.sig2_charRefused, makeCharRefused);
    bindPublisher(o.sig2_handRaised, makeRoomHandRaised);
    bindPublisher(o.sig2_commGroup, makeCommGroup);
    bindPublisher(o.sig2_roomSocial, makeRoomSocial);
    bindPublisher(o.sig2_exitLook, makeRoomLook);
    bindPublisher(o.sig2_shopList, makeShopList);
    bindPublisher(o.sig2_shopDeal, makeShopDeal);
    bindPublisher(o.sig2_guildTeacher, makeGuildTeacher);
    bindPublisher(o.sig2_guildPractised, makeGuildPractised);
    bindPublisher(o.sig2_innOffer, makeInnOffer);
    bindPublisher(o.sig2_charTrophies, makeCharTrophies);
    // A text MUME showed through its viewer, which the driving frontend claimed.
    bindPublisher(o.sig2_viewText, makeViewText);

    // State: kept by publish() as the package's row says (whole, merged fields).
    bindPublisher(o.sig2_charBurden, makeCharBurden);
    bindPublisher(o.sig2_charWimpy, makeCharWimpy);
    bindPublisher(o.sig2_charLanguages, makeCharLanguages);
    bindPublisher(o.sig2_roomDoors, makeRoomDoor);
    bindPublisher(o.sig2_charLevel, makeCharLevel);
    bindPublisher(o.sig2_charAbilities, makeCharAbilities);
    bindPublisher(o.sig2_charSkills, makeCharSkills);

    // Hunger and thirst, state: sent whole after each line that changed them.
    o.sig2_charNeedLine.connect(m_lifetime, [this](const CharNeedLine &line) {
        if (m_charNeeds.receive(line)) {
            m_target.publish(makeCharNeeds(m_charNeeds));
        }
    });

    // The packages below do more than build and publish.

    // A combat event, and what it changed of the effects on the player's character, which is
    // state: sent whole after the event that changed it.
    o.sig2_sentToUserCombat.connect(m_lifetime, [this](const CombatEvent &event) {
        m_target.publish(makeCombatEvent(event));
        if (m_charAffects.receiveEvent(event, QDateTime::currentSecsSinceEpoch())) {
            publishCharAffects();
        }
    });

    // The character's figures as the last reply to `stat`, `score` or `info` gave them (Score
    // merged, since `score` restates only the pools), and the effects and wounds they list.
    o.sig2_charStat.connect(m_lifetime, [this](const CharStat &stat) {
        m_target.publish(makeCharStat(stat));
        // `stat`'s list sets the tracked effects right: after the reply it came in.
        // Both, then one message: the wounds come in the same reply.
        const bool affectsChanged = m_charAffects.receiveStat(stat.affects);
        const bool woundsChanged = m_charAffects.receiveWounds(stat.wounds);
        if (affectsChanged || woundsChanged) {
            publishCharAffects();
        }
    });
    o.sig2_charScore.connect(m_lifetime, [this](const CharScore &score) {
        m_target.publish(makeCharScore(score));
        // `info`'s effects list states the wounds as `stat`'s does.
        if (score.effectsKnown && m_charAffects.receiveWounds(score.wounds)) {
            publishCharAffects();
        }
    });

    // The followers, whole at each change. What a frontend that connects later is told is what
    // lasts of it, which is not what is published.
    o.sig2_charFollowers.connect(m_lifetime, [this](const CharFollowers &followers) {
        m_replay.remember(makeCharFollowers(lastingFollowers(followers)));
        m_target.broadcast(makeCharFollowers(followers));
    });

    // MUME's account menu and the account's characters: the login was accepted.
    o.sig2_accountMenu.connect(m_lifetime, [this](const AccountMenu &menu) {
        m_target.rememberAccepted();
        m_target.publish(makeAccountMenu(menu));
    });
    o.sig2_accountChars.connect(m_lifetime, [this](const AccountChars &chars) {
        m_target.rememberAccepted();
        m_target.publish(makeAccountChars(chars));
    });

    // Snapshots built from the map and the item readers (see FrontendServer.h).
    o.sig2_groundChanged.connect(m_lifetime,
                                 [this](const GroundState &ground) { onGroundChanged(ground); });
    o.sig2_roomContents.connect(m_lifetime, [this](const RoomContentsSnapshot &contents) {
        onRoomContents(contents);
    });
    o.sig2_itemBlock.connect(m_lifetime, [this](const ItemBlock &block) { onItemBlock(block); });

    // An item moved: no stable object IDs exist in text replies, so the snapshots of what was
    // carried and what lay in the room must not be replayed.
    o.sig2_itemEvent.connect(m_lifetime, [this](const ItemEvent &event) {
        if (event.action != ItemActionEnum::REFUSED) {
            m_replay.clear(ReplayScopeEnum::ITEMS);
        }
        m_target.publish(makeCharItem(event));
    });
    o.sig2_itemCommand.connect(m_lifetime, [this](const ItemCommandObservation &command) {
        if (command.status == QStringLiteral("pending")
            && command.action != QStringLiteral("equipment")
            && command.action != QStringLiteral("inventory")
            && command.action != QStringLiteral("look")
            && command.action != QStringLiteral("examine")) {
            m_replay.clear(ReplayScopeEnum::ITEMS);
        }
        m_target.publish(makeCharCommand(command));
    });

    // Every second, from MumeClock::slot_tick. Most ticks change nothing a frontend's own clock
    // does not already know; onClockTick() decides.
    o.sig2_tick.connect(m_lifetime, [this](const MumeMoment &moment) {
        onClockTick(moment, QDateTime::currentSecsSinceEpoch());
    });

    // What MUME's own GMCP sent, relayed verbatim under its own name. (The Log reads it too, from
    // the build's own connection: race, hit points, group, who is in the room.)
    o.sig2_sentToUserGmcp.connect(m_lifetime, [this](const GmcpMessage &msg) {
        // Core and MUME.Client are not relayed: the proxy only filters out the MUME.Client
        // messages it knows, and MUME's Core ones come through, so both are dropped here before
        // anything a frontend subscribed to by name could match them.
        if (!FrontendSubscriptions::isRelayable(msg)) {
            return;
        }
        m_target.publish(msg);
    });

    // Terminal output goes to each frontend as its filter has it.
    o.sig2_sentToUserTerminal.connect(m_lifetime, [this](const TerminalOutput &out) {
        m_target.publishTerminal(out);
    });
    // An event. A room's description goes only to the frontends that were spared it.
    o.sig2_terminalHidden.connect(m_lifetime, [this](const TerminalHidden &hidden) {
        m_target.publishTerminalHidden(hidden);
    });
}

void FrontendPublishers::registerSessionHandlers()
{
    GameObserver &o = m_observer;

    o.sig2_connected.connect(m_lifetime, [this]() {
        m_upstreamConnected = true;
        m_loginPrompt = LoginPrompt{};
        // (The build forgets the login held for remembering, and the Log's state, first.)
        // A new game session invalidates everything we cached from the previous one.
        m_replay.clear(ReplayScopeEnum::ACCOUNT);
        m_replay.setInVoid(false);
        m_charAffects.reset();
        m_charNeeds.reset();
        m_target.publishSessionState();
    });

    o.sig2_disconnected.connect(m_lifetime, [this]() {
        m_upstreamConnected = false;
        m_loginPrompt = LoginPrompt{};
        // What was carried and what lay in the room is not known any more; the rest of what
        // MUME said stays until a character leaves the game or a new connection begins.
        m_replay.clear(ReplayScopeEnum::ITEMS);
        // No character is anywhere: the void ends with the connection (the observer forgets it too).
        m_replay.setInVoid(false);
        m_target.publishSessionState();
    });

    o.sig2_gameStateChanged.connect(m_lifetime, [this](const GameStateEnum state) {
        if (state == GameStateEnum::IN_VOID) {
            // Pulled into the void: still the same character in the game; only `game` changes.
            // What MUME says of a room meanwhile is the void's, and is not kept as the room's.
            m_replay.setInVoid(true);
            m_target.publishSessionState();
            return;
        }
        // Back from the void (FIX.463): MUME restates neither the room's people nor its contents,
        // which the frontends forgot in the void, so the room as it was is told again; MUME's
        // answer to the command that brought the character back comes after it and wins.
        const bool fromVoid = m_replay.inVoid();
        m_replay.setInVoid(false);
        if (state != GameStateEnum::PLAYING) {
            // Rented, quit or at the menu: what MUME said of the character, the room and what
            // was carried is not the state of anything now, and must not be replayed to a
            // frontend that connects while MUME waits at its menu. The account's menu and
            // characters stay: they are what MUME's menu shows.
            m_replay.clear(ReplayScopeEnum::GAME);
            // The effects were this character's: the next one to enter starts with none known.
            m_charAffects.reset();
            m_charNeeds.reset();
        } else {
            // A character is in the game: no login prompt stands, and the login was accepted.
            m_loginPrompt = LoginPrompt{};
            m_target.rememberAccepted();
        }
        m_target.publishSessionState();
        if (fromVoid && state == GameStateEnum::PLAYING) {
            m_replay.replayRoom([this](const GmcpMessage &msg) { m_target.broadcast(msg); });
        }
    });

    o.sig2_toggledEchoMode.connect(m_lifetime, [this](const bool echo) {
        m_echo = echo;
        m_target.publishSessionState();
    });

    // State: the login prompt MUME waits at, in MMapper.Session.State's `login`, so that it
    // comes with `game` and `echo` in one message and is replayed with them. Sent at every
    // prompt, the same one again too: that is how a refusal is told.
    o.sig2_loginPrompt.connect(m_lifetime, [this](const LoginPrompt &prompt) {
        m_loginPrompt = prompt;
        m_target.publishSessionState();
    });
}

void FrontendPublishers::publishCharAffects()
{
    m_target.publish(frontend_messages::makeCharAffects(m_charAffects.affects()));
    if (const auto endsAt = m_charAffects.bleedingEndsAt()) {
        const int64_t wait = std::max<int64_t>(*endsAt - QDateTime::currentSecsSinceEpoch(), 0);
        m_bleedTimer->start(static_cast<int>(wait * 1000 + 100));
    } else {
        m_bleedTimer->stop();
    }
}

void FrontendPublishers::onGroundChanged(const GroundState &ground)
{
    // GroundTracker reports at the prompt that ends a room display, after the host has moved the
    // player (the GUI's path machine moves at the prompt before MumeXmlParser emits its elements;
    // the core reports the position at that prompt first), so the current room is the one this
    // ground was seen in.
    const GmcpMessage msg = frontend_messages::makeGroundState(ground, m_host.currentRoom());
    m_replay.hold(msg);
    m_target.broadcast(msg);
}

void FrontendPublishers::onRoomContents(const RoomContentsSnapshot &observed)
{
    RoomContentsSnapshot contents = observed;
    contents.snapshotId = QUuid::createUuid().toString(QUuid::WithoutBraces);
    if (contents.entered) {
        m_replay.forgetContainers();
    }
    // Reported at the prompt that ends a room display, after the host has moved the player (see
    // onGroundChanged), so the current room is the one these objects lie in.
    const GmcpMessage msg = frontend_messages::makeRoomContents(contents, m_host.currentRoom());
    m_replay.hold(msg);
    m_target.broadcast(msg);
}

void FrontendPublishers::onItemBlock(const ItemBlock &observed)
{
    ItemBlock block = observed;
    block.snapshotId = QUuid::createUuid().toString(QUuid::WithoutBraces);
    switch (block.kind) {
    case ItemBlockKindEnum::EQUIPMENT: {
        const GmcpMessage msg = frontend_messages::makeCharEquipment(block);
        if (block.owner == QStringLiteral("you")) {
            m_replay.hold(msg);
        }
        m_target.broadcast(msg);
        break;
    }
    case ItemBlockKindEnum::INVENTORY: {
        const GmcpMessage msg = frontend_messages::makeCharInventory(block);
        if (!block.peek) {
            m_replay.hold(msg);
        }
        m_target.broadcast(msg);
        break;
    }
    case ItemBlockKindEnum::CONTAINER: {
        const GmcpMessage msg = frontend_messages::makeCharContainer(block);
        // Without an isolated query selector the header cannot distinguish identical pouches.
        if (block.target.isEmpty()) {
            m_replay.forgetContainers();
        } else {
            // A closed reply has no location: it replaces the previous open observation for
            // this selector rather than leaving both to be replayed.
            m_replay.holdContainer(block.target, msg);
        }
        m_target.broadcast(msg);
        break;
    }
    }
}

void FrontendPublishers::onClockTick(const MumeMoment &moment, const int64_t nowSecs)
{
    const MumeClockPrecisionEnum precision = (m_clock != nullptr) ? m_clock->getPrecision(nowSecs)
                                                                  : MumeClockPrecisionEnum::UNSET;

    // MUME minutes since its epoch; one passes every real second, so a frontend that was told
    // the time `nowSecs - m_timeStateSentAt` seconds ago believes it is `expected` now.
    const int64_t minutes = moment.toSeconds();
    const int64_t expected = m_timeStateMinutes + (nowSecs - m_timeStateSentAt);
    const bool setAgain = std::llabs(minutes - expected) > 1;
    const bool changed = moment.hour != m_timeStateHour
                         || static_cast<int>(precision) != m_timeStatePrecision;
    if (m_replay.has(GmcpMessageTypeEnum::MMAPPER_TIME_STATE) && !setAgain && !changed) {
        return;
    }

    const GmcpMessage msg = frontend_messages::makeTimeState(moment, precision);
    m_replay.hold(msg);
    m_timeStateMinutes = minutes;
    m_timeStateSentAt = nowSecs;
    m_timeStateHour = moment.hour;
    m_timeStatePrecision = static_cast<int>(precision);
    m_target.broadcast(msg);
}

} // namespace mumeproto
