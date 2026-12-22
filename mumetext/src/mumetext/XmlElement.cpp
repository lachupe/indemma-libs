// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 The MMapper Authors

#include "XmlElement.h"

#include "LineText.h"
#include "support/Text.h"

#include <functional>
#include <optional>
#include <sstream>

#include <QRegularExpression>

namespace {

struct NODISCARD XmlTagName final
{
    std::string_view name;
    XmlTagEnum tag;
    XmlCategoryEnum category;
};

const XmlTagName g_tagNames[] = {
#define X_DECL_XML_TAG_NAME(UPPER_CASE, lower_case, category) \
    XmlTagName{lower_case, XmlTagEnum::UPPER_CASE, XmlCategoryEnum::category},
    XFOREACH_XML_TAG(X_DECL_XML_TAG_NAME)
#undef X_DECL_XML_TAG_NAME
};

} // namespace

XmlTagEnum toXmlTag(const std::string_view name)
{
    for (const XmlTagName &entry : g_tagNames) {
        if (entry.name == name) {
            return entry.tag;
        }
    }
    return XmlTagEnum::UNKNOWN;
}

std::string_view to_string_view(const XmlTagEnum tag)
{
    for (const XmlTagName &entry : g_tagNames) {
        if (entry.tag == tag) {
            return entry.name;
        }
    }
    return "unknown";
}

XmlCategoryEnum toXmlCategory(const XmlTagEnum tag)
{
    for (const XmlTagName &entry : g_tagNames) {
        if (entry.tag == tag) {
            return entry.category;
        }
    }
    return XmlCategoryEnum::UNKNOWN;
}

std::string_view to_string_view(const XmlCategoryEnum category)
{
    switch (category) {
    case XmlCategoryEnum::ROOM:
        return "room";
    case XmlCategoryEnum::STATUS:
        return "status";
    case XmlCategoryEnum::COMBAT:
        return "combat";
    case XmlCategoryEnum::MAGIC:
        return "magic";
    case XmlCategoryEnum::ENTITY:
        return "entity";
    case XmlCategoryEnum::MOVEMENT:
        return "movement";
    case XmlCategoryEnum::COMMUNICATION:
        return "communication";
    case XmlCategoryEnum::PROGRESS:
        return "progress";
    case XmlCategoryEnum::FORMATTING:
        return "formatting";
    case XmlCategoryEnum::UNKNOWN:
        break;
    }
    return "unknown";
}

QString plainTextOf(const XmlElement &element)
{
    return line_text::plainOf(element.text).trimmed();
}

namespace {

/// A direction as MUME writes it in prose or in a `dir` attribute, in its canonical lowercase
/// form, or empty for any other word.
NODISCARD std::string directionWord(const QString &word)
{
    const QString lower = word.trimmed().toLower();
    static const char *const directions[] = {"north", "south", "east", "west", "up", "down"};
    for (const char *const direction : directions) {
        if (lower == QLatin1String{direction}) {
            return direction;
        }
    }
    if (lower == QLatin1String{"above"}) {
        return "up";
    }
    if (lower == QLatin1String{"below"}) {
        return "down";
    }
    return {};
}

/// Blanks out the text of every name inside the element, however deeply nested, so that a
/// direction word in somebody's name cannot be taken for the direction they went.
void blankNames(const XmlElement &element, QString &text)
{
    for (const XmlElement &child : element.children) {
        const QString name = plainTextOf(child);
        if (toXmlCategory(child.tag) == XmlCategoryEnum::ENTITY && !name.isEmpty()) {
            const qsizetype at = text.indexOf(name);
            if (at >= 0) {
                text.replace(at, name.length(), QString(name.length(), QChar{' '}));
            }
            continue;
        }
        blankNames(child, text);
    }
}

} // namespace

std::string deriveMovementDirection(const XmlElement &element)
{
    switch (element.tag) {
    case XmlTagEnum::MOVEMENT:
    case XmlTagEnum::MOVE_IN:
    case XmlTagEnum::MOVE_OUT:
        break;
    default:
        return {};
    }

    // MUME's own statement, wherever it makes one, outranks reading the line.
    for (const auto &attribute : element.attributes) {
        if (attribute.first == "dir") {
            const std::string stated = directionWord(QString::fromStdString(attribute.second));
            if (!stated.empty()) {
                return stated;
            }
        }
    }
    // The player's own move is only ever what MUME states; there is no line to read.
    if (element.tag == XmlTagEnum::MOVEMENT) {
        return {};
    }

    QString text = plainTextOf(element);
    blankNames(element, text);
    std::string found;
    QString word;
    const auto consider = [&found, &word]() {
        if (!word.isEmpty()) {
            const std::string direction = directionWord(word);
            if (!direction.empty()) {
                found = direction;
            }
            word.clear();
        }
    };
    for (const QChar c : text) {
        if (c.isLetter()) {
            word.append(c);
        } else {
            consider();
        }
    }
    consider();
    return found;
}

namespace {

// A group label trails a name in parentheses, "Ugúlukk (lead)", or in square brackets,
// "*Stolb the Orc* [stolb]". The same pattern as CombatLines.cpp's g_label, less the possessive
// "s" that only a blow's line can carry; not shared, because every target that compiles this file
// would then have to compile the combat parser as well.
const QRegularExpression g_groupLabel{QStringLiteral(R"(\s+(?:\([^()]{1,8}\)|\[[^\[\]]{1,12}\])$)")};

// The one who is coming or going: everything before the verb. "X leaves north.", "X leaves east
// riding a hungry warg.", "X leaves with a sigh.", "X has arrived from the south.", and any other
// verb that is followed by the way itself, "A trout swims east.". The name is matched as short
// as it can be, so the rider is taken, not the mount.
// The verb is group "v": "leaves", "has arrived", "arrives", or the other verb ("swims").
const QRegularExpression g_moverLine{QStringLiteral(
    R"(^(?<n>.+?) (?<v>leaves|has arrived|arrives|[a-z]+s(?= (?:north|south|east|west|up|down)\b)))")};

// The verbs a plain line (no markup) is taken for a departure by besides "leaves", followed by the
// way: how beasts go. Indemma's list, from its transcript reader of 2026-10 (RoomOccupantsHints,
// LEAVING_VERBS); a marked-up line takes any verb (g_moverLine).
const QRegularExpression g_plainGoes{QStringLiteral(
    R"(^\S.*? (?:flies|swims|rides|wades|climbs|crawls|slithers|flutters|scurries|hops) (?:north|south|east|west|up|down)(?:[ ,].*)?\.$)")};

/// The longest a name read out of a line may be. A longer one is a line this does not know, not
/// a name.
constexpr qsizetype MAX_MOVER_NAME = 80;

NODISCARD bool namesSomebody(const XmlTagEnum tag)
{
    return tag == XmlTagEnum::CHARACTER || tag == XmlTagEnum::PLAYER || tag == XmlTagEnum::ENEMY;
}

/// The first name inside the element, depth first in document order, as a consumer walking its
/// children meets it.
NODISCARD const XmlElement *firstName(const XmlElement &element)
{
    for (const XmlElement &child : element.children) {
        if (namesSomebody(child.tag)) {
            return &child;
        }
        if (const XmlElement *const inner = firstName(child)) {
            return inner;
        }
    }
    return nullptr;
}

NODISCARD QString withoutLeadingStar(const QString &text)
{
    QString trimmed = text.trimmed();
    while (trimmed.startsWith(QChar{'*'})) {
        trimmed.remove(0, 1);
    }
    return trimmed;
}

NODISCARD QRegularExpressionMatch matchMoverLine(const XmlElement &element)
{
    if (element.tag != XmlTagEnum::MOVE_IN && element.tag != XmlTagEnum::MOVE_OUT) {
        return {};
    }
    return g_moverLine.match(plainTextOf(element));
}

} // namespace

QString readMoverVerb(const XmlElement &element)
{
    const QRegularExpressionMatch m = matchMoverLine(element);
    return m.hasMatch() ? m.captured(u"v") : QString{};
}

QString readMoverName(const XmlElement &element)
{
    const QRegularExpressionMatch m = matchMoverLine(element);
    if (!m.hasMatch()) {
        return {};
    }
    QString name = m.captured(u"n");
    name.remove(g_groupLabel);
    name = name.trimmed();
    if (name.length() > MAX_MOVER_NAME) {
        return {};
    }
    return name;
}

std::optional<XmlElement> plainMovementElement(const QString &line)
{
    static const QRegularExpression leaves{
        QStringLiteral(R"(^\S.*? leaves (?:north|south|east|west|up|down)(?:[ ,].*)?\.$)")};
    static const QRegularExpression arrives{QStringLiteral(
        R"(^\S.*? (?:has arrived|arrives) from (?:the (?:north|south|east|west)|above|below)(?:[ ,].*)?\.$)")};
    const QString text = line.trimmed();
    if (text.isEmpty() || text.size() > 120) {
        return std::nullopt;
    }
    // Speech is never a move: "Bob says 'I swim north.'"
    if (text.contains(QStringLiteral(" '")) || text.contains(QChar{'"'})) {
        return std::nullopt;
    }
    XmlElement element;
    if (leaves.match(text).hasMatch() || g_plainGoes.match(text).hasMatch()) {
        element.tag = XmlTagEnum::MOVE_OUT;
    } else if (arrives.match(text).hasMatch()) {
        element.tag = XmlTagEnum::MOVE_IN;
    } else {
        return std::nullopt;
    }
    element.name = std::string{to_string_view(element.tag)};
    element.text = text;
    completeMovementElement(element);
    if (element.children.empty() || element.direction.empty()) {
        return std::nullopt; // no name or no way could be read: not a line this knows
    }
    return element;
}

void completeMovementElement(XmlElement &element)
{
    if (element.tag == XmlTagEnum::MOVE_IN || element.tag == XmlTagEnum::MOVE_OUT) {
        // Whether MUME tagged the one the line is about: the first name in it opens the line.
        // A tagged mount further on ("... riding <character>a warg</character>.") is not them.
        const XmlElement *const tagged = firstName(element);
        const QString subject = tagged == nullptr ? QString{}
                                                  : withoutLeadingStar(plainTextOf(*tagged));
        const bool subjectTagged = !subject.isEmpty()
                                   && withoutLeadingStar(plainTextOf(element)).startsWith(subject);
        if (!subjectTagged) {
            const QString name = readMoverName(element);
            if (!name.isEmpty()) {
                XmlElement character;
                character.tag = XmlTagEnum::CHARACTER;
                character.name = std::string{to_string_view(XmlTagEnum::CHARACTER)};
                character.text = name;
                element.children.insert(element.children.begin(), std::move(character));
            }
        }
    }
    element.verb = readMoverVerb(element);
    // After the name, so that a name read out of the line is left out of the search too.
    element.direction = deriveMovementDirection(element);
}

// Lifted from MumeXmlParser::element(), which built this and then discarded the result.
// Shared rather than duplicated so that there is one answer to what MUME's attribute
// syntax means.
XmlAttributes parseXmlAttributes(const QString &tagBody)
{
    enum class NODISCARD StateEnum : uint8_t {
        /// still reading the tag name, as in <room
        ELEMENT,
        /// <room terrain
        ATTRIBUTE,
        /// <room terrain=
        EQUALS,
        /// <room terrain=field
        UNQUOTED_VALUE,
        /// <room terrain='field'
        SINGLE_QUOTED_VALUE,
        /// <room terrain="field"
        DOUBLE_QUOTED_VALUE
    };

    XmlAttributes attributes;

    std::ostringstream os;
    std::optional<std::string> key;
    StateEnum state = StateEnum::ELEMENT;

    const auto makeAttribute = [&key, &os, &attributes, &state]() {
        if (key.has_value()) {
            // REVISIT: Translate XML entities into text
            attributes.emplace_back(key.value(), os.str());
            key.reset();
        }
        os.str(std::string());
        state = StateEnum::ATTRIBUTE;
    };

    for (const QChar qc : tagBody) {
        if (qc.unicode() >= 256) {
            continue;
        }
        const char c = static_cast<char>(qc.unicode());

        switch (state) {
        case StateEnum::ELEMENT:
            if (mumetext::text::isAsciiSpace(c)) {
                state = StateEnum::ATTRIBUTE;
            }
            break;
        case StateEnum::ATTRIBUTE:
            if (mumetext::text::isAsciiSpace(c) || c == '/') {
                continue;
            } else if (c == '=') {
                key = os.str();
                os.str(std::string());
                state = StateEnum::EQUALS;
            } else {
                os << c;
            }
            break;
        case StateEnum::EQUALS:
            if (mumetext::text::isAsciiSpace(c)) {
                continue;
            } else if (c == '\'') {
                state = StateEnum::SINGLE_QUOTED_VALUE;
            } else if (c == '"') {
                state = StateEnum::DOUBLE_QUOTED_VALUE;
            } else {
                os << c;
                state = StateEnum::UNQUOTED_VALUE;
            }
            break;
        case StateEnum::UNQUOTED_VALUE:
            // Note: This format is not valid according to the W3C XML standard, but MUME
            // sends it anyway.
            if (mumetext::text::isAsciiSpace(c) || c == '/') {
                makeAttribute();
            } else {
                os << c;
            }
            break;
        case StateEnum::SINGLE_QUOTED_VALUE:
            if (c == '\'') {
                makeAttribute();
            } else {
                os << c;
            }
            break;
        case StateEnum::DOUBLE_QUOTED_VALUE:
            if (c == '"') {
                makeAttribute();
            } else {
                os << c;
            }
            break;
        }
    }
    if (key.has_value()) {
        makeAttribute();
    }
    return attributes;
}
