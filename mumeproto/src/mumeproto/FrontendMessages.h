#pragma once
// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 The MMapper Authors

#include "global/macros.h"
#include "mumeproto/GmcpMessage.h"
#include "mumeproto/Host.h"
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
#include "mumetext/RoomEvents.h"
#include "mumetext/RoomSocial.h"
#include "mumetext/TrackLines.h"
#include "mumetext/WeatherLines.h"
#include "mumetext/WhoisLines.h"
#include "mumetext/XmlElement.h"

#include <cstdint>
#include <optional>
#include <string_view>
#include <vector>

#include <QJsonObject>
#include <QString>
#include <QStringList>

/// Builders for the MMapper.* GMCP packages published to frontend clients, one copy for both MMapper
/// builds (FrontendMessagesAccount.cpp, -Char, -Room, -Session, -Time, -Xml). What differs between
/// the builds -- the room the player stands in, the loaded map -- they read from the host
/// (mumeproto/Host.h): a field is sent when the host knows it.
///
/// These packages are MMapper's own; they are never sent upstream to MUME. Each one is
/// shaped so that MUME could plausibly define an equivalent one day, per the frontend
/// protocol design rule: describe the fact, not the implementation.
namespace frontend_messages {

NODISCARD GmcpMessage makeCharCommand(const ItemCommandObservation &command);

/// MMapper.Xml.Element -- one element from MUME's XML mode, once it closed.
///
/// MUME marks up its output with tags this parser otherwise strips before anything sees
/// them, and several of them carry facts GMCP has no package for at all: hit, damage, miss
/// and avoid_damage bracket each blow, character/player/enemy/familiar name the people in
/// it, and object marks what is lying in the room.
///
/// `tag` is the name as MUME spelled it, so an element this build does not recognise is
/// still identifiable; `category` is the classification, and is "unknown" for those. Nested
/// elements are inside `children` rather than reported separately, so a blow arrives
/// together with its participants. `text` is what MUME would have shown, children included.
NODISCARD GmcpMessage makeXmlElement(const XmlElement &element);

/// MMapper.Combat.Event -- one event in a fight, read off a line of MUME's text.
///
/// GMCP carries the state of a fight -- Char.Vitals names the opponent, Room.Chars says who
/// fights whom -- but none of its events, which are read off MUME's prose here. The XML
/// elements that bracket a blow still go out as MMapper.Xml.Element (above), but it is this
/// package that says where the blow landed. `kind` is blow, flee, refused, bash, backstab,
/// condition, death, cast or self. People are named as MUME wrote
/// them, "you" for the player, with group labels removed. Only the fields a kind uses are
/// sent: a blow has `outcome` (hit, parry, dodge, miss), `verb`, and for a hit `part`,
/// `quality`, `severity` and `effect`; flee, cast and self have a `phase`; cast also carries
/// `quality` ("sun" when casting or breaking under the sun, or a speed word like "quick");
/// flee's direction, a condition, and a spell's uttered words are in `detail`. `text` is the line itself.
NODISCARD GmcpMessage makeCombatEvent(const CombatEvent &event);

/// MMapper.Char.Equipment -- what someone wears and wields, from "You are using:" or
/// "<someone> is using:".
///
/// MUME has no GMCP package for items; its listings are text, read by ItemBlockTracker. `owner`
/// is "you" for the player's own, which is state and replayed, and otherwise the person as MUME
/// named them, group label taken off, which is an event (a look at someone). Each of `items` has
/// the `slot` id its label maps to (see equipmentSlot), the `label` in MUME's words, the `name`,
/// `count`, `condition` (null when none is given) and `flags` of the item, `twoHanded` when it is
/// wielded in both hands, and the line as `text`. Repeated slots keep MUME's order.
NODISCARD GmcpMessage makeCharEquipment(const ItemBlock &block);

/// MMapper.Char.Inventory -- what someone carries, from "You are carrying:".
///
/// Items as in MMapper.Char.Equipment, without slot and label. `owner` is "you", and `peek` is
/// false, for the player's own inventory, which is state and replayed. A thief's "You attempt to
/// peek at the inventory:" gives `peek` true and the owner of the equipment shown just before it
/// in the same reply, or null; that is an event.
NODISCARD GmcpMessage makeCharInventory(const ItemBlock &block);

/// MMapper.Char.Container -- what is in one container, from "<keyword> (used|carried|here) :".
///
/// `keyword` is MUME's own first keyword for it, `where` is used (worn), carried or here (in the
/// room), or null when the reply did not say, and `closed` is true for a look answered "It is
/// closed.", which has no items. State per container; the server keeps the last few.
NODISCARD GmcpMessage makeCharContainer(const ItemBlock &block);

/// MMapper.Char.Item -- one line that changed, or refused to change, what the player wears or
/// carries.
///
/// `action` is wear, remove, wield, hold, light, get, put, drop, give, receive or refused, and
/// `text` the line. The rest is sent only when the line says it: `item` as MUME named it,
/// `container` it came out of or went into, `place` on the body in MUME's words and its `slot`
/// id, the `other` person given to or received from, and for refused the `reason`: slot-taken,
/// hands-full, two-hands, too-many, too-heavy, cursed, wont-fit, not-carried, not-worn or
/// cannot. An event, so it is not replayed.
NODISCARD GmcpMessage makeCharItem(const ItemEvent &event);

/// MMapper.Char.Stat -- MUME's reply to `stat`.
///
/// Numbers are JSON numbers, and a figure the reply did not state is left out: `ob`, `db`,
/// `pb`, `armour` (percent; 0 for "Armour: none."), `wimpy`, `neededXp`, `neededTp` (both
/// absent at the highest level), `gold`, and `wp` in old wordings. `mood` and `alert` are
/// MUME's words, lowercase; `condition` lists "hungry", "thirsty", "drunk" when the line says
/// any. `affects` and `wounds` are always sent: the names after "Affected by:" and the wounds
/// among them ("a light wound at the head (clean)"), empty when the reply listed none. `text` is
/// the reply. State: replayed to a frontend that connects later.
NODISCARD GmcpMessage makeCharStat(const CharStat &stat);

/// MMapper.Char.Score -- MUME's reply to `score` (`reply` "score": the pools only) or to `info`
/// (`reply` "info": the whole sheet).
///
/// Every figure is left out unless the reply stated it: `abilities` (an object of `str`, `int`,
/// `wis`, `dex`, `con`, `wil`, `per`), `ob`, `db`, `pb`, `armour` (0 for "You are not wearing
/// any armour."), `hp`, `maxhp`, `mana`, `maxmana`, `mp`, `maxmp`, `mood`, `wimpy` (0 for "You
/// will fight to the death."), `xp`, `tp`, `renown` (the line less its "(N wp)") and `wp`,
/// `neededXp`, `neededTp`, `gold`, `silver`, `copper`, `language`, and `swim` and `climb` as
/// MUME's sentences. From the head of the sheet, each likewise only when stated: `sex`, `race`,
/// `age` (an object of `years`, `months` and, in older sheets, `days`), `played` and `session`
/// (MUME's words: "4 hours", "10 mins"), `name`, `title` (the rank less the name: "the Man
/// Adventurer") and `level`, `height` and `weight` (MUME's words: "five feet nine", "eleven
/// stone and eleven pounds"), `perception` (an object of `vision`, `hearing`, `smell`),
/// `alertness`, `alignment` (the sentence), `welcome` (an array of places) and `war` ("You are
/// not known for any acts of war.", which is in `renown` as well). `effects` and `wounds` are
/// sent when the sheet was complete: empty when it had no effects list. State: the fields are
/// merged for a frontend that connects later, so a one-line `score` updates the pools of the
/// last sheet rather than replacing it.
NODISCARD GmcpMessage makeCharScore(const CharScore &score);

/// MMapper.Char.Burden -- "Your equipment weighs one hundred fourteen pounds. Heavy, but we will
/// manage..." from `info`: `pounds` as a number (0 for "nothing"), `word` MUME's comment when
/// there is one, and `text` the line. State: replayed.
NODISCARD GmcpMessage makeCharBurden(const CharBurden &burden);

/// MMapper.Char.Level -- the reply to CHAR_LEVEL_REQUEST (`info MMXP %l %x %X %t %T`), which a
/// frontend sends itself: `level`, `xp`, `neededXp` (experience still needed for the next
/// level), `tp` and `neededTp` (travel points still needed; a character levels only when both
/// are met), and `text` the line as MUME sent it. A figure MUME did not print as a number is
/// left out. The line is not shown in the terminal. State: replayed as last sent.
NODISCARD GmcpMessage makeCharLevel(const CharLevel &level);

/// MMapper.Char.Abilities -- the reply to a CHAR_ABILITIES_*_REQUEST (`info MMAB unmodified
/// %b`, `... unaffected %G`, `... reference %B`), which a frontend sends itself: one key, the
/// set, holding `str`, `int`, `wis`, `dex`, `con`, `wil` and `per`, e.g.
/// {"unmodified":{"str":18,...}}. The line is not shown in the terminal. State: each set as
/// last sent, merged.
NODISCARD GmcpMessage makeCharAbilities(const CharAbilitySet &set);

/// MMapper.Char.Wimpy -- the hit points below which the character flees, as MUME last stated
/// them: `{"wimpy": 120}`, 0 for none. From the reply to `change wimpy` ("Wimpy set to: 120"),
/// and again after each `stat` and `info` that states it. State: replayed as last sent.
NODISCARD GmcpMessage makeCharWimpy(const CharWimpy &wimpy);

/// MMapper.Char.Improved -- an event: a skill improved by use, {skill: the skill MUME named, or null for "Yes!
/// You're beginning to get the idea." (the one just used), text}.
NODISCARD GmcpMessage makeCharImproved(const CharImproved &improved);

/// MMapper.Char.Languages -- the reply to a bare `change language`: {languages: [{name,
/// knowledge, speaking}], speaking: the name of the one spoken, or null}.
NODISCARD GmcpMessage makeCharLanguages(const CharLanguages &languages);

/// MMapper.Char.Affects -- the lasting effects on the player's character, whole, at each
/// change: `{"affects": [{"name": "armour", "since": 1790842000, "refreshed": 1790842600,
/// "source": "line"}, {"name": "noquit", "source": "stat"}]}`. `since` and `refreshed` are unix
/// seconds and left out when not known; `source` is "line" when one of MUME's lines told of the
/// effect, "stat" when only `stat`'s list did. State: replayed as last sent. See
/// CharAffectsTracker.
///
/// Two kinds of entry have rules of their own:
/// - `{"name": "bleeding", "since": ..., "refreshed": ..., "source": "line"}`: the player is
///   bleeding. On at the player's first bleed line ("You bleed from open wounds.", "You wish
///   that your wounds would stop BLEEDING so much!", "You really wish that your wounds wouldn't
///   BLEED so much!", "You bleed from your many wounds."), `refreshed` renewed by each one. It
///   goes when a line says the player's wound is bound up, securely bound or successfully bound
///   ("poorly bound" leaves it on), or when a `stat` or `info` lists no wound, or only bound
///   ones. MUME never says the bleeding stopped, and MMapper does not end it by time (FEAT.423
///   decision 5): the game takes it as stopped when `refreshed` (else `since`) is 90 seconds old
///   (the spec's "the effects on the character").
/// - one `{"name": "wound", "source": "stat", "severity": "deep", "location": "left foot",
///   "state": "poorly bound", "dirty": false, "bandaged": true}` per wound, from `stat`'s (or
///   `info`'s) "- a deep wound at the left foot (poorly bound)". `severity` is light, deep,
///   serious, critical or grievous; `location` is without "the"; `state` is MUME's word --
///   clean, dirty, poorly bound, bound up, securely bound -- "bound" after a line that said it
///   was bound but not how well, or "" when MUME gave none; `dirty` is state == "dirty";
///   `bandaged` is true for the bound states. Each `stat` (and `info` with its effects list)
///   replaces the wounds. A line binding or cleaning the player's wound updates the one it can
///   tell (the only one it fits, else the most severe, unbound ones first for a bind), which
///   then has `source` "line" and `refreshed`; a line never adds a wound `stat` did not list.
NODISCARD GmcpMessage makeCharAffects(const std::vector<CharAffect> &affects);

/// MMapper.Char.Followers -- the creatures that follow the player's character and take its
/// orders, whole, at each change: `{"followers": [{"name": "a mother eagle", "label": "one",
/// "kind": "charmie", "here": true, "state": "following", "since": 1790842000, "lastOrder":
/// "assist", "lastRefused": "ride donk"}], "reply": {"order": "assist", "who": "followers",
/// "result": "failed", "failed": ["a mother eagle"]}}`. `kind` is charmie, mount, summoned or
/// unknown; `state` following, refusing, lost, left or dead, the last two sent once and the
/// follower in no message after; `label` is "" when none is known; `since` (unix seconds),
/// `lastOrder` and `lastRefused` are left out when not known. `reply` is there only in the
/// message an `order`'s answer caused: `result` ok, failed, none-here, syntax or asleep.
/// With them, the other side of following: `"following": "Grayelf"` (whom the character
/// follows; left out when nobody), `"leader": {"name": "Grayelf", "you": false}` or `{"you":
/// true}` when the character follows nobody and a player or a bound follower follows it (left
/// out when nobody is known to lead), `"players": ["Budach"]` (the players that follow the
/// character; always there) and `"protect": {"protecting": ["Kazadoe"]}` (whom the character
/// said it will try to protect; left out until a line stated it), `"groupLeader": {"grouped":
/// true, "name": "Zalasta", "you": false}` (who leads the character's group by MUME's group
/// sentences: `{"grouped": true, "you": true}` when the character leads, `{"grouped": false,
/// "you": false}` after it left the group or the group was disbanded; left out until a group
/// sentence was read). State:
/// replayed as lastingFollowers() of the last sent -- without `reply` and without those that
/// left or died. See CharFollowersTracker.
NODISCARD GmcpMessage makeCharFollowers(const CharFollowers &followers);

/// MMapper.Char.Consider -- MUME's verdict on `consider <character>`: `verdict` (a stable code,
/// easiest first: pushover, trivial, easy, fairly-easy, even, some-luck, lot-of-luck,
/// great-equipment, deadly, mad, hopeless), `grade` (0-based place on that ladder), `text` (the
/// line) and, where the command was seen, `target` (what the player typed after `consider`). An
/// event: not replayed. See CharConsider.
NODISCARD GmcpMessage makeCharConsider(const CharConsider &consider);
NODISCARD GmcpMessage makeCharTrack(const TrackEvent &track);
NODISCARD GmcpMessage makeCharWhois(const CharWhois &whois);

/// MMapper.Char.Needs -- the character's hunger and thirst as MUME's lines last said them:
/// `hungry` and `thirsty`, each a boolean, left out until a line spoke of it ("You begin to feel
/// hungry." on; "You eat ...", "You are full." off; the same for thirst). Whole at each change,
/// replayed as last sent, forgotten when the character leaves the game. See CharNeedsTracker.
NODISCARD GmcpMessage makeCharNeeds(const CharNeedsTracker &needs);

/// MMapper.Char.Refused -- a command MUME refused, read off its sentence: `text` (the line),
/// `reason` (a stable code: already, fighting, not-fighting, position, slept, self, queued, busy,
/// no-target, no-space, afraid, silenced, no-skill, no-item, noride, no-control, unwilling,
/// riding, guarded, door-moving, door-iced, door-blocked, door-locked, dark, water, not-here,
/// unknown), and where the line or the command says them `action` (the frontend's action: move,
/// flee, bash, cast, open ...), `target` (who or what the line names) and `dir` (the side of a
/// move or a door, one letter). An event: not replayed. The refusals that are already
/// MMapper.Combat.Event `refused`, MMapper.Char.Followers `reply`, MMapper.Guild.Practised or
/// MMapper.Room.Container are not sent again here, except a ride refused. See CharRefused.
NODISCARD GmcpMessage makeCharRefused(const CharRefused &refused);

/// MMapper.Account.Menu -- MUME's account menu: `commands`, each {`name` (the command word,
/// lowercase), `usage` ("Play <name>"), `help`}, in the menu's order, and `sorts`, the sort
/// orders `list` takes where the menu names them. State: replayed as last sent, and kept when
/// the game state changes (it is what MUME's menu offers while no character plays).
NODISCARD GmcpMessage makeAccountMenu(const AccountMenu &menu);

/// MMapper.Account.Chars -- MUME's reply to `list [<sort>]`: `account` and `chars`, each
/// {`name`, `race`, `lvl`, `class`, `level`, `logon`, `playing`, `area`, `rent`, `delete`}, in
/// the reply's order. The host column is never sent. An empty column is left out. State:
/// replayed as last sent, and kept when the game state changes.
NODISCARD GmcpMessage makeAccountChars(const AccountChars &chars);

/// MMapper.Account.Reply -- a one-line answer of the menu: `kind` "wait" (`seconds` before the
/// character may log in), "unknown" (`command` MUME did not know) or "prompt" (MUME's `Account> `
/// prompt: it waits for an account command; `text` is "Account>"), and `text`. Event.
NODISCARD GmcpMessage makeAccountReply(const AccountReply &reply);

/// MMapper.Question.State -- a question MUME waits at with its answers listed ("Are you sure you
/// want to leave retirement? [yes/no]"): `open`, `id` and, while it is open, `text` (the question
/// without the choices) and `choices` (as MUME wrote them). The next line sent is the answer, so
/// any line closes it: the same `id` with `open` false. A new question has a new `id`. State:
/// replayed as last sent, and kept when the game state changes. See QuestionTracker.
NODISCARD GmcpMessage makeQuestionState(const QuestionState &state);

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
    /// The lines of a typed `stat`'s reply (TerminalOutput::stat). MMapper.Char.Stat still comes.
    bool stat = false;
};

/// Reads an MMapper.Terminal.Filter payload onto `filter`: an object whose known keys
/// (`roomDescriptions`, `stat`) are booleans; keys it does not have are left as they are, and keys not
/// known are ignored. False, with `filter` untouched, for anything else.
NODISCARD bool applyTerminalFilter(const GmcpMessage &msg, TerminalFilter &filter);

/// MMapper.Terminal.Filter -- the filter as it stands, sent back to the frontend that set it:
/// `roomDescriptions` and `stat`.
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
/// spares it. Nullopt for a line of `stat`'s reply the filter spares, and when nothing is left
/// of the chunk but its line end and colour, which
/// would otherwise stand as an empty line where the description was. Without such parts, or
/// with the filter off, it is the message makeTerminalOutput() below gives, byte for byte.
NODISCARD std::optional<GmcpMessage> makeTerminalOutput(const TerminalOutput &out,
                                                        const TerminalFilter &filter);

/// MMapper.Terminal.Output — one chunk of downstream terminal text.
///
/// The text is exactly what a telnet client would have received, ANSI escapes included
/// and telnet framing excluded. A chunk is not necessarily a whole line: when goAhead is
/// true the chunk ends at a telnet GO-AHEAD and is a prompt rather than a finished line.
NODISCARD GmcpMessage makeTerminalOutput(const TerminalOutput &out);
NODISCARD GmcpMessage makeTerminalOutput(SendToUserSourceEnum source,
                                         const QString &text,
                                         bool goAhead);

using mumeproto::MapIdentity;

/// MMapper.Session.State — MMapper's own connection state, distinct from character state.
///
/// `role` is "driving" for the frontend that owns MMapper's single downstream session and
/// may therefore send input, and "observing" for one watching a session another client
/// owns. It is per-connection: two frontends attached at once see different values.
///
/// `mapName`, `mapRooms` and `mapGeneration` name the loaded map, so that a frontend reading
/// its own export of a map can notice when that is not the map MMapper is using, or no longer
/// matches it; `mapLoaded` is true when the map has any rooms. All four are there only where the
/// host has a map (FrontendHost::mapIdentity(): the GUI); the core leaves them out.
///
/// `game` says whether a character is in the game: "playing", "rented" (rent or camp rent),
/// "quit", "menu" (MUME's account menu or login prompt, no rent or quit seen before it), "void"
/// (idle, pulled into the void: still in the game, out of its room, until the next command) or
/// "unknown" (nothing seen yet, or MUME not connected). MUME goes back to its menu after a rent
/// or a quit with the connection open, so `upstream` alone cannot say the character has gone.
///
/// `hidden` is the version
/// of MMapper.Terminal.Filter and MMapper.Terminal.Hidden: 2 since the filter's key `stat`. `viewer` is MUME's
/// `change viewer` setting as far as MMapper knows it: "external", "simple", "off" or "unknown"
/// (CommandRunner::viewerState()).
///
/// `log` is the version of the prioritised Log, MMapper.Log (spec section 37), 1 today.
///
/// `packages` lists, by name without the "MMapper." prefix, the packages and package fields
/// this MMapper sends that a client can stop parsing MUME text for: "Account.Reply.prompt" (the
/// `Account> ` prompt as a reply of kind "prompt"), "Char.Affects" (the
/// timed states), "Char.Consider" (the verdict on `consider`), "Char.Needs",
/// "Char.Refused", "Comm.Group" (the group channel), "Question.State" (a question with its
/// choices), "Room.Social" (socials and emotes), "Xml.Element.verb" (the movers' verb). A client treats a missing list as an old
/// MMapper.
///
/// `login` is there only while MUME waits at a login prompt (LoginLinesTracker): `kind` "name"
/// or "password", `text` (the prompt as MUME printed it), `serial` (one more for every prompt
/// MUME prints, to tell a prompt printed again from the state sent again) and, when MUME asks
/// again, `refused` {`reason` "wrong-password", "no-such-name" or "illegal-name", `text` MUME's
/// words}. It never holds what the player answered.
///
/// `rememberedAccount` is the account MMapper logs in to by itself (its auto-login: in the GUI the
/// account name in its configuration and the pass phrase in the system keychain; in the core held
/// in memory for this run), or null when it remembers none; never the pass phrase
/// (MMapper.Session.RememberLogin, LoginMemory). `rememberUnavailable` is there only when
/// remembering cannot be done or failed: "no keychain" in a GUI build without QtKeychain, or the
/// keychain's own error.
NODISCARD GmcpMessage makeSessionState(bool upstreamConnected,
                                       const std::optional<MapIdentity> &map,
                                       bool echo,
                                       bool driving,
                                       GameStateEnum game = GameStateEnum::UNKNOWN,
                                       const QString &viewer = QStringLiteral("unknown"),
                                       const LoginPrompt &login = LoginPrompt{},
                                       const QString &rememberedAccount = QString{},
                                       const QString &rememberUnavailable = QString{});

/// MMapper.Session.Error — a protocol error reported to one frontend.
///
/// Reported in preference to closing the connection, so that a misbehaving client can be
/// debugged rather than merely disconnected.
NODISCARD GmcpMessage makeError(const QString &code, const QString &message);

/// MMapper.Map.Position -- the room the player stands in, one package for both builds (decision 2
/// of docs/mumeproto-design.md). A field is sent when the host knows it (mumeproto::HostRoom):
///
///   serverId   MUME's own id, from GMCP Room.Info. Globally stable, and the key to prefer;
///              omitted when MUME did not supply one. Both builds.
///   name, area, terrain  as the host has them (the GUI's map; what Room.Info or the room
///              display gave in the core). Both builds, always present.
///   exits      always present: one entry per exit the room has (the GUI's map; Room.Info in the
///              core), keyed by the side's letter (n e s w u d), with the room it leads to as far as
///              the host knows it -- its `serverId` when MUME gave one, and in the GUI its
///              `externalId` and `ridable` -- and `hidden` true for a hidden exit. An exit to a room
///              the host does not know is `{}`. An exit to several rooms names the one with the
///              lowest externalId, as the fingerprint does. No door's name is in it.
///   externalId MMapper's persistent id within the GUI's map file. GUI only.
///   id         A session-local handle of the GUI's map: it changes when the map is reloaded, so
///              clients must never persist it. GUI only.
///   ridable    what the GUI's map says of riding into the room: true, false, or null when the map
///              does not say. GUI only.
///   fingerprint a hash of what the room shows (the GUI's map/RoomFingerprint.h), the same as the
///              `fingerprint` attribute the XML export writes on the room. GUI only.
///   layout     the room on MMapper's classic map grid ({kind "mmapper-grid", x, y, z}): one
///              possible arrangement of the room graph, not a metric or canonical 3D embedding.
///              GUI only.
///   sync       the core's position sync (FrontendSync), where it runs. Core only.
NODISCARD GmcpMessage makeMapPosition(const mumeproto::HostRoom &room);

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
/// Complete at the prompt that ends each room display, which follows MMapper moving the player,
/// so `room` is the room MMapper.Map.Position has just named, with the same identities as far as
/// the host knows them (roomRef(): serverId, and in the GUI externalId), and is omitted when there
/// is no current room or none of them is known. `snow` is none, some, lot or deep; `frost` none,
/// slight, frosty, very or frozen; `ice` none, film, some, thick or frozen; each is "unknown"
/// when the display could not say (dense fog, darkness). `entered` is true for a room display
/// and false for a change of the ground where the character stands. State, so the latest is
/// replayed to a frontend that subscribes later.
NODISCARD GmcpMessage makeGroundState(const GroundState &state,
                                      const std::optional<mumeproto::HostRoom> &room);

/// MMapper.Room.Contents -- the objects lying in the room where the body stands.
///
/// MUME has no GMCP package for what lies in a room; its room display lists it after the
/// description, mixed with the people there. MMapper takes those lines and leaves out the ones
/// Room.Chars names as people. Complete at the prompt that ends each room display, which
/// follows MMapper moving the player, so `serverId` and `externalId` name the room the latest
/// MMapper.Map.Position did; both are omitted when there is no current room, `serverId` when
/// MUME gave none, and `externalId` where the host has no map (the core). Each object has its `index` in MUME's list (the order "2.chest" counts
/// in), the `line`, the `name` of an <object> element in it or null, `count`, whether MMapper
/// takes it for a `container`, and for a container its `keyword` and `target`, the word a
/// command should use for it now. `state` says what replies have shown of it: `open`,
/// `locked`, `pickproof` and `empty` are true or false, or null while unknown, and `known` is
/// when the latest evidence arrived, in Unix seconds, 0 for none. `seen` is false when the
/// display could not show the room; `entered` is false when this was sent again because a
/// container's state changed. State, so the latest is replayed to a frontend that subscribes.
NODISCARD GmcpMessage makeRoomContents(const RoomContentsSnapshot &contents,
                                       const std::optional<mumeproto::HostRoom> &room);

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

NODISCARD GmcpMessage makeRoomEvent(const RoomEvent &event);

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

NODISCARD GmcpMessage makeLogLine(int64_t seq,
                                  const QString &text,
                                  const QString &plain,
                                  int priority,
                                  const QString &route,
                                  const QStringList &tags,
                                  const QString &about,
                                  const QString &ruleId,
                                  const QString &watch = QString{},
                                  const std::vector<XmlSpan> &xml = {});

/// MMapper.Log.Rules -- the rules as they stand: `version`, `file` (the user's rule file; GUI only),
/// `user` (the user's rules in full), `disabled` (default rules switched off), `defaults` (how
/// many default rules there are) and `inactive` ({`id`, `reason`} of rules loaded but never
/// matched, such as a `when` MMapper does not know: "when.swimming"); `fileVersion` only when
/// the file is of a newer MMapper and is therefore not written (GUI only). State: replayed on subscribe
/// and sent again after every change. The payload is LogRuleSet::toRulesJson().
NODISCARD GmcpMessage makeLogRules(const QJsonObject &rules);

/// MMapper.Log.RuleSaved -- the answer to MMapper.Log.SetRule or .DeleteRule, to the frontend
/// that sent it: `requestId` (echoed), `ok`, `id` (the rule's), and `samplePriority` (what the
/// request's `sample` line ranks now) when it gave one; when not ok, `error` ("invalid-rule",
/// "unwritable" or "newer-file" in the GUI, "read-only" in the core) and `message`.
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
