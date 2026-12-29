// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 The MMapper Authors

#include "global/TextUtils.h"
#include "global/parserutils.h"
#include "map/ExitDirection.h"
#include "map/mmapper2room.h"
#include "map/roomid.h"
#include "mumeproto/FrontendJson.h"
#include "mumeproto/FrontendMessages.h"

#include <algorithm>
#include <array>
#include <optional>

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMetaEnum>

using frontend_json::maybeBool;
using frontend_json::orNull;
using frontend_json::putNumber;
using frontend_json::putRoomRef;
using frontend_json::putText;
using frontend_json::roomRef;
using frontend_json::toGmcpJson;

namespace {

NODISCARD QJsonValue idOrNull(const QString &id)
{
    return id.isEmpty() ? QJsonValue{QJsonValue::Null} : QJsonValue{id};
}

/// What this MMapper sends of the packages (and package fields) a client may stop parsing MUME
/// text for, named without the "MMapper." prefix; a field is "Package.field". Session.State's
/// `packages`. A later slice adds its name here and nowhere else.
const std::array<const char *, 11> g_sentPackages{
    "Account.Reply.prompt",
    "Char.Affects",
    "Char.Consider",
    "Char.Needs",
    "Char.Refused",
    "Char.Track",
    "Char.Whois",
    "Comm.Group",
    "Question.State",
    "Room.Social",
    "Xml.Element.verb",
};

void putXmlSpans(QJsonObject &obj, const std::vector<XmlSpan> &spans)
{
    QJsonArray places;
    for (const XmlSpan &span : spans) {
        if (span.empty()) {
            continue;
        }
        QJsonObject place;
        place["tag"] = mmqt::toQStringUtf8(span.name);
        place["id"] = static_cast<qint64>(span.element);
        if (span.parent > 0) {
            place["parent"] = static_cast<qint64>(span.parent);
        }
        place["start"] = static_cast<qint64>(span.start);
        place["end"] = static_cast<qint64>(span.end);
        if (span.continued) {
            place["continued"] = true;
        }
        if (span.open) {
            place["open"] = true;
        }
        if (span.truncated) {
            place["truncated"] = true;
        }
        places.append(place);
    }
    if (!places.isEmpty()) {
        obj["xml"] = places;
    }
}

NODISCARD QJsonObject terminalOutput(const SendToUserSourceEnum source,
                                     const QString &text,
                                     const bool goAhead)
{
    QJsonObject obj;
    obj["text"] = text;
    obj["format"] = QStringLiteral("ansi");
    obj["encoding"] = QStringLiteral("utf-8");
    obj["source"] = mmqt::toQStringUtf8(frontend_messages::toProtocolString(source));
    obj["goAhead"] = goAhead;
    return obj;
}

} // namespace

namespace frontend_messages {

std::string_view toProtocolString(const SendToUserSourceEnum source)
{
    switch (source) {
    case SendToUserSourceEnum::FromMud:
        return "mud";
    case SendToUserSourceEnum::DuplicatePrompt:
        return "duplicate-prompt";
    case SendToUserSourceEnum::SimulatedPrompt:
        return "simulated-prompt";
    case SendToUserSourceEnum::SimulatedOutput:
        return "simulated-output";
    case SendToUserSourceEnum::FromMMapper:
        return "mmapper";
    case SendToUserSourceEnum::NoLongerPrompted:
        return "no-longer-prompted";
    }
    return "unknown";
}

bool applyTerminalFilter(const GmcpMessage &msg, TerminalFilter &filter)
{
    const auto &optJson = msg.getJson();
    const QJsonDocument doc = optJson.has_value() ? QJsonDocument::fromJson(optJson->toQByteArray())
                                                  : QJsonDocument{};
    if (!doc.isObject()) {
        return false;
    }
    const QJsonObject obj = doc.object();
    TerminalFilter result = filter;
    if (const QJsonValue value = obj.value("roomDescriptions"); !value.isUndefined()) {
        if (!value.isBool()) {
            return false;
        }
        result.roomDescriptions = value.toBool();
    }
    if (const QJsonValue value = obj.value("stat"); !value.isUndefined()) {
        if (!value.isBool()) {
            return false;
        }
        result.stat = value.toBool();
    }
    filter = result;
    return true;
}

GmcpMessage makeTerminalFilter(const TerminalFilter &filter)
{
    QJsonObject obj;
    obj["roomDescriptions"] = filter.roomDescriptions;
    obj["stat"] = filter.stat;
    return GmcpMessage{GmcpMessageTypeEnum::MMAPPER_TERMINAL_FILTER, toGmcpJson(obj)};
}

std::string_view toProtocolString(const TerminalHiddenEnum kind)
{
    switch (kind) {
    case TerminalHiddenEnum::ROOM_DESCRIPTION:
        return "room.description";
    case TerminalHiddenEnum::CHAR_LEVEL:
        return "char.level";
    case TerminalHiddenEnum::CHAR_ABILITIES:
        return "char.abilities";
    }
    return "unknown";
}

GmcpMessage makeTerminalHidden(const TerminalHidden &hidden)
{
    QJsonObject obj;
    obj["kind"] = mmqt::toQStringUtf8(toProtocolString(hidden.kind));
    obj["text"] = hidden.text;
    if (hidden.roomId.has_value()) {
        obj["roomId"] = static_cast<qint64>(*hidden.roomId);
    }
    return GmcpMessage{GmcpMessageTypeEnum::MMAPPER_TERMINAL_HIDDEN, toGmcpJson(obj)};
}

bool wantsTerminalHidden(const TerminalHidden &hidden, const TerminalFilter &filter)
{
    return hidden.kind != TerminalHiddenEnum::ROOM_DESCRIPTION || filter.roomDescriptions;
}

std::optional<GmcpMessage> makeTerminalOutput(const TerminalOutput &out,
                                              const TerminalFilter &filter)
{
    if (filter.stat && out.stat) {
        return std::nullopt;
    }
    if (!filter.roomDescriptions || out.roomDescription.empty()) {
        return makeTerminalOutput(out);
    }
    QString rest;
    RemovedRanges spared;
    qsizetype at = 0;
    for (const TerminalSpan &span : out.roomDescription) {
        // Cut to the text, and to what is left of it: the parts are the parser's, in order.
        const qsizetype size = out.text.size();
        const qsizetype start = std::clamp<qsizetype>(span.start, at, size);
        const qsizetype end = std::clamp<qsizetype>(span.start + span.length, start, size);
        rest += out.text.mid(at, start - at);
        spared.remove(start, end - start);
        at = end;
    }
    rest += out.text.mid(at);
    // The description filled the chunk: what is left is its line end, and perhaps colour.
    QString plain = rest;
    ParserUtils::removeAnsiMarksInPlace(plain);
    if (plain.trimmed().isEmpty()) {
        return std::nullopt;
    }
    TerminalOutput left;
    left.source = out.source;
    left.text = rest;
    left.goAhead = out.goAhead;
    left.xml = out.xml;
    spared.applyTo(left.xml);
    return makeTerminalOutput(left);
}

GmcpMessage makeTerminalOutput(const TerminalOutput &out)
{
    QJsonObject obj = terminalOutput(out.source, out.text, out.goAhead);
    putXmlSpans(obj, plainXmlSpans(out.xml, out.text));
    return GmcpMessage{GmcpMessageTypeEnum::MMAPPER_TERMINAL_OUTPUT, toGmcpJson(obj)};
}

GmcpMessage makeTerminalOutput(const SendToUserSourceEnum source,
                               const QString &text,
                               const bool goAhead)
{
    return GmcpMessage{GmcpMessageTypeEnum::MMAPPER_TERMINAL_OUTPUT,
                       toGmcpJson(terminalOutput(source, text, goAhead))};
}

GmcpMessage makeSessionState(const bool upstreamConnected,
                             const std::optional<mumeproto::MapIdentity> &map,
                             const bool echo,
                             const bool driving,
                             const GameStateEnum game,
                             const QString &viewer,
                             const LoginPrompt &login,
                             const QString &rememberedAccount,
                             const QString &rememberUnavailable)
{
    QJsonObject obj;
    obj["itemCommands"] = 8;
    obj["trade"] = 1;
    obj["commandState"] = 1;
    obj["quiet"] = 5;
    obj["hidden"] = 2;
    obj["log"] = 1;
    QJsonArray packages;
    for (const char *name : g_sentPackages) {
        packages.append(QString::fromLatin1(name));
    }
    obj["packages"] = packages;
    obj["viewer"] = viewer;
    obj["upstream"] = upstreamConnected ? QStringLiteral("connected")
                                        : QStringLiteral("disconnected");
    // The loaded map, where the host has one (the GUI).
    if (map.has_value()) {
        obj["mapLoaded"] = map->rooms != 0;
        obj["mapName"] = map->name;
        obj["mapRooms"] = map->rooms;
        obj["mapGeneration"] = map->generation;
    }
    obj["echo"] = echo;
    obj["role"] = driving ? QStringLiteral("driving") : QStringLiteral("observing");
    // Only in the game while MUME is there at all.
    obj["game"] = mmqt::toQStringUtf8(
        gameStateName(upstreamConnected ? game : GameStateEnum::UNKNOWN));
    // Only while MUME waits at a login prompt; a frontend that finds none asks nothing.
    if (upstreamConnected && login.kind != LoginPromptKindEnum::NONE) {
        QJsonObject prompt;
        prompt["kind"] = mmqt::toQStringUtf8(loginPromptKindName(login.kind));
        prompt["text"] = login.text;
        prompt["serial"] = login.serial;
        if (!login.refusedReason.isEmpty()) {
            QJsonObject refused;
            refused["reason"] = login.refusedReason;
            refused["text"] = login.refusedText;
            prompt["refused"] = refused;
        }
        obj["login"] = prompt;
    }
    // The account MMapper logs in to by itself, never its pass phrase; null for none.
    obj["rememberedAccount"] = rememberedAccount.isEmpty() ? QJsonValue{QJsonValue::Null}
                                                           : QJsonValue{rememberedAccount};
    if (!rememberUnavailable.isEmpty()) {
        obj["rememberUnavailable"] = rememberUnavailable;
    }
    return GmcpMessage{GmcpMessageTypeEnum::MMAPPER_SESSION_STATE, toGmcpJson(obj)};
}

GmcpMessage makeError(const QString &code, const QString &message)
{
    QJsonObject obj;
    obj["code"] = code;
    obj["message"] = message;
    return GmcpMessage{GmcpMessageTypeEnum::MMAPPER_SESSION_ERROR, toGmcpJson(obj)};
}

GmcpMessage makeLogLine(const int64_t seq,
                        const QString &text,
                        const QString &plain,
                        const int priority,
                        const QString &route,
                        const QStringList &tags,
                        const QString &about,
                        const QString &ruleId,
                        const QString &watch,
                        const std::vector<XmlSpan> &xml)
{
    QJsonObject obj;
    obj["seq"] = static_cast<qint64>(seq);
    obj["text"] = text;
    obj["plain"] = plain;
    obj["priority"] = priority;
    obj["route"] = route;
    obj["tags"] = QJsonArray::fromStringList(tags);
    obj["about"] = about;
    obj["rule"] = idOrNull(ruleId);
    if (!watch.isEmpty()) {
        obj["watch"] = watch;
    }
    putXmlSpans(obj, xml);
    return GmcpMessage{GmcpMessageTypeEnum::MMAPPER_LOG_LINE, toGmcpJson(obj)};
}

GmcpMessage makeLogRules(const QJsonObject &rules)
{
    return GmcpMessage{GmcpMessageTypeEnum::MMAPPER_LOG_RULES, toGmcpJson(rules)};
}

GmcpMessage makeLogRuleSaved(const QString &requestId,
                             const bool ok,
                             const QString &id,
                             const QString &error,
                             const QString &message,
                             const std::optional<int> samplePriority)
{
    QJsonObject obj;
    obj["requestId"] = requestId;
    obj["ok"] = ok;
    obj["id"] = idOrNull(id);
    if (!ok) {
        obj["error"] = error;
        obj["message"] = message;
    }
    if (samplePriority.has_value()) {
        obj["samplePriority"] = *samplePriority;
    }
    return GmcpMessage{GmcpMessageTypeEnum::MMAPPER_LOG_RULE_SAVED, toGmcpJson(obj)};
}

GmcpMessage makeLogExplained(const QString &text,
                             const QString &templateText,
                             const QStringList &tags,
                             const QStringList &names,
                             const int priority,
                             const QString &route,
                             const QString &ruleId)
{
    QJsonObject obj;
    obj["text"] = text;
    obj["template"] = templateText;
    obj["tags"] = QJsonArray::fromStringList(tags);
    obj["names"] = QJsonArray::fromStringList(names);
    obj["priority"] = priority;
    obj["route"] = route;
    obj["rule"] = idOrNull(ruleId);
    return GmcpMessage{GmcpMessageTypeEnum::MMAPPER_LOG_EXPLAINED, toGmcpJson(obj)};
}

} // namespace frontend_messages
