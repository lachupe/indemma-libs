// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 The MMapper Authors

#include "ItemLines.h"

#include "CombatLines.h"
#include "ContainerLines.h"
#include "LineText.h"
#include "support/Text.h"

#include <algorithm>
#include <array>
#include <utility>

#include <QRegularExpression>

namespace {

using A = ItemActionEnum;
using K = ItemBlockKindEnum;

/// Bound malformed input while allowing backpacks containing hundreds of distinct rows.
constexpr int MAX_BLOCK_LINES = 4096;

struct NODISCARD SlotName final
{
    const char *label;
    const char *slot;
};

// MUME's equipment labels and the slot ids the frontend protocol fixes for them. The first
// block is the table of the protocol spec; the second are the other wordings the logs show for
// the same places, and one place the table left out (across the back: a quiver, a longbow).
constexpr std::array SLOTS{SlotName{"used as light", "light"},
                           SlotName{"worn on finger", "finger"},
                           SlotName{"worn around neck", "neck"},
                           SlotName{"worn on body", "body"},
                           SlotName{"worn on head", "head"},
                           SlotName{"worn on legs", "legs"},
                           SlotName{"worn on feet", "feet"},
                           SlotName{"worn on hands", "hands"},
                           SlotName{"worn as belt", "belt"},
                           SlotName{"worn on belt", "belt"},
                           SlotName{"worn on arms", "arms"},
                           SlotName{"worn as shield", "shield"},
                           SlotName{"worn about body", "about"},
                           SlotName{"worn about waist", "waist"},
                           SlotName{"worn around wrist", "wrist"},
                           SlotName{"worn on wrist", "wrist"},
                           SlotName{"wielded", "wielded"},
                           SlotName{"held", "held"},
                           SlotName{"worn on back", "back"},
                           // Seen in the logs besides the table.
                           SlotName{"used as shield", "shield"},
                           SlotName{"worn on forearm", "shield"},
                           SlotName{"wielded two-handed", "wielded"},
                           SlotName{"as two-handed weapon", "wielded"},
                           SlotName{"as right weapon", "wielded"},
                           SlotName{"worn across shoulder", "across_back"},
                           SlotName{"worn across back", "across_back"}};

// Where a wear, remove or refusal puts it, as "on your X" and friends say it, and the slot.
constexpr std::array PLACES{SlotName{"feet", "feet"},
                            SlotName{"hands", "hands"},
                            SlotName{"body", "body"},
                            SlotName{"legs", "legs"},
                            SlotName{"head", "head"},
                            SlotName{"arms", "arms"},
                            SlotName{"back", "back"},
                            SlotName{"belt", "belt"},
                            SlotName{"girdle", "belt"},
                            SlotName{"arm", "shield"},
                            SlotName{"neck", "neck"},
                            SlotName{"around neck", "neck"},
                            SlotName{"about body", "about"},
                            SlotName{"around body", "about"},
                            SlotName{"about waist", "waist"},
                            SlotName{"around waist", "waist"},
                            SlotName{"waist", "waist"},
                            SlotName{"wrist", "wrist"},
                            SlotName{"right wrist", "wrist"},
                            SlotName{"left wrist", "wrist"},
                            SlotName{"finger", "finger"},
                            SlotName{"right finger", "finger"},
                            SlotName{"left finger", "finger"},
                            SlotName{"shoulder", "across_back"},
                            SlotName{"across shoulder", "across_back"},
                            SlotName{"across back", "across_back"}};

// A group label trails a name in parentheses: "Stolb (S)", "the sage (buh)".
const QRegularExpression g_label{QStringLiteral(R"(\s+\([^()]{1,8}\)$)")};

const QRegularExpression g_equipment{QStringLiteral(R"(^<([^<>]+)>\s*(\S.*)$)")};
const QRegularExpression g_condition{QStringLiteral(R"(\s*\(([^()]*)\)$)")};
const QRegularExpression g_conditionWords{QStringLiteral(R"(^[a-z][a-z ,.-]*$)")};

// "Miltar of the Golden Wood is using:", "*Herby the Dwarf* is using:".
const QRegularExpression g_using{QStringLiteral(R"(^([A-Z*].*) is using:$)")};
// "backpack (used) :", "pouch (carried) :", "corpse (here) :", "the corpse of *an Elf* (here):",
// "In your sable pouch (worn on belt):" and, for a keyring, "On your keyring with a set of lock
// picks (worn on wrist):".
const QRegularExpression g_container{QStringLiteral(
    R"(^(?:(?:In|On) your )?([a-z*][^()]*?) \((used|carried|in inventory|here|on ground|on the ground|held|wielded|worn(?: [^()]*)?)\) ?:$)")};
const QRegularExpression g_isClosed{QStringLiteral(R"(^(?:The|An?) (.+) is closed\.$)")};

// Replies of one line.
const QRegularExpression g_wear{
    QStringLiteral(R"(^You wear (.+?) (on|about|around|across|over) your (.+)\.$)")};
const QRegularExpression g_fasten{
    QStringLiteral(R"(^You fasten (.+?) on your (.+?)(?:, (?:becoming|looking) .+)?\.$)")};
const QRegularExpression g_coverArms{QStringLiteral(R"(^You cover your arms with (.+)\.$)")};
const QRegularExpression g_putOverOrAround{QStringLiteral(
    R"(^You put (?!.* into )(.+?) (?:over your (shoulder)|around your (neck))\.$)")};
const QRegularExpression g_putOnYour{QStringLiteral(R"(^You put (.+?) (?:on|across) your (.+)\.$)")};
const QRegularExpression g_putOn{QStringLiteral(R"(^You put (.+?) on (.+)\.$)")};
const QRegularExpression g_putIn{QStringLiteral(R"(^You put (.+) in (.+)\.$)")};
const QRegularExpression g_wield{QStringLiteral(
    R"(^You (?:awkwardly )?wield (.+?)(?: as (two-handed) weapon)?(?:, (?:looking|having|becoming|ready to) .+)?\.$)")};
const QRegularExpression g_hold{QStringLiteral(R"(^You hold (?!on )(.+)\.$)")};
const QRegularExpression g_grab{
    QStringLiteral(R"(^You grab (?!the handle |the ladder )([^,]+)\.$)")};
const QRegularExpression g_light{QStringLiteral(R"(^You light (.+)\.$)")};
const QRegularExpression g_stopUsing{QStringLiteral(R"(^You stop using (.+)\.$)")};
const QRegularExpression g_takeOff{QStringLiteral(R"(^You take (.+) off (?:the|your) (\S+)\.$)")};
const QRegularExpression g_removeFrom{QStringLiteral(
    R"(^You remove (.+?) from (your keyring|.+?)(?: and put into your inventory)?\.$)")};
const QRegularExpression g_remove{QStringLiteral(R"(^You remove (.+)\.$)")};
const QRegularExpression g_drawn{QStringLiteral(R"(^You (?:[a-z]+ly )?(?:draw|wield) .+)")};
const QRegularExpression g_getFrom{QStringLiteral(R"(^You get (?!a shock )(.+) from (.+)\.$)")};
const QRegularExpression g_get{QStringLiteral(R"(^You get (?!a shock )(.+)\.$)")};
const QRegularExpression g_drop{QStringLiteral(R"(^You drop (.+)\.$)")};
const QRegularExpression g_give{QStringLiteral(R"(^You give (.+?) to (.+)\.$)")};
const QRegularExpression g_receive{QStringLiteral(R"(^([A-Z*][^'"]*?) gives you (.+)\.$)")};

const QRegularExpression g_slotTaken{
    QStringLiteral(R"(^You are already wearing something (on|about|around) your (.+)\.$)")};
const QRegularExpression g_tooMany{
    QStringLiteral(R"(^You can't get (.+), you are carrying too many items already\.$)")};
const QRegularExpression g_tooHeavy{
    QStringLiteral(R"(^You can't get (.+), (?:it's|it is|they're|they are) too heavy\.$)")};
const QRegularExpression g_cursed{
    QStringLiteral(R"(^You can't remove (.+)\. It appears to be cursed\.$)")};
const QRegularExpression g_wontFit{QStringLiteral(R"(^(.+) won't fit in (.+)\.$)")};
const QRegularExpression g_cantPut{QStringLiteral(R"(^You can't put (.+) in (.+)\.$)")};
const QRegularExpression g_cant{QStringLiteral(R"(^You can't (?:wear|wield|hold|take) (.+)\.$)")};
const QRegularExpression g_dontHave{QStringLiteral(R"(^You don't have (?!the proper key)(.+)\.$)")};
const QRegularExpression g_notWearing{
    QStringLiteral(R"(^You (?:aren't|are not) wearing (?:any )?(.+)\.$)")};

NODISCARD QString withoutLabel(QString name)
{
    name.remove(g_label);
    return name;
}

NODISCARD QString placeSlot(const QString &place)
{
    if (place.isEmpty()) {
        return QString{};
    }
    const QString lower = place.toLower();
    for (const SlotName &entry : PLACES) {
        if (lower == QLatin1String(entry.label)) {
            return QString::fromLatin1(entry.slot);
        }
    }
    QString slot = lower;
    slot.replace(QLatin1Char(' '), QLatin1Char('_'));
    return slot;
}

/// "around neck" for "around your neck", "feet" for "on your feet".
NODISCARD QString placeOf(const QString &preposition, const QString &part)
{
    if (preposition.isEmpty() || preposition == QStringLiteral("on")) {
        return part;
    }
    return preposition + QLatin1Char(' ') + part;
}

NODISCARD ItemEvent event(const A action, const QString &item, const QString &text)
{
    ItemEvent result;
    result.action = action;
    result.item = item;
    result.text = text;
    return result;
}

NODISCARD ItemEvent placed(const A action,
                           const QString &item,
                           const QString &place,
                           const QString &text)
{
    ItemEvent result = event(action, item, text);
    result.place = place;
    result.slot = placeSlot(place);
    return result;
}

NODISCARD ItemEvent refused(const QString &reason, const QString &text)
{
    ItemEvent result = event(A::REFUSED, QString{}, text);
    result.reason = reason;
    return result;
}

/// "It is closed.", or "The leather backpack is closed." for the container `word` names; not
/// "The door is closed.", which a look in a direction says.
NODISCARD bool isClosedReply(const QString &text, const QString &word)
{
    if (text == QStringLiteral("It is closed.")) {
        return true;
    }
    const auto match = g_isClosed.match(text);
    return match.hasMatch() && !word.isEmpty()
           && match.captured(1).split(QLatin1Char(' ')).contains(word, Qt::CaseInsensitive);
}

NODISCARD bool isNothing(const QString &text)
{
    return text == QStringLiteral("Nothing.") || text == QStringLiteral("You don't see anything.");
}

/// The noun a header of the player's own container names it by: the last container noun before
/// " with ", so that "sable pouch" is a pouch rather than a sable, and "keyring with a set of
/// lock picks" a keyring. Empty when no noun is known.
NODISCARD QString headerKeyword(const QString &name)
{
    const QStringList words = name.section(QStringLiteral(" with "), 0, 0)
                                  .split(QLatin1Char(' '), Qt::SkipEmptyParts);
    // The shortest tail holding a noun holds the last one; a tail keeps "key ring" whole.
    for (qsizetype i = words.size() - 1; i >= 0; --i) {
        const QString noun = containerKeyword(words.mid(i).join(QLatin1Char(' ')));
        if (!noun.isEmpty()) {
            return noun;
        }
    }
    return QString{};
}

/// Whether a look's word names a container by any word of its header, as MUME takes any of an
/// object's keywords: `examine equipment.sable` is answered "In your sable pouch (worn on belt):".
NODISCARD bool namesAnyWord(const QString &word, const QString &name)
{
    static const QRegularExpression separators{QStringLiteral(R"([\s-]+)")};
    for (const QString &part : name.toLower().split(separators, Qt::SkipEmptyParts)) {
        if (part.size() >= 3 && namesContainer(word, part)) {
            return true;
        }
    }
    return false;
}

} // namespace

ListedItem parseListedItem(const QString &line)
{
    const QString text = line.simplified();
    // The name and count as the room's container listings have them, so that both packages
    // agree on "two azure scrolls".
    const ContainerItem base = parseContainerItem(text);

    ListedItem item;
    item.name = base.name;
    item.count = base.count;
    item.text = text;

    QString rest = text;
    if (const qsizetype semicolon = rest.indexOf(QLatin1Char(';')); semicolon > 0) {
        for (const QString &flag : rest.mid(semicolon + 1).split(QLatin1Char(';'))) {
            if (const QString trimmed = flag.trimmed(); !trimmed.isEmpty()) {
                item.flags << trimmed;
            }
        }
        rest = rest.left(semicolon);
    }
    // "(flawless)", "(worn out)", "(brand new)". "(invisible)" is not a condition but a flag,
    // as "; it is invisible" is.
    const auto match = g_condition.match(rest);
    if (match.hasMatch() && match.capturedStart() > 0) {
        const QString words = match.captured(1).trimmed();
        if (words == QStringLiteral("invisible")) {
            item.flags.prepend(words);
        } else if (g_conditionWords.match(words).hasMatch()) {
            item.condition = words;
        }
    }
    return item;
}

std::optional<ListedItem> parseEquipmentLine(const QString &line)
{
    const QString text = line.simplified();
    const auto match = g_equipment.match(text);
    if (!match.hasMatch()) {
        return std::nullopt;
    }
    ListedItem item = parseListedItem(match.captured(2));
    item.text = text;
    item.label = match.captured(1).trimmed();
    item.slot = equipmentSlot(item.label);
    const QString lower = item.label.toLower();
    item.twoHanded = lower == QStringLiteral("wielded two-handed")
                     || lower == QStringLiteral("as two-handed weapon");
    return item;
}

QString equipmentSlot(const QString &label)
{
    const QString lower = label.simplified().toLower();
    for (const SlotName &entry : SLOTS) {
        if (lower == QLatin1String(entry.label)) {
            return QString::fromLatin1(entry.slot);
        }
    }
    QString slot = lower;
    slot.replace(QLatin1Char(' '), QLatin1Char('_'));
    return slot;
}

std::optional<ItemEvent> parseItemEvent(const QString &line)
{
    const QString text = line_text::cleanedForItems(line);
    if (text.size() < 8) {
        return std::nullopt;
    }

    if (text.startsWith(QStringLiteral("You "))) {
        if (const auto m = g_wear.match(text); m.hasMatch()) {
            return placed(A::WEAR, m.captured(1), placeOf(m.captured(2), m.captured(3)), text);
        }
        if (const auto m = g_fasten.match(text); m.hasMatch()) {
            // "on your belt", and a shield "on your arm, becoming very impressive".
            return placed(A::WEAR, m.captured(1), m.captured(2), text);
        }
        if (const auto m = g_coverArms.match(text); m.hasMatch()) {
            return placed(A::WEAR, m.captured(1), QStringLiteral("arms"), text);
        }
        if (const auto m = g_putOnYour.match(text); m.hasMatch()) {
            // The keyring is a container; a finger, a head or a back is a place.
            if (m.captured(2) == QStringLiteral("keyring")) {
                ItemEvent result = event(A::PUT, m.captured(1), text);
                result.container = QStringLiteral("your keyring");
                return result;
            }
            return placed(A::WEAR, m.captured(1), m.captured(2), text);
        }
        if (const auto m = g_putIn.match(text); m.hasMatch()) {
            ItemEvent result = event(A::PUT, m.captured(1), text);
            result.container = m.captured(2);
            return result;
        }
        if (const auto m = g_putOn.match(text); m.hasMatch()) {
            // A saddle "on a trained horse (my)'s back".
            ItemEvent result = event(A::PUT, m.captured(1), text);
            result.container = m.captured(2);
            return result;
        }
        if (const auto m = g_putOverOrAround.match(text); m.hasMatch()) {
            return placed(A::WEAR, m.captured(1), m.captured(m.lastCapturedIndex()), text);
        }
        if (const auto m = g_wield.match(text); m.hasMatch()) {
            return placed(A::WIELD, m.captured(1), m.captured(2), text);
        }
        if (const auto m = g_hold.match(text); m.hasMatch()) {
            return event(A::HOLD, m.captured(1), text);
        }
        if (const auto m = g_grab.match(text); m.hasMatch()) {
            return event(A::HOLD, m.captured(1), text);
        }
        if (const auto m = g_light.match(text); m.hasMatch()) {
            return event(A::LIGHT, m.captured(1), text);
        }
        if (const auto m = g_stopUsing.match(text); m.hasMatch()) {
            return event(A::REMOVE, m.captured(1), text);
        }
        if (const auto m = g_takeOff.match(text); m.hasMatch()) {
            return placed(A::REMOVE, m.captured(1), m.captured(2), text);
        }
        if (const auto m = g_removeFrom.match(text); m.hasMatch()) {
            // Off the keyring, or out of a corpse: either way into the inventory.
            ItemEvent result = event(A::GET, m.captured(1), text);
            result.container = m.captured(2);
            return result;
        }
        if (const auto m = g_remove.match(text); m.hasMatch()) {
            return event(A::REMOVE, m.captured(1), text);
        }
        if (const auto m = g_getFrom.match(text); m.hasMatch()) {
            ItemEvent result = event(A::GET, m.captured(1), text);
            result.container = m.captured(2);
            return result;
        }
        if (const auto m = g_get.match(text); m.hasMatch()) {
            return event(A::GET, m.captured(1), text);
        }
        if (const auto m = g_drop.match(text); m.hasMatch()) {
            return event(A::DROP, m.captured(1), text);
        }
        if (const auto m = g_give.match(text); m.hasMatch()) {
            ItemEvent result = event(A::GIVE, m.captured(1), text);
            result.other = withoutLabel(m.captured(2));
            return result;
        }

        // Refusals.
        if (const auto m = g_slotTaken.match(text); m.hasMatch()) {
            ItemEvent result = refused(QStringLiteral("slot-taken"), text);
            result.place = placeOf(m.captured(1), m.captured(2));
            result.slot = placeSlot(result.place);
            return result;
        }
        if (text == QStringLiteral("You are already holding too much.")) {
            return refused(QStringLiteral("hands-full"), text);
        }
        if (text == QStringLiteral("You need two hands free to wield that.")) {
            return refused(QStringLiteral("two-hands"), text);
        }
        if (text == QStringLiteral("You can't carry that many items.")) {
            return refused(QStringLiteral("too-many"), text);
        }
        if (text == QStringLiteral("You can't carry that.")) {
            return refused(QStringLiteral("too-heavy"), text);
        }
        if (text == QStringLiteral("You are not carrying that.")) {
            return refused(QStringLiteral("not-carried"), text);
        }
        if (text == QStringLiteral("You are not holding that item.")) {
            return refused(QStringLiteral("not-worn"), text);
        }
        const auto withItem = [&text](const QString &reason, const QString &item) {
            ItemEvent result = refused(reason, text);
            result.item = item;
            return result;
        };
        if (const auto m = g_tooMany.match(text); m.hasMatch()) {
            return withItem(QStringLiteral("too-many"), m.captured(1));
        }
        if (const auto m = g_tooHeavy.match(text); m.hasMatch()) {
            return withItem(QStringLiteral("too-heavy"), m.captured(1));
        }
        if (const auto m = g_cursed.match(text); m.hasMatch()) {
            return withItem(QStringLiteral("cursed"), m.captured(1));
        }
        if (const auto m = g_cantPut.match(text); m.hasMatch()) {
            ItemEvent result = withItem(QStringLiteral("cannot"), m.captured(1));
            result.container = m.captured(2);
            return result;
        }
        if (const auto m = g_cant.match(text); m.hasMatch()) {
            return withItem(QStringLiteral("cannot"), m.captured(1));
        }
        if (const auto m = g_dontHave.match(text); m.hasMatch()) {
            return withItem(QStringLiteral("not-carried"), m.captured(1));
        }
        if (const auto m = g_notWearing.match(text); m.hasMatch()) {
            return withItem(QStringLiteral("not-worn"), m.captured(1));
        }
        return std::nullopt;
    }

    if (const auto m = g_wontFit.match(text); m.hasMatch()) {
        // "A leather backpack won't fit in a large sack."
        ItemEvent result = refused(QStringLiteral("wont-fit"), text);
        result.item = m.captured(1);
        result.container = m.captured(2);
        return result;
    }
    if (const auto m = g_receive.match(text); m.hasMatch()) {
        ItemEvent result = event(A::RECEIVE, m.captured(2), text);
        result.other = withoutLabel(m.captured(1));
        return result;
    }
    return std::nullopt;
}

std::string_view to_string_view(const ItemBlockKindEnum kind)
{
    switch (kind) {
    case K::EQUIPMENT:
        return "equipment";
    case K::INVENTORY:
        return "inventory";
    case K::CONTAINER:
        return "container";
    }
    return "inventory";
}

std::string_view to_string_view(const ItemActionEnum action)
{
    switch (action) {
    case A::WEAR:
        return "wear";
    case A::REMOVE:
        return "remove";
    case A::WIELD:
        return "wield";
    case A::HOLD:
        return "hold";
    case A::LIGHT:
        return "light";
    case A::GET:
        return "get";
    case A::PUT:
        return "put";
    case A::DROP:
        return "drop";
    case A::GIVE:
        return "give";
    case A::RECEIVE:
        return "receive";
    case A::REFUSED:
        return "refused";
    }
    return "refused";
}

std::optional<ItemBlockTracker::Look> ItemBlockTracker::currentLook() const
{
    const auto sent = queryCommand(
        [](const SentCommand &one) {
            const auto command = parseContainerCommand(one.line);
            return command.has_value() && command->action == ContainerActionEnum::LOOK;
        },
        CommandMatchEnum::BY_WORDS);
    if (!sent.has_value()) {
        return std::nullopt;
    }
    const auto command = parseContainerCommand(sent->line);
    if (!command.has_value() || command->action != ContainerActionEnum::LOOK) {
        return std::nullopt;
    }
    QString word = command->target;
    const auto parts = word.split(QLatin1Char('.'));
    if (!parts.isEmpty()
        && (QStringLiteral("equipment").startsWith(parts.front())
            || QStringLiteral("inventory").startsWith(parts.front())
            || QStringLiteral("room").startsWith(parts.front()))) {
        word = parts.back();
    } else {
        word = command->word;
    }
    return Look{word,
                command->target,
                QStringLiteral("examine").startsWith(sent->verb) ? QStringLiteral("separate")
                                                                 : QStringLiteral("grouped")};
}

std::vector<ItemBlock> ItemBlockTracker::receiveLine(const QString &line)
{
    std::vector<ItemBlock> blocks;
    m_lastClaimed = false;
    m_lastClaimedOwner = QStringLiteral("you");
    const QString text = line_text::cleanedForItems(line);

    if (m_open.has_value()) {
        if (text.isEmpty()) {
            m_open->paging.receiveBlank();
            return blocks;
        }
        if (m_open->paging.ended()) {
            blocks = close();
        } else if (m_open->overflow || accept(text)) {
            m_open->paging.receiveRow();
            m_lastClaimed = true;
            m_lastClaimedOwner = m_open->block.owner;
            return blocks;
        } else if (!m_open->paging.waiting()) {
            blocks = close();
        }
    }
    if (text.isEmpty()) {
        return blocks;
    }

    if (text == QStringLiteral("You are using:")) {
        ItemBlock block;
        block.kind = K::EQUIPMENT;
        open(blocks, std::move(block), text);
    } else if (text == QStringLiteral("You are carrying:")) {
        ItemBlock block;
        block.kind = K::INVENTORY;
        open(blocks, std::move(block), text);
    } else if (text == QStringLiteral("You attempt to peek at the inventory:")) {
        // After a look at someone: the peek follows their equipment in the same reply.
        ItemBlock block;
        block.kind = K::INVENTORY;
        block.peek = true;
        block.owner = m_lastOwner;
        open(blocks, std::move(block), text);
    } else if (const auto using_ = g_using.match(text); using_.hasMatch()) {
        ItemBlock block;
        block.kind = K::EQUIPMENT;
        block.owner = withoutLabel(using_.captured(1));
        m_lastOwner = block.owner;
        open(blocks, std::move(block), text);
    } else if (const auto header = g_container.match(text); header.hasMatch()) {
        ItemBlock block;
        block.kind = K::CONTAINER;
        const bool own = text.startsWith(QStringLiteral("In your "))
                         || text.startsWith(QStringLiteral("On your "));
        block.keyword = own ? headerKeyword(header.captured(1)) : header.captured(1);
        if (block.keyword.isEmpty()) {
            block.keyword = header.captured(1);
        }
        block.where = header.captured(2).startsWith(QStringLiteral("worn")) ? QStringLiteral("used")
                                                                            : header.captured(2);
        if (block.where == QStringLiteral("held") || block.where == QStringLiteral("wielded")) {
            block.where = QStringLiteral("used");
        } else if (block.where == QStringLiteral("on ground")
                   || block.where == QStringLiteral("on the ground")) {
            block.where = QStringLiteral("here");
        }
        if (block.where == QStringLiteral("in inventory")) {
            block.where = QStringLiteral("carried");
        }
        if (const auto look = currentLook();
            look.has_value()
            && (namesContainer(look->word, block.keyword)
                || namesAnyWord(look->word, header.captured(1)))) {
            block.target = look->target;
            block.listingMode = look->listingMode;
        }
        open(blocks, std::move(block), text);
    } else if (const auto look = currentLook();
               look.has_value() && isClosedReply(text, look->word)) {
        ItemBlock block;
        block.kind = K::CONTAINER;
        block.keyword = look->word;
        block.target = look->target;
        block.listingMode = look->listingMode;
        block.closed = true;
        block.text = text;
        blocks.push_back(std::move(block));
        m_lastClaimed = true;
    }
    return blocks;
}

void ItemBlockTracker::receivePager(const int percent)
{
    if (m_open.has_value()) {
        m_open->paging.receivePager(percent);
    }
}

std::vector<ItemBlock> ItemBlockTracker::receivePrompt()
{
    std::vector<ItemBlock> blocks = close();
    m_lastOwner.clear();
    m_toldEquipment.clear();
    return blocks;
}

void ItemBlockTracker::reset()
{
    m_lastClaimed = false;
    m_lastClaimedOwner = QStringLiteral("you");
    m_open.reset();
    m_lastOwner.clear();
    m_toldEquipment.clear();
}

void ItemBlockTracker::open(std::vector<ItemBlock> &blocks, ItemBlock block, const QString &header)
{
    bool told = false;
    if (m_open.has_value() && m_open->paging.waiting() && m_open->lines.front() == header) {
        m_open->block.items.clear();
        block = std::move(m_open->block);
        told = m_open->told;
    } else if (m_open.has_value() && m_open->paging.waiting() && m_open->block.peek
               && header == m_toldEquipment) {
        told = true;
    } else if (m_open.has_value()) {
        if (block.peek && m_open->block.kind == K::EQUIPMENT) {
            m_open->paging.receiveLastRow();
        }
        blocks = close();
    }
    m_open = Open{std::move(block), QStringList{header}};
    m_open->told = told;
    m_lastClaimed = true;
    m_lastClaimedOwner = m_open->block.owner;
}

bool ItemBlockTracker::accept(const QString &text)
{
    Open &open = m_open.value();
    ItemBlock &block = open.block;
    if (isNothing(text)) {
        open.lines << text;
    } else if (block.kind == K::EQUIPMENT) {
        auto item = parseEquipmentLine(text);
        if (!item.has_value()) {
            return false;
        }
        block.items.push_back(std::move(*item));
        open.lines << text;
    } else if (line_text::isItemLine(text) && !g_container.match(text).hasMatch()) {
        // The header of a container is lowercase too, and opens a listing of its own.
        block.items.push_back(parseListedItem(text));
        open.lines << text;
    } else {
        return false;
    }
    if (open.lines.size() > MAX_BLOCK_LINES) {
        open.overflow = true;
    }
    return true;
}

std::vector<ItemBlock> ItemBlockTracker::close()
{
    std::vector<ItemBlock> blocks;
    if (!m_open.has_value()) {
        return blocks;
    }
    Open open = std::move(*m_open);
    m_open.reset();
    if (open.overflow || open.told) {
        return blocks;
    }
    open.block.complete = open.paging.complete();
    if (open.block.kind == K::EQUIPMENT && open.block.complete) {
        m_toldEquipment = open.lines.front();
    }
    open.block.text = open.lines.join(QLatin1Char('\n'));
    blocks.push_back(std::move(open.block));
    return blocks;
}

std::optional<bool> itemEventReply(const QString &action, const ItemEvent &event)
{
    if (event.action == ItemActionEnum::REFUSED) {
        return false;
    }
    if (action == mumetext::text::toQStringUtf8(to_string_view(event.action))) {
        return true;
    }
    if (action == QStringLiteral("draw") && event.action == ItemActionEnum::WIELD) {
        return true;
    }
    return std::nullopt;
}

std::optional<bool> itemLineReply(const QString &action, const QString &text)
{
    const bool consumed = (action == QStringLiteral("eat")
                           && text.startsWith(QStringLiteral("You eat ")))
                          || (action == QStringLiteral("drink")
                              && text.startsWith(QStringLiteral("You drink ")));
    const bool butchered = action == QStringLiteral("butcher")
                           && text.startsWith(QStringLiteral("You produce "));
    const bool quaffed = action == QStringLiteral("quaff") && text == QStringLiteral("Ok.");
    const bool drawn = action == QStringLiteral("draw") && g_drawn.match(text).hasMatch();
    const bool opening = action == QStringLiteral("open") || action == QStringLiteral("close");
    if (consumed || butchered || quaffed || drawn
        || (opening
            && (text == QStringLiteral("Ok.") || text == QStringLiteral("It is already open.")
                || text == QStringLiteral("It is already closed.")
                || text == QStringLiteral("It's already open!")
                || text == QStringLiteral("But it's already open!")
                || text == QStringLiteral("It's already closed!")
                || text == QStringLiteral("But it's already closed!")))) {
        return true;
    }
    static const QRegularExpression refusal{QStringLiteral(
        R"(^(?:It is closed\.|It seems to be locked\.|It's locked\.|You (?:don't|do not) see .+ here\.|You can't find .+\.|No[- ]one by that name here\.?|(?:Get|Put|Wear|Remove|Drop|Give|Open|Close) what\?|You don't have the proper key\.)$)")};
    if (refusal.match(text).hasMatch() && action != QStringLiteral("look")
        && action != QStringLiteral("examine")) {
        return false;
    }
    return std::nullopt;
}

void ItemCommandTracker::receiveCommand(const SentCommand &sent)
{
    if (auto observation = accept(sent)) {
        m_ready.push_back(std::move(*observation));
    }
}

void ItemCommandTracker::reset()
{
    // What was told of the commands still waiting is final: they ended without a prompt.
    for (ItemCommandObservation &observation : finish(false)) {
        m_ready.push_back(std::move(observation));
    }
}

std::vector<ItemCommandObservation> ItemCommandTracker::takeReady()
{
    return std::exchange(m_ready, {});
}

ItemCommandTracker::Pending *ItemCommandTracker::findPending(const QString &id)
{
    const auto it = std::find_if(m_pending.begin(), m_pending.end(), [&id](const Pending &entry) {
        return entry.observation.id == id;
    });
    return it == m_pending.end() ? nullptr : &*it;
}

bool ItemCommandTracker::hasPending(const QString &id) const
{
    return std::any_of(m_pending.begin(), m_pending.end(), [&id](const Pending &entry) {
        return entry.observation.id == id;
    });
}

QString ItemCommandTracker::statusOf(const Pending &pending, const bool prompt)
{
    const ItemCommandObservation &obs = pending.observation;
    return !prompt          ? QStringLiteral("unknown")
           : pending.overflow ? QStringLiteral("ambiguous")
           : obs.successes > 0 && obs.refusals > 0 ? QStringLiteral("partial")
           : obs.successes > 0                     ? QStringLiteral("observed")
           : obs.refusals > 0                      ? QStringLiteral("refused")
                                                   : QStringLiteral("unknown");
}

std::optional<ItemCommandObservation> ItemCommandTracker::accept(const SentCommand &sent)
{
    const QString trimmed = sent.line.trimmed();
    if (trimmed.contains(QLatin1Char('\n')) || trimmed.contains(QLatin1Char('\r'))) {
        return std::nullopt;
    }
    const QString command = trimmed.simplified();
    const QString &verb = sent.verb;
    const QStringList verbs{QStringLiteral("get"),       QStringLiteral("put"),
                            QStringLiteral("drop"),      QStringLiteral("give"),
                            QStringLiteral("wear"),      QStringLiteral("remove"),
                            QStringLiteral("wield"),     QStringLiteral("hold"),
                            QStringLiteral("light"),     QStringLiteral("equipment"),
                            QStringLiteral("inventory"), QStringLiteral("look"),
                            QStringLiteral("examine"),   QStringLiteral("open"),
                            QStringLiteral("close"),     QStringLiteral("use"),
                            QStringLiteral("eat"),       QStringLiteral("taste"),
                            QStringLiteral("drink"),     QStringLiteral("sip"),
                            QStringLiteral("butcher"),   QStringLiteral("scalp"),
                            QStringLiteral("cook"),      QStringLiteral("read"),
                            QStringLiteral("consider"),  QStringLiteral("light"),
                            QStringLiteral("snuff"),     QStringLiteral("fill"),
                            QStringLiteral("lock"),      QStringLiteral("unlock"),
                            QStringLiteral("pour"),      QStringLiteral("empty"),
                            QStringLiteral("recite"),    QStringLiteral("whet"),
                            QStringLiteral("quaff"),     QStringLiteral("draw")};
    if (sent.id.isEmpty() || !verbs.contains(verb) || m_pending.size() >= 64) {
        return std::nullopt;
    }
    ItemCommandObservation observation;
    observation.id = sent.id;
    observation.command = command;
    observation.action = verb;
    m_pending.push_back(Pending{observation, false});
    return observation;
}

void ItemCommandTracker::receiveEvent(const ItemEvent &event)
{
    const auto matched = queryCommand(
        [this, &event](const SentCommand &sent) {
            const Pending *const entry = findPending(sent.id);
            if (entry == nullptr) {
                return false;
            }
            return event.action == ItemActionEnum::REFUSED
                   || itemEventReply(entry->observation.action, event).has_value();
        },
        CommandMatchEnum::BY_WORDS);
    if (!matched.has_value()) {
        return;
    }
    Pending *const pending = findPending(matched->id);
    if (pending == nullptr) {
        return;
    }
    ItemCommandObservation &obs = pending->observation;
    if (obs.replies.size() >= 4096) {
        pending->overflow = true;
        return;
    }
    if (event.action == ItemActionEnum::REFUSED) {
        ++obs.refusals;
        obs.replies.push_back(event);
    } else if (itemEventReply(obs.action, event).has_value()) {
        ++obs.successes;
        obs.replies.push_back(event);
    }
}

std::vector<ItemCommandObservation> ItemCommandTracker::finish(const bool prompt)
{
    std::vector<ItemCommandObservation> result;
    if (!prompt) {
        for (Pending &entry : m_pending) {
            entry.observation.status = statusOf(entry, false);
            result.push_back(std::move(entry.observation));
        }
        m_pending.clear();
        return result;
    }
    const auto answered = queryCommand({}, CommandMatchEnum::ANSWERED);
    std::erase_if(m_pending, [&answered, &result](Pending &entry) {
        const ItemCommandObservation &obs = entry.observation;
        const bool done = (answered.has_value() && obs.id == answered->id) || obs.successes > 0
                          || obs.refusals > 0 || entry.overflow;
        if (!done) {
            return false;
        }
        entry.observation.status = statusOf(entry, true);
        result.push_back(std::move(entry.observation));
        return true;
    });
    return result;
}

NODISCARD static bool breaksIntoLook(const QString &action, const QString &text)
{
    if (action != QStringLiteral("look") && action != QStringLiteral("examine")) {
        return false;
    }
    const std::optional<CombatEvent> event = parseCombatLine(text);
    if (!event.has_value() || event->kind == CombatKindEnum::REFUSED) {
        return false;
    }
    const bool state = event->kind == CombatKindEnum::CONDITION
                       || event->kind == CombatKindEnum::AFFECT;
    return !state || event->actor == QStringLiteral("you");
}

void ItemCommandTracker::receiveLine(const QString &line)
{
    if (m_pending.empty()) {
        return;
    }
    const QString text = line_text::cleanedForItems(line);
    if (text.isEmpty()) {
        return;
    }
    const auto appendText = [&text](ItemCommandObservation &obs) {
        if (obs.text.size() < 32) {
            obs.text.push_back(text.left(1024));
        }
    };
    if (const auto event = parseItemEvent(text); event.has_value()) {
        const auto matched = queryCommand(
            [this, &event](const SentCommand &sent) {
                const Pending *const entry = findPending(sent.id);
                if (entry == nullptr) {
                    return false;
                }
                return event->action == ItemActionEnum::REFUSED
                       || itemEventReply(entry->observation.action, *event).has_value();
            },
            CommandMatchEnum::BY_WORDS);
        if (matched.has_value()) {
            if (Pending *const pending = findPending(matched->id)) {
                appendText(pending->observation);
            }
        }
        return;
    }
    const auto inTurn = queryCommand({}, CommandMatchEnum::IN_TURN);
    Pending *const turnPending = inTurn.has_value() ? findPending(inTurn->id) : nullptr;
    if (text == QStringLiteral("Ok.")) {
        if (turnPending != nullptr) {
            appendText(turnPending->observation);
            if (const std::optional<bool> landed = itemLineReply(turnPending->observation.action,
                                                                 text)) {
                ++(landed.value() ? turnPending->observation.successes
                                  : turnPending->observation.refusals);
            }
        }
        return;
    }
    const auto matched = queryCommand(
        [this, &text](const SentCommand &sent) {
            const Pending *const entry = findPending(sent.id);
            return entry != nullptr && itemLineReply(entry->observation.action, text).has_value();
        },
        CommandMatchEnum::BY_WORDS);
    if (matched.has_value()) {
        if (Pending *const pending = findPending(matched->id)) {
            appendText(pending->observation);
            if (const std::optional<bool> landed = itemLineReply(pending->observation.action,
                                                                 text)) {
                ++(landed.value() ? pending->observation.successes
                                  : pending->observation.refusals);
            }
        }
        return;
    }
    if (turnPending != nullptr && !breaksIntoLook(turnPending->observation.action, text)) {
        appendText(turnPending->observation);
    }
}

void ItemCommandTracker::receiveBlock(const ItemBlock &block)
{
    const auto matched = queryCommand(
        [this, &block](const SentCommand &sent) {
            const Pending *const entry = findPending(sent.id);
            if (entry == nullptr) {
                return false;
            }
            const ItemCommandObservation &obs = entry->observation;
            return (block.kind == K::INVENTORY && !block.peek
                    && obs.action == QStringLiteral("inventory"))
                   || (block.kind == K::EQUIPMENT && block.owner == QStringLiteral("you")
                       && obs.action == QStringLiteral("equipment"))
                   || (block.kind == K::CONTAINER && !block.target.isEmpty()
                       && (obs.action == QStringLiteral("look")
                           || obs.action == QStringLiteral("examine")));
        },
        CommandMatchEnum::BY_WORDS);
    if (matched.has_value()) {
        if (Pending *const pending = findPending(matched->id)) {
            ++pending->observation.successes;
        }
    }
}

void ItemCommandTracker::receiveRoom(const bool)
{
    const auto inTurn = queryCommand({}, CommandMatchEnum::IN_TURN);
    if (!inTurn.has_value()) {
        return;
    }
    Pending *const pending = findPending(inTurn->id);
    if (pending != nullptr
        && (pending->observation.command.compare(QStringLiteral("look"), Qt::CaseInsensitive) == 0
            || pending->observation.command.compare(QStringLiteral("examine"), Qt::CaseInsensitive)
                   == 0)) {
        ++pending->observation.successes;
    }
}

std::vector<ItemCommandObservation> ItemCommandTracker::expire(const int64_t)
{
    std::vector<ItemCommandObservation> result;
    if (!hasCommandPending()) {
        return result;
    }
    std::erase_if(m_pending, [this, &result](Pending &entry) {
        const CommandPendingEnum state = commandPending(entry.observation.id);
        if (state == CommandPendingEnum::PENDING) {
            return false;
        }
        entry.observation.status = QStringLiteral("unknown");
        if (state == CommandPendingEnum::TIMED_OUT) {
            entry.observation.text.push_back(
                QStringLiteral("MMapper: command observation timed out; refresh before retrying."));
        }
        result.push_back(std::move(entry.observation));
        return true;
    });
    return result;
}
