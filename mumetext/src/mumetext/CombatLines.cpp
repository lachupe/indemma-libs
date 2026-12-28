// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 The MMapper Authors

#include "CombatLines.h"

#include "CharFollowers.h"
#include "LineText.h"

#include <algorithm>
#include <utility>

#include <QRegularExpression>

namespace {

// Every attack verb MUME's logs show, in each form it takes ("charges" is a mounted charge: "An
// orkish warg-rider barely charges your body and tickles it."). Listing them is what anchors the
// parse: attacker and target are both free text of any length, and without a known verb
// between them a greedy match reads "You pound the one-eyed orc's arm" as the verb "the".
#define VERBS \
    "hits?|slash(?:es)?|pierces?|pounds?|crush(?:es)?|cleaves?|stabs?|whips?|smites?|bites?|" \
    "claws?|stings?|shoots?|strikes?|punch(?:es)?|kicks?|lash(?:es)?|gores?|butts?|mauls?|" \
    "burns?|freezes?|shocks?|rams?|tramples?|charges?"

// The same verbs in the base form MUME uses after "tries to", "attempt to" and "fails to". Kept
// as a list rather than "any word", because "<someone> fails to <word> <someone>." also fits
// "The guard fails to notice you.", which is not a blow.
#define BASE_VERBS \
    "hit|slash|pierce|pound|crush|cleave|stab|whip|smite|bite|claw|sting|shoot|strike|punch|" \
    "kick|lash|gore|butt|maul|burn|freeze|shock|ram|trample|charge"

// Where a blow lands, every part the logs name. Beasts have fore- and hindlegs and -feet, bats
// claws, a clump of roots a tip, a fungus a crown, a shrub leaves. Words MUME also uses for a
// body outside a blow ("burns your eyes", "freezes your spine") are left out.
#define PARTS \
    "(?:left |right )?(?:head|neck|body|arm|hand|leg|foot|wing|tail|back|chest|shoulder|face|" \
    "trunk|root|branch|paw|horn|belly|flank|side|waist|thigh|fin|foreleg|hindleg|forefoot|" \
    "hindfoot|claw|tip|crown|leaves|tail fin)"

// A group label trails a name in parentheses, "Kazadoe (K)", "the sage (buh)", or in square
// brackets, "*Stolb the Orc* [stolb]". One MUME port writes a possessive as "[stolb]s'" and
// "*an Orc*s'", so an s straight after the brackets or the stars comes off with them.
const QRegularExpression g_label{
    QStringLiteral(R"((?:\s+(?:\([^()]{1,8}\)|\[[^\[\]]{1,12}\]s?)|(?<=\*)s)$)")};
// Some players have MUME add a counter after the line's last full stop: "*Hazad* sends you
// sprawling. [Damage:1]". It is not part of the sentence, and comes off before any pattern below
// is tried.
const QRegularExpression g_annotation{QStringLiteral(R"((?<=[.!?])\s+\[[A-Za-z]+: ?-?\d+\]$)")};

// A tunic that turns a blow aside, told to its wearer ("Your ebony tunic shimmers as a mother
// eagle fails to hit you.", "Your tunic shimmers and a great warg fails to engage you.") and to
// the room ("A lithe orc tries to engage *a noble Elf*, but his ebony tunic shimmers and shifts
// him."). "engage" is the opening of a fight, which the tunic turns aside as well; no other line
// in the logs uses it. The tunic is named as MUME names it: "ebony tunic", "frayed tunic", "grey
// tunic", "tunic".
#define TUNIC R"((?<item>(?:[a-z]+ )?tunic))"
const QRegularExpression g_shimmer{
    QStringLiteral(R"(^Your )" TUNIC R"( shimmers (?:as|and) (?<a>.+?) fails to (?<v>)" BASE_VERBS
                   R"(|engage) you\.$)")};
const QRegularExpression g_shimmerOther{QStringLiteral(
    R"(^(?<a>.+?) tries to (?<v>)" BASE_VERBS R"(|engage) (?<t>.+?), but (?:his|her|its) )" TUNIC
    R"( shimmers and shifts (?:him|her|it)\.$)")};

// The top tier of damage has a second wording, "*a Troll* hits Dragomir's body and reduce it to
// small fragments." (sic), read as the effect "fragment".
const QRegularExpression g_hit{QStringLiteral(
    R"(^(?<a>.+?) (?:(?<q>barely|lightly|strongly|brutally|savagely) )?(?<v>)" VERBS
    R"() (?:(?<you>your)|(?<t>.+?)'s?) (?<p>)" PARTS
    R"()(?: (?<s>(?:very |extremely |incredibly )?hard))?(?: and (?<e>[a-z]+) (?:it|them)| and reduce (?:it|them) to small (?<frag>fragments))?[.!]$)")};
// "<someone> tries to <verb> <someone>, but ...", where the tail says how it ended: a parry, a
// dodge ("you dodge swiftly", a kick's "you manage to avoid his foot"), or nothing ("but fails").
// Keeping somebody at bay ("but you keep him at bay", "but she manages to keep it at bay") is
// a parry.
// One MUME port names the part aimed at and drops the comma: "*an Orc* tries to cleave your neck
// but you manage to dodge it."
const QRegularExpression g_tries{QStringLiteral(
    R"(^(?<a>.+?) (?:tries|try) to (?<v>)" BASE_VERBS R"() (?:(?<you>you)(?:r (?<p>)" PARTS
    R"())?|(?<t>.+?)),? but (?:(?<parry>your parry is successful|(?:he|she|it) parries successfully|you swiftly parry it|(?:you|(?:he|she|it) manages to) keep (?:him|her|it|them) at bay)|(?<dodge>you dodge swiftly|you manage to (?:avoid (?:his|her|its) foot|dodge it))|(?<miss>fails?))\.$)")};
// A blow stopped, told from the defender's side, so the attacker comes second: "You swiftly
// dodge a dirty uruk's attempt to slash you.", "A shadow swiftly dodges your attempt to pierce
// it.", and one port's "*a Dreadful Orc* blocks your attempt to stab his head." and "X swiftly
// parries Y's attempt to cleave his neck."
const QRegularExpression g_defended{QStringLiteral(
    R"(^(?:(?<dyou>You)|(?<d>.+?)) (?:swiftly )?(?<how>dodges?|parry|parries|blocks?) (?:(?<ayou>your)|(?<a>.+?)'s?) attempt to (?<v>)" BASE_VERBS
    R"() (?:you|him|her|it|them|(?:your|his|her|its) (?<p>)" PARTS R"())\.$)")};
// A shadow's own defence, which names neither verb nor part: "The icy grasp of a shadow blocks
// your attempt!"
const QRegularExpression g_grasp{QStringLiteral(
    R"(^The icy grasp of (?<d>.+?) blocks (?:(?<ayou>your)|(?<a>.+?)'s?) attempt!$)")};
// Somebody stepping in to take a blow meant for someone else: "Pampa (P) intercepts *a Troll*'s
// blow.", "*Guthol the Dwarf* intercepts your blow.", "You intercept a burly orc's blow." -- but
// not "You fail to intercept ...", after which the blow goes where it was aimed.
const QRegularExpression g_intercept{QStringLiteral(
    R"(^(?:(?<dyou>You) intercept|(?<d>.+?) intercepts) (?:(?<ayou>your)|(?<a>.+?)'s?) blow\.$)")};
// The first swing of a fight, closing in: "You approach *a Dwarf* (ff), trying to pound him.",
// "*a Troll* approaches Pampa (P), trying to pound him.", and one port's "You approach *an Orc*
// [dork] and attack him." Where it lands, if it does, is a line of its own.
const QRegularExpression g_approach{QStringLiteral(
    R"(^(?:(?<ayou>You) approach|(?<a>.+?) approaches) (?:(?<you>you)|(?<t>.+?))(?:, trying to (?<v>)" BASE_VERBS
    R"() (?:you|him|her|it|them)| and attacks? (?:you|him|her|it|them))\.$)")};
const QRegularExpression g_miss{
    QStringLiteral(R"(^(?<a>.+?) fails? to (?<v>)" BASE_VERBS R"() (?<t>.+?)\.$)")};
// One port's own miss: "Your attempt to stab *an Orc* [stolb] fails."
const QRegularExpression g_yourMiss{
    QStringLiteral(R"(^Your attempt to (?<v>)" BASE_VERBS R"() (?<t>.+?) fails\.$)")};
// Somebody opening a fight on the player, the counterpart of "You approach X, trying to ...":
// "A mother eagle quickly approaches, trying to hit you."
const QRegularExpression g_quickApproach{
    QStringLiteral(R"(^(?<a>.+?) quickly approaches, trying to (?<v>)" BASE_VERBS R"() you\.$)")};
// The player's opening held off: "You approach *a dreadful Orc*, but he manages to keep you at
// bay."
const QRegularExpression g_approachHeld{
    QStringLiteral(R"(^You approach (?<t>.+?), but (?:he|she|it) manages to keep you at bay\.$)")};
// The defender failing to hold an opening off, so the one who approached gets through: "You try
// to keep *Ful the Orc* at bay, but fail.", "*Jir the Black Numenorean* tries to keep you at bay,
// but fails.", "A lithe orc tries to keep a mother eagle at bay, but fails." The one kept at bay
// is the attacker.
const QRegularExpression g_atBayFailed{QStringLiteral(
    R"(^(?:(?<dyou>You) try|(?<d>.+?) tries) to keep (?:(?<ayou>you)|(?<a>.+?)) at bay, but fails?\.$)")};
// A beast's bite or sting that names no part: "A huge tarantula bites you!", "A pack leader bites
// a lithe orc!", "Mormaeg stings you.", "A huge queen bee deeply stings *Flex the Orc*!" A part
// ("bites your arm") is a blow of the ordinary kind, so the target may hold no apostrophe.
const QRegularExpression g_bite{QStringLiteral(
    R"(^(?<a>.+?) (?:(?<q>deeply) )?(?<v>bites|stings) (?:(?<you>you)|(?!your )(?<t>[^']+?))[.!]$)")};
// A kick names no part, and MUME tells its three ends in a line of their own: "*X* kicks Y, who
// staggers back from the impact and pain.", "X kicks Y really hard, killing him.", "You kick X to
// death.", with "You land a kick on X, the force causing him to stagger back." and "X lands a solid
// kick on you." beside them. A kick that killed has the detail "kill", which only describes the blow: the death itself comes from the DEATH event of the line that tells it.
const QRegularExpression g_kick{QStringLiteral(
    R"(^(?:(?<a>.+?) kicks (?<t>.+?)(?:, who staggers back from the impact and pain| really hard, (?<k>killing) (?:him|her|it))|You kick (?<yt>.+?) (?<yk>to) death|You land a kick on (?<lt>.+?), the force causing (?:him|her|it) to stagger back|(?<la>.+?) lands a solid kick on (?<lyou>you))\.$)")};
// "A troll mother tries a kick at Maren but misses.", "Your kick at *Runvok the Sindarin Elf* misses."
const QRegularExpression g_kickMiss{QStringLiteral(
    R"(^(?:(?<a>.+?) tries a kick at (?<t>.+?) but misses|(?<ayou>Your) kick at (?<yt>.+?) misses)\.$)")};
// A called shot at a gap in the armour; the blow itself follows on a line of its own: "*an Orc*
// strikes for a weakness in your armour!", "You aim for a gap in *a Hobbit*'s armour!", "You
// strike for a weakness in a giant termite's chitinous armour!"
const QRegularExpression g_armourGap{QStringLiteral(
    R"(^(?:(?<ayou>You) (?:strike|aim)|(?<a>.+?) (?:strikes|aims)) for a (?:weakness|gap) in (?:(?<you>your)|(?<t>.+?)'s?(?: [a-z]+)?) armour!$)")};
// A fumble that lands on the one who swung: "Ooops! You fumble... and hit yourself HARD!",
// "*an Orc* fumbles and hits himself HARD."
const QRegularExpression g_fumble{QStringLiteral(
    R"(^(?:Ooops! (?<you>You) fumble\.\.\. and hit yourself HARD!|(?<a>.+?) fumbles and hits (?:himself|herself|itself) HARD\.)$)")};

// A missile weapon made ready (docs/combat-messages.md in Indemma, sections 3.11 and 5d row 37);
// the shot itself is an ordinary blow with the verb "shoot" ("You strongly shoot the sage's body
// and tickle it."). Aimed at the player: "A dark orkish archer is aiming a vicious bow at you."
// (the logs show no such line for somebody else as the target); a bow readied, seen from the
// room, at nobody named: "*Buford the Orc* nocks a missile in a black horn shortbow."; the
// player's own crossbow loaded: "You load a metal-cased bolt into your crossbow."
const QRegularExpression g_aiming{QStringLiteral(R"(^(?<a>.+?) is aiming (?<w>.+?) at you\.$)")};
const QRegularExpression g_nocks{QStringLiteral(R"(^(?<a>.+?) nocks a missile in (?<w>.+?)\.$)")};
const QRegularExpression g_load{QStringLiteral(R"(^You load .+? into your (?<w>.+?)\.$)")};
// "a vicious bow" to "vicious bow": a weapon named as MUME named it, without its article.
const QRegularExpression g_article{QStringLiteral(R"(^(?:a|an|the) )")};

// Attack spells that land, in the forms that name both sides: burning hands ("You burn *an
// Elf*.", "*an Elf* burns you.", "Auluua (Au) burns *Thralk the Orc*."), magic missile and
// fireball ("Your fireball hits a shadow with full force, causing an immediate death."). The
// burn between two others must not read the things MUME says burn: "A small campfire burns here,
// its low flames ...", "The fiery liquid burns down your throat, ...", "A candle burns in a
// silver stand, ...", "A cobweb burns away completely.", "X burns a cobweb." (the spell, on no
// one), "The glare of the sun burns your eyes.", "... burns you! You slowly turn into stone."
const QRegularExpression g_burn{QStringLiteral(
    R"(^(?:(?<ayou>You) burn (?!your )(?<t>.+?)|(?<a>.+?) burns (?:(?<you>you)|(?!(?:here|your|down|DOWN|in|away)\b|a cobweb\.)(?<t2>[^,!]+?)))\.$)")};
const QRegularExpression g_missileStrike{
    QStringLiteral(R"(^You strike (?<t>.+?) with a magical missile\.$)")};
const QRegularExpression g_missileThrown{QStringLiteral(
    R"(^(?<a>.+?) throws a glowing magical missile at (?:(?<you>you)|(?<t>.+?))\.$)")};
const QRegularExpression g_spellHit{QStringLiteral(
    R"(^(?:(?<ayou>Your)|(?<a>.+?)'s?) (?<sp>magic missile|fireball) (?:hits|completely envelops) (?:(?<you>you)|(?<t>.+?))(?: in flames|, causing infernal pain| with full force, causing an immediate death)?\.$)")};

/// An attack spell landing, as MUME tells it to the caster, to the one it struck and to the
/// room, and the killing forms. A named group "a" is the caster and "t" the one struck; where a
/// line names neither, `yours` and `onYou` say the player is the one. A line that names no caster
/// and does not say it is the player's is `unnamed`: its caster is left empty, for
/// OwnCastTracker::attribute() to fill. The spell's name is the event's detail, and the verb the
/// line's own where it has one.
struct NODISCARD SpellLine final
{
    QRegularExpression pattern;
    const char *spell;
    const char *verb;
    bool yours;
    bool onYou;
    bool unnamed = false;
};

const SpellLine g_spellLines[] = {
    // Lightning bolt. The caster's line names no caster: "The lightning bolt hits *an Elf* with
    // full impact." follows the player's own "You start to concentrate..." and "Ok.", and is
    // the only strength the logs show. Nothing in the line says whose bolt it was, so it is the
    // player's only while the player's own spell is going off (OwnCastTracker::attribute()).
    {QRegularExpression{QStringLiteral(R"(^The lightning bolt hits (?<t>.+?) with full impact\.$)")},
     "lightning bolt",
     "hit",
     false,
     false,
     true},
    {QRegularExpression{QStringLiteral(
         R"(^(?<a>.+?) sends a powerful lightning bolt at you, you stagger from the impact\.$)")},
     "lightning bolt",
     "hit",
     false,
     true},
    {QRegularExpression{QStringLiteral(
         R"(^(?<t>.+?) staggers back as the lightning bolt sent by (?<a>.+?) hits (?:him|her|it)\.$)")},
     "lightning bolt",
     "hit",
     false,
     false},
    {QRegularExpression{QStringLiteral(R"(^The impact of your lightning bolt kills (?<t>.+?)\.$)")},
     "lightning bolt",
     "hit",
     true,
     false},
    {QRegularExpression{QStringLiteral(R"(^A lightning bolt from (?<a>.+?) shatters (?<t>.+?)\.$)")},
     "lightning bolt",
     "hit",
     false,
     false},
    // Earthquake strikes the room, so no one is its target: the caster's line, the room's,
    // the one heard from nearby with no caster, and the debris on the player (the caster too).
    {QRegularExpression{QStringLiteral(R"(^The earth trembles beneath your feet!$)")},
     "earthquake",
     "",
     true,
     false},
    {QRegularExpression{QStringLiteral(R"(^(?<a>.+?) makes the earth tremble and shiver\.$)")},
     "earthquake",
     "",
     false,
     false},
    {QRegularExpression{QStringLiteral(R"(^The earth trembles and shivers\.$)")},
     "earthquake",
     "",
     false,
     false},
    {QRegularExpression{QStringLiteral(R"(^Some debris falls on you from above\.$)")},
     "earthquake",
     "",
     false,
     true},
    // Dispel evil, Elbereth's name on the good side.
    {QRegularExpression{
         QStringLiteral(R"(^As you call upon Elbereth, (?<t>.+?) shivers in pain\.$)")},
     "dispel evil",
     "",
     true,
     false},
    {QRegularExpression{QStringLiteral(
         R"(^(?<a>.+?) makes your evil soul suffer with (?:his|her|its) goodness\.$)")},
     "dispel evil",
     "",
     false,
     true},
    {QRegularExpression{QStringLiteral(
         R"(^(?<a>.+?) cries 'Elbereth Gilthoniel' and makes (?<t>.+?) shiver in pain\.$)")},
     "dispel evil",
     "",
     false,
     false},
    {QRegularExpression{QStringLiteral(R"(^(?<t>.+?) is dissolved by your goodness\.$)")},
     "dispel evil",
     "",
     true,
     false},
    {QRegularExpression{QStringLiteral(
         R"(^(?<a>.+?) completely dissolves (?<t>.+?) with (?:his|her|its) goodness\.$)")},
     "dispel evil",
     "",
     false,
     false},
    // Harm, the dark powers on the other.
    {QRegularExpression{
         QStringLiteral(R"(^As you call on ancient powers, (?<t>.+?) twists in great pain\.$)")},
     "harm",
     "",
     true,
     false},
    {QRegularExpression{QStringLiteral(
         R"(^(?<a>.+?) raises (?:his|her|its) voice and calls great pain upon you\.$)")},
     "harm",
     "",
     false,
     true},
    {QRegularExpression{QStringLiteral(
         R"(^(?<a>.+?) raises (?:his|her|its) voice and ancient powers make (?<t>.+?) twist in pain\.$)")},
     "harm",
     "",
     false,
     false},
    // Colour spray.
    {QRegularExpression{
         QStringLiteral(R"(^You spray (?<t>.+?) with many-coloured rays of bright light\.$)")},
     "colour spray",
     "spray",
     true,
     false},
    {QRegularExpression{
         QStringLiteral(R"(^(?<a>.+?) sprays you with piercing rays of many-coloured light\.$)")},
     "colour spray",
     "spray",
     false,
     true},
    {QRegularExpression{QStringLiteral(
         R"(^(?<a>.+?) sprays (?<t>.+?) with painfully bright, concentrated rays of light\.$)")},
     "colour spray",
     "spray",
     false,
     false},
    {QRegularExpression{QStringLiteral(
         R"(^Your spray of light rips (?<t>.+?) apart completely, killing (?:him|her|it)\.$)")},
     "colour spray",
     "spray",
     true,
     false},
    {QRegularExpression{QStringLiteral(
         R"(^As (?<a>.+?) completes (?:his|her|its) incantations, (?<t>.+?)'s? body is ripped apart by rays of light\.$)")},
     "colour spray",
     "spray",
     false,
     false},
    // Shocking grasp.
    {QRegularExpression{QStringLiteral(R"(^You grasp at (?<t>.+?), shocking (?:him|her|it)\.$)")},
     "shocking grasp",
     "grasp",
     true,
     false},
    {QRegularExpression{QStringLiteral(R"(^You get a shock as (?<a>.+?) grasps at you\.$)")},
     "shocking grasp",
     "grasp",
     false,
     true},
    {QRegularExpression{
         QStringLiteral(R"(^(?<t>.+?) looks shocked as (?<a>.+?) grasps at (?:him|her|it)\.$)")},
     "shocking grasp",
     "grasp",
     false,
     false},
    {QRegularExpression{QStringLiteral(
         R"(^(?<a>.+?) looks pleased as (?:he|she|it) shocks (?<t>.+?) to death\.$)")},
     "shocking grasp",
     "grasp",
     false,
     false},
    {QRegularExpression{QStringLiteral(R"(^(?<t>.+?) dies as you shock (?:him|her|it)\.$)")},
     "shocking grasp",
     "grasp",
     true,
     false},
    // Chill touch, which the logs show from wights and players alike ('qpurr hajqp'); MUME
    // writes "who suddenly seem less lively" as often as "seems" for some.
    {QRegularExpression{QStringLiteral(R"(^You feel drained of life as (?<a>.+?) touches you\.$)")},
     "chill touch",
     "touch",
     false,
     true},
    {QRegularExpression{
         QStringLiteral(R"(^(?<a>.+?) chills (?<t>.+?) who suddenly seems? less lively\.$)")},
     "chill touch",
     "touch",
     false,
     false},
    // Smother ('gwahpzf').
    {QRegularExpression{QStringLiteral(
         R"(^Your lungs seem to burst as (?<a>.+?) squeezes the air out of them\.$)")},
     "smother",
     "",
     false,
     true},
    {QRegularExpression{QStringLiteral(
         R"(^As (?<a>.+?) reaches towards (?:him|her|it), (?<t>.+?) chokes and shivers in pain\.$)")},
     "smother",
     "",
     false,
     false},
    // Fireball and magic missile in the forms g_spellHit does not read.
    {QRegularExpression{QStringLiteral(
         R"(^(?<a>.+?) throws a fireball at (?<t>.+?), completely enveloping (?:him|her|it) in flames\.$)")},
     "fireball",
     "burn",
     false,
     false},
    {QRegularExpression{QStringLiteral(
         R"(^The fireball sent by (?<a>.+?) hits (?<t>.+?) with full force, causing an immediate death\.$)")},
     "fireball",
     "burn",
     false,
     false},
    {QRegularExpression{
         QStringLiteral(R"(^A magic missile sent by (?<a>.+?) hits you, causing some pain\.$)")},
     "magic missile",
     "hit",
     false,
     true},
    {QRegularExpression{QStringLiteral(
         R"(^Your magic missile blows the life force away from (?<t>.+?), killing (?:him|her|it)\.$)")},
     "magic missile",
     "hit",
     true,
     false},
    // Magic missile that kills, seen from the room: before g_spellHit, which would take "Y falls
    // to the ground in a lifeless heap, as X" for the caster.
    {QRegularExpression{QStringLiteral(
         R"(^(?<t>.+?) falls to the ground in a lifeless heap, as (?<a>.+?)'s? magic missile hits (?:him|her|it)\.$)")},
     "magic missile",
     "hit",
     false,
     false},
    // Call lightning: the caster's line and its killing form, the one struck ("A loud crack of
    // thunder can be heard as *an Elf* calls down lightning on you.") and killed, and the room's;
    // the last two only the 2003-2006 logs show.
    {QRegularExpression{
         QStringLiteral(R"(^With a crack of thunder, you call down lightning on (?<t>.+?)\.$)")},
     "call lightning",
     "",
     true,
     false},
    {QRegularExpression{
         QStringLiteral(R"(^As you call down lightning, (?<t>.+?) is scorched to death\.$)")},
     "call lightning",
     "",
     true,
     false},
    {QRegularExpression{QStringLiteral(
         R"(^A loud crack of thunder can be heard as (?<a>.+?) calls down lightning on you\.$)")},
     "call lightning",
     "",
     false,
     true},
    {QRegularExpression{
         QStringLiteral(R"(^(?<a>.+?) calls down lightning from the sky, killing you\.$)")},
     "call lightning",
     "",
     false,
     true},
    {QRegularExpression{QStringLiteral(
         R"(^(?<a>.+?) strikes (?<t>.+?) with a mighty bolt of lightning from the sky\.$)")},
     "call lightning",
     "",
     false,
     false},
    // Black breath, the shaman's: it strikes all in its path, so no one is its target.
    {QRegularExpression{QStringLiteral(
         R"(^Your exhalation of a black wind withers and weakens all in its path\.\.\.$)")},
     "black breath",
     "",
     true,
     false},
    // Burning hands that kills; the plain burn is g_burn.
    {QRegularExpression{QStringLiteral(R"(^You burned (?<t>.+?) to death\.$)")},
     "burning hands",
     "burn",
     true,
     false},
    {QRegularExpression{QStringLiteral(
         R"(^(?<a>.+?) reaches out for (?<t>.+?) and burns (?:him|her|it) to death\.$)")},
     "burning hands",
     "burn",
     false,
     false},
};

// Somebody else's flee, and the same flee failing: "*an Orc* panics, but can't stop fighting to
// flee."
const QRegularExpression g_fleeAttempt{QStringLiteral(
    R"(^(?<w>.+?) panics, (?:and attempts to flee|(?<failed>but can't stop fighting to flee))\.$)")};
const QRegularExpression g_fleeHeels{QStringLiteral(R"(^You flee head over heels\.$)")};
// Somebody else's flee that got away, "*a Man* (one) flees head over heels.": seen from the room it
// names no way, and no "leaves" line follows it. MUME does not write "X flees north." for others;
// their way out is in the "X leaves north." that follows "X panics, and attempts to flee.", which
// reaches a client as a move_out element, not here.
const QRegularExpression g_fleesHeels{QStringLiteral(R"(^(?<w>.+?) flees head over heels\.$)")};
const QRegularExpression g_fleeDirection{
    QStringLiteral(R"(^You flee (?<dir>north|south|east|west|up|down)\.$)")};
// The player's flee or escape failing, roots holding the player among them.
const QRegularExpression g_fleeFailed{QStringLiteral(
    R"(^(?:PANIC! You (?:couldn't escape|can't quit the fight)!|You try to flee, but cannot!|You failed to escape the fight!|You can't seem to escape (?:the|a clump of) roots!)$)")};
const QRegularExpression g_escaped{QStringLiteral(R"(^(?<w>.+?) escaped the fight\.$)")};
// The escape skill, a slower way out of a fight: the player's "You seek to escape...", then
// "You successfully escaped the fight!" or "You failed to escape the fight!"; seen from the room,
// "X tried to escape but failed." (MUME's room line for the attempt is not in the logs, only a
// client's own "<E S C A P E>", which is never read here).
const QRegularExpression g_escapeStart{QStringLiteral(R"(^You seek to escape\.\.\.$)")};
const QRegularExpression g_escapedYou{QStringLiteral(R"(^You successfully escaped the fight!$)")};
// The room's line for disengage: somebody stops fighting without leaving the room. The help files
// file it under disengage, not escape (docs/combat-messages.md in Indemma, section 3.8).
const QRegularExpression g_avoidsFight{QStringLiteral(R"(^(?<w>.+?) seems to avoid the fight\.$)")};
const QRegularExpression g_escapeFailed{
    QStringLiteral(R"(^(?<w>.+?) tried to escape but failed\.$)")};

/// A move MUME refused, and why. These are the lines MMapper's path machine drops a queued move
/// for (MumeXmlParserBase::initActionMap in AbstractParser-Actions.cpp), taken a little wider
/// where the logs show MUME wording one differently -- "Alas, you cannot go that way." with one
/// full stop, "Nah... You feel too relaxed to do that.." with two. A named group "t" is the
/// thing in the way: the door, or the mount.
struct NODISCARD Refusal final
{
    QRegularExpression pattern;
    const char *detail;
};

const Refusal g_refusals[] = {
    {QRegularExpression{QStringLiteral(R"(^No way! You are fighting for your life!$)")}, "fighting"},
    {QRegularExpression{QStringLiteral(R"(^You are too exhausted(?: to ride)?[.!]$)")}, "exhausted"},
    // A pack animal or a mount: "A pack horse (my) is too exhausted."
    {QRegularExpression{QStringLiteral(R"(^(?<t>.+?) is too exhausted\.$)")}, "mount-exhausted"},
    {QRegularExpression{QStringLiteral(R"(^Your mount refuses to follow your orders!$)")},
     "mount-refuses"},
    {QRegularExpression{
         QStringLiteral(R"(^ZBLAM! (?<t>.+?) doesn't want you riding (?:him|her|it) anymore\.$)")},
     "thrown"},
    {QRegularExpression{QStringLiteral(R"(^Nah\.\.\. You feel too relaxed(?: to do that)?\.+$)")},
     "resting"},
    {QRegularExpression{QStringLiteral(R"(^Maybe you should get on your feet first\?$)")},
     "sitting"},
    {QRegularExpression{QStringLiteral(R"(^In your dreams, or what\?$)")}, "sleeping"},
    // "The door seems to be closed.", "The bushes seems to be closed.", "The bars seem to be
    // closed.": the door's name as MUME gave it, which is its keyword.
    {QRegularExpression{QStringLiteral(R"(^The (?<t>.+?) seems? to be closed\.$)")}, "door-closed"},
    {QRegularExpression{QStringLiteral(R"(^Alas, you cannot go that way\.+$)")}, "no-exit"},
    {QRegularExpression{QStringLiteral(
         R"(^(?:The (?:ascent|descent) is too steep, you need to climb to go there\.|If you still want to try, you must 'climb' there\.)$)")},
     "climb"},
    {QRegularExpression{QStringLiteral(R"(^You failed to climb there(?: and .+)?\.$)")},
     "climb-failed"},
    {QRegularExpression{QStringLiteral(R"(^You need to swim to go there\.$)")}, "swim"},
    {QRegularExpression{QStringLiteral(R"(^You failed swimming there\.$)")}, "swim-failed"},
    {QRegularExpression{QStringLiteral(R"(^You (?:can't go|cannot ride) into deep water!$)")},
     "deep-water"},
    {QRegularExpression{QStringLiteral(R"(^You cannot ride there\.$)")}, "cannot-ride"},
    // Today's wording, and the older one; the path machine does not know either yet.
    {QRegularExpression{QStringLiteral(
         R"(^(?:OOPS! You cannot go there while riding|Oops! You cannot go there riding)!$)")},
     "cannot-ride"},
    {QRegularExpression{QStringLiteral(R"(^You unsuccessfully try to break through the ice\.$)")},
     "ice"},
    {QRegularExpression{QStringLiteral(R"(^Your boat cannot enter this place\.$)")}, "boat"},
    // The refusals of kill and hit, which are not moves and which the path machine does not
    // read: nobody by the name typed (with the name, "You don't see any *orc* here."), nobody in
    // sight or reach in a crowded or dark room, a second kill in a fight, and the one typed at
    // having gone by the time the attack or a spell was to land.
    {QRegularExpression{QStringLiteral(R"(^Nobody here by that name\.$)")}, "no-target"},
    {QRegularExpression{QStringLiteral(R"(^You don't see any (?<t>.+?) here\.$)")}, "no-target"},
    {QRegularExpression{
         QStringLiteral(R"(^Alas! There was no clear line of sight to (?:him|her|it|them)!$)")},
     "no-line-of-sight"},
    {QRegularExpression{QStringLiteral(
         R"(^Alas! There is no fighting space left to reach (?:him|her|it|them)!$)")},
     "no-space"},
    {QRegularExpression{QStringLiteral(R"(^You're already fighting(?: (?:him|her|it|them))?!$)")},
     "already-fighting"},
    {QRegularExpression{
         QStringLiteral(R"(^Alas! You failed to reach (?:him|her|it|them) through the melee\.$)")},
     "melee"},
    {QRegularExpression{QStringLiteral(R"(^Your victim has disappeared!$)")}, "victim-gone"},
    // What a fight rules out: a command that cannot be used in one (the help matrix files it
    // under kill and hit; the commands typed before it in the logs are scan, score and order),
    // and "stand" typed while fighting, which already counts as standing.
    {QRegularExpression{QStringLiteral(R"(^You can't do that while fighting\.$)")},
     "while-fighting"},
    {QRegularExpression{QStringLiteral(R"(^Do you not consider fighting as standing\?$)")},
     "already-standing"},
    // The refusals of disengage: not in a fight at all, and nobody fighting the player to
    // disengage from. The help matrix files both as refusals; no log shows what follows them.
    {QRegularExpression{QStringLiteral(R"(^You are not fighting\.$)")}, "not-fighting"},
    {QRegularExpression{QStringLiteral(R"(^Nobody was fighting you\.$)")}, "nobody-fighting-you"},
    // Shoot's refusal to load a loaded crossbow: "But your crossbow is already loaded!", with
    // the weapon as MUME named it.
    {QRegularExpression{QStringLiteral(R"(^But your (?<t>.+?) is already loaded!$)")},
     "already-loaded"},
};

const QRegularExpression g_bash{QStringLiteral(
    R"(^(?<a>.+?) sends (?<t>.+?) sprawling(?: with a powerful bash)?[.!](?: \[.*\])?$)")};
const QRegularExpression g_yourBash{
    QStringLiteral(R"(^Your bash at (?<t>.+?) sends (?:him|her|it|them) sprawling\.$)")};
// "The cave-worm whips its tail around, sending Beat sprawling!"
const QRegularExpression g_tailBash{QStringLiteral(
    R"(^(?<a>.+?) whips (?:his|her|its) tail around, sending (?<t>.+?) sprawling!$)")};
// "The scaly beast slaps its tail at Brannick and sends him sprawling." Tried before g_bash,
// which would read "The scaly beast slaps its tail at Brannick and" as the one who sends.
const QRegularExpression g_tailSlap{QStringLiteral(
    R"(^(?<a>.+?) slaps (?:his|her|its) tail at (?:(?<you>you)|(?<t>.+?)) and sends (?:you|him|her|it|them) sprawling[.!]$)")};

// A creature's own attack that is neither a blow nor a spell, told in one line: the web a spider
// weaves, the wind a wraith breathes, the howl of a wolf. `detail` is the name the sounds use;
// the group `you` says the player is the target, `t` names somebody else.
struct NODISCARD SpecialLine final
{
    QRegularExpression pattern;
    const char *detail;
};

const SpecialLine g_specials[] = {
    {QRegularExpression{QStringLiteral(
         R"(^(?<a>.+?) looks maliciously at (?<you>you) and starts threading webs!$)")},
     "web-start"},
    {QRegularExpression{QStringLiteral(
         R"(^(?<a>.+?) quickly begins to weave a tight, sticky web around (?:(?<you>your)|(?<t>.+?)'s?) body!$)")},
     "web"},
    {QRegularExpression{QStringLiteral(R"(^(?<a>.+?) breathes a black and withering wind!$)")},
     "wind"},
    {QRegularExpression{QStringLiteral(R"(^(?<a>.+?) utters a piercing shriek\.$)")}, "shriek"},
    {QRegularExpression{QStringLiteral(
         R"(^(?<a>.+?) issues a thundering roar as it lands a massive paw on (?:(?<you>you)|(?<t>.+?))!$)")},
     "roar"},
    {QRegularExpression{QStringLiteral(
         R"(^(?<a>.+?) turns (?:his|her|its) muzzle upwards and starts a long, wolfish howl!$)")},
     "howl"},
    {QRegularExpression{QStringLiteral(
         R"(^(?<a>.+?) entangles (?:(?<you>you)|(?<t>.+?)) with (?:his|her|its) great whip, tearing (?:your|his|her|its) flesh!$)")},
     "whip"},
    {QRegularExpression{QStringLiteral(
         R"(^(?<a>.+?) slaps (?:his|her|its) tail around, making the ground tremble\.$)")},
     "tail"},
};
// "You hear the long howl of a wolf from the east." (north, south, west, above, below; some
// lines are in capitals). Nobody is named; `direction` is the way, as the death cry heard from
// the next room gives it.
const QRegularExpression g_farHowl{
    QStringLiteral(
        R"(^You hear the long howl of a wolf from (?:the )?(?<d>north|south|east|west|above|below)\.$)"),
    QRegularExpression::CaseInsensitiveOption};
// Getting on and off a mount, told by MUME as the one line of the act. `detail` is the name the
// sounds use: mount, dismount, or unseated (the mount fell or died under its rider). The group
// `a` names somebody else; a line with none is the player's own. `m` is the mount.
struct NODISCARD RideLine final
{
    QRegularExpression pattern;
    const char *detail;
};

const RideLine g_rides[] = {
    {QRegularExpression{QStringLiteral(
         R"(^You pick up (?<m>.+?)'s reins,? and start riding (?:him|her|it)\.$)")},
     "mount"},
    {QRegularExpression{QStringLiteral(
         R"(^You grab on to (?<m>.+?)'s fur,? and start riding (?:him|her|it)\.$)")},
     "mount"},
    {QRegularExpression{QStringLiteral(R"(^You are now riding (?<m>.+?)\.$)")}, "mount"},
    {QRegularExpression{QStringLiteral(
         R"(^(?<a>.+?) picks up (?<m>.+?)'s reins,? and starts riding (?:him|her|it)\.$)")},
     "mount"},
    {QRegularExpression{QStringLiteral(
         R"(^(?<a>.+?) grabs on to (?<m>.+?)'s fur,? and starts riding (?:him|her|it)\.$)")},
     "mount"},
    {QRegularExpression{QStringLiteral(
         R"(^(?<a>.+?) mounts on (?<m>.+?), and begins riding (?:him|her|it)\.$)")},
     "mount"},
    {QRegularExpression{QStringLiteral(
         R"(^You stop riding (?<m>.+?) as (?:he|she|it) falls\.$)")},
     "unseated"},
    {QRegularExpression{QStringLiteral(R"(^You stop riding (?<m>.+?)\.$)")}, "dismount"},
    {QRegularExpression{QStringLiteral(
         R"(^(?<a>.+?) dismounts from (?<m>.+?) as (?:he|she|it) falls to the ground\.$)")},
     "unseated"},
    {QRegularExpression{QStringLiteral(
         R"(^(?<a>.+?) dismounts from (?<m>.+?), and stops riding (?:him|her|it)\.$)")},
     "dismount"},
};
// A bash that missed floors the one who tried it, whoever tells it: the one who dodged, a
// bystander, or the one who fell.
const QRegularExpression g_bashDodged{QStringLiteral(
    R"(^You dodge a bash from (?<a>.+?) who loses (?:his|her|its) balance(?: and falls)?\.$)")};
const QRegularExpression g_bashEvaded{QStringLiteral(
    R"(^You evade (?<a>.+?)(?: \[[^\]]+\])?'s? bash, causing (?:him|her|it) to fall flat on (?:his|her|its) face\.$)")};
const QRegularExpression g_bashAvoided{QStringLiteral(
    R"(^(?<t>.+?) avoids being bashed by (?<a>.+?) who loses (?:his|her|its) balance(?: and falls)?\.$)")};
const QRegularExpression g_yourBashAvoided{QStringLiteral(
    R"(^As (?<t>.+?) avoids your bash, you topple over and (?:lose your balance|fall to the ground)\.$)")};
// Most often a few rounds after the player was sent sprawling (624 of 723 times in the logs,
// against 5 after the player's own bash), so it is read as getting over being bashed.
const QRegularExpression g_bashOver{
    QStringLiteral(R"(^(?:Your head stops stinging\.|You have recovered from being bashed!)$)")};
// Somebody else getting over a bash: "*an Orc* seems to have recovered his senses."
const QRegularExpression g_senses{
    QStringLiteral(R"(^(?<w>.+?) seems to have recovered (?:his|her|its) senses\.$)")};
// A backstab on the player, the killing one too: "Suddenly *an Orc* stabs you in the back, you
// die."
const QRegularExpression g_backstab{
    QStringLiteral(R"(^Suddenly (?<a>.+?) stabs you in the back(?:, you die)?\.$)")};
// The player's own backstab landing, the one stabbed first: "A hillman-warrior makes a strange
// sound but is suddenly very silent, as you place a black runed dagger in his back." (the silent
// one kills); and somebody else's that kills, told to the room.
const QRegularExpression g_yourBackstab{QStringLiteral(
    R"(^(?<t>.+?) makes a strange sound(?: but is suddenly very silent)?, as you place .+? in (?:his|her|its) back\.$)")};
const QRegularExpression g_backstabKill{QStringLiteral(
    R"(^(?<a>.+?) places .+? in the back of (?<t>.+?), resulting in some strange noises, a lot of blood and a corpse\.$)")};
// Setting one up: the player's own start, and somebody sneaking behind the player ("An assassin
// tries to sneak behind you!") or behind somebody else ("Zamdar tries to sneak behind *Malak the
// Orc*...").
const QRegularExpression g_backstabStart{
    QStringLiteral(R"(^You begin to move silently to the back of your victim\.\.\.$)")};
const QRegularExpression g_sneakBehind{
    QStringLiteral(R"(^(?<a>.+?) tries to sneak behind (?:(?<you>you)!|(?<t>.+?)\.\.\.)$)")};
// The victim noticed: detail "sensed" or "caught" (turned on the player).
const QRegularExpression g_backstabFailed{QStringLiteral(
    R"(^Oops, your victim (?:(?<sensed>seems to have sensed a danger)|caught you by surprise)!$)")};
const QRegularExpression g_backstabAvoided{QStringLiteral(
    R"(^(?:(?<t>.+?) easily avoids your backstab|(?<a>.+?) tried to sneak up and backstab you, but you avoid it easily)\.$)")};
const QRegularExpression g_backstabAbsorbed{QStringLiteral(
    R"(^(?!Your (?:[a-z]+ )?tunic shimmers)(?<a>.+?) fails? to backstab (?<t>.+?)\.$)")};
const Refusal g_backstabRefusals[] = {
    {QRegularExpression{QStringLiteral(R"(^You can't backstab a fighting person, too alert!$)")},
     "fighting"},
    {QRegularExpression{QStringLiteral(R"(^Backstab whom\?$)")}, "no-target"},
    {QRegularExpression{QStringLiteral(
         R"(^For a successful backstab you need to be wielding a suitable weapon\.$)")},
     "weapon"},
};

// Rescue: the rescuer takes the attacker's attention off the one rescued. The rescuer's own line
// ("Heroically you come to Eve's rescue!"), the one rescued's ("You are rescued by Gildur (g), you
// are confused!") and the room's ("Kohrn (koh) heroically rescues Malantur (mal)."); the rescuer's
// failure, and the command refused.
const QRegularExpression g_rescueYours{
    QStringLiteral(R"(^Heroically you come to (?<t>.+?)'s? rescue!$)")};
const QRegularExpression g_rescuedYou{
    QStringLiteral(R"(^You are rescued by (?<a>.+?), you are confused!$)")};
const QRegularExpression g_rescues{QStringLiteral(R"(^(?<a>.+?) heroically rescues (?<t>.+?)\.$)")};
const QRegularExpression g_rescueFailed{QStringLiteral(R"(^You fail the rescue\.$)")};
const Refusal g_rescueRefusals[] = {
    {QRegularExpression{QStringLiteral(R"(^Who do you want to rescue\?$)")}, "no-target"},
    {QRegularExpression{QStringLiteral(R"(^But nobody is fighting (?:him|her|it|them)\?$)")},
     "not-fighting"},
};

// Assist: somebody joins a fight on somebody's side, by the assist command or ordered to ("X issues
// the order 'assist'."): "Tâcö joins Ugúlukk (lead)'s fight.", "A mother eagle (AA) joins your
// fight.", the player's own "You assist Ugúlukk (lead).", and the command refused.
const QRegularExpression g_joins{
    QStringLiteral(R"(^(?<a>.+?) joins (?:(?<you>your)|(?<t>.+?)'s?) fight\.$)")};
const QRegularExpression g_youAssist{QStringLiteral(R"(^You assist (?<t>.+?)\.$)")};
const QRegularExpression g_assistRefused{QStringLiteral(R"(^Who do you want to assist\?$)")};

const QRegularExpression g_death{QStringLiteral(
    R"(^(?<w>.+?) (?:is dead! R\.I\.P\.|has drawn (?:his|her|its) last breath! R\.I\.P\.)$)")};
const QRegularExpression g_disappeared{
    QStringLiteral(R"(^(?<w>[\p{L}\p{M}0-9 ()*-]+) disappears into nothing\.$)")};
const QRegularExpression g_youDead{QStringLiteral(R"(^You are dead!\s+Sorry\.\.\.$)")};
// A death cry in the room: "You hear a rooster's death cry as it collapses.", "Your blood freezes
// as you hear *a Dwarf*'s death cry." (the logs survey: some 8,000 lines of the first form, 1,600
// of the second; the user's test of 2026-10-11 saw them in the Log untagged). The tail is optional
// because a pasted or cut line may end at "death cry".
const QRegularExpression g_deathCry{QStringLiteral(
    R"(^(?:You hear|Your blood freezes as you hear) (?<w>.+?)'s? death cry(?: as (?:he|she|it) collapses)?\.?$)")};
// A death in the next room, heard: "You hear a death cry from the south." (the powwow logs, some
// 1,200 lines; "from above"/"from below" too). Nobody is named; `detail` is the direction.
const QRegularExpression g_deathCryAway{QStringLiteral(
    R"(^You hear a death cry from (?:the )?(?<d>north|south|east|west|above|below)\.$)")};
// The player's blow stunned the one fought: "Your victim is shocked by your hit!" (Indemma's live
// test of 2026-10-03, all-2026-10-03-110500.log:973; some 14,000 lines in the powwow logs).
const QRegularExpression g_victimShocked{QStringLiteral(R"(^Your victim is shocked by your hit!$)")};
// The tail is MUME's prognosis, "and will slowly die, if not aided", and nothing else, so that
// "You are stunned by the shine that glimmers in his eyes." is not taken for a condition.
const QRegularExpression g_condition{QStringLiteral(
    R"(^(?:(?<you>You) are|(?<w>.+?) is) (?<c>incapacitated|mortally wounded|stunned)(?:,? (?:and|an|but) will .+)?\.$)")};

// "You muster all of your concentration..." is the same start, and "Struggling against the
// Yellow Face" is how it reads for a character the sun troubles.
const QRegularExpression g_concentrate{QStringLiteral(
    R"(^(?:You start to concentrate|You muster all of your concentration|(?<sun>Struggling against the Yellow Face, you try to concentrate))\.\.\.$)")};
// An older form that names the spell: "You start casting burning hands [quickly]."
const QRegularExpression g_startCasting{
    QStringLiteral(R"(^You start casting (?<s>[a-z' ]+?) ?(?:\[(?<q>[a-z]+)\])?\.$)")};
// A stored spell cast: quick, since it was prepared beforehand.
const QRegularExpression g_recall{QStringLiteral(R"(^You quickly recall your stored spell\.\.\.$)")};
const QRegularExpression g_concentrationBroken{QStringLiteral(
    R"(^(?:Aye! You cannot concentrate any more\.\.\.|Argh! You cannot concentrate any more\.\.\.|You were not able to keep your concentration while moving\.|You lost your concentration[.!]|Ack! You can(?:'t|not) concentrate any ?more(?:\.\.\.|\.)|(?<sun>The cruel light of the sun made you lose your concentration!))$)")};
// Before any concentration began: "resting" when MUME says why, otherwise no detail.
const QRegularExpression g_castRefused{QStringLiteral(
    R"(^(?:You can't concentrate enough while (?<why>resting)\.|Impossible! You can't concentrate enough!?\.|You can't concentrate enough\.|Alas, not enough (?<mana>mana) flows through you\.\.\.)$)")};
// The framing refusals of cast (docs/combat-messages.md in Indemma, section 5d row 30): a spell
// that needs a target typed without one, and a character who knows no spell. The logs have the
// first as "... cast UPon?" four times in 69, from MUME itself, so "upon" is read in any case.
const Refusal g_castFraming[] = {
    {QRegularExpression{QStringLiteral(R"(^What should the spell be cast (?i:upon)\?$)")},
     "no-target"},
    {QRegularExpression{QStringLiteral(R"(^Try learning some spells first!$)")}, "no-spells"},
};
// A spell that went wrong on its caster: "You have a sudden lapse of memory... Your spell
// backfired! You feel drained.", "*X*'s spell backfires, and he squeals in surprise!"
const QRegularExpression g_backfire{QStringLiteral(
    R"(^(?:(?:You have a sudden lapse of memory|You mispronounced the magical words)\.\.\. )?Your spell backfired!(?: You feel (?:drained|exhausted|your life draining away)\.)?$)")};
const QRegularExpression g_backfireOther{
    QStringLiteral(R"(^(?<a>.+?)'s? spell backfires, and (?:he|she|it) squeals in surprise!$)")};
const QRegularExpression g_incantation{
    QStringLiteral(R"(^(?<a>.+?) begins some strange incantations\.\.\.$)")};
// "utters the words 'lightning bolt'", and for a spell of one word "utters the word 'pabraw'".
const QRegularExpression g_utters{QStringLiteral(R"(^(?<a>.+?) utters the words? '(?<w>[^']+)'$)")};

const QRegularExpression g_reciteStart{QStringLiteral(R"(^You start reciting (?<i>.+?)\.$)")};
const QRegularExpression g_reciteDone{QStringLiteral(R"(^You recite (?<i>.+?) which dissolves\.$)")};
const QRegularExpression g_recites{QStringLiteral(R"(^(?<a>.+?) begins to recite (?<i>.+?)\.$)")};
const QRegularExpression g_usePower{
    QStringLiteral(R"(^You attempt to use the power of (?<i>.+?)\.$)")};
const QRegularExpression g_castingHere{QStringLiteral(
    R"(^(?<a>.+?) is (?:standing |sitting |resting )?here,? (?:trying to concentrate|(?<scroll>reciting a scroll))(?:, riding .+?)?(?: \([a-z ]+\))*\.$)")};

struct NODISCARD SkillLine final
{
    QRegularExpression pattern;
    CombatPhaseEnum phase;
    const char *skill;
    const char *quality = "";
    bool unnamed = false;
};

#define SKILL_LINE(re, phase, skill) \
    {QRegularExpression{QStringLiteral(re)}, CombatPhaseEnum::phase, skill}
#define SKILL_STAGE(re, phase, skill, stage) \
    {QRegularExpression{QStringLiteral(re)}, CombatPhaseEnum::phase, skill, stage}
#define SKILL_UNNAMED(re, phase, skill, stage) \
    {QRegularExpression{QStringLiteral(re)}, CombatPhaseEnum::phase, skill, stage, true}

const SkillLine g_skillLines[] = {
    SKILL_LINE(R"(^You try to bind your wounds\.$)", STARTED, "bandage"),
    SKILL_LINE(R"(^(?<a>.+?) successfully binds (?!your ).+? wound\.$)", DONE, "bandage"),
    SKILL_LINE(R"(^(?<a>.+?) fails to bind .+? wound\.$)", BROKEN, "bandage"),
    SKILL_LINE(R"(^(?<a>.+?) tries to bind (?:his|her|its|their) wound, but only makes it worse\.$)",
               BROKEN,
               "bandage"),
    SKILL_LINE(R"(^You begin smearing the thick paste onto your wounds\.$)", STARTED, "smear"),
    SKILL_LINE(R"(^(?<a>.+?) begins smearing some thick paste onto (?:his|her|its|their) wounds\.$)",
               STARTED,
               "smear"),
    SKILL_LINE(R"(^Using .+?, you try to (?:pick|enable) the lock ?\.\.\.$)", STARTED, "pick"),
    SKILL_LINE(R"(^You begin to try to (?:pick|enable) the lock ?\.\.\.$)", STARTED, "pick"),
    SKILL_LINE(R"(^Using .+?, (?<a>(?!you ).+?) tries to (?:pick|enable) .*?lock ?\.\.\.$)",
               STARTED,
               "pick"),
    SKILL_LINE(R"(^(?<a>.+?) skill?fully picks the lock of the (?<i>.+?)\.$)", DONE, "pick"),
    SKILL_LINE(R"(^You stop trying to pick the lock\.$)", BROKEN, "pick"),
    SKILL_LINE(R"(^You failed to pick the lock\.$)", BROKEN, "pick"),
    SKILL_STAGE(R"(^(?<a>.+?) is (?:standing |sitting |resting )?here,? picking a lock\.$)",
                STARTED,
                "pick",
                "midway"),
    SKILL_LINE(R"(^You begin to search(?: ?\.\.\.| .+\.)$)", STARTED, "search"),
    SKILL_LINE(R"(^You start to search for (?<i>.+?)\.$)", STARTED, "reveal"),
    SKILL_LINE(R"(^You lose your bearings and stop searching\.$)", BROKEN, "track"),
    SKILL_LINE(R"(^You carefully examine the ground around you, looking for tracks\.\.\.$)",
               STARTED,
               "track"),
    SKILL_LINE(
        R"(^(?<a>.+?) carefully examines the ground around (?:him|her|it), looking for tracks\.\.\.$)",
        STARTED,
        "track"),
    SKILL_LINE(R"(^You attempt to hide yourself\.$)", STARTED, "hide"),
    SKILL_LINE(R"(^You start butchering (?<i>the corpse(?: of .+?)?)\.$)", STARTED, "butcher"),
    SKILL_LINE(R"(^(?<a>.+?) starts butchering (?<i>the corpse(?: of .+?)?)\.$)",
               STARTED,
               "butcher"),
    SKILL_LINE(R"(^(?<a>.+?) finishes butchering the corpse(?: of .+?)?\.$)", DONE, "butcher"),
    SKILL_LINE(R"(^(?<a>.+?) stops butchering the corpse(?: of .+?)?\.$)", BROKEN, "butcher"),
    SKILL_LINE(R"(^You start taking the scalp from (?<i>the corpse(?: of .+?)?)\.$)",
               STARTED,
               "scalp"),
    SKILL_LINE(R"(^(?<a>.+?) starts taking the scalp from (?<i>the corpse(?: of .+?)?)\.$)",
               STARTED,
               "scalp"),
    SKILL_LINE(R"(^You start draining the blood from (?<i>the corpse(?: of .+?)?) into your .+\.$)",
               STARTED,
               "drain"),
    SKILL_LINE(
        R"(^(?<a>.+?) starts draining the blood from (?<i>the corpse(?: of .+?)?) into (?:his|her|its|their) .+\.$)",
        STARTED,
        "drain"),
    SKILL_LINE(R"(^You gather wood and prepare a pyre\.$)", STARTED, "pyre"),
    SKILL_LINE(R"(^(?<a>.+?) gathers wood and prepares a pyre\.$)", STARTED, "pyre"),
    SKILL_LINE(R"(^Flames rise quickly as (?<a>.+?) sets fire to the corpses?\.$)", DONE, "pyre"),
    SKILL_LINE(R"(^You start crushing the plant\.$)", STARTED, "crush"),
    SKILL_LINE(R"(^(?<a>.+?) starts crushing a plant\.$)", STARTED, "crush"),
    SKILL_LINE(R"(^You start mixing the contents of (?<i>.+?)\.$)", STARTED, "mix"),
    SKILL_LINE(R"(^(?<a>.+?) starts mixing some stuff in (?<i>.+?)\.$)", STARTED, "mix"),
    SKILL_LINE(R"(^You stop mixing the contents of .+\.$)", BROKEN, "mix"),
    SKILL_LINE(R"(^You put all your weight against the (?<i>.+?), trying to (?:open|close) it\.$)",
               STARTED,
               "push"),
    SKILL_LINE(R"(^You try to help the (?<i>.+?) (?:open|close)\.$)", STARTED, "push"),
    SKILL_LINE(
        R"(^(?<a>.+?) puts all (?:his|her|its|their) weight against the (?<i>.+?), trying to (?:open|close) it\.$)",
        STARTED,
        "push"),
    SKILL_LINE(
        R"(^With a powerful magical gesture, and uttering ancient words of power, you draw upon the corrupting influence of the servants of Morgoth\.$)",
        STARTED,
        "corrupt"),
    SKILL_UNNAMED(R"(^In response, a strange black aura begins to form around the (?<i>.+?)\.\.\.$)",
                  STEP,
                  "corrupt",
                  "aura"),
    SKILL_STAGE(
        R"(^You try to channel the powers of darkness into the (?<i>.+?), which seems to resist with every ounce of its strength\.$)",
        STEP,
        "corrupt",
        "resist"),
    SKILL_STAGE(
        R"(^Suddenly you scream, as painful arcs of lightning jump back and forth between the altar, the .+? and you\.$)",
        STEP,
        "corrupt",
        "lightning"),
    SKILL_STAGE(R"(^The contest of will between you and the (?<i>.+?) slowly continues\.$)",
                STEP,
                "corrupt",
                "contest"),
    SKILL_UNNAMED(R"(^With a thundering noise, (?<i>.+?) is twisted into .+\.$)", DONE, "corrupt", ""),
    SKILL_STAGE(
        R"(^(?<a>.+?) screams loudly and staggers, as lightning arcs through (?:his|her|its|their) body\.$)",
        STEP,
        "corrupt",
        "lightning"),
    SKILL_STAGE(
        R"(^(?<a>.+?) grows pale, as s?he draws on every ounce of (?:his|her|its|their) stamina\.$)",
        STEP,
        "corrupt",
        "contest"),
    SKILL_LINE(R"(^(?<a>.+?) cackles as (?<i>.+?) is twisted into .+\.$)", DONE, "corrupt"),
    SKILL_LINE(R"(^A nucleus of pure energy coalesces in front of you\.\.\.$)", STARTED, "focus"),
    SKILL_STAGE(R"(^When the pain and the horror reach a terrifying climax, you collapse\.$)",
                STEP,
                "focus",
                "collapse"),
    SKILL_UNNAMED(R"(^Suddenly a white light fills the room with a peaceful aura\.+$)",
                  STEP,
                  "focus",
                  "light"),
    SKILL_LINE(R"(^You extract the matter from the .+? and create your focus\.+$)", DONE, "focus"),
};

#undef SKILL_UNNAMED
#undef SKILL_STAGE
#undef SKILL_LINE

const char *const g_spellNames[] = {
    "armour",
    "black breath",
    "bless",
    "blindness",
    "block door",
    "break door",
    "breath of briskness",
    "burning hands",
    "call familiar",
    "call lightning",
    "charm",
    "chill touch",
    "colour spray",
    "control weather",
    "corrupt",
    "create focus",
    "create food",
    "create light",
    "create water",
    "cure blindness",
    "cure critic",
    "cure disease",
    "cure light",
    "cure serious",
    "curse",
    "darkness",
    "detect evil",
    "detect invisibility",
    "detect magic",
    "detect poison",
    "dispel evil",
    "dispel magic",
    "divination",
    "earthquake",
    "enchant",
    "energy drain",
    "fear",
    "find the path",
    "fireball",
    "harm",
    "heal",
    "hold",
    "identify",
    "lightning bolt",
    "locate",
    "locate life",
    "locate magic",
    "magic blast",
    "magic missile",
    "night vision",
    "poison",
    "portal",
    "protection from evil",
    "raise dead",
    "remove curse",
    "remove poison",
    "sanctuary",
    "scry",
    "sense life",
    "shield",
    "shocking grasp",
    "shroud",
    "silence",
    "sleep",
    "smother",
    "store",
    "strength",
    "summon",
    "teleport",
    "transfer",
    "ventriloquate",
    "watch room",
    "word of recall",
};

/// What an observer hears when the caster's language is not one they know: MUME garbles the
/// spell's name, one fixed form per spell, as many words as the name has. The table is
/// docs/combat-messages.md section 6.5 in Indemma, inferred from the effect line that follows in
/// 1,035 logs of 2013-2026; the weakest mappings are cure light (8 of 13 effect lines agree),
/// portal (3 of 5), blindness (74 of 91) and cure serious (43 of 53). The client-made forms some
/// players see instead ("<-~~~~ bolt ~~~~->") are not MUME's and are not here.
struct NODISCARD Incantation final
{
    const char *words;
    const char *spell;
};

const Incantation g_incantations[] = {
    {"diesilla barh", "lightning bolt"},
    {"zabrahpdjatz", "earthquake"},
    {"qahijf gsfal", "colour spray"},
    {"eugszr zzur", "dispel evil"},
    {"yufzbarr", "fireball"},
    {"mosailla paieg", "burning hands"},
    {"noselacri", "blindness"},
    {"judicandus dies", "cure light"},
    {"pabraw", "harm"},
    {"braqt eaaf", "block door"},
    {"judicandus gzfuajg", "cure serious"},
    {"gpaqtuio ofags", "shocking grasp"},
    {"bfzahp ay bfugtizgg", "breath of briskness"},
    {"gwahpzf", "smother"},
    {"waouq wuggurz", "magic missile"},
    {"grzzs", "sleep"},
    {"gaiqhjabral", "sanctuary"},
    {"pzar", "heal"},
    {"eabratizgg", "darkness"},
    {"qfzahz yaae", "create food"},
    {"qpurr hajqp", "chill touch"},
    {"safhar", "portal"},
};

/// The spell uttered: the words themselves when the observer understood them, the spell the
/// incantation stands for when they did not and the table knows it, else the words as heard.
NODISCARD QString spellUttered(const QString &words)
{
    for (const Incantation &incantation : g_incantations) {
        if (words.compare(QLatin1String(incantation.words), Qt::CaseInsensitive) == 0) {
            return QString::fromLatin1(incantation.spell);
        }
    }
    return words;
}

const QRegularExpression g_stunned{
    QStringLiteral(R"(^You are stunned and cannot realize what is going on!$)")};
const QRegularExpression g_sleepy{QStringLiteral(R"(^You feel sleepy\.$)")};
const QRegularExpression g_stood{QStringLiteral(R"(^You stand up\.$)")};
// Thrown down: by an earthquake ("You fall, and hit yourself!", which the help files give as the
// earthquake's line for the one it throws), or by the ground giving way.
const QRegularExpression g_fell{QStringLiteral(
    R"(^(?:(?<quake>You fall, and hit yourself)|You lose your balance and fall)!$)")};
// A thrown pouch of powder.
const QRegularExpression g_flash{
    QStringLiteral(R"(^An extremely bright flash of light stuns you!$)")};

/// Lasting effects taking hold, wearing off and being renewed, heals landing, and the harmful
/// states that are conditions. Each line is MUME's own as the logs and the help show it. A named
/// group "w" is the one it is on; without one it is the player.
///
/// The detail is MUME's own name for the effect, as `stat` lists it, lowercase ("detect magic",
/// "battle glory"), except "poisoned" and "blind", which `stat` calls "poison" and "blindness":
/// CharAffects.cpp holds the one table that brings the two together.
///
/// Where the later lines come from (<powwow>; "magic.pow" is pow/magic.pow, "tmp"
/// is pow/send/tmp/magic.pow, logs are under logs/):
/// - "revitalized" beside "revitalised": pow/send/magic.pow:27,30; the logs have the z 3454
///   times and the s 88 (archives/log-2005.09.05-19.23.16.txt:1371);
/// - sense life renewed: magic.pow:39; nelly.mov:18427;
/// - shroud renewed: tmp:368; archives/log-2006.05.20-01.28.11.txt:74820;
/// - detect magic: magic.pow:44-46; archives/log-2005.09.05-19.23.16.txt:258;
/// - tiredness, haggardness, lethargy: magic.pow:47-52; lethargy's "vanishes" is
///   moria.gjurza.mov:104199;
/// - depression: magic.pow:55-56; archives/log-2005.09.05-19.23.16.txt:68226 (MUME breaks the
///   line after "has", so both the first half and the whole are read);
/// - night vision wearing off: magic.pow:58; logs/Moria_Whitey_Escape.txt:2019;
/// - detect invisibility wearing off: tmp:404; Mochomurka/.../logs/haste.txt:27;
/// - battle glory: magic.pow:61-62; Mochomurka/.../logs/wpriest.txt:145; old/!best/log.txt:1886;
/// - blood of Sauron wearing off: magic.pow:64 only (what it says taking hold is not known);
/// - watch room: tmp:399-400; archives/log-2005.09.29-03.25.26.txt:10430 and :12160 (the room's
///   key in brackets before the line);
/// - disorientation: tmp:389-390 only, in no log;
/// - protection from evil: old/!best/orodreth.txt:4945; logs/deacondies.txt:653;
/// - Orkish draught: archives/log-2005.09.07-02.50.20.txt:2841 and :53549 (`stat` lists it
///   after the first line in 145 of 185 cases and no longer after the second in 150 of 157);
/// - panic wearing off: logs/deacondies.txt:652 (`stat` listed panic before "You feel bolder."
///   in 1995 of 2781 cases and not after it in 2191 of 2615). What starts it is a flight, which
///   says nothing of its own.
///
/// "Your eyes tingle." is deliberately not here: it is what night vision says taking hold
/// (old/!best/orod3.txt:814-819), and detect invisibility (archives/log-2005.09.06-14.57.57.txt:
/// 2655-2659), and what a cure blindness on somebody who sees says
/// (archives/log-2006.04.24-13.45.52.txt:4723), so the line does not say which effect it is.
struct NODISCARD AffectLine final
{
    QRegularExpression pattern;
    CombatKindEnum kind;
    CombatPhaseEnum phase;
    const char *detail;
    /// The event's effect, for a wound tended: its new state. A named group "e" in the
    /// pattern gives it instead, lowercase.
    const char *effect = nullptr;
    /// The after-effect the line starts as it ends `detail` (afterEffectOf()).
    const char *then = nullptr;
};

#define HEAL_LINE(re, strength) \
    {QRegularExpression{QStringLiteral(re)}, \
     CombatKindEnum::AFFECT, \
     CombatPhaseEnum::UP, \
     "heal", \
     strength}
#define AFFECT_LINE(re, phase, detail) \
    {QRegularExpression{QStringLiteral(re)}, CombatKindEnum::AFFECT, CombatPhaseEnum::phase, detail}
#define AFTER_LINE(re, detail, then) \
    {QRegularExpression{QStringLiteral(re)}, \
     CombatKindEnum::AFFECT, \
     CombatPhaseEnum::DOWN, \
     detail, \
     nullptr, \
     then}
#define CONDITION_LINE(re, detail) \
    {QRegularExpression{QStringLiteral(re)}, \
     CombatKindEnum::CONDITION, \
     CombatPhaseEnum::NONE, \
     detail}
/// The player's own wound tended: an AFFECT with detail "wound", no phase, and the wound's new
/// state as the effect (CharAffectsTracker picks the wound it is about).
#define WOUND_LINE(re, effect) \
    {QRegularExpression{QStringLiteral(re)}, \
     CombatKindEnum::AFFECT, \
     CombatPhaseEnum::NONE, \
     "wound", \
     effect}

const AffectLine g_affectLines[] = {
    AFFECT_LINE(R"(^A blue transparent wall slowly appears around you\.$)", UP, "armour"),
    AFFECT_LINE(R"(^You feel less protected\.$)", DOWN, "armour"),
    AFFECT_LINE(R"(^Your magic armour is revitali[sz]ed\.$)", REFRESH, "armour"),
    AFFECT_LINE(R"(^You feel protected\.$)", UP, "shield"),
    AFFECT_LINE(R"(^Your magical shield wears off\.$)", DOWN, "shield"),
    AFFECT_LINE(R"(^Your protection is revitali[sz]ed\.$)", REFRESH, "shield"),
    AFFECT_LINE(R"(^Your control on (?<w>.+?) is renewed!$)", REFRESH, "charm"),
    AFFECT_LINE(R"(^You start glowing\.$)", UP, "sanctuary"),
    AFFECT_LINE(R"(^(?<w>.+?) is surrounded by a (?:dim |brilliant )?white aura\.$)",
                UP,
                "sanctuary"),
    AFFECT_LINE(R"(^The white aura around your body fades\.$)", DOWN, "sanctuary"),
    AFFECT_LINE(R"(^Your aura glows more intensely\.$)", REFRESH, "sanctuary"),
    AFFECT_LINE(R"(^You begin to feel the light of Aman shine upon you\.$)", UP, "bless"),
    AFFECT_LINE(R"(^The light of Aman fades away from you\.$)", DOWN, "bless"),
    AFFECT_LINE(R"(^You feel a renewed light shine upon you\.$)", REFRESH, "bless"),
    AFFECT_LINE(R"(^You feel stronger\.$)", UP, "strength"),
    AFFECT_LINE(R"(^You feel weaker\.$)", DOWN, "strength"),
    AFFECT_LINE(R"(^The duration of the strength spell has been improved\.$)", REFRESH, "strength"),
    AFFECT_LINE(R"(^An energy begins to flow within your legs as your body becomes lighter\.$)",
                UP,
                "breath of briskness"),
    AFFECT_LINE(R"(^Your legs feel heavier\.$)", DOWN, "breath of briskness"),
    AFFECT_LINE(R"(^The energy in your legs is refreshed\.$)", REFRESH, "breath of briskness"),
    AFFECT_LINE(R"(^You are surrounded by a misty shroud\.$)", UP, "shroud"),
    AFFECT_LINE(R"(^You feel yourself exposed\.$)", DOWN, "shroud"),
    AFFECT_LINE(R"(^Your misty shroud is renewed\.$)", REFRESH, "shroud"),
    AFFECT_LINE(R"(^You feel your awareness improve\.$)", UP, "sense life"),
    AFFECT_LINE(R"(^You feel less aware of your surroundings\.$)", DOWN, "sense life"),
    AFFECT_LINE(R"(^Your awareness is refreshed\.$)", REFRESH, "sense life"),
    AFFECT_LINE(R"(^You become sensitive of magical auras\.$)", UP, "detect magic"),
    AFFECT_LINE(R"(^Your perception of magical auras wears off\.$)", DOWN, "detect magic"),
    AFFECT_LINE(R"(^Your awareness of magical auras is renewed\.$)", REFRESH, "detect magic"),
    AFFECT_LINE(R"(^Your vision blurs\.$)", DOWN, "night vision"),
    AFFECT_LINE(R"(^The detect invisible wears off\.$)", DOWN, "detect invisibility"),
    AFFECT_LINE(R"(^Hearing the horn blow, you feel your urge to battle increase!$)",
                UP,
                "battle glory"),
    AFFECT_LINE(R"(^You feel your newfound strength leaving you again\.$)", DOWN, "battle glory"),
    AFFECT_LINE(R"(^The warm taste of blood in your mouth vanishes\.$)", DOWN, "blood of sauron"),
    AFFECT_LINE(R"(^You have a righteous feeling!$)", UP, "protection from evil"),
    AFFECT_LINE(R"(^You feel less righteous\.$)", DOWN, "protection from evil"),
    // A watch room's line may have the room's key before it: "[xanscasoebb] Your awareness
    // decreases."
    AFFECT_LINE(R"(^You feel aware of this (?:place|room)\.$)", UP, "watch room"),
    AFFECT_LINE(R"(^(?:\[\w+\] )?Your awareness decreases\.$)", DOWN, "watch room"),
    AFFECT_LINE(R"(^The draught burns down your throat, and a fiery feeling fills your limbs\.$)",
                UP,
                "orkish draught"),
    AFFECT_LINE(R"(^As the warmth of the draught recedes from your limbs, you feel less energetic\.$)",
                DOWN,
                "orkish draught"),
    // What a spell leaves behind when it wears off or backfires, and a flight's panic ending.
    AFFECT_LINE(
        R"(^You feel your muscles relax and your pulse slow as the strength that welled within you subsides\.$)",
        UP,
        "tiredness"),
    AFFECT_LINE(R"(^You feel your muscles regain some of their former energy\.$)",
                DOWN,
                "tiredness"),
    AFFECT_LINE(
        R"(^You feel a sudden flash of dizziness causing you to pause before getting your directional bearings back\.$)",
        UP,
        "haggardness"),
    AFFECT_LINE(R"(^You feel steadier now\.$)", DOWN, "haggardness"),
    AFFECT_LINE(
        R"(^You feel a sudden loss of energy as the power that once mingled with your own (?:has now vanished|vanishes)\.$)",
        UP,
        "lethargy"),
    AFFECT_LINE(R"(^You feel your magic energy coming back to you\.$)", DOWN, "lethargy"),
    AFFECT_LINE(
        R"(^Alas, you reali[sz]e that yet again the mighty knowledge of drowned \S+ has(?: been lost\.\.\. Despair settles on you\.)?$)",
        UP,
        "depression"),
    AFFECT_LINE(R"(^Your heart feels lighter\.$)", DOWN, "depression"),
    AFFECT_LINE(
        R"(^A haze seems to cloud your eyes, blurring your vision, making it difficult for you to see anything clearly\.$)",
        UP,
        "disorientation"),
    AFFECT_LINE(R"(^You feel less disoriented\.$)", DOWN, "disorientation"),
    AFFECT_LINE(R"(^You feel bolder\.$)", DOWN, "panic"),
    // The rest of the library (docs/frontend-affect-library.md): lines from the powwow logs
    // (archives 2005-2006) and the user's own powwow actions where no log had them.
    AFFECT_LINE(R"(^You feel cured\.$)", DOWN, "disease"),
    AFFECT_LINE(R"(^The grip on your lungs recedes\.$)", DOWN, "smother"),
    AFFECT_LINE(R"(^You feel warmer\.$)", DOWN, "chill touch"),
    AFFECT_LINE(R"(^(?:The drowsiness completely overwhelms you\.|You feel very sleepy\.\.\. zzzzzz)$)",
                UP,
                "sleep"),
    AFFECT_LINE(R"(^You feel less tired\.$)", DOWN, "sleep"),
    AFFECT_LINE(R"(^You are paraly[sz]ed!$)", UP, "paralysis"),
    AFFECT_LINE(R"(^You can move again\.$)", DOWN, "paralysis"),
    // Hunger and thirst: stat lists them. The first line starts it, the second repeats while it
    // lasts (a refresh, so the repeat does not restart the clock). Nothing says it ended: eating
    // or drinking says "You are full." for both.
    AFFECT_LINE(R"(^You begin to feel hungry\.$)", UP, "hunger"),
    AFFECT_LINE(R"(^You are hungry\.$)", REFRESH, "hunger"),
    AFFECT_LINE(R"(^You begin to feel thirsty\.$)", UP, "thirst"),
    AFFECT_LINE(R"(^You are thirsty\.$)", REFRESH, "thirst"),
    // The user's powwow actions; no log line (detect evil, antidote). Detect evil's own down line
    // is the watch room's "Your awareness decreases.", so it is not told apart.
    AFFECT_LINE(R"(^You feel aware of all that is foul and evil\.$)", UP, "detect evil"),
    AFFECT_LINE(R"(^You feel a strange taste in your mouth\.$)", DOWN, "antidote"),
    // Community-observed lines (FEAT.419 in Indemma, its ADR 0184): the timer table of Khazdul's
    // mumecockpit (github.com/Khazdul/mumecockpit, lua/core/affects_data.lua at 0fffa08b), which
    // the user allows to copy; no powwow log had them. Where one line ends an effect and starts
    // its after-effect (second wind and winded, the haste tea, heightened senses, dark aura), it
    // is an AFTER_LINE: the end of the first, and afterEffectOf() the start of the second
    // (Indemma FEAT.677). Not taken: "Your eyes
    // tingle." (ambiguous, above), "A warm feeling runs through your body." (antidote here, a
    // failed potion in another tool, poison's end in a longer wording), "You are full." (hunger
    // and thirst alike), "You completely drain..." (no subject), the two robes (one end line
    // for both).
    AFFECT_LINE(R"(^Your awareness of evil is refreshed\.$)", REFRESH, "detect evil"),
    AFFECT_LINE(R"(^You sense the red in your vision disappear\.$)", DOWN, "detect evil"),
    AFFECT_LINE(R"(^Your night vision is refreshed\.$)", REFRESH, "night vision"),
    AFFECT_LINE(R"(^You feel a renewed righteousness\.$)", REFRESH, "protection from evil"),
    AFFECT_LINE(R"(^You feel more exposed\.$)", DOWN, "shroud"),
    AFFECT_LINE(R"(^You feel a pleasant warmth filling your limbs\.$)", UP, "miruvor"),
    AFFECT_LINE(R"(^The warmth of the cordial slowly leaves your body\.$)", DOWN, "miruvor"),
    AFFECT_LINE(R"(^You feel a surge of power\.$)", UP, "blood of sauron"),
    AFFECT_LINE(R"(^An icy gust of wind makes you shiver with cold\.$)", UP, "chill touch"),
    AFFECT_LINE(R"(^Your lungs seem to burst as .+$)", UP, "smother"),
    AFFECT_LINE(R"(^You do not feel hungry anymore\.$)", DOWN, "hunger"),
    AFFECT_LINE(
        R"(^(?:You do not feel thirsty anymore|You are not thirsty anymore|You feel less thirsty)\.$)",
        DOWN,
        "thirst"),
    AFFECT_LINE(R"(^You are filled with anger!$)", UP, "anger"),
    AFFECT_LINE(R"(^Your focus sharpens as you share (?:an enslaved shadow|a dreadful warg)\b.*$)",
                UP,
                "shadow-link"),
    AFFECT_LINE(R"(^Your link to the wraith-world disappears\.$)", DOWN, "shadow-link"),
    AFFECT_LINE(R"(^A spectral energy courses through your veins\.$)", UP, "spectral health"),
    AFFECT_LINE(R"(^The spectral energy sustaining your health wanes\.$)", DOWN, "spectral health"),
    AFFECT_LINE(R"(^Your burden is (?:really heavy|sheer torture)\.$)", UP, "heavy burden"),
    AFFECT_LINE(R"(^(?:Your load feels light|Your burden is no longer all that heavy)\.$)",
                DOWN,
                "heavy burden"),
    AFFECT_LINE(R"(^As you remove the amulet, a cloud descends over your mind\.$)", UP, "torpor"),
    AFFECT_LINE(R"(^You feel much better now\.$)", DOWN, "torpor"),
    AFFECT_LINE(
        R"(^As you drink from the murky river, a wave of exhaustion sweeps over you and you are cast into a deep sleep\.$)",
        UP,
        "dreaming"),
    AFFECT_LINE(
        R"(^(?:A deep fog recedes from your sleep, and you feel once again able to wake|The visions end abruptly and your mind reels from the shock)\.$)",
        DOWN,
        "dreaming"),
    AFFECT_LINE(R"(^Tethel gently ties a blindfold over your eyes\.$)", UP, "blindfolded"),
    AFFECT_LINE(R"(^Tethel removes your blindfold and helps you disembark\.$)", DOWN, "blindfolded"),
    AFFECT_LINE(R"(^You feel your Master's strength join your own\.$)", UP, "shadow-veil"),
    AFFECT_LINE(R"(^You feel your Master's strength refreshed\.$)", REFRESH, "shadow-veil"),
    AFFECT_LINE(R"(^Your Master's strength leaves you\.$)", DOWN, "shadow-veil"),
    AFFECT_LINE(R"(^You feel comfortable\.$)", UP, "comfortable"),
    AFFECT_LINE(R"(^You no longer feel comfortable\.$)", DOWN, "comfortable"),
    AFFECT_LINE(R"(^You're starting to feel very comfortable\.$)", UP, "very comfortable"),
    AFFECT_LINE(R"(^(?:You no longer feel very comfortable|You feel slightly less comfortable)\.$)",
                DOWN,
                "very comfortable"),
    AFFECT_LINE(R"(^You feel a surge of energy as you gain a second wind\.$)", UP, "second wind"),
    AFTER_LINE(R"(^Your energy wanes as your second wind fades\.$)", "second wind", "winded"),
    AFFECT_LINE(R"(^You feel less winded\.$)", DOWN, "winded"),
    AFFECT_LINE(R"(^As you drink the tea, your muscles begin to quiver and twitch\.$)", UP, "haste"),
    AFTER_LINE(R"(^You feel less hasty\.$)", "haste", "haste recovery"),
    AFFECT_LINE(R"(^Your muscles feel normal again\.$)", DOWN, "haste recovery"),
    AFFECT_LINE(
        R"(^You quaff the potion and a pounding fills your head, but it is soon replaced with calm, sharp focus\.$)",
        UP,
        "heightened senses"),
    AFTER_LINE(R"(^Your new-found clarity fades and is replaced by a slight headache\.$)",
               "heightened senses",
               "faded senses"),
    AFFECT_LINE(R"(^The prickly feeling behind your eyes dissipates\.$)", DOWN, "faded senses"),
    AFFECT_LINE(R"(^You are surrounded by a murky aura\.$)", UP, "dark aura"),
    AFTER_LINE(R"(^The dark aura surrounding you fades\.$)", "dark aura", "faded dark aura"),
    AFFECT_LINE(R"(^The last vestiges of darkness surrounding you dissipates\.$)",
                DOWN,
                "faded dark aura"),
    HEAL_LINE(R"(^Your scratches and bruises disappear\.$)", "cure light"),
    HEAL_LINE(R"(^You begin to see scars fade away and a feeling of health comes over you\.$)",
              "cure serious"),
    HEAL_LINE(R"(^You can feel the broken bones within you heal and reshape themselves\.$)",
              "cure critic"),
    HEAL_LINE(R"(^A warm feeling fills your body\.$)", "heal"),
    HEAL_LINE(R"(^You feel a surge of healing power flow through you\.$)", "stone"),
    HEAL_LINE(R"(^You heal yourself\.$)", "heal"),
    HEAL_LINE(R"(^You heal (?<w>.+?)\.$)", "heal"),
    HEAL_LINE(R"(^(?<w>.+?) heals (?:himself|herself|itself)\.$)", "heal"),
    HEAL_LINE(R"(^.+? heals (?<w>.+?)\.$)", "heal"),
    AFFECT_LINE(R"(^(?<w>.+?) glows briefly as healing energy flows into (?:him|her|it)\.$)",
                UP,
                "heal"),
    AFFECT_LINE(R"(^(?<w>.+?) looks better\.$)", UP, "heal"),
    // Poison: arachnia, venom, psylonia; and remove poison.
    CONDITION_LINE(
        R"(^(?:Your|(?<w>.+?)'s?) body turns numb as the poison speeds to (?:your|his|her|its) brain!$)",
        "poisoned"),
    CONDITION_LINE(R"(^The venom (?:enters your body|runs into your veins)!$)", "poisoned"),
    CONDITION_LINE(R"(^(?<w>.+?) is shaken with spasm as the venom enters (?:his|her|its) body!$)",
                   "poisoned"),
    CONDITION_LINE(R"(^You suddenly feel a terrible headache!$)", "poisoned"),
    AFFECT_LINE(R"(^A warm feeling runs through your body, you feel better\.$)", DOWN, "poisoned"),
    CONDITION_LINE(R"(^(?:You bleed|(?<w>.+?) bleeds) from open wounds\.$)", "bleeding"),
    CONDITION_LINE(R"(^You wish that your wounds would stop BLEEDING so much!$)", "bleeding"),
    CONDITION_LINE(R"(^You really wish that your wounds wouldn't BLEED so much!$)", "bleeding"),
    CONDITION_LINE(R"(^You bleed from your many wounds\.$)", "bleeding"),
    // The player's own wound bound or cleaned, by the player ("You try to bind your wounds.")
    // or by somebody tending it ("Sedoha (Se) starts tending your wounds."). How well it is
    // bound comes as "Your wound is now ...", and "successfully binds" after it or alone; the
    // failures ("You fail to bind your wound.", "You try to bind your wound but only make it
    // worse.") change nothing known and are not read. "You successfully bind the wound." is
    // somebody else's wound (after "firstaid trori"). Logs-survey templates t013303, t015454,
    // t058349 and their neighbours.
    WOUND_LINE(R"(^Your wound is now (?<e>poorly bound|bound up|bound UP|securely bound)\.$)",
               nullptr),
    WOUND_LINE(R"(^You successfully bind your wound\.$)", "bound"),
    WOUND_LINE(R"(^.+? successfully binds your wound\.$)", "bound"),
    WOUND_LINE(R"(^You (?:barely )?(?:manage to )?clean your wound\.$)", "clean"),
    WOUND_LINE(R"(^You don't have any wounds to bind\.$)", "none unbound"),
    // Webs.
    CONDITION_LINE(R"(^You fight the web to get free, but just become more entangled\.$)",
                   "entangled"),
    CONDITION_LINE(R"(^You try to break free, but stay entangled to (?:foul spider webs|something)\.$)",
                   "entangled"),
    CONDITION_LINE(R"(^Thick, sticky cobwebs stick to your limbs, preventing you from moving\.$)",
                   "entangled"),
    CONDITION_LINE(
        R"(^(?<w>.+?) struggles to free (?:himself|herself|itself) from the thick cobwebs\.$)",
        "entangled"),
    AFFECT_LINE(R"(^You break free as the cobwebs around you go up in flames\.$)",
                DOWN,
                "entangled"),
    CONDITION_LINE(R"(^(?<w>.+?) seems to be blinded!$)", "blind"),
    CONDITION_LINE(R"(^You have been blinded!$)", "blind"),
    AFFECT_LINE(R"(^(?:You feel a cloak of blindness dissolve\.|Your vision returns!)$)",
                DOWN,
                "blind"),
};

#undef AFFECT_LINE
#undef CONDITION_LINE
#undef HEAL_LINE

/// "you" for the player in any grammatical form, otherwise the name without its group label.
NODISCARD QString who(QString name)
{
    name = name.trimmed();
    if (name.compare(QStringLiteral("you"), Qt::CaseInsensitive) == 0
        || name.compare(QStringLiteral("your"), Qt::CaseInsensitive) == 0) {
        return QStringLiteral("you");
    }
    name.remove(g_label);
    return name;
}

NODISCARD QString withoutArticle(QString item)
{
    item.remove(g_article);
    return item;
}

/// A verb or effect as MUME conjugates it for a third person, back to its base form:
/// "slashes" to "slash", "tickles" to "tickle", "hits" to "hit".
NODISCARD QString base(const QString &word)
{
    for (const char *ending : {"ches", "shes", "sses"}) {
        if (word.endsWith(QLatin1String(ending)) && word.length() > 4) {
            return word.left(word.length() - 2);
        }
    }
    if (word.endsWith(QLatin1Char('s')) && word.length() > 2) {
        return word.left(word.length() - 1);
    }
    return word;
}

/// A direction as the exits name it: "above" is "up", "below" is "down", the compass points as
/// they are, in lower case.
NODISCARD QString directionOf(const QString &way)
{
    const QString lower = way.toLower();
    return lower == QStringLiteral("above")   ? QStringLiteral("up")
           : lower == QStringLiteral("below") ? QStringLiteral("down")
                                              : lower;
}

NODISCARD CombatEvent make(const CombatKindEnum kind, const QString &text)
{
    CombatEvent event;
    event.kind = kind;
    event.text = text;
    return event;
}

/// One side of a blow from a pattern that has a group for the player ("you", "your") beside the
/// group for a name: "you" when the first matched, otherwise the name.
NODISCARD QString side(const QRegularExpressionMatch &m,
                       const QStringView you,
                       const QStringView name)
{
    return m.captured(you).isEmpty() ? who(m.captured(name)) : QStringLiteral("you");
}

NODISCARD CombatEvent blow(const BlowOutcomeEnum outcome,
                           const QString &line,
                           const QString &actor,
                           const QString &target)
{
    CombatEvent event = make(CombatKindEnum::BLOW, line);
    event.outcome = outcome;
    event.actor = actor;
    event.target = target;
    return event;
}

} // namespace

std::optional<CombatEvent> parseCombatLine(const QString &raw)
{
    QString line = line_text::trimmedWithoutTwiddlers(raw);
    line.remove(g_annotation);
    if (line.isEmpty()) {
        return std::nullopt;
    }

    QRegularExpressionMatch m;

    if ((m = g_shimmer.match(line)).hasMatch() || (m = g_shimmerOther.match(line)).hasMatch()) {
        // Tried before anything else: the wearer's line otherwise reads as a miss by "Your ebony
        // tunic shimmers as a mother eagle".
        CombatEvent event = blow(BlowOutcomeEnum::DODGE,
                                 line,
                                 who(m.captured(u"a")),
                                 m.captured(u"t").isEmpty() ? QStringLiteral("you")
                                                            : who(m.captured(u"t")));
        event.verb = m.captured(u"v");
        if (event.verb == QStringLiteral("engage")) {
            event.phase = CombatPhaseEnum::ATTEMPT;
        }
        event.effect = m.captured(u"item");
        event.detail = QStringLiteral("shimmer");
        return event;
    }
    for (const SpecialLine &special : g_specials) {
        if ((m = special.pattern.match(line)).hasMatch()) {
            CombatEvent event = make(CombatKindEnum::SPECIAL, line);
            event.actor = who(m.captured(u"a"));
            if (!m.captured(u"you").isEmpty()) {
                event.target = QStringLiteral("you");
            } else if (m.capturedStart(u"t") >= 0) {
                event.target = who(m.captured(u"t"));
            }
            event.detail = QString::fromLatin1(special.detail);
            return event;
        }
    }
    for (const RideLine &ride : g_rides) {
        if ((m = ride.pattern.match(line)).hasMatch()) {
            CombatEvent event = make(CombatKindEnum::RIDE, line);
            event.actor = m.capturedStart(u"a") >= 0 ? who(m.captured(u"a")) : QStringLiteral("you");
            event.target = who(m.captured(u"m"));
            event.detail = QString::fromLatin1(ride.detail);
            return event;
        }
    }
    if ((m = g_farHowl.match(line)).hasMatch()) {
        CombatEvent event = make(CombatKindEnum::SPECIAL, line);
        event.detail = QStringLiteral("far-howl");
        event.direction = directionOf(m.captured(u"d"));
        return event;
    }
    if ((m = g_tailSlap.match(line)).hasMatch()) {
        CombatEvent event = make(CombatKindEnum::BASH, line);
        event.actor = who(m.captured(u"a"));
        event.target = m.captured(u"you").isEmpty() ? who(m.captured(u"t")) : QStringLiteral("you");
        event.detail = QStringLiteral("tail");
        return event;
    }
    if ((m = g_defended.match(line)).hasMatch()) {
        // Told from the defender's side: "You swiftly dodge X's attempt". Tried before a hit,
        // which "You block X's attempt to cleave your head." would otherwise read as.
        const QString how = m.captured(u"how");
        const bool dodged = how.startsWith(QLatin1String("dodge"));
        CombatEvent event = blow(dodged ? BlowOutcomeEnum::DODGE : BlowOutcomeEnum::PARRY,
                                 line,
                                 side(m, u"ayou", u"a"),
                                 side(m, u"dyou", u"d"));
        event.verb = m.captured(u"v");
        event.part = m.captured(u"p");
        if (how.startsWith(QLatin1String("block"))) {
            event.detail = QStringLiteral("block");
        }
        return event;
    }
    if ((m = g_hit.match(line)).hasMatch()) {
        CombatEvent event = blow(BlowOutcomeEnum::HIT,
                                 line,
                                 who(m.captured(u"a")),
                                 side(m, u"you", u"t"));
        event.quality = m.captured(u"q");
        event.verb = base(m.captured(u"v"));
        event.part = m.captured(u"p");
        event.severity = m.captured(u"s");
        event.effect = m.captured(u"frag").isEmpty() ? base(m.captured(u"e"))
                                                     : QStringLiteral("fragment");
        return event;
    }
    if ((m = g_tries.match(line)).hasMatch()) {
        const BlowOutcomeEnum outcome = !m.captured(u"parry").isEmpty()   ? BlowOutcomeEnum::PARRY
                                        : !m.captured(u"dodge").isEmpty() ? BlowOutcomeEnum::DODGE
                                                                          : BlowOutcomeEnum::MISS;
        CombatEvent event = blow(outcome, line, who(m.captured(u"a")), side(m, u"you", u"t"));
        event.verb = m.captured(u"v");
        event.part = m.captured(u"p");
        return event;
    }
    if ((m = g_grasp.match(line)).hasMatch()) {
        CombatEvent event = blow(BlowOutcomeEnum::PARRY,
                                 line,
                                 side(m, u"ayou", u"a"),
                                 who(m.captured(u"d")));
        event.detail = QStringLiteral("block");
        return event;
    }
    if ((m = g_intercept.match(line)).hasMatch()) {
        // The one who stepped in is the one the blow met.
        CombatEvent event = blow(BlowOutcomeEnum::PARRY,
                                 line,
                                 side(m, u"ayou", u"a"),
                                 side(m, u"dyou", u"d"));
        event.detail = QStringLiteral("intercept");
        return event;
    }
    if ((m = g_approach.match(line)).hasMatch()) {
        CombatEvent event = blow(BlowOutcomeEnum::HIT,
                                 line,
                                 side(m, u"ayou", u"a"),
                                 side(m, u"you", u"t"));
        event.phase = CombatPhaseEnum::ATTEMPT;
        event.verb = m.captured(u"v");
        return event;
    }
    if ((m = g_quickApproach.match(line)).hasMatch()) {
        CombatEvent event = blow(BlowOutcomeEnum::HIT,
                                 line,
                                 who(m.captured(u"a")),
                                 QStringLiteral("you"));
        event.phase = CombatPhaseEnum::ATTEMPT;
        event.verb = m.captured(u"v");
        return event;
    }
    if ((m = g_approachHeld.match(line)).hasMatch()) {
        CombatEvent event = blow(BlowOutcomeEnum::PARRY,
                                 line,
                                 QStringLiteral("you"),
                                 who(m.captured(u"t")));
        event.phase = CombatPhaseEnum::ATTEMPT;
        event.detail = QStringLiteral("keep-at-bay");
        return event;
    }
    if ((m = g_atBayFailed.match(line)).hasMatch()) {
        // The one who was to be kept off gets through: an opening, whose blow follows.
        CombatEvent event = blow(BlowOutcomeEnum::HIT,
                                 line,
                                 side(m, u"ayou", u"a"),
                                 side(m, u"dyou", u"d"));
        event.phase = CombatPhaseEnum::ATTEMPT;
        event.detail = QStringLiteral("keep-at-bay");
        return event;
    }
    if ((m = g_yourMiss.match(line)).hasMatch()) {
        CombatEvent event = blow(BlowOutcomeEnum::MISS,
                                 line,
                                 QStringLiteral("you"),
                                 who(m.captured(u"t")));
        event.verb = m.captured(u"v");
        return event;
    }
    if ((m = g_kick.match(line)).hasMatch()) {
        const bool killed = !m.captured(u"k").isEmpty() || !m.captured(u"yk").isEmpty();
        QString actor;
        QString target;
        if (!m.captured(u"a").isEmpty()) {
            actor = who(m.captured(u"a"));
            target = who(m.captured(u"t"));
        } else if (!m.captured(u"yt").isEmpty()) {
            actor = QStringLiteral("you");
            target = who(m.captured(u"yt"));
        } else if (!m.captured(u"lt").isEmpty()) {
            actor = QStringLiteral("you");
            target = who(m.captured(u"lt"));
        } else {
            actor = who(m.captured(u"la"));
            target = QStringLiteral("you");
        }
        CombatEvent event = blow(BlowOutcomeEnum::HIT, line, actor, target);
        event.verb = QStringLiteral("kick");
        if (killed) {
            event.detail = QStringLiteral("kill");
        }
        return event;
    }
    if ((m = g_kickMiss.match(line)).hasMatch()) {
        const bool yours = !m.captured(u"ayou").isEmpty();
        CombatEvent event = blow(BlowOutcomeEnum::MISS,
                                 line,
                                 yours ? QStringLiteral("you") : who(m.captured(u"a")),
                                 who(m.captured(yours ? u"yt" : u"t")));
        event.verb = QStringLiteral("kick");
        return event;
    }
    if ((m = g_bite.match(line)).hasMatch()) {
        CombatEvent event = blow(BlowOutcomeEnum::HIT,
                                 line,
                                 who(m.captured(u"a")),
                                 side(m, u"you", u"t"));
        event.quality = m.captured(u"q");
        event.verb = base(m.captured(u"v"));
        return event;
    }
    if ((m = g_armourGap.match(line)).hasMatch()) {
        CombatEvent event = blow(BlowOutcomeEnum::HIT,
                                 line,
                                 side(m, u"ayou", u"a"),
                                 side(m, u"you", u"t"));
        event.phase = CombatPhaseEnum::ATTEMPT;
        event.detail = QStringLiteral("armour-gap");
        return event;
    }
    if ((m = g_fumble.match(line)).hasMatch()) {
        const QString fumbler = side(m, u"you", u"a");
        CombatEvent event = blow(BlowOutcomeEnum::HIT, line, fumbler, fumbler);
        event.verb = QStringLiteral("hit");
        event.detail = QStringLiteral("fumble");
        return event;
    }
    // A missile weapon made ready: an opening whose shot, if it comes, is a line of its own; the
    // weapon in effect, as the tunic is.
    {
        const auto readied = [&line,
                              &m](const QString &actor, const QString &target, const QString &how) {
            CombatEvent event = blow(BlowOutcomeEnum::HIT, line, actor, target);
            event.phase = CombatPhaseEnum::ATTEMPT;
            event.verb = QStringLiteral("shoot");
            event.effect = m.captured(u"w").remove(g_article);
            event.detail = how;
            return event;
        };
        if ((m = g_aiming.match(line)).hasMatch()) {
            return readied(who(m.captured(u"a")), QStringLiteral("you"), QStringLiteral("aim"));
        }
        if ((m = g_nocks.match(line)).hasMatch()) {
            return readied(who(m.captured(u"a")), QString(), QStringLiteral("nock"));
        }
        if ((m = g_load.match(line)).hasMatch()) {
            return readied(QStringLiteral("you"), QString(), QStringLiteral("load"));
        }
    }
    // Before g_burn, which would read "X reaches out for Y and burns her to death." as a burn of
    // "her to death".
    for (const SpellLine &spell : g_spellLines) {
        if ((m = spell.pattern.match(line)).hasMatch()) {
            const QString actor = side(m, u"ayou", u"a");
            const QString target = side(m, u"you", u"t");
            CombatEvent event = blow(BlowOutcomeEnum::HIT,
                                     line,
                                     actor.isEmpty() && spell.yours ? QStringLiteral("you") : actor,
                                     target.isEmpty() && spell.onYou ? QStringLiteral("you")
                                                                     : target);
            event.verb = QString::fromLatin1(spell.verb);
            event.detail = QString::fromLatin1(spell.spell);
            event.casterUnnamed = spell.unnamed;
            return event;
        }
    }
    if ((m = g_burn.match(line)).hasMatch()) {
        CombatEvent event = blow(BlowOutcomeEnum::HIT,
                                 line,
                                 side(m, u"ayou", u"a"),
                                 m.captured(u"t2").isEmpty() ? side(m, u"you", u"t")
                                                             : who(m.captured(u"t2")));
        event.verb = QStringLiteral("burn");
        event.detail = QStringLiteral("burning hands");
        return event;
    }
    if ((m = g_missileStrike.match(line)).hasMatch()) {
        CombatEvent event = blow(BlowOutcomeEnum::HIT,
                                 line,
                                 QStringLiteral("you"),
                                 who(m.captured(u"t")));
        event.verb = QStringLiteral("strike");
        event.detail = QStringLiteral("magic missile");
        return event;
    }
    if ((m = g_missileThrown.match(line)).hasMatch()) {
        CombatEvent event = blow(BlowOutcomeEnum::HIT,
                                 line,
                                 who(m.captured(u"a")),
                                 side(m, u"you", u"t"));
        event.verb = QStringLiteral("strike");
        event.detail = QStringLiteral("magic missile");
        return event;
    }
    if ((m = g_spellHit.match(line)).hasMatch()) {
        CombatEvent event = blow(BlowOutcomeEnum::HIT,
                                 line,
                                 side(m, u"ayou", u"a"),
                                 side(m, u"you", u"t"));
        event.detail = m.captured(u"sp");
        event.verb = event.detail == QStringLiteral("fireball") ? QStringLiteral("burn")
                                                                : QStringLiteral("hit");
        return event;
    }
    if ((m = g_avoidsFight.match(line)).hasMatch()) {
        CombatEvent event = make(CombatKindEnum::FLEE, line);
        event.phase = CombatPhaseEnum::DISENGAGED;
        event.actor = who(m.captured(u"w"));
        return event;
    }
    if ((m = g_fleeAttempt.match(line)).hasMatch()) {
        CombatEvent event = make(CombatKindEnum::FLEE, line);
        event.phase = m.captured(u"failed").isEmpty() ? CombatPhaseEnum::ATTEMPT
                                                      : CombatPhaseEnum::FAILED;
        event.actor = who(m.captured(u"w"));
        return event;
    }
    if ((m = g_escapeFailed.match(line)).hasMatch()) {
        CombatEvent event = make(CombatKindEnum::FLEE, line);
        event.phase = CombatPhaseEnum::FAILED;
        event.actor = who(m.captured(u"w"));
        return event;
    }
    if (g_escapeStart.match(line).hasMatch()) {
        CombatEvent event = make(CombatKindEnum::FLEE, line);
        event.phase = CombatPhaseEnum::ATTEMPT;
        event.actor = QStringLiteral("you");
        return event;
    }
    if (g_escapedYou.match(line).hasMatch()) {
        CombatEvent event = make(CombatKindEnum::FLEE, line);
        event.phase = CombatPhaseEnum::ESCAPED;
        event.actor = QStringLiteral("you");
        return event;
    }
    if (g_fleeHeels.match(line).hasMatch()) {
        CombatEvent event = make(CombatKindEnum::FLEE, line);
        event.phase = CombatPhaseEnum::ATTEMPT;
        event.actor = QStringLiteral("you");
        return event;
    }
    if ((m = g_fleesHeels.match(line)).hasMatch()) {
        CombatEvent event = make(CombatKindEnum::FLEE, line);
        event.phase = CombatPhaseEnum::ESCAPED;
        event.actor = who(m.captured(u"w"));
        return event;
    }
    if ((m = g_fleeDirection.match(line)).hasMatch()) {
        CombatEvent event = make(CombatKindEnum::FLEE, line);
        event.phase = CombatPhaseEnum::ESCAPED;
        event.actor = QStringLiteral("you");
        event.detail = m.captured(u"dir");
        return event;
    }
    if (g_fleeFailed.match(line).hasMatch()) {
        CombatEvent event = make(CombatKindEnum::FLEE, line);
        event.phase = CombatPhaseEnum::FAILED;
        event.actor = QStringLiteral("you");
        return event;
    }
    if ((m = g_escaped.match(line)).hasMatch()) {
        CombatEvent event = make(CombatKindEnum::FLEE, line);
        event.phase = CombatPhaseEnum::ESCAPED;
        event.actor = who(m.captured(u"w"));
        return event;
    }
    if ((m = g_rescueYours.match(line)).hasMatch()) {
        CombatEvent event = make(CombatKindEnum::RESCUE, line);
        event.actor = QStringLiteral("you");
        event.target = who(m.captured(u"t"));
        return event;
    }
    if ((m = g_rescuedYou.match(line)).hasMatch()) {
        CombatEvent event = make(CombatKindEnum::RESCUE, line);
        event.actor = who(m.captured(u"a"));
        event.target = QStringLiteral("you");
        return event;
    }
    if ((m = g_rescues.match(line)).hasMatch()) {
        CombatEvent event = make(CombatKindEnum::RESCUE, line);
        event.actor = who(m.captured(u"a"));
        event.target = who(m.captured(u"t"));
        return event;
    }
    if (g_rescueFailed.match(line).hasMatch()) {
        CombatEvent event = make(CombatKindEnum::RESCUE, line);
        event.phase = CombatPhaseEnum::FAILED;
        event.actor = QStringLiteral("you");
        return event;
    }
    for (const Refusal &refusal : g_rescueRefusals) {
        if (refusal.pattern.match(line).hasMatch()) {
            CombatEvent event = make(CombatKindEnum::RESCUE, line);
            event.phase = CombatPhaseEnum::REFUSED;
            event.actor = QStringLiteral("you");
            event.detail = QString::fromLatin1(refusal.detail);
            return event;
        }
    }
    if ((m = g_joins.match(line)).hasMatch()) {
        CombatEvent event = make(CombatKindEnum::ASSIST, line);
        event.actor = who(m.captured(u"a"));
        event.target = side(m, u"you", u"t");
        return event;
    }
    if ((m = g_youAssist.match(line)).hasMatch()) {
        CombatEvent event = make(CombatKindEnum::ASSIST, line);
        event.actor = QStringLiteral("you");
        event.target = who(m.captured(u"t"));
        return event;
    }
    if (g_assistRefused.match(line).hasMatch()) {
        CombatEvent event = make(CombatKindEnum::ASSIST, line);
        event.phase = CombatPhaseEnum::REFUSED;
        event.actor = QStringLiteral("you");
        event.detail = QStringLiteral("no-target");
        return event;
    }
    for (const Refusal &refusal : g_refusals) {
        if ((m = refusal.pattern.match(line)).hasMatch()) {
            CombatEvent event = make(CombatKindEnum::REFUSED, line);
            event.actor = QStringLiteral("you");
            event.target = who(m.captured(u"t"));
            event.detail = QString::fromLatin1(refusal.detail);
            return event;
        }
    }
    if ((m = g_yourBash.match(line)).hasMatch()) {
        CombatEvent event = make(CombatKindEnum::BASH, line);
        event.actor = QStringLiteral("you");
        event.target = who(m.captured(u"t"));
        return event;
    }
    if ((m = g_bash.match(line)).hasMatch()) {
        CombatEvent event = make(CombatKindEnum::BASH, line);
        event.actor = who(m.captured(u"a"));
        event.target = who(m.captured(u"t"));
        return event;
    }
    if ((m = g_tailBash.match(line)).hasMatch()) {
        CombatEvent event = make(CombatKindEnum::BASH, line);
        event.actor = who(m.captured(u"a"));
        event.target = who(m.captured(u"t"));
        event.detail = QStringLiteral("tail");
        return event;
    }
    if ((m = g_bashDodged.match(line)).hasMatch() || (m = g_bashEvaded.match(line)).hasMatch()) {
        CombatEvent event = make(CombatKindEnum::BASH, line);
        event.phase = CombatPhaseEnum::DODGED;
        event.actor = who(m.captured(u"a"));
        event.target = QStringLiteral("you");
        return event;
    }
    if ((m = g_yourBashAvoided.match(line)).hasMatch()) {
        CombatEvent event = make(CombatKindEnum::BASH, line);
        event.phase = CombatPhaseEnum::DODGED;
        event.actor = QStringLiteral("you");
        event.target = who(m.captured(u"t"));
        return event;
    }
    if ((m = g_bashAvoided.match(line)).hasMatch()) {
        CombatEvent event = make(CombatKindEnum::BASH, line);
        event.phase = CombatPhaseEnum::DODGED;
        event.actor = who(m.captured(u"a"));
        event.target = who(m.captured(u"t"));
        return event;
    }
    if (g_bashOver.match(line).hasMatch()) {
        CombatEvent event = make(CombatKindEnum::BASH, line);
        event.phase = CombatPhaseEnum::RECOVERED;
        event.target = QStringLiteral("you");
        return event;
    }
    if ((m = g_senses.match(line)).hasMatch()) {
        CombatEvent event = make(CombatKindEnum::BASH, line);
        event.phase = CombatPhaseEnum::RECOVERED;
        event.target = who(m.captured(u"w"));
        return event;
    }
    if ((m = g_backstab.match(line)).hasMatch()) {
        CombatEvent event = make(CombatKindEnum::BACKSTAB, line);
        event.actor = who(m.captured(u"a"));
        event.target = QStringLiteral("you");
        return event;
    }
    if ((m = g_yourBackstab.match(line)).hasMatch()) {
        CombatEvent event = make(CombatKindEnum::BACKSTAB, line);
        event.actor = QStringLiteral("you");
        event.target = who(m.captured(u"t"));
        return event;
    }
    if ((m = g_backstabKill.match(line)).hasMatch()) {
        CombatEvent event = make(CombatKindEnum::BACKSTAB, line);
        event.actor = who(m.captured(u"a"));
        event.target = who(m.captured(u"t"));
        return event;
    }
    if (g_backstabStart.match(line).hasMatch()) {
        CombatEvent event = make(CombatKindEnum::BACKSTAB, line);
        event.phase = CombatPhaseEnum::ATTEMPT;
        event.actor = QStringLiteral("you");
        return event;
    }
    if ((m = g_sneakBehind.match(line)).hasMatch()) {
        CombatEvent event = make(CombatKindEnum::BACKSTAB, line);
        event.phase = CombatPhaseEnum::ATTEMPT;
        event.actor = who(m.captured(u"a"));
        event.target = side(m, u"you", u"t");
        return event;
    }
    if ((m = g_backstabFailed.match(line)).hasMatch()) {
        CombatEvent event = make(CombatKindEnum::BACKSTAB, line);
        event.phase = CombatPhaseEnum::FAILED;
        event.actor = QStringLiteral("you");
        event.detail = m.captured(u"sensed").isEmpty() ? QStringLiteral("caught")
                                                       : QStringLiteral("sensed");
        return event;
    }
    if ((m = g_backstabAvoided.match(line)).hasMatch()) {
        CombatEvent event = make(CombatKindEnum::BACKSTAB, line);
        const bool yours = m.captured(u"a").isEmpty();
        event.phase = CombatPhaseEnum::FAILED;
        event.actor = yours ? QStringLiteral("you") : who(m.captured(u"a"));
        event.target = yours ? who(m.captured(u"t")) : QStringLiteral("you");
        event.detail = QStringLiteral("avoided");
        return event;
    }
    if ((m = g_backstabAbsorbed.match(line)).hasMatch()) {
        CombatEvent event = make(CombatKindEnum::BACKSTAB, line);
        event.phase = CombatPhaseEnum::FAILED;
        event.actor = who(m.captured(u"a"));
        event.target = who(m.captured(u"t"));
        event.detail = QStringLiteral("absorbed");
        return event;
    }
    for (const Refusal &refusal : g_backstabRefusals) {
        if (refusal.pattern.match(line).hasMatch()) {
            CombatEvent event = make(CombatKindEnum::BACKSTAB, line);
            event.phase = CombatPhaseEnum::REFUSED;
            event.actor = QStringLiteral("you");
            event.detail = QString::fromLatin1(refusal.detail);
            return event;
        }
    }
    if ((m = g_death.match(line)).hasMatch()) {
        CombatEvent event = make(CombatKindEnum::DEATH, line);
        event.actor = who(m.captured(u"w"));
        return event;
    }
    if ((m = g_disappeared.match(line)).hasMatch()) {
        CombatEvent event = make(CombatKindEnum::DEATH, line);
        event.actor = who(m.captured(u"w"));
        event.detail = QStringLiteral("disappeared");
        return event;
    }
    if (line == QStringLiteral("You receive your share of experience.")) {
        CombatEvent event = make(CombatKindEnum::EXPERIENCE, line);
        event.actor = QStringLiteral("you");
        return event;
    }
    if (g_youDead.match(line).hasMatch()) {
        CombatEvent event = make(CombatKindEnum::DEATH, line);
        event.actor = QStringLiteral("you");
        return event;
    }
    if ((m = g_deathCry.match(line)).hasMatch()) {
        CombatEvent event = make(CombatKindEnum::DEATH, line);
        event.actor = who(m.captured(u"w"));
        return event;
    }
    if ((m = g_deathCryAway.match(line)).hasMatch()) {
        CombatEvent event = make(CombatKindEnum::DEATH, line);
        event.detail = directionOf(m.captured(u"d"));
        return event;
    }
    if (g_victimShocked.match(line).hasMatch()) {
        CombatEvent event = make(CombatKindEnum::CONDITION, line);
        event.detail = QStringLiteral("shocked");
        return event;
    }
    if ((m = g_condition.match(line)).hasMatch()) {
        CombatEvent event = make(CombatKindEnum::CONDITION, line);
        event.actor = m.captured(u"you").isEmpty() ? who(m.captured(u"w")) : QStringLiteral("you");
        event.detail = m.captured(u"c");
        return event;
    }
    if ((m = g_concentrate.match(line)).hasMatch()) {
        CombatEvent event = make(CombatKindEnum::CAST, line);
        event.phase = CombatPhaseEnum::STARTED;
        event.actor = QStringLiteral("you");
        if (!m.captured(u"sun").isEmpty()) {
            event.quality = QStringLiteral("sun");
        }
        return event;
    }
    if ((m = g_startCasting.match(line)).hasMatch()) {
        CombatEvent event = make(CombatKindEnum::CAST, line);
        event.phase = CombatPhaseEnum::STARTED;
        event.actor = QStringLiteral("you");
        event.detail = m.captured(u"s");
        event.quality = m.captured(u"q");
        return event;
    }
    if (line == QStringLiteral("You stored it.")
        || line == QStringLiteral("Your mind feels empty for a while.")
        || line == QStringLiteral("You blast the area with magical energies.")
        || line.endsWith(QStringLiteral(" blasts the area with magical energies."))) {
        CombatEvent event = make(CombatKindEnum::STORED, line);
        event.actor = QStringLiteral("you");
        if (line == QStringLiteral("You stored it.")) {
            event.phase = CombatPhaseEnum::UP;
        } else if (line == QStringLiteral("Your mind feels empty for a while.")) {
            event.phase = CombatPhaseEnum::DOWN;
        } else {
            event.phase = CombatPhaseEnum::BROKEN;
        }
        return event;
    }
    if (g_recall.match(line).hasMatch()) {
        CombatEvent event = make(CombatKindEnum::CAST, line);
        event.phase = CombatPhaseEnum::STARTED;
        event.actor = QStringLiteral("you");
        event.quality = QStringLiteral("quick");
        event.detail = QStringLiteral("stored");
        event.effect = QStringLiteral("stored");
        return event;
    }
    if ((m = g_concentrationBroken.match(line)).hasMatch()) {
        CombatEvent event = make(CombatKindEnum::CAST, line);
        event.phase = CombatPhaseEnum::BROKEN;
        event.actor = QStringLiteral("you");
        if (!m.captured(u"sun").isEmpty()) {
            event.quality = QStringLiteral("sun");
        }
        return event;
    }
    if (g_backfire.match(line).hasMatch()) {
        CombatEvent event = make(CombatKindEnum::CAST, line);
        event.phase = CombatPhaseEnum::BROKEN;
        event.actor = QStringLiteral("you");
        event.detail = QStringLiteral("backfire");
        return event;
    }
    if ((m = g_backfireOther.match(line)).hasMatch()) {
        CombatEvent event = make(CombatKindEnum::CAST, line);
        event.phase = CombatPhaseEnum::BROKEN;
        event.actor = who(m.captured(u"a"));
        event.detail = QStringLiteral("backfire");
        return event;
    }
    if ((m = g_castRefused.match(line)).hasMatch()) {
        CombatEvent event = make(CombatKindEnum::CAST, line);
        event.phase = CombatPhaseEnum::REFUSED;
        event.actor = QStringLiteral("you");
        event.detail = m.captured(u"why").isEmpty() ? m.captured(u"mana") : m.captured(u"why");
        return event;
    }
    for (const Refusal &refusal : g_castFraming) {
        if (refusal.pattern.match(line).hasMatch()) {
            CombatEvent event = make(CombatKindEnum::CAST, line);
            event.phase = CombatPhaseEnum::REFUSED;
            event.actor = QStringLiteral("you");
            event.detail = QString::fromLatin1(refusal.detail);
            return event;
        }
    }
    if ((m = g_incantation.match(line)).hasMatch()) {
        CombatEvent event = make(CombatKindEnum::CAST, line);
        event.phase = CombatPhaseEnum::STARTED;
        event.actor = who(m.captured(u"a"));
        return event;
    }
    if ((m = g_utters.match(line)).hasMatch()) {
        CombatEvent event = make(CombatKindEnum::CAST, line);
        event.phase = CombatPhaseEnum::DONE;
        event.actor = who(m.captured(u"a"));
        event.detail = spellUttered(m.captured(u"w"));
        return event;
    }
    if ((m = g_reciteStart.match(line)).hasMatch() || (m = g_usePower.match(line)).hasMatch()) {
        CombatEvent event = make(CombatKindEnum::CAST, line);
        event.phase = CombatPhaseEnum::STARTED;
        event.actor = QStringLiteral("you");
        event.effect = withoutArticle(m.captured(u"i"));
        return event;
    }
    if ((m = g_reciteDone.match(line)).hasMatch()) {
        CombatEvent event = make(CombatKindEnum::CAST, line);
        event.phase = CombatPhaseEnum::DONE;
        event.actor = QStringLiteral("you");
        event.effect = withoutArticle(m.captured(u"i"));
        return event;
    }
    if ((m = g_recites.match(line)).hasMatch()) {
        CombatEvent event = make(CombatKindEnum::CAST, line);
        event.phase = CombatPhaseEnum::STARTED;
        event.actor = who(m.captured(u"a"));
        event.effect = withoutArticle(m.captured(u"i"));
        return event;
    }
    if ((m = g_castingHere.match(line)).hasMatch()) {
        CombatEvent event = make(CombatKindEnum::CAST, line);
        event.phase = CombatPhaseEnum::STARTED;
        event.actor = who(m.captured(u"a"));
        event.quality = QStringLiteral("midway");
        if (!m.captured(u"scroll").isEmpty()) {
            event.effect = QStringLiteral("scroll");
        }
        return event;
    }
    for (const SkillLine &skill : g_skillLines) {
        if ((m = skill.pattern.match(line)).hasMatch()) {
            CombatEvent event = make(CombatKindEnum::SKILL, line);
            event.phase = skill.phase;
            event.casterUnnamed = skill.unnamed;
            if (!skill.unnamed) {
                event.actor = m.captured(u"a").isEmpty() ? QStringLiteral("you")
                                                         : who(m.captured(u"a"));
            }
            event.detail = QString::fromLatin1(skill.skill);
            event.effect = withoutArticle(m.captured(u"i"));
            event.quality = QString::fromLatin1(skill.quality);
            return event;
        }
    }
    if (g_stunned.match(line).hasMatch()) {
        CombatEvent event = make(CombatKindEnum::SELF, line);
        event.phase = CombatPhaseEnum::STUNNED;
        event.actor = QStringLiteral("you");
        return event;
    }
    if (g_sleepy.match(line).hasMatch()) {
        CombatEvent event = make(CombatKindEnum::SELF, line);
        event.phase = CombatPhaseEnum::SLEEPY;
        event.actor = QStringLiteral("you");
        return event;
    }
    if (g_stood.match(line).hasMatch()) {
        CombatEvent event = make(CombatKindEnum::SELF, line);
        event.phase = CombatPhaseEnum::STOOD;
        event.actor = QStringLiteral("you");
        return event;
    }
    if ((m = g_fell.match(line)).hasMatch()) {
        CombatEvent event = make(CombatKindEnum::SELF, line);
        event.phase = CombatPhaseEnum::FELL;
        event.actor = QStringLiteral("you");
        if (!m.captured(u"quake").isEmpty()) {
            event.detail = QStringLiteral("earthquake");
        }
        return event;
    }
    if (g_flash.match(line).hasMatch()) {
        CombatEvent event = make(CombatKindEnum::SELF, line);
        event.phase = CombatPhaseEnum::STUNNED;
        event.actor = QStringLiteral("you");
        return event;
    }
    for (const AffectLine &affect : g_affectLines) {
        if ((m = affect.pattern.match(line)).hasMatch()) {
            CombatEvent event = make(affect.kind, line);
            event.phase = affect.phase;
            event.actor = m.captured(u"w").isEmpty() ? QStringLiteral("you")
                                                     : who(m.captured(u"w"));
            event.detail = QString::fromLatin1(affect.detail);
            if (const QString said = m.captured(u"e"); !said.isEmpty()) {
                event.effect = said.toLower();
            } else if (affect.effect != nullptr) {
                event.effect = QString::fromLatin1(affect.effect);
            }
            return event;
        }
    }
    // Last, because its shape -- "<someone> fails to <verb> <someone>." -- is the loosest, and
    // any line that fits a stricter one above is better read that way.
    if ((m = g_miss.match(line)).hasMatch()) {
        CombatEvent event = blow(BlowOutcomeEnum::MISS,
                                 line,
                                 who(m.captured(u"a")),
                                 who(m.captured(u"t")));
        event.verb = m.captured(u"v");
        return event;
    }
    return std::nullopt;
}

std::optional<CombatEvent> afterEffectOf(const CombatEvent &event)
{
    if (event.kind != CombatKindEnum::AFFECT || event.phase != CombatPhaseEnum::DOWN) {
        return std::nullopt;
    }
    for (const AffectLine &affect : g_affectLines) {
        if (affect.then != nullptr && event.detail == QLatin1String(affect.detail)
            && affect.pattern.match(event.text).hasMatch()) {
            CombatEvent next = event;
            next.phase = CombatPhaseEnum::UP;
            next.detail = QString::fromLatin1(affect.then);
            next.effect.clear();
            return next;
        }
    }
    return std::nullopt;
}

std::string_view to_string_view(const CombatKindEnum kind)
{
    switch (kind) {
    case CombatKindEnum::BLOW:
        return "blow";
    case CombatKindEnum::FLEE:
        return "flee";
    case CombatKindEnum::REFUSED:
        return "refused";
    case CombatKindEnum::BASH:
        return "bash";
    case CombatKindEnum::BACKSTAB:
        return "backstab";
    case CombatKindEnum::CONDITION:
        return "condition";
    case CombatKindEnum::DEATH:
        return "death";
    case CombatKindEnum::STORED:
        return "stored";
    case CombatKindEnum::EXPERIENCE:
        return "experience";
    case CombatKindEnum::CAST:
        return "cast";
    case CombatKindEnum::SELF:
        return "self";
    case CombatKindEnum::AFFECT:
        return "affect";
    case CombatKindEnum::RESCUE:
        return "rescue";
    case CombatKindEnum::ASSIST:
        return "assist";
    case CombatKindEnum::SKILL:
        return "skill";
    case CombatKindEnum::SPECIAL:
        return "special";
    case CombatKindEnum::RIDE:
        return "ride";
    }
    return "unknown";
}

std::string_view to_string_view(const BlowOutcomeEnum outcome)
{
    switch (outcome) {
    case BlowOutcomeEnum::HIT:
        return "hit";
    case BlowOutcomeEnum::PARRY:
        return "parry";
    case BlowOutcomeEnum::DODGE:
        return "dodge";
    case BlowOutcomeEnum::MISS:
        return "miss";
    }
    return "unknown";
}

std::string_view to_string_view(const CombatPhaseEnum phase)
{
    switch (phase) {
    case CombatPhaseEnum::NONE:
        return "";
    case CombatPhaseEnum::ATTEMPT:
        return "attempt";
    case CombatPhaseEnum::FAILED:
        return "failed";
    case CombatPhaseEnum::ESCAPED:
        return "escaped";
    case CombatPhaseEnum::STARTED:
        return "started";
    case CombatPhaseEnum::DONE:
        return "done";
    case CombatPhaseEnum::BROKEN:
        return "broken";
    case CombatPhaseEnum::STUNNED:
        return "stunned";
    case CombatPhaseEnum::SLEEPY:
        return "sleepy";
    case CombatPhaseEnum::STOOD:
        return "stood";
    case CombatPhaseEnum::REFUSED:
        return "refused";
    case CombatPhaseEnum::DODGED:
        return "dodged";
    case CombatPhaseEnum::RECOVERED:
        return "recovered";
    case CombatPhaseEnum::FELL:
        return "fell";
    case CombatPhaseEnum::UP:
        return "up";
    case CombatPhaseEnum::DOWN:
        return "down";
    case CombatPhaseEnum::REFRESH:
        return "refresh";
    case CombatPhaseEnum::DISENGAGED:
        return "disengaged";
    case CombatPhaseEnum::STEP:
        return "step";
    }
    return "unknown";
}

QString combatName(const QString &name)
{
    return who(name);
}

namespace {
NODISCARD QString spellByPrefix(const QString &nameTyped)
{
    const QStringList typed = nameTyped.toLower().split(QLatin1Char(' '), Qt::SkipEmptyParts);
    if (typed.isEmpty()) {
        return QString{};
    }
    QString found;
    for (const char *const name : g_spellNames) {
        const QString spell = QString::fromLatin1(name);
        const QStringList words = spell.split(QLatin1Char(' '));
        if (typed.size() > words.size()) {
            continue;
        }
        bool fits = true;
        for (qsizetype k = 0; k < typed.size() && fits; ++k) {
            fits = words.at(k).startsWith(typed.at(k));
        }
        if (!fits) {
            continue;
        }
        if (typed.join(QLatin1Char(' ')) == spell) {
            return spell;
        }
        if (!found.isEmpty()) {
            return QString{};
        }
        found = spell;
    }
    return found;
}
} // namespace

QString spellOfCastCommand(const QString &verb, const QString &args)
{
    if (verb.isEmpty() || !QStringLiteral("cast").startsWith(verb)) {
        return QString{};
    }
    const qsizetype open = args.indexOf(QLatin1Char('\''));
    if (open < 0) {
        return QString{};
    }
    qsizetype close = args.indexOf(QLatin1Char('\''), open + 1);
    if (close < 0) {
        close = args.size();
    }
    return spellByPrefix(args.mid(open + 1, close - open - 1));
}

namespace {
NODISCARD QString storedSpell(const SentCommand &sent)
{
    QString name;
    if (sent.verb.size() >= 3 && QStringLiteral("store").startsWith(sent.verb)) {
        name = sent.args.trimmed();
    } else if (spellOfCastCommand(sent.verb, sent.args) == QStringLiteral("store")) {
        const qsizetype open = sent.args.indexOf(QLatin1Char('\''));
        const qsizetype close = sent.args.indexOf(QLatin1Char('\''), open + 1);
        if (close >= 0) {
            name = sent.args.mid(close + 1).trimmed();
        }
    }
    if (name.startsWith(QLatin1Char('\'')) && name.endsWith(QLatin1Char('\'')) && name.size() > 1) {
        name = name.mid(1, name.size() - 2);
    }
    return spellByPrefix(name);
}

NODISCARD bool answersCastCommand(const CombatEvent &event)
{
    return event.kind == CombatKindEnum::CAST && event.actor == QStringLiteral("you")
           && (event.phase == CombatPhaseEnum::STARTED || event.phase == CombatPhaseEnum::REFUSED)
           && (event.effect.isEmpty() || event.effect == QStringLiteral("stored"))
           && event.quality != QStringLiteral("midway");
}

NODISCARD bool endsAtPrompt(const QString &skill)
{
    return !skill.isEmpty() && skill != QStringLiteral("focus");
}
} // namespace

void OwnCastTracker::receiveCommand(const SentCommand &command)
{
    if (command.verb.size() >= 4 && QStringLiteral("backstab").startsWith(command.verb)) {
        m_victim = command.args.trimmed();
        return;
    }
    if (command.verb.size() >= 3
        && (QStringLiteral("shoot").startsWith(command.verb)
            || QStringLiteral("load").startsWith(command.verb))) {
        const bool waits = m_casting || !m_skill.isEmpty() || m_turns > 0;
        m_missilePrompts = waits || m_missilePrompts > 0 ? std::max(1, m_missilePrompts) + 1 : 1;
        return;
    }
    if (command.verb.size() >= 2 && QStringLiteral("bash").startsWith(command.verb)) {
        CombatEvent event;
        event.kind = CombatKindEnum::SKILL;
        event.phase = CombatPhaseEnum::STARTED;
        event.actor = QStringLiteral("you");
        event.detail = QStringLiteral("bash");
        event.text = command.line;
        m_skill = event.detail;
        m_commandEvents.push_back(std::move(event));
    }
}

std::vector<CombatEvent> OwnCastTracker::takeCommandEvents()
{
    return std::exchange(m_commandEvents, {});
}

void OwnCastTracker::receiveEvent(const CombatEvent &event)
{
    const bool yours = event.actor == QStringLiteral("you");
    if (event.kind == CombatKindEnum::CAST && yours) {
        m_casting = event.phase == CombatPhaseEnum::STARTED;
        m_released = event.phase == CombatPhaseEnum::DONE;
        m_spell = m_casting ? event.detail : QString{};
        m_charming = m_casting && m_spell == QStringLiteral("charm");
        if (m_skill != QStringLiteral("bash")) {
            m_skill.clear();
        }
        m_turns = 0;
    } else if (event.kind == CombatKindEnum::AFFECT && event.detail == QStringLiteral("charm")) {
        m_charming = false;
    } else if (event.kind == CombatKindEnum::SKILL && yours) {
        const bool under = event.phase == CombatPhaseEnum::STARTED
                           || event.phase == CombatPhaseEnum::STEP;
        m_skill = under ? event.detail : QString{};
        m_prompts = 0;
    } else if (event.kind == CombatKindEnum::BACKSTAB && yours) {
        m_skill = event.phase == CombatPhaseEnum::ATTEMPT ? QStringLiteral("backstab") : QString{};
    } else if (event.kind == CombatKindEnum::DEATH && yours) {
        m_casting = false;
        m_released = false;
        m_skill.clear();
    } else if (event.kind == CombatKindEnum::REFUSED
               && event.detail == QStringLiteral("victim-gone")) {
        m_casting = false;
    }
}

std::optional<CombatEvent> OwnCastTracker::charmChange(const CharFollowers &state, const QString &line)
{
    if (!m_casting || !m_charming || !line.endsWith(QStringLiteral(" starts following you."))) {
        return std::nullopt;
    }
    const auto joined = parseFollowerLine(line);
    if (!joined || joined->kind != FollowerLineEnum::FOLLOWS || joined->leader != QStringLiteral("you")) {
        return std::nullopt;
    }
    for (const CharFollower &member : state.followers) {
        if (member.kind == FollowerKindEnum::CHARMIE && member.state == FollowerStateEnum::FOLLOWING
            && member.name == joined->name && member.label == joined->label) {
            m_charming = false;
            CombatEvent event = make(CombatKindEnum::AFFECT, line);
            event.phase = CombatPhaseEnum::UP;
            event.detail = QStringLiteral("charm");
            event.actor = member.name;
            return event;
        }
    }
    return std::nullopt;
}

void OwnCastTracker::attribute(CombatEvent &event) const
{
    const bool own = event.kind == CombatKindEnum::SKILL ? m_skill == event.detail
                                                         : m_casting || m_released;
    if (event.casterUnnamed && event.actor.isEmpty() && own) {
        event.actor = QStringLiteral("you");
    }
    if (event.kind == CombatKindEnum::STORED && event.phase == CombatPhaseEnum::UP) {
        if (const auto sent = queryCommand({}, CommandMatchEnum::IN_TURN)) {
            event.detail = storedSpell(*sent);
        }
    }
    if (answersCastCommand(event) && event.phase == CombatPhaseEnum::STARTED) {
        const auto command = queryCommand(
            [](const SentCommand &sent) {
                return !sent.verb.isEmpty() && QStringLiteral("cast").startsWith(sent.verb);
            },
            event.effect == QStringLiteral("stored") ? CommandMatchEnum::IN_TURN
                                                     : CommandMatchEnum::BY_WORDS);
        if (command.has_value()) {
            const QString spell = spellOfCastCommand(command->verb, command->args);
            if (!spell.isEmpty()) {
                event.detail = spell;
            }
        }
    }
    if (event.kind == CombatKindEnum::BACKSTAB && event.phase == CombatPhaseEnum::ATTEMPT
        && event.actor == QStringLiteral("you")) {
        event.target = m_victim;
    }
    if (event.kind == CombatKindEnum::CAST && event.phase == CombatPhaseEnum::BROKEN
        && event.actor == QStringLiteral("you") && !m_casting && !m_skill.isEmpty()) {
        event.kind = CombatKindEnum::SKILL;
        event.detail = m_skill;
    }
}

std::optional<CombatEvent> OwnCastTracker::receiveTwiddler(const QByteArray &chunk)
{
    if (chunk.size() != 2 || chunk.at(1) != '\b') {
        return std::nullopt;
    }
    const char c = chunk.at(0);
    if (c != '\\' && c != '|' && c != '/' && c != '-') {
        return std::nullopt;
    }
    CombatEvent event;
    if (!m_casting) {
        if (!m_skill.isEmpty() || m_missilePrompts > 0 || ++m_turns < UNKNOWN_ACTION_TURNS) {
            return std::nullopt;
        }
        m_skill = QStringLiteral("busy");
        event.kind = CombatKindEnum::SKILL;
        event.phase = CombatPhaseEnum::STARTED;
        event.actor = QStringLiteral("you");
        event.detail = m_skill;
        return event;
    }
    event.kind = CombatKindEnum::CAST;
    event.phase = CombatPhaseEnum::STEP;
    event.actor = QStringLiteral("you");
    event.text = QString(QLatin1Char(c));
    return event;
}

std::optional<CombatEvent> OwnCastTracker::receivePrompt()
{
    m_released = m_casting;
    m_turns = 0;
    m_missilePrompts = std::max(0, m_missilePrompts - 1);
    if (m_casting) {
        m_casting = false;
        CombatEvent event;
        event.kind = CombatKindEnum::CAST;
        event.phase = CombatPhaseEnum::DONE;
        event.actor = QStringLiteral("you");
        event.detail = m_spell;
        return event;
    }
    if (endsAtPrompt(m_skill)) {
        CombatEvent event;
        event.kind = CombatKindEnum::SKILL;
        event.phase = CombatPhaseEnum::DONE;
        event.actor = QStringLiteral("you");
        event.detail = std::exchange(m_skill, QString{});
        return event;
    }
    if (!m_skill.isEmpty() && ++m_prompts >= MAX_SKILL_PROMPTS) {
        m_skill.clear();
    }
    return std::nullopt;
}
