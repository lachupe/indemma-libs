// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 The MMapper Authors
#pragma once

// The JSON helpers every frontend message builder shares (ARCH.29): one place for how a package's payload is
// written, so that the FrontendMessages*.cpp, TradeMessages.cpp and FrontendReplayCache.cpp carry no copies. How a
// package names a room (roomRef(), putRoomRef()) reads the host's room (mumeproto/Host.h).

#include "global/TextUtils.h"
#include "global/macros.h"
#include "mumeproto/GmcpMessage.h"
#include "mumeproto/Host.h"

#include <cstdint>
#include <optional>

#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonValue>
#include <QString>

namespace frontend_json {

/// A payload as the compact JSON text MMapper writes on the wire.
NODISCARD inline GmcpJson toGmcpJson(const QJsonDocument &doc)
{
    return GmcpJson{mmqt::toStdStringUtf8(doc.toJson(QJsonDocument::Compact))};
}

NODISCARD inline GmcpJson toGmcpJson(const QJsonObject &obj)
{
    return toGmcpJson(QJsonDocument{obj});
}

/// `key` is written only when the value is there ("quiet on the wire").
inline void putNumber(QJsonObject &obj, const char *const key, const std::optional<int64_t> &value)
{
    if (value.has_value()) {
        obj[key] = static_cast<qint64>(*value);
    }
}

/// `key` is written only when the text is not empty.
inline void putText(QJsonObject &obj, const char *const key, const QString &value)
{
    if (!value.isEmpty()) {
        obj[key] = value;
    }
}

inline void putCutShort(QJsonObject &obj, const bool complete)
{
    if (!complete) {
        obj["complete"] = false;
    }
}

NODISCARD inline bool isCutShort(const QJsonObject &obj)
{
    return obj.value("complete") == QJsonValue{false};
}

/// The text, or JSON null where it is empty: a key that is always there, with nothing known of it.
NODISCARD inline QJsonValue orNull(const QString &text)
{
    return text.isEmpty() ? QJsonValue{QJsonValue::Null} : QJsonValue{text};
}

/// The flag, or JSON null where it is not known.
NODISCARD inline QJsonValue maybeBool(const std::optional<bool> &value)
{
    return value.has_value() ? QJsonValue{*value} : QJsonValue{QJsonValue::Null};
}

/// How every package names a room (ARCH.12): MUME's own id where the game supplied one, and MMapper's id in its map
/// file where the host has a map (the GUI) -- each omitted rather than zeroed, so that a client can tell "unknown"
/// from a legitimate id. The session-local `id` is deliberately not part of it, nor is riding, which
/// MMapper.Map.Position adds where it carries it.
///
/// Where the object goes is each package's own: its top level for MMapper.Map.Position and MMapper.Room.Contents
/// (putRoomRef()), `room` for MMapper.Weather.Ground, and an exit's entry for the room it leads to.
/// MMapper.Room.Door and MMapper.Room.Look carry a bare `room` number of the parser.
NODISCARD inline QJsonObject roomRef(const mumeproto::HostRoomRef &room)
{
    QJsonObject ref;
    if (room.externalId.has_value()) {
        ref["externalId"] = static_cast<qint64>(room.externalId->asUint32());
    }
    if (room.serverId != INVALID_SERVER_ROOMID) {
        ref["serverId"] = static_cast<qint64>(room.serverId.asUint32());
    }
    return ref;
}

/// roomRef(room)'s keys written into `obj`.
inline void putRoomRef(QJsonObject &obj, const mumeproto::HostRoomRef &room)
{
    const QJsonObject ref = roomRef(room);
    for (auto it = ref.begin(); it != ref.end(); ++it) {
        obj.insert(it.key(), it.value());
    }
}

} // namespace frontend_json
