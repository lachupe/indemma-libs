// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 The MMapper Authors

#include "FrontendHostRoom.h"

#include "../map/ExitDirection.h"

namespace frontend_host {

mumeproto::HostRoom hostRoom(const RoomPosition &position, const std::optional<QJsonObject> &sync)
{
    mumeproto::HostRoom out;
    out.serverId = position.serverId;
    out.name = position.name;
    out.area = position.area;
    out.terrain = position.terrain;
    for (const ExitDirEnum dir : ALL_EXITS_NESWUD) {
        const RoomInfoExit &exit = position.exits[dir];
        mumeproto::HostExit &to = out.exits[dir];
        to.exists = exit.exists;
        to.hidden = exit.hidden;
        to.to.serverId = exit.to;
    }
    out.sync = sync;
    return out;
}

} // namespace frontend_host
