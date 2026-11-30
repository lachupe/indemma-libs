#pragma once
// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 The MMapper Authors

// What mumeproto asks of the MMapper build it runs in (FEAT.423 step 5c, docs/mumeproto-design.md,
// "Proposal" 3): the room the player stands in and the map that is loaded. The GUI answers from its
// map (every field); the core has no map, and answers with what MUME said, plus its position sync.

#include "global/EnumIndexedArray.h"
#include "global/macros.h"
#include "map/ExitDirection.h"
#include "map/mmapper2room.h"
#include "map/roomid.h"

#include <cstdint>
#include <optional>

#include <QJsonObject>
#include <QString>

namespace mumeproto {

/// What the host's map says of riding into a room. A host without a map has none of these: the
/// field is then left out of the packages, not sent as null.
enum class NODISCARD MapRidableEnum : uint8_t {
    /// The map does not say (null on the wire).
    UNDEFINED,
    RIDABLE,
    NOT_RIDABLE
};

/// A room as packages name it (ARCH.12): MUME's id where the game gave one, and the host map's own id
/// and riding where the host has a map. Each is left out when not known, never zeroed.
struct NODISCARD HostRoomRef final
{
    /// MUME's own id (GMCP Room.Info), INVALID_SERVER_ROOMID where MUME gave none.
    ServerRoomId serverId = INVALID_SERVER_ROOMID;
    /// The room's id in the host's map file. GUI only.
    std::optional<ExternalRoomId> externalId;
    /// What the host's map says of riding into it. GUI only.
    std::optional<MapRidableEnum> ridable;

    NODISCARD bool isEmpty() const
    {
        return serverId == INVALID_SERVER_ROOMID && !externalId.has_value() && !ridable.has_value();
    }
};

/// One exit of the room.
struct NODISCARD HostExit final
{
    /// The room has an exit this way: MUME listed it (core), or the map has it (GUI).
    bool exists = false;
    /// A hidden exit (MUME's GMCP flag "hidden"; the GUI's map keeps it as the door flag HIDDEN).
    bool hidden = false;
    /// The room it leads to, as far as the host knows it; empty where it does not. An exit to
    /// several rooms of the GUI's map names the one with the lowest externalId, as the fingerprint
    /// does.
    HostRoomRef to;
};
using HostExits = EnumIndexedArray<HostExit, ExitDirEnum, NUM_EXITS>;

/// A room's place on MMapper's own grid (the GUI's map). One arrangement of the graph, not its
/// geometry.
struct NODISCARD HostGridPosition final
{
    int x = 0;
    int y = 0;
    int z = 0;
};

/// The room the player stands in, as MMapper.Map.Position and the packages that name a room send it.
///
/// Always filled, by both builds: serverId (INVALID where MUME gave none), name, area, terrain and
/// exits. Filled where the host has a map (the GUI): id, externalId, ridable, fingerprint and grid.
/// Filled where the host runs the position sync (the core, once the game gave it a map): sync.
struct NODISCARD HostRoom final
{
    ServerRoomId serverId = INVALID_SERVER_ROOMID;
    QString name;
    QString area;
    RoomTerrainEnum terrain = RoomTerrainEnum::UNDEFINED;
    HostExits exits{};

    /// The map's session-local handle: it changes when the map is loaded again.
    std::optional<RoomId> id;
    std::optional<ExternalRoomId> externalId;
    std::optional<MapRidableEnum> ridable;
    /// The room's fingerprint (the GUI's map/RoomFingerprint.h).
    std::optional<QString> fingerprint;
    std::optional<HostGridPosition> grid;

    /// The core's position sync (mumecore frontend/FrontendSync.h), where it runs.
    std::optional<QJsonObject> sync;

    /// The room's own reference: serverId, externalId and ridable.
    NODISCARD HostRoomRef ref() const { return HostRoomRef{serverId, externalId, ridable}; }
};

/// The map the host has loaded, as MMapper.Session.State names it. Only the GUI has one.
struct NODISCARD MapIdentity final
{
    /// The map file's name without its directory, or empty for a map never loaded or saved.
    QString name;
    /// How many rooms it has.
    qint64 rooms = 0;
    /// 0 when the map was loaded (or a new one started), and one more for each change since.
    qint64 generation = 0;
};

/// The host interface: one small class each build implements (the GUI over its map, the core over
/// what MUME said). The account and the user's rule storage join it in step 5d.
class NODISCARD FrontendHost
{
public:
    virtual ~FrontendHost();

    /// The room the player stands in now; nullopt where there is none (no map position in the GUI,
    /// no room display yet in the core, or MUME not connected in the core).
    NODISCARD virtual std::optional<HostRoom> currentRoom() const = 0;

    /// The map the host has loaded. The GUI gives it; the core has none.
    NODISCARD virtual std::optional<MapIdentity> mapIdentity() const { return std::nullopt; }
};

} // namespace mumeproto
