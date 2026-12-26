// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 The MMapper Authors

#include "LineTags.h"

#include "CharAffects.h"
#include "LineText.h"

#include <array>
#include <utility>

#include <QRegularExpression>

namespace {

constexpr const std::array<std::string_view, NUM_LINE_TAGS> g_tagNames{{
#define X_NAME(UPPER_CASE, name) name,
    XFOREACH_LINE_TAG(X_NAME)
#undef X_NAME
}};

void addName(LineFacts &facts, const QString &raw)
{
    QString name = raw.trimmed();
    // "*an Orc*" is a name as the player sees it; the stars mark it as an enemy.
    if (name.isEmpty() || name.compare(QStringLiteral("you"), Qt::CaseInsensitive) == 0) {
        return;
    }
    if (!facts.names.contains(name)) {
        facts.names.append(name);
    }
}

/// The first entity named inside an element: who spoke, who struck.
NODISCARD QString firstEntity(const XmlElement &element)
{
    for (const XmlElement &child : element.children) {
        if (toXmlCategory(child.tag) == XmlCategoryEnum::ENTITY) {
            return plainTextOf(child);
        }
        if (QString inner = firstEntity(child); !inner.isEmpty()) {
            return inner;
        }
    }
    return QString{};
}

/// The speaker of a line of communication MUME did not tag inside: the words before the verb.
NODISCARD QString speakerOf(const QString &text)
{
    static const QRegularExpression speaker{QStringLiteral(
        R"(^(.+?) (?:tells|narrates|says|yells|shouts|sings|prays|asks|exclaims|whispers)\b)")};
    const QString trimmed = text.trimmed();
    if (const auto m = speaker.match(trimmed); m.hasMatch()) {
        return m.captured(1);
    }
    return QString{};
}

} // namespace

std::string_view lineTagName(const LineTagEnum tag)
{
    return g_tagNames.at(static_cast<size_t>(tag));
}

std::optional<LineTagEnum> lineTagFromName(const QString &name)
{
    const QByteArray utf8 = name.toUtf8();
    const std::string_view wanted{utf8.constData(), static_cast<size_t>(utf8.size())};
    for (size_t i = 0; i < NUM_LINE_TAGS; ++i) {
        if (g_tagNames[i] == wanted) {
            return static_cast<LineTagEnum>(i);
        }
    }
    return std::nullopt;
}

QStringList LineTagSet::names() const
{
    QStringList out;
    for (size_t i = 0; i < NUM_LINE_TAGS; ++i) {
        if ((bits & (uint64_t{1} << i)) != 0) {
            out.append(QString::fromLatin1(g_tagNames[i].data(),
                                           static_cast<qsizetype>(g_tagNames[i].size())));
        }
    }
    return out;
}

std::optional<LineTagEnum> commTagOf(const XmlElement &element)
{
    switch (element.tag) {
    case XmlTagEnum::TELL: {
        const QString text = plainTextOf(element);
        const QString before = text.left(text.indexOf(QStringLiteral(" tells the group '")));
        const bool quoted = before.contains(QLatin1Char('\'')) || before.contains(QLatin1Char('"'));
        if ((before.size() < text.size() && !quoted)
            || text.startsWith(QStringLiteral("You tell the group"))) {
            return LineTagEnum::COMM_GTELL;
        }
        return LineTagEnum::COMM_TELL;
    }
    case XmlTagEnum::NARRATE:
        return LineTagEnum::COMM_NARRATE;
    case XmlTagEnum::YELL:
        return LineTagEnum::COMM_YELL;
    case XmlTagEnum::SHOUT:
        return LineTagEnum::COMM_SHOUT;
    case XmlTagEnum::SAY:
        return LineTagEnum::COMM_SAY;
    case XmlTagEnum::SONG:
        return LineTagEnum::COMM_SONG;
    case XmlTagEnum::PRAY:
        return LineTagEnum::COMM_PRAY;
    case XmlTagEnum::EMOTE:
        return LineTagEnum::COMM_EMOTE;
    case XmlTagEnum::SOCIAL:
        return LineTagEnum::COMM_SOCIAL;
    default:
        break;
    }
    return std::nullopt;
}

namespace {

NODISCARD QString affectClassOf(const QString &detail)
{
    const QString name = charAffectName(detail);
    if (name == u"armour" || name == u"shield" || name == u"sanctuary" || name == u"bless"
        || name == u"strength" || name == u"breath of briskness" || name == u"sense life"
        || name == u"shroud" || name == u"detect magic" || name == u"night vision"
        || name == u"detect invisibility" || name == u"detect evil"
        || name == u"protection from evil" || name == u"watch room" || name == u"shadow-veil") {
        return QStringLiteral("spell");
    }
    if (name == u"battle glory" || name == u"orkish draught" || name == u"miruvor"
        || name == u"antidote" || name == u"blood of sauron" || name == u"second wind"
        || name == u"anger" || name == u"shadow-link" || name == u"spectral health"
        || name == u"heightened senses" || name == u"dark aura" || name == u"haste tea"
        || name == u"haste") {
        return QStringLiteral("boon");
    }
    if (name == u"tiredness" || name == u"haggardness" || name == u"lethargy"
        || name == u"depression" || name == u"disorientation" || name == u"disease"
        || name == u"chill touch" || name == u"smother" || name == u"winded"
        || name == u"torpor" || name == u"heavy burden" || name == u"daze"
        || name == u"faded senses" || name == u"faded dark aura"
        || name == u"haste recovery") {
        return QStringLiteral("trouble");
    }
    if (name == u"poison" || name == u"blindness" || name == u"sleep" || name == u"paralysis"
        || name == u"paralysed" || name == u"entangled" || name == u"bleeding"
        || name == u"panic" || name == u"blindfolded") {
        return QStringLiteral("condition");
    }
    if (name == u"hunger" || name == u"thirst" || name == u"hungry" || name == u"thirsty") {
        return QStringLiteral("need");
    }
    if (name == u"wound") {
        return QStringLiteral("wound");
    }
    if (name == u"heal") {
        return QStringLiteral("heal");
    }
    return QStringLiteral("other");
}

NODISCARD QString affectPhaseOf(const CombatPhaseEnum phase)
{
    switch (phase) {
    case CombatPhaseEnum::UP:
        return QStringLiteral("got");
    case CombatPhaseEnum::REFRESH:
        return QStringLiteral("refreshed");
    case CombatPhaseEnum::DOWN:
        return QStringLiteral("lost");
    default:
        return QStringLiteral("got");
    }
}

} // namespace

QString combatLineKindOf(const CombatEvent &event)
{
    switch (event.kind) {
    case CombatKindEnum::BLOW:
        if (event.effect == u"shatter" && event.target == u"you") {
            return QStringLiteral("combat.blow.shatter");
        }
        if (event.detail == u"aim" && event.target == u"you") {
            return QStringLiteral("combat.blow.aim");
        }
        return QStringLiteral("combat.blow");
    case CombatKindEnum::FLEE:
        switch (event.phase) {
        case CombatPhaseEnum::ESCAPED:
            return QStringLiteral("combat.flee.escaped");
        case CombatPhaseEnum::FAILED:
            return QStringLiteral("combat.flee.failed");
        case CombatPhaseEnum::ATTEMPT:
            return QStringLiteral("combat.flee.attempt");
        case CombatPhaseEnum::DISENGAGED:
            return QStringLiteral("combat.flee.disengaged");
        default:
            return QStringLiteral("combat.flee");
        }
    case CombatKindEnum::REFUSED:
        if (event.detail == u"thrown") {
            return QStringLiteral("combat.refused.thrown");
        }
        if (event.detail == u"climb-failed" || event.detail == u"swim-failed"
            || event.detail == u"deep-water") {
            return QStringLiteral("combat.refused.hazard");
        }
        if (event.detail == u"door-closed") {
            return QStringLiteral("combat.refused.door");
        }
        if (event.detail == u"cannot-ride" || event.detail == u"mount-refuses") {
            return QStringLiteral("combat.refused.mount");
        }
        if (event.detail == u"fighting" || event.detail == u"while-fighting") {
            return QStringLiteral("combat.refused.fighting");
        }
        if (event.detail == u"no-exit") {
            return QStringLiteral("combat.refused.no_exit");
        }
        return QStringLiteral("combat.refused.other");
    case CombatKindEnum::BASH:
        if (event.phase == CombatPhaseEnum::DODGED) {
            return QStringLiteral("combat.bash.dodged");
        }
        if (event.phase == CombatPhaseEnum::RECOVERED) {
            return QStringLiteral("combat.bash.recovered");
        }
        return QStringLiteral("combat.bash.landed");
    case CombatKindEnum::BACKSTAB:
        return QStringLiteral("combat.backstab");
    case CombatKindEnum::CONDITION:
        if (event.detail == u"bleeding") {
            return QStringLiteral("affect.bleeding.got");
        }
        if (event.detail == u"blind" || event.detail == u"poisoned" || event.detail == u"entangled"
            || event.detail == u"paralysed" || event.detail == u"paralyzed"
            || event.detail == u"sleep") {
            return QStringLiteral("affect.condition.got");
        }
        return QStringLiteral("combat.condition");
    case CombatKindEnum::DEATH:
        return QStringLiteral("combat.death");
    case CombatKindEnum::CAST:
        switch (event.phase) {
        case CombatPhaseEnum::STARTED:
            return QStringLiteral("combat.cast.started");
        case CombatPhaseEnum::DONE:
            return QStringLiteral("combat.cast.done");
        case CombatPhaseEnum::BROKEN:
            return QStringLiteral("combat.cast.broken");
        case CombatPhaseEnum::REFUSED:
            return QStringLiteral("combat.cast.refused");
        default:
            return QStringLiteral("combat.cast");
        }
    case CombatKindEnum::SELF:
        switch (event.phase) {
        case CombatPhaseEnum::STUNNED:
            return QStringLiteral("combat.self.stunned");
        case CombatPhaseEnum::SLEEPY:
            return QStringLiteral("combat.self.sleepy");
        case CombatPhaseEnum::FELL:
            return QStringLiteral("combat.self.fell");
        case CombatPhaseEnum::STOOD:
            return QStringLiteral("combat.self.stood");
        default:
            return QStringLiteral("combat.self");
        }
    case CombatKindEnum::AFFECT: {
        const QString cls = affectClassOf(event.detail);
        if (cls == u"need") {
            return QStringLiteral("affect.need");
        }
        if (cls == u"wound") {
            return QStringLiteral("affect.wound.tended");
        }
        if (cls == u"heal") {
            return QStringLiteral("affect.heal");
        }
        return QStringLiteral("affect.%1.%2").arg(cls, affectPhaseOf(event.phase));
    }
    case CombatKindEnum::RESCUE:
        return QStringLiteral("combat.rescue");
    case CombatKindEnum::ASSIST:
        return QStringLiteral("combat.assist");
    case CombatKindEnum::SKILL:
        return QStringLiteral("combat.skill");
    case CombatKindEnum::SPECIAL:
        return QStringLiteral("combat.special");
    case CombatKindEnum::RIDE:
        if (event.detail == u"unseated") {
            return QStringLiteral("combat.ride.unseated");
        }
        if (event.detail == u"dismount") {
            return QStringLiteral("combat.ride.dismount");
        }
        return QStringLiteral("combat.ride.mount");
    }
    return QString{};
}

QString eventLineKindOf(const QString &plain)
{
    const QString t = plain.trimmed();
    if (t.isEmpty()) {
        return QString{};
    }
    if (t == u"You feel a hidden presence."
        || t.endsWith(u" leaves his hiding place.")
        || t.endsWith(u" leaves her hiding place.")
        || t.endsWith(u" passes dangerously close to your hiding place.")) {
        return QStringLiteral("room.ambush");
    }
    if (t.startsWith(u"You shudder while ")
        && t.contains(u" attempts to force ")
        && t.endsWith(u" will upon you.")) {
        return QStringLiteral("combat.charm.attempt");
    }
    if (t == u"Your equipment has been confiscated to cover the cost.") {
        return QStringLiteral("session.rent_confiscated");
    }
    if (t == u"Unread messages:"
        || t.startsWith(u"News of Arda ")
        || t == u"Use \"look board\" to see a list of messages you have not read yet.") {
        return QStringLiteral("news.unread");
    }
    return QString{};
}

void tagCombat(LineFacts &facts, const CombatEvent &event)
{
    if (event.kind != CombatKindEnum::SKILL) {
        facts.tags.insert(LineTagEnum::COMBAT);
    }
    switch (event.kind) {
    case CombatKindEnum::BLOW:
        facts.tags.insert(LineTagEnum::COMBAT_BLOW);
        switch (event.outcome) {
        case BlowOutcomeEnum::HIT:
            facts.tags.insert(LineTagEnum::COMBAT_HIT);
            break;
        case BlowOutcomeEnum::PARRY:
            facts.tags.insert(LineTagEnum::COMBAT_PARRY);
            break;
        case BlowOutcomeEnum::DODGE:
            facts.tags.insert(LineTagEnum::COMBAT_DODGE);
            break;
        case BlowOutcomeEnum::MISS:
            facts.tags.insert(LineTagEnum::COMBAT_MISS);
            break;
        }
        break;
    case CombatKindEnum::FLEE:
        facts.tags.insert(LineTagEnum::COMBAT_FLEE);
        break;
    case CombatKindEnum::REFUSED:
        facts.tags.insert(LineTagEnum::COMBAT_REFUSED);
        break;
    case CombatKindEnum::BASH:
        facts.tags.insert(LineTagEnum::COMBAT_BASH);
        break;
    case CombatKindEnum::BACKSTAB:
        facts.tags.insert(LineTagEnum::COMBAT_BACKSTAB);
        break;
    case CombatKindEnum::CONDITION:
        facts.tags.insert(LineTagEnum::COMBAT_CONDITION);
        break;
    case CombatKindEnum::DEATH:
        facts.tags.insert(LineTagEnum::COMBAT_DEATH);
        break;
    case CombatKindEnum::CAST:
        facts.tags.insert(LineTagEnum::COMBAT_CAST);
        break;
    case CombatKindEnum::SELF:
        facts.tags.insert(LineTagEnum::COMBAT_SELF);
        break;
    case CombatKindEnum::AFFECT:
        facts.tags.insert(LineTagEnum::COMBAT_AFFECT);
        break;
    case CombatKindEnum::RESCUE:
        facts.tags.insert(LineTagEnum::COMBAT_RESCUE);
        break;
    case CombatKindEnum::ASSIST:
        facts.tags.insert(LineTagEnum::COMBAT_ASSIST);
        break;
    case CombatKindEnum::SKILL:
        facts.tags.insert(LineTagEnum::COMBAT_SKILL);
        break;
    case CombatKindEnum::SPECIAL:
        facts.tags.insert(LineTagEnum::COMBAT_SPECIAL);
        break;
    case CombatKindEnum::RIDE:
        facts.tags.insert(LineTagEnum::COMBAT_RIDE);
        break;
    }
    const bool you = event.actor == QStringLiteral("you") || event.target == QStringLiteral("you")
                     || event.kind == CombatKindEnum::SELF;
    if (you) {
        facts.about = LineAboutEnum::YOU;
    }
    if (facts.kind.isEmpty()) {
        facts.kind = combatLineKindOf(event);
    }
    addName(facts, event.actor);
    addName(facts, event.target);
}

void tagItemLine(LineFacts &facts, const QString &owner)
{
    facts.tags.insert(LineTagEnum::ITEMS);
    if (owner == QStringLiteral("you")) {
        facts.about = LineAboutEnum::YOU;
    } else {
        addName(facts, owner);
    }
}

void tagElements(LineFacts &facts, const std::vector<XmlElement> &elements)
{
    for (const XmlElement &element : elements) {
        switch (toXmlCategory(element.tag)) {
        case XmlCategoryEnum::COMMUNICATION:
            if (const auto comm = commTagOf(element)) {
                facts.tags.insert(LineTagEnum::COMM);
                facts.tags.insert(*comm);
                const QString text = plainTextOf(element);
                if (*comm == LineTagEnum::COMM_GTELL) {
                    facts.about = LineAboutEnum::GROUP;
                } else if (*comm == LineTagEnum::COMM_TELL
                           && !text.startsWith(QStringLiteral("You "))) {
                    facts.about = LineAboutEnum::YOU;
                }
                QString speaker = firstEntity(element);
                if (speaker.isEmpty()) {
                    speaker = speakerOf(text);
                }
                addName(facts, speaker);
            }
            break;
        case XmlCategoryEnum::MOVEMENT:
            facts.tags.insert(LineTagEnum::MOVE);
            addName(facts, firstEntity(element));
            break;
        case XmlCategoryEnum::MAGIC:
            facts.tags.insert(LineTagEnum::MAGIC);
            break;
        case XmlCategoryEnum::PROGRESS:
            facts.tags.insert(LineTagEnum::ACHIEVEMENT);
            break;
        case XmlCategoryEnum::COMBAT:
            // The fight reader's tags are finer; an element it could not read still says this
            // much.
            facts.tags.insert(LineTagEnum::COMBAT);
            break;
        case XmlCategoryEnum::ROOM:
        case XmlCategoryEnum::STATUS:
        case XmlCategoryEnum::ENTITY:
        case XmlCategoryEnum::FORMATTING:
        case XmlCategoryEnum::UNKNOWN:
            break;
        }
    }
}

std::vector<LineFacts> LineTagger::finish(LineFacts facts, const bool commOpen)
{
    std::vector<LineFacts> out;
    const bool interrupts = facts.tags.contains(LineTagEnum::PROMPT)
                            || facts.tags.contains(LineTagEnum::PAGER);
    if (m_pending.has_value() && interrupts) {
        // A message whose element never closed before the prompt: what came of it goes out.
        out.push_back(std::exchange(m_pending, std::nullopt).value());
        m_pendingLines = 0;
    }
    if (m_pending.has_value()) {
        LineFacts &held = *m_pending;
        held.text += QLatin1Char('\n') + facts.text;
        if (!facts.plain.isEmpty()) {
            held.plain = held.plain.isEmpty() ? facts.plain
                                              : held.plain + QLatin1Char(' ') + facts.plain;
        }
        held.tags.bits |= facts.tags.bits;
        held.to = facts.to;
        for (const QString &name : facts.names) {
            if (!held.names.contains(name)) {
                held.names.append(name);
            }
        }
        if (held.about == LineAboutEnum::UNKNOWN) {
            held.about = facts.about;
        }
        if (commOpen && ++m_pendingLines < MAX_JOINED_LINES) {
            return out;
        }
        facts = std::exchange(m_pending, std::nullopt).value();
        m_pendingLines = 0;
    } else if (commOpen && !interrupts) {
        m_pending = std::move(facts);
        m_pendingLines = 1;
        return out;
    }
    if (facts.tags.empty()) {
        facts.tags.insert(LineTagEnum::TEXT);
    }
    out.push_back(std::move(facts));
    return out;
}

void LineTagger::reset()
{
    m_pending.reset();
    m_pendingLines = 0;
}
