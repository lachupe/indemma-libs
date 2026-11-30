#pragma once
// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 The MMapper Authors

#include "../global/macros.h"
#include "../map/roomid.h"
#include "mumeproto/FrontendMessages.h"
#include "mumeproto/GmcpMessage.h"
#include "mumeproto/RoomPosition.h"
#include "mumeproto/SendToUserSourceEnum.h"
#include "mumeproto/gameobserver.h"
#include "mumeproto/mumeclock.h"
#include "mumeproto/mumemoment.h"
#include "mumetext/AccountLines.h"
#include "mumetext/CharAffects.h"
#include "mumetext/CharConsider.h"
#include "mumetext/CharFollowers.h"
#include "mumetext/CharLines.h"
#include "mumetext/CharNeeds.h"
#include "mumetext/CharRefused.h"
#include "mumetext/CombatLines.h"
#include "mumetext/CommGroup.h"
#include "mumetext/ContainerLines.h"
#include "mumetext/ExitLooks.h"
#include "mumetext/GameStateLines.h"
#include "mumetext/ItemLines.h"
#include "mumetext/LoginLines.h"
#include "mumetext/RoomContents.h"
#include "mumetext/RoomDoors.h"
#include "mumetext/RoomSocial.h"
#include "mumetext/WeatherLines.h"
#include "mumetext/XmlElement.h"

#include <optional>
#include <string_view>

#include <QString>

/// Builders for the MMapper.* GMCP packages published to frontend clients. Those both MMapper
/// builds share as they are (the Account, Char and Xml builders) are declared in mumeproto's
/// FrontendMessages.h, included above.
///
/// These packages are MMapper's own; they are never sent upstream to MUME. Each one is
/// shaped so that MUME could plausibly define an equivalent one day, per the frontend
/// protocol design rule: describe the fact, not the implementation.
namespace frontend_messages {

/// Stable protocol-level name for the producer of a chunk of terminal text, so that a
/// client can distinguish game output from MMapper's own injected messages.
NODISCARD std::string_view toProtocolString(SendToUserSourceEnum source);

/// What one frontend asked to be spared in its MMapper.Terminal.Output, with
/// MMapper.Terminal.Filter. Kept per connection, nothing set to begin with, and of no effect on
/// MMapper's own client or a telnet client: those are sent every chunk whole.
struct NODISCARD TerminalFilter final
{
    /// The description paragraph of a room display. The name, the exits, who and what is there
    /// and everything else stay.
    bool roomDescriptions = false;
};

/// Reads an MMapper.Terminal.Filter payload onto `filter`: an object whose known keys
/// (`roomDescriptions`) are booleans; keys it does not have are left as they are, and keys not
/// known are ignored. False, with `filter` untouched, for anything else.
NODISCARD bool applyTerminalFilter(const GmcpMessage &msg, TerminalFilter &filter);

/// MMapper.Terminal.Filter -- the filter as it stands, sent back to the frontend that set it:
/// `roomDescriptions`.
NODISCARD GmcpMessage makeTerminalFilter(const TerminalFilter &filter);

/// "room.description", "char.level".
NODISCARD std::string_view toProtocolString(TerminalHiddenEnum kind);

/// MMapper.Terminal.Hidden -- something kept out of the terminal: `kind`, `text` (the hidden
/// text itself, colour removed) and, for a room's description, `roomId` when MMapper knew it. An
/// event, not replayed. The quiet command's is built by CommandRunner (makeQuietHidden()).
NODISCARD GmcpMessage makeTerminalHidden(const TerminalHidden &hidden);

/// Whether a frontend with `filter` is told of `hidden`: a room's description only if it was
/// spared it, since the others were sent the text itself; anything else always.
NODISCARD bool wantsTerminalHidden(const TerminalHidden &hidden, const TerminalFilter &filter);

/// MMapper.Terminal.Output for a frontend with `filter`: the chunk without the parts the filter
/// spares it. Nullopt when nothing is left of the chunk but its line end and colour, which
/// would otherwise stand as an empty line where the description was. Without such parts, or
/// with the filter off, it is the message makeTerminalOutput() below gives, byte for byte.
NODISCARD std::optional<GmcpMessage> makeTerminalOutput(const TerminalOutput &out,
                                                        const TerminalFilter &filter);

/// MMapper.Terminal.Output — one chunk of downstream terminal text.
///
/// The text is exactly what a telnet client would have received, ANSI escapes included
/// and telnet framing excluded. A chunk is not necessarily a whole line: when goAhead is
/// true the chunk ends at a telnet GO-AHEAD and is a prompt rather than a finished line.
NODISCARD GmcpMessage makeTerminalOutput(SendToUserSourceEnum source,
                                         const QString &text,
                                         bool goAhead);

/// MMapper.Session.State — MMapper's own connection state, distinct from character state.
///
/// `role` is "driving" for the frontend that owns MMapper's single downstream session and
/// may therefore send input, and "observing" for one watching a session another client
/// owns. It is per-connection: two frontends attached at once see different values.
///
/// `game` says whether a character is in the game: "playing", "rented" (rent or camp rent),
/// "quit", "menu" (MUME's account menu or login prompt, no rent or quit seen before it), "void"
/// (idle, pulled into the void: still in the game, out of its room, until the next command) or
/// "unknown" (nothing seen yet, or MUME not connected). MUME goes back to its menu after a rent
/// or a quit with the connection open, so `upstream` alone cannot say the character has gone.
///
/// `trade` is the version of the trade operations MMapper.Trade.Request runs (CommandRunner),
/// 1 today, and `quiet` the version of the quiet command, MMapper.Input.Quiet, 1 as well: a
/// frontend that finds no `quiet` is talking to an MMapper without it. `hidden` is the version
/// of MMapper.Terminal.Filter and MMapper.Terminal.Hidden, 1 too. `viewer` is MUME's
/// `change viewer` setting as far as MMapper knows it: "external", "simple", "off" or "unknown"
/// (CommandRunner::viewerState()).
///
/// `log` is the version of the prioritised Log, MMapper.Log (spec section 37), 1 today.
///
/// `packages` lists, by name without the "MMapper." prefix, the packages and package fields
/// this MMapper sends that a client can stop parsing MUME text for: "Account.Reply.prompt" (the
/// `Account> ` prompt as a reply of kind "prompt"), "Char.Affects" (the
/// timed states), "Char.Consider" (the verdict on `consider`), "Char.Needs",
/// "Char.Refused", "Comm.Group" (the group channel), "Room.Social" (socials and emotes), "Xml.Element.verb" (the movers' verb). A client treats a missing list as an old
/// MMapper.
///
/// `login` is there only while MUME waits at a login prompt (LoginLinesTracker): `kind` "name"
/// or "password", `text` (the prompt as MUME printed it), `serial` (one more for every prompt
/// MUME prints, to tell a prompt printed again from the state sent again) and, when MUME asks
/// again, `refused` {`reason` "wrong-password", "no-such-name" or "illegal-name", `text` MUME's
/// words}. It never holds what the player answered.
///
/// `rememberedAccount` is the account MMapper logs in to by itself (its auto-login, held in
/// memory for this run), or null when it remembers none; never the pass phrase
/// (MMapper.Session.RememberLogin, LoginMemory).
NODISCARD GmcpMessage makeSessionState(bool upstreamConnected,
                                       bool echo,
                                       bool driving,
                                       GameStateEnum game = GameStateEnum::UNKNOWN,
                                       const QString &viewer = QStringLiteral("unknown"),
                                       const LoginPrompt &login = LoginPrompt{},
                                       const QString &rememberedAccount = QString{});

/// MMapper.Session.Error — a protocol error reported to one frontend.
///
/// Reported in preference to closing the connection, so that a misbehaving client can be
/// debugged rather than merely disconnected.
NODISCARD GmcpMessage makeError(const QString &code, const QString &message);

/// MMapper.Map.Position -- where MUME says the player is, at the end of each room display.
///
/// MMapper keeps no map: nothing here comes from one, and the position is not tracked between
/// MUME's reports. `serverId` is MUME's own room id from GMCP Room.Info, omitted when MUME gave
/// none (GMCP off, a dark or blind display). `name`, `area` and `terrain` are as Room.Info or the
/// room display gave them, empty (terrain "UNDEFINED") when neither did. `exits` has one entry
/// per exit Room.Info listed, keyed by the side's letter (n e s w u d): `serverId` of the room it
/// leads to where MUME said, and `hidden` true for an exit MUME flags hidden.
/// `sync`: the built-in core's position sync (FrontendSync), where it runs; absent otherwise.
NODISCARD GmcpMessage makeMapPosition(const RoomPosition &position,
                                      const std::optional<QJsonObject> &sync = std::nullopt);

/// MMapper.Time.State -- the game clock as MMapper knows it.
///
/// MUME publishes no clock over GMCP: it announces the sun's changes (Event.Sun) and the
/// moon's (Event.Moon), and the rest is MMapper's MumeClock, synchronised from the `time`
/// command, MSSP and those events. A renderer needs more than the four phases -- where the
/// sun stands between dawn and dusk, how bright the moon is -- so the whole moment goes out.
///
/// `month` and `day` count from 1. `precision` is MMapper's own confidence: "unset" and
/// "day" mean the hour is only a guess and should not move a sun, "hour" and "minute" that
/// it can. The moon is MMapper's model of it; MUME itself sends no phase. `weekday` is
/// MMapper's computation, which MUME's own calendar help does not agree with.
///
/// Published when the hour changes, when the precision changes and when the clock is set
/// again, so a frontend runs its own clock in between at `secondsPerHour`.
NODISCARD GmcpMessage makeTimeState(const MumeMoment &moment, MumeClockPrecisionEnum precision);

/// MMapper.Weather.Event -- one of MUME's weather or terrain lines, read.
///
/// GMCP gives the sky's state as the prompt's symbols (Char.Vitals) and the sun, the moon and
/// the Darkness as Event.*; the rest of what MUME says about the weather is prose, which
/// WeatherLines reads. `kind` is lightning (seen), thunder (heard), fog, storm, snow, frost,
/// ice, darkness or unknown. Only the fields a kind uses are sent: `level` (the state, or the
/// state a change is heading for when `changing` is true; "none" for lightning that stopped),
/// `direction` for fog drifting in and for a storm seen or heard elsewhere, `precipitation`
/// for a storm, and `magic` for weather someone changed with a spell. `text` is always the
/// line itself. An event, so it is not replayed.
NODISCARD GmcpMessage makeWeatherEvent(const WeatherLine &line);

/// MMapper.Weather.Ground -- snow lying, frost and ice where the body stands.
///
/// Complete at the prompt that ends each room display, so `room` is {`serverId`} of the room
/// MMapper.Map.Position has just named, and is omitted when MUME gave no id. `snow` is none, some, lot or deep; `frost` none,
/// slight, frosty, very or frozen; `ice` none, film, some, thick or frozen; each is "unknown"
/// when the display could not say (dense fog, darkness). `entered` is true for a room display
/// and false for a change of the ground where the character stands. State, so the latest is
/// replayed to a frontend that subscribes later.
NODISCARD GmcpMessage makeGroundState(const GroundState &state, ServerRoomId room);

/// MMapper.Room.Contents -- the objects lying in the room where the body stands.
///
/// MUME has no GMCP package for what lies in a room; its room display lists it after the
/// description, mixed with the people there. MMapper takes those lines and leaves out the ones
/// Room.Chars names as people. Complete at the prompt that ends each room display, so
/// `serverId` names the room the latest MMapper.Map.Position did; it is omitted when MUME
/// gave none. Each object has its `index` in MUME's list (the order "2.chest" counts
/// in), the `line`, the `name` of an <object> element in it or null, `count`, whether MMapper
/// takes it for a `container`, and for a container its `keyword` and `target`, the word a
/// command should use for it now. `state` says what replies have shown of it: `open`,
/// `locked`, `pickproof` and `empty` are true or false, or null while unknown, and `known` is
/// when the latest evidence arrived, in Unix seconds, 0 for none. `seen` is false when the
/// display could not show the room; `entered` is false when this was sent again because a
/// container's state changed. State, so the latest is replayed to a frontend that subscribes.
NODISCARD GmcpMessage makeRoomContents(const RoomContentsSnapshot &contents, ServerRoomId room);

/// MMapper.Room.Container -- one reply to a container command, paired with the command.
///
/// `target` is what the player named ("chest", "2.chest"), `action` one of open, close,
/// unlock, lock, pick, look, get or put, and `result` what the reply said: opened, closed,
/// already-open, already-closed, locked, unlocked, no-key, key-broke, picking, picked,
/// pick-failed, pick-stopped, pickproof, empty, contents, not-found or cannot. `items` lists
/// what a look showed inside, or what was taken out or put in, each with a `name`, a `count`
/// and MUME's own `text`; it is omitted when there are none. `index` is the object in
/// MMapper.Room.Contents the command reached, omitted when that could not be told. `text` is
/// the reply itself. An event, so it is not replayed.
NODISCARD GmcpMessage makeContainerEvent(const ContainerEvent &event);

/// MMapper.Room.HandRaised -- a player in the room raised a hand to be grouped (MUME's `raise`
/// social): `name` as the line gives it, `keyword` (the word `group` takes) and `text`. An event:
/// not replayed. See HandRaised.
NODISCARD GmcpMessage makeRoomHandRaised(const HandRaised &hand);

/// MMapper.Comm.Group -- a message on the group's channel, from the `<tell>` lines "X tells the
/// group '...'" and "You tell the group '...'": `speaker` as MUME wrote it ("you" for the player),
/// `text` (what was said) and `line` (the whole line). An event: not replayed. See CommGroup.
NODISCARD GmcpMessage makeCommGroup(const CommGroup &group);

/// MMapper.Room.Social -- a social or emote someone in the room did, from the lines MUME marks
/// <social>: `actor` as MUME wrote it, `social` (the command's name), `form` (alone, other, you,
/// self), `text` (the line) and `target` where there is one ("you" for the player, the actor's
/// own name for a social at themself). The player's own socials are not told. An event: not
/// replayed. See RoomSocial.
NODISCARD GmcpMessage makeRoomSocial(const RoomSocial &social);

/// MMapper.Room.Door -- the doors of the room the character stands in, as MUME told the player
/// on this visit: `doors`, each {`dir` (one letter; left out when not known), `name` (the
/// door's keyword; left out when MUME has not shown it), `state` (open, closed, locked, iced,
/// blocked, broken, molten, unknown), `since` (unix seconds of the state's last change)}, and
/// `room`, MUME's id of the room, left out when it gave none. Never from MMapper's map. State:
/// whole at each change, replayed as last sent, and empty again in another room. See
/// RoomDoorTracker.
NODISCARD GmcpMessage makeRoomDoor(const RoomDoors &doors);

/// MMapper.Room.Look -- MUME's answer to a look at a side, paired with the look whichever client
/// sent it: `room` (MUME's id of the room it was sent in; left out when Room.Info gave none),
/// `dir` (north, east, south, west, up, down), `command` (the line as sent), `kind`
/// (description, nothing, door, dark, no-exit, empty, other), `text` (the answer, its lines
/// joined with "\n", MUME's own asynchronous lines left out), `lines`, `door` {`name`, `state`
/// (open, closed, broken)} when the answer named one, `uncertain` and `reasons` (extra-prompt,
/// fight, room-display, moved, empty, other, lost), `dropped` (the lines left out of `text`) and
/// `raw` (every line from the look to the prompt that closed it). An event: not replayed. Sent
/// to every subscriber of MMapper.Room, driving or observing. See ExitLookTracker.
NODISCARD GmcpMessage makeRoomLook(const ExitLook &look);

/// MMapper.Log.Line -- one line of MUME's that the prioritised Log shows (spec section 37):
/// `seq` (one more for every line classified since MMapper started), `text` (as the terminal had
/// it, ANSI kept; a message over several lines joined by "\n"), `plain` (colour removed,
/// trimmed), `priority` 1 to 10, `route` "log" or "screen", `tags` (what MMapper's readers made
/// of it: "comm", "comm.gtell", ...), `about` ("you", "group" or "other") and `rule` (the id of
/// the rule that ranked it, or null for a line no rule knows). An event, batched per prompt
/// window; never sent for priority 0. See ImportantLog.
NODISCARD GmcpMessage makeLogLine(int64_t seq,
                                  const QString &text,
                                  const QString &plain,
                                  int priority,
                                  const QString &route,
                                  const QStringList &tags,
                                  const QString &about,
                                  const QString &ruleId);

/// MMapper.Log.Rules -- the rules as they stand: `version`, `user` (the user's rules in full,
/// as the driving frontend sent them this run), `disabled` (default rules switched off), `defaults` (how
/// many default rules there are) and `inactive` ({`id`, `reason`} of rules loaded but never
/// matched, such as a `when` MMapper does not know: "when.swimming"). State: replayed on subscribe
/// and sent again after every change. The payload is LogRuleSet::toRulesJson().
NODISCARD GmcpMessage makeLogRules(const QJsonObject &rules);

/// MMapper.Log.RuleSaved -- the answer to MMapper.Log.SetRule or .DeleteRule, to the frontend
/// that sent it: `requestId` (echoed), `ok`, `id` (the rule's), and `samplePriority` (what the
/// request's `sample` line ranks now) when it gave one; when not ok, `error` ("invalid-rule" or
/// "read-only") and `message`.
NODISCARD GmcpMessage makeLogRuleSaved(const QString &requestId,
                                       bool ok,
                                       const QString &id,
                                       const QString &error,
                                       const QString &message,
                                       std::optional<int> samplePriority);

/// MMapper.Log.Explained -- the answer to MMapper.Log.Explain: `text` (as asked), `template`
/// (the template MMapper suggests for it), `tags` and `names` (as the readers had them; empty
/// for a line older than the last 1000), `priority`, `route` and `rule` (the id of the rule that
/// ranked it, or null).
NODISCARD GmcpMessage makeLogExplained(const QString &text,
                                       const QString &templateText,
                                       const QStringList &tags,
                                       const QStringList &names,
                                       int priority,
                                       const QString &route,
                                       const QString &ruleId);

} // namespace frontend_messages
