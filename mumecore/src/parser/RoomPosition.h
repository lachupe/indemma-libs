#pragma once
// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 The MMapper Authors

#include "../global/EnumIndexedArray.h"
#include "../global/macros.h"
#include "../map/CommandId.h"
#include "../map/ExitDirection.h"
#include "../map/mmapper2room.h"
#include "../map/roomid.h"

#include <QString>

/// One exit of the room as MUME's Room.Info lists it.
struct NODISCARD RoomInfoExit final
{
    bool exists = false;
    /// MUME flags it "hidden": the player found it, but it is not on the obvious exits.
    bool hidden = false;
    /// MUME's id of the room it leads to, where Room.Info says.
    ServerRoomId to = INVALID_SERVER_ROOMID;
};
using RoomInfoExits = EnumIndexedArray<RoomInfoExit, ExitDirEnum, NUM_EXITS>;

/// Where MUME says the player is, at the end of a room display: MUME's own room id and what
/// Room.Info and the room display gave. MMapper.Map.Position publishes it as it is; nothing in
/// it comes from a map.
struct NODISCARD RoomPosition final
{
    ServerRoomId serverId = INVALID_SERVER_ROOMID;
    QString name;
    QString area;
    RoomTerrainEnum terrain = RoomTerrainEnum::UNDEFINED;
    RoomInfoExits exits{};
    /// The room's description, where the display showed one (descriptionShown).
    QString description;
    bool descriptionShown = false;
    /// How the player came here (Event.Moved): a direction, LOOK for no movement, UNKNOWN or
    /// NONE for a move without one.
    CommandEnum moved = CommandEnum::LOOK;
    /// The player could see the room: a name that is not the dark or fog line, a room not dark,
    /// no heavy fog. MUME's missing id then means a room without a number (mumesync).
    bool canSee = true;
    // Only the position sync (FrontendSync) reads description, moved and canSee; the package
    // MMapper.Map.Position publishes them through its `sync` field alone.
};
