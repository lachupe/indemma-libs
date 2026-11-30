#pragma once
// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 The MMapper Authors

#include "global/macros.h"
#include "mumeproto/GmcpMessage.h"
#include "mumeproto/gameobserver.h"
#include "mumetext/AccountLines.h"
#include "mumetext/CharAffects.h"
#include "mumetext/CharConsider.h"
#include "mumetext/CharFollowers.h"
#include "mumetext/CharLines.h"
#include "mumetext/CharNeeds.h"
#include "mumetext/CharRefused.h"
#include "mumetext/CombatLines.h"
#include "mumetext/ItemLines.h"
#include "mumetext/XmlElement.h"

#include <vector>

/// Builders for the MMapper.* GMCP packages published to frontend clients: the ones both MMapper
/// builds share as they are (FrontendMessagesAccount.cpp, FrontendMessagesChar.cpp,
/// FrontendMessagesXml.cpp). The others are still each build's own, in its frontend/
/// FrontendMessages.h, which includes this one.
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
/// `quality`, `severity` and `effect`; flee, cast and self have a `phase`; flee's direction,
/// a condition, and a spell's uttered words are in `detail`. `text` is the line itself.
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
///   BLEED so much!", "You bleed from your many wounds."), `refreshed` renewed by each one. MUME
///   never says it stopped, so it goes when no bleed line came for 90 seconds
///   (CharAffectsTracker::BLEED_QUIET_SECONDS), when a line says the player's wound is bound
///   up, securely bound or successfully bound ("poorly bound" leaves it on), or when a `stat`
///   or `info` lists no wound, or only bound ones.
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
/// said it will try to protect; left out until a line stated it). State:
/// replayed as lastingFollowers() of the last sent -- without `reply` and without those that
/// left or died. See CharFollowersTracker.
NODISCARD GmcpMessage makeCharFollowers(const CharFollowers &followers);

/// MMapper.Char.Consider -- MUME's verdict on `consider <character>`: `verdict` (a stable code,
/// easiest first: pushover, trivial, easy, fairly-easy, even, some-luck, lot-of-luck,
/// great-equipment, deadly, mad, hopeless), `grade` (0-based place on that ladder), `text` (the
/// line) and, where the command was seen, `target` (what the player typed after `consider`). An
/// event: not replayed. See CharConsider.
NODISCARD GmcpMessage makeCharConsider(const CharConsider &consider);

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

} // namespace frontend_messages
