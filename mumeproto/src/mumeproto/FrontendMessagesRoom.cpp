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
using frontend_json::putCutShort;
using frontend_json::putNumber;
using frontend_json::putRoomRef;
using frontend_json::putText;
using frontend_json::roomRef;
using frontend_json::toGmcpJson;

namespace {

/// What the host's map says of riding into a room: true, false, or null where it does not say.
NODISCARD QJsonValue ridableValue(const mumeproto::MapRidableEnum ridable)
{
    switch (ridable) {
    case mumeproto::MapRidableEnum::RIDABLE:
        return true;
    case mumeproto::MapRidableEnum::NOT_RIDABLE:
        return false;
    case mumeproto::MapRidableEnum::UNDEFINED:
        break;
    }
    return QJsonValue::Null;
}

} // namespace

namespace frontend_messages {

GmcpMessage makeMapPosition(const mumeproto::HostRoom &room)
{
    QJsonObject obj;

    // Session-local handle; clients must not persist this.
    if (room.id.has_value()) {
        obj["id"] = static_cast<qint64>(room.id->asUint32());
    }
    putRoomRef(obj, room.ref());

    obj["name"] = room.name;
    obj["area"] = room.area;
    obj["terrain"] = mmqt::toQStringUtf8(to_string_view(room.terrain));

    // Whether a mount may go there, for this room and for the room each exit leads to: MUME
    // refuses the ride only once the move is made ("Oops! You cannot go there riding!"), and
    // a host with a map knows beforehand. Null where the map does not say. No door is named here.
    if (room.ridable.has_value()) {
        obj["ridable"] = ridableValue(*room.ridable);
    }
    QJsonObject exits;
    for (const ExitDirEnum dir : ALL_EXITS_NESWUD) {
        const mumeproto::HostExit &exit = room.exits[dir];
        if (!exit.exists) {
            continue;
        }
        QJsonObject to = roomRef(exit.to);
        if (exit.to.ridable.has_value()) {
            to["ridable"] = ridableValue(*exit.to.ridable);
        }
        if (exit.hidden) {
            to["hidden"] = true;
        }
        exits[QString(QLatin1Char(lowercaseDirection(dir)[0]))] = to;
    }
    obj["exits"] = exits;

    // The same as the XML export's, so that a frontend can find the room in its own export
    // even when it has no serverId and the export numbers its rooms differently.
    if (room.fingerprint.has_value()) {
        obj["fingerprint"] = *room.fingerprint;
    }

    if (room.grid.has_value()) {
        QJsonObject layout;
        layout["kind"] = QStringLiteral("mmapper-grid");
        layout["x"] = room.grid->x;
        layout["y"] = room.grid->y;
        layout["z"] = room.grid->z;
        obj["layout"] = layout;
    }

    if (room.sync.has_value()) {
        obj["sync"] = *room.sync;
    }

    return GmcpMessage{GmcpMessageTypeEnum::MMAPPER_MAP_POSITION, toGmcpJson(obj)};
}

GmcpMessage makeRoomContents(const RoomContentsSnapshot &contents,
                             const std::optional<mumeproto::HostRoom> &room)
{
    QJsonObject obj;
    if (room.has_value()) {
        putRoomRef(obj, room->ref());
    }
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
        if (!object.holds.empty()) {
            QJsonArray holds;
            for (const HeldItem &item : object.holds) {
                QJsonObject held;
                held["name"] = item.name;
                held["count"] = item.count;
                held["text"] = item.text;
                holds.append(held);
            }
            entry["holds"] = holds;
        }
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
    putCutShort(obj, event.complete);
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

GmcpMessage makeRoomEvent(const RoomEvent &event)
{
    QJsonObject obj;
    obj["kind"] = mmqt::toQStringUtf8(to_string_view(event.kind));
    obj["phase"] = mmqt::toQStringUtf8(to_string_view(event.phase));
    putText(obj, "actor", event.actor);
    putText(obj, "target", event.target);
    putText(obj, "detail", event.detail);
    obj["text"] = event.text;
    return GmcpMessage{GmcpMessageTypeEnum::MMAPPER_ROOM_EVENT, toGmcpJson(obj)};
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
