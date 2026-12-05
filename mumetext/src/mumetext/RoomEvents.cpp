// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 The MMapper Authors

#include "RoomEvents.h"

#include "CombatLines.h"
#include "LineText.h"

#include <QRegularExpression>

namespace {

#define DIR "north|south|east|west|up|down"

struct NODISCARD RoomEventLine final
{
    QRegularExpression pattern;
    RoomEventKindEnum kind;
    RoomEventPhaseEnum phase;
    const char *detail = "";
};

#define ROOM_EVENT(re, kind, phase, detail) \
    {QRegularExpression{QStringLiteral(re)}, \
     RoomEventKindEnum::kind, \
     RoomEventPhaseEnum::phase, \
     detail}

const RoomEventLine g_lines[] = {
    ROOM_EVENT(R"(^A magic mushroom suddenly appears\.$)", CREATE, MUSHROOM, "magic mushroom"),
    ROOM_EVENT(R"(^(?<a>[^,]+?) magically creates a mushroom\.$)",
               CREATE,
               MUSHROOM,
               "magic mushroom"),
    ROOM_EVENT(R"(^A shimmering portal appears, giving hints about the other side of it\.$)",
               TRAVEL,
               PORTAL_OPEN,
               ""),
    ROOM_EVENT(
        R"(^A shimmering wall of colou?rs has appeared floating above the ground, giving only hints to the other side of it\.$)",
        TRAVEL,
        PORTAL_OPEN,
        ""),
    ROOM_EVENT(R"(^There is a portal (?:(?<d>)" DIR R"()|here)(?:, leading to '(?<k>[^']+)')?\.$)",
               TRAVEL,
               PORTAL,
               ""),
    ROOM_EVENT(R"(^You sense a portal leading here(?: from '(?<k>[^']+)')?\.$)",
               TRAVEL,
               PORTAL_SENSE,
               ""),
    ROOM_EVENT(R"(^(?<a>[^,]+?) slowly fades out of existence\.$)", TRAVEL, DEPART, "fade"),
    ROOM_EVENT(R"(^(?<a>[^,]+?) slowly fades into existence\.$)", TRAVEL, ARRIVE, "fade"),
    ROOM_EVENT(R"(^(?<a>[^,]+?) suddenly disappears\.$)", TRAVEL, DEPART, "sudden"),
    ROOM_EVENT(R"(^(?<a>[^,]+?) suddenly appears\.$)", TRAVEL, ARRIVE, "sudden"),
    ROOM_EVENT(R"(^(?<a>.+?) has summoned (?<t>you)!$)", TRAVEL, SUMMONED, ""),
    ROOM_EVENT(R"(^(?<a>.+?) has transferred (?<t>you)[!.]$)", TRAVEL, TRANSFERRED, ""),
    ROOM_EVENT(R"(^Your vision is troubled and you feel disoriented\.$)", TRAVEL, RECALLED, ""),
    ROOM_EVENT(R"(^(?<a>.+?) leaves (?<d>)" DIR R"() sneaking\.$)", STEALTH, SNEAK_MOVE, ""),
    ROOM_EVENT(
        R"(^(?<a>.+?) has arrived from (?:the )?(?<d>north|south|east|west|above|below) sneaking\.$)",
        STEALTH,
        SNEAK_ARRIVE,
        ""),
    ROOM_EVENT(R"(^(?<a>.+?) leaves (?:his|her|its) hiding place\.$)", STEALTH, HIDE_LEAVE, ""),
    ROOM_EVENT(R"(^(?<a>You) leave your hiding place\.$)", STEALTH, HIDE_LEAVE, ""),
    ROOM_EVENT(R"(^(?<a>Your) icy ring feels thinner than before\.$)", WARD, THINNER, "icy ring"),
    ROOM_EVENT(R"(^(?:(?<a>Your)|(?<b>.+?)'s?) icy ring shatters\.$)", WARD, SHATTER, "icy ring"),
};

#undef ROOM_EVENT
#undef DIR

NODISCARD QString direction(const QString &word)
{
    if (word == QStringLiteral("above")) {
        return QStringLiteral("up");
    }
    if (word == QStringLiteral("below")) {
        return QStringLiteral("down");
    }
    return word;
}

} // namespace

std::optional<RoomEvent> parseRoomEventLine(const QString &raw)
{
    const QString line = line_text::trimmedWithoutTwiddlers(raw);
    if (line.isEmpty()) {
        return std::nullopt;
    }
    for (const RoomEventLine &entry : g_lines) {
        const QRegularExpressionMatch m = entry.pattern.match(line);
        if (!m.hasMatch()) {
            continue;
        }
        RoomEvent event;
        event.kind = entry.kind;
        event.phase = entry.phase;
        event.text = line;
        QString actor = m.captured(u"a");
        if (actor.isEmpty()) {
            actor = m.captured(u"b");
        }
        event.actor = actor.isEmpty() ? QString{} : combatName(actor);
        event.target = m.captured(u"t").isEmpty() ? m.captured(u"k") : combatName(m.captured(u"t"));
        const QString said = m.captured(u"d");
        event.detail = said.isEmpty() ? QString::fromLatin1(entry.detail) : direction(said);
        return event;
    }
    return std::nullopt;
}

QString createdObjectLine(const RoomEvent &event)
{
    if (event.kind == RoomEventKindEnum::CREATE && event.phase == RoomEventPhaseEnum::MUSHROOM) {
        return QStringLiteral("A magic mushroom lies here.");
    }
    return QString{};
}

std::string_view to_string_view(const RoomEventKindEnum kind)
{
    switch (kind) {
    case RoomEventKindEnum::TRAVEL:
        return "travel";
    case RoomEventKindEnum::CREATE:
        return "create";
    case RoomEventKindEnum::STEALTH:
        return "stealth";
    case RoomEventKindEnum::WARD:
        return "ward";
    }
    return "unknown";
}

std::string_view to_string_view(const RoomEventPhaseEnum phase)
{
    switch (phase) {
    case RoomEventPhaseEnum::PORTAL_OPEN:
        return "portal-open";
    case RoomEventPhaseEnum::PORTAL:
        return "portal";
    case RoomEventPhaseEnum::PORTAL_SENSE:
        return "portal-sense";
    case RoomEventPhaseEnum::DEPART:
        return "depart";
    case RoomEventPhaseEnum::ARRIVE:
        return "arrive";
    case RoomEventPhaseEnum::SUMMONED:
        return "summoned";
    case RoomEventPhaseEnum::TRANSFERRED:
        return "transferred";
    case RoomEventPhaseEnum::RECALLED:
        return "recalled";
    case RoomEventPhaseEnum::MUSHROOM:
        return "mushroom";
    case RoomEventPhaseEnum::SNEAK_MOVE:
        return "sneak-move";
    case RoomEventPhaseEnum::SNEAK_ARRIVE:
        return "sneak-arrive";
    case RoomEventPhaseEnum::HIDE_LEAVE:
        return "hide-leave";
    case RoomEventPhaseEnum::THINNER:
        return "thinner";
    case RoomEventPhaseEnum::SHATTER:
        return "shatter";
    }
    return "unknown";
}
