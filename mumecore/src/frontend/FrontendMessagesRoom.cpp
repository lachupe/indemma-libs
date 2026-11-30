// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 The MMapper Authors

#include "../global/TextUtils.h"
#include "../global/parserutils.h"
#include "../map/ExitDirection.h"
#include "../map/mmapper2room.h"
#include "../map/roomid.h"
#include "FrontendJson.h"
#include "FrontendMessages.h"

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

namespace frontend_messages {

GmcpMessage makeMapPosition(const RoomPosition &position, const std::optional<QJsonObject> &sync)
{
    QJsonObject obj;
    putRoomRef(obj, position.serverId);
    obj["name"] = position.name;
    obj["area"] = position.area;
    obj["terrain"] = mmqt::toQStringUtf8(to_string_view(position.terrain));

    QJsonObject exits;
    for (const ExitDirEnum dir : ALL_EXITS_NESWUD) {
        const RoomInfoExit &exit = position.exits[dir];
        if (!exit.exists) {
            continue;
        }
        QJsonObject to = roomRef(exit.to);
        if (exit.hidden) {
            to["hidden"] = true;
        }
        exits[QString(QLatin1Char(lowercaseDirection(dir)[0]))] = to;
    }
    obj["exits"] = exits;
    if (sync.has_value()) {
        obj["sync"] = *sync;
    }

    return GmcpMessage{GmcpMessageTypeEnum::MMAPPER_MAP_POSITION, toGmcpJson(obj)};
}

GmcpMessage makeRoomContents(const RoomContentsSnapshot &contents, const ServerRoomId room)
{
    QJsonObject obj;
    putRoomRef(obj, room);
    if (!contents.snapshotId.isEmpty()) {
        obj["snapshotId"] = contents.snapshotId;
        obj["roomKey"] = contents.roomKey;
    }
    obj["seen"] = contents.seen;
    obj["entered"] = contents.entered;

    QJsonArray objects;
    for (const RoomObject &object : contents.objects) {
        QJsonObject entry;
        entry["index"] = object.index;
        if (!contents.snapshotId.isEmpty()) {
            entry["handle"] = contents.snapshotId + QLatin1Char(':')
                              + QString::number(object.index);
            entry["selector"] = QJsonValue::Null;
            entry["targetEvidence"] = QStringLiteral("display-order-unverified");
        }
        entry["line"] = object.line;
        entry["name"] = orNull(object.name);
        entry["count"] = object.count;
        entry["container"] = object.container;
        entry["keyword"] = orNull(object.keyword);
        entry["target"] = orNull(object.target);
        QJsonObject state;
        state["open"] = maybeBool(object.state.open);
        state["locked"] = maybeBool(object.state.locked);
        state["pickproof"] = maybeBool(object.state.pickproof);
        state["empty"] = maybeBool(object.state.empty);
        state["known"] = static_cast<qint64>(object.state.known);
        entry["state"] = state;
        objects.append(entry);
    }
    obj["objects"] = objects;
    return GmcpMessage{GmcpMessageTypeEnum::MMAPPER_ROOM_CONTENTS, toGmcpJson(obj)};
}

GmcpMessage makeContainerEvent(const ContainerEvent &event)
{
    QJsonObject obj;
    obj["target"] = event.command.target;
    obj["action"] = mmqt::toQStringUtf8(to_string_view(event.command.action));
    obj["result"] = mmqt::toQStringUtf8(to_string_view(event.result));
    if (!event.items.empty()) {
        QJsonArray items;
        for (const ContainerItem &item : event.items) {
            QJsonObject entry;
            entry["name"] = item.name;
            entry["count"] = item.count;
            entry["text"] = item.text;
            items.append(entry);
        }
        obj["items"] = items;
    }
    if (event.index >= 0) {
        obj["index"] = event.index;
    }
    obj["text"] = event.text;
    return GmcpMessage{GmcpMessageTypeEnum::MMAPPER_ROOM_CONTAINER, toGmcpJson(obj)};
}

GmcpMessage makeCommGroup(const CommGroup &group)
{
    QJsonObject obj;
    obj["speaker"] = group.speaker;
    obj["text"] = group.text;
    obj["line"] = group.line;
    return GmcpMessage{GmcpMessageTypeEnum::MMAPPER_COMM_GROUP, toGmcpJson(obj)};
}

GmcpMessage makeRoomSocial(const RoomSocial &social)
{
    QJsonObject obj;
    obj["actor"] = social.actor;
    obj["social"] = social.social;
    putText(obj, "target", social.target);
    obj["form"] = social.form;
    obj["text"] = social.text;
    return GmcpMessage{GmcpMessageTypeEnum::MMAPPER_ROOM_SOCIAL, toGmcpJson(obj)};
}

GmcpMessage makeRoomHandRaised(const HandRaised &hand)
{
    QJsonObject obj;
    obj["name"] = hand.name;
    obj["keyword"] = hand.keyword;
    obj["text"] = hand.text;
    return GmcpMessage{GmcpMessageTypeEnum::MMAPPER_ROOM_HAND_RAISED, toGmcpJson(obj)};
}

GmcpMessage makeRoomDoor(const RoomDoors &doors)
{
    QJsonArray rows;
    for (const RoomDoor &door : doors.doors) {
        QJsonObject row;
        putText(row, "dir", door.dir);
        putText(row, "name", door.name);
        row["state"] = mmqt::toQStringUtf8(to_string_view(door.state));
        row["since"] = static_cast<qint64>(door.since);
        putText(row, "by", door.by);
        rows.append(row);
    }
    QJsonObject obj;
    putNumber(obj, "room", doors.room);
    obj["doors"] = rows;
    return GmcpMessage{GmcpMessageTypeEnum::MMAPPER_ROOM_DOOR, toGmcpJson(obj)};
}

GmcpMessage makeRoomLook(const ExitLook &look)
{
    QJsonObject obj;
    putNumber(obj, "room", look.room);
    obj["dir"] = look.dir;
    obj["command"] = look.command;
    obj["kind"] = mmqt::toQStringUtf8(to_string_view(look.kind));
    obj["text"] = look.text;
    obj["lines"] = QJsonArray::fromStringList(look.lines);
    if (!look.door.isEmpty()) {
        QJsonObject door;
        door["name"] = look.door;
        putText(door, "state", look.doorState);
        obj["door"] = door;
    }
    obj["uncertain"] = look.uncertain;
    obj["reasons"] = QJsonArray::fromStringList(look.reasons);
    obj["dropped"] = QJsonArray::fromStringList(look.dropped);
    obj["raw"] = QJsonArray::fromStringList(look.raw);
    return GmcpMessage{GmcpMessageTypeEnum::MMAPPER_ROOM_LOOK, toGmcpJson(obj)};
}

} // namespace frontend_messages
