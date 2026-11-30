// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 The MMapper Authors
#pragma once

// The JSON helpers every frontend message builder shares (ARCH.29). Those both builds share are mumeproto's
// (mumeproto/FrontendJson.h); how a package names a room is this build's own.

#include "../global/TextUtils.h"
#include "../global/macros.h"
#include "../map/roomid.h"
#include "mumeproto/FrontendJson.h"
#include "mumeproto/GmcpMessage.h"

#include <cstdint>
#include <optional>

#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonValue>
#include <QString>

namespace frontend_json {

/// How every package names a room: MUME's own id, where the game supplied one -- omitted rather
/// than zeroed, so that a client can tell "unknown" from a legitimate id. MMapper keeps no map,
/// so there is no other id.
///
/// Where the object goes is each package's own: its top level for MMapper.Map.Position and
/// MMapper.Room.Contents (putRoomRef()), `room` for MMapper.Weather.Ground. MMapper.Room.Door and
/// MMapper.Room.Look carry a bare `room` number of the parser.
NODISCARD inline QJsonObject roomRef(const ServerRoomId serverId)
{
    QJsonObject ref;
    if (serverId != INVALID_SERVER_ROOMID) {
        ref["serverId"] = static_cast<qint64>(serverId.asUint32());
    }
    return ref;
}

/// roomRef(serverId)'s keys written into `obj`.
inline void putRoomRef(QJsonObject &obj, const ServerRoomId serverId)
{
    const QJsonObject ref = roomRef(serverId);
    for (auto it = ref.begin(); it != ref.end(); ++it) {
        obj.insert(it.key(), it.value());
    }
}

} // namespace frontend_json
