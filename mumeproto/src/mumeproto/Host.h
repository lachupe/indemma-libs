#pragma once
// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 The MMapper Authors

// What mumeproto asks of the MMapper build it runs in (FEAT.423 steps 5c and 5d,
// docs/mumeproto-design.md, "Proposal" 3): the room the player stands in and the map that is loaded
// (the GUI answers from its map, every field; the core has no map, and answers with what MUME said,
// plus its position sync), MMapper's own auto-login (the GUI's configuration and keychain, the
// core's memory) and the user's Log rules (a file beside the GUI's settings, the core's memory).

#include "global/EnumIndexedArray.h"
#include "global/macros.h"
#include "map/ExitDirection.h"
#include "map/mmapper2room.h"
#include "map/roomid.h"

#include <cstdint>
#include <optional>

#include <QByteArray>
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

/// MMapper's own auto-login as the host keeps it (MMapper.Session.RememberLogin, LoginMemory): the
/// GUI's configuration (Preferences > General, the pass phrase in the system keychain), the core's
/// configuration in memory for this run. Never the pass phrase itself.
struct NODISCARD HostAccount final
{
    QString name;
    /// A pass phrase is stored for it.
    bool passwordStored = false;
    /// MMapper logs in to it by itself.
    bool rememberLogin = false;
};

/// The user's Log rules as the host last kept them (LogRuleSet, MMapper.Log.SetRule).
struct NODISCARD HostUserRules final
{
    /// The rules in MMapper's own format ({"version", "disabled", "rules"}); empty for none kept.
    QByteArray json;
    /// Why what is kept could not be read; empty when it was. What cannot be read is left as it
    /// is: edits are refused (`unwritable`) rather than overwrite it.
    QString unreadable;
    /// Where they are kept, as MMapper.Log.Rules' `file` says it: the GUI's file; nullopt for
    /// the core, which keeps them in memory.
    std::optional<QString> file;
};

/// The host interface: one small class each build implements (the GUI over its map, its
/// configuration and its files; the core over what MUME said, and memory).
class NODISCARD FrontendHost
{
public:
    virtual ~FrontendHost();

    /// The room the player stands in now; nullopt where there is none (no map position in the GUI,
    /// no room display yet in the core, or MUME not connected in the core).
    NODISCARD virtual std::optional<HostRoom> currentRoom() const = 0;

    /// The map the host has loaded. The GUI gives it; the core has none.
    NODISCARD virtual std::optional<MapIdentity> mapIdentity() const { return std::nullopt; }

public:
    /// MMapper's auto-login as it is kept now.
    NODISCARD virtual HostAccount account() const = 0;
    /// Whether the host can keep a pass phrase at all: the GUI with its keychain (a build with
    /// WITH_QTKEYCHAIN=OFF cannot), the core always (in memory, for this run).
    NODISCARD virtual bool keychainAvailable() const = 0;
    /// Keeps `account` as MMapper's auto-login. With `passPhrase` the pass phrase is stored too;
    /// the GUI's keychain answers later, and the host then tells LoginMemory how it went
    /// (stored(), failed()) and publishes MMapper.Session.State. Without it only the name and the
    /// flags change: turning the auto-login off leaves the GUI's keychain entry (Preferences >
    /// General manages it) and drops the core's pass phrase.
    virtual void saveAccount(const HostAccount &account, std::optional<QString> passPhrase) = 0;

    /// The user's Log rules as last kept (none on a first start).
    NODISCARD virtual HostUserRules loadUserRules() = 0;
    /// Keeps the user's Log rules, MMapper's format. False, with `error` set, when they could
    /// not be kept (MMapper.Log.RuleSaved `unwritable`).
    NODISCARD virtual bool saveUserRules(const QJsonObject &json, QString *error) = 0;
};

} // namespace mumeproto
