#pragma once
// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 The MMapper Authors

// mumesync: position syncing for MUME without a room id (FEAT.414). Plain C++17, no Qt, and no
// map structures of anyone's: the host shows its map through MapView, and the library builds its
// own indexes from it once.

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace mumesync {

/// MUME's six directions, in MMapper's order (n, e, s, w, u, d).
enum class Dir : uint8_t { North = 0, East, South, West, Up, Down };
inline constexpr size_t NUM_DIRS = 6;
inline constexpr std::array<Dir, NUM_DIRS> ALL_DIRS{
    Dir::North, Dir::East, Dir::South, Dir::West, Dir::Up, Dir::Down};

constexpr Dir opposite(const Dir d)
{
    switch (d) {
    case Dir::North:
        return Dir::South;
    case Dir::East:
        return Dir::West;
    case Dir::South:
        return Dir::North;
    case Dir::West:
        return Dir::East;
    case Dir::Up:
        return Dir::Down;
    case Dir::Down:
        return Dir::Up;
    }
    return d;
}

/// A room is its index in the host's map, 0 .. roomCount() - 1.
using RoomIndex = uint32_t;
inline constexpr RoomIndex NO_ROOM = UINT32_MAX;
/// MUME's own room number (Room.Info `id`).
using ServerId = int64_t;

/// One exit of a mapped room, as the sync needs it.
struct ExitInfo final
{
    /// The exit is there (also when where it leads is unknown: `to` empty).
    bool exists = false;
    /// Every room the exit leads to (an exit may have several; empty where unknown).
    std::vector<RoomIndex> to;
    /// Not on MUME's obvious exits: a hidden exit or a secret door.
    bool hidden = false;
    /// A door is mapped on it (a closed one may hide the exit from the list).
    bool door = false;
    /// Leads somewhere else each time (random exits, mazes): never followed.
    bool random = false;
};

/// The host's map, read-only. Implement it over your own structures (Indemma's baked map, MMapper's
/// World); VectorMap below is a ready one.
class MapView
{
public:
    virtual ~MapView() = default;
    virtual size_t roomCount() const = 0;
    virtual std::string_view name(RoomIndex room) const = 0;
    /// "" where the map has none.
    virtual std::string_view description(RoomIndex room) const = 0;
    /// MUME's terrain word ("road", "inside", ...), "" where unknown.
    virtual std::string_view terrain(RoomIndex room) const = 0;
    virtual std::optional<ServerId> serverId(RoomIndex room) const = 0;
    /// An exit that does not exist is a default ExitInfo (exists false).
    virtual ExitInfo exit(RoomIndex room, Dir dir) const = 0;
};

/// A map held in memory: for tests, and for a host that has no structures of its own to show.
struct MapRoom final
{
    std::string name;
    std::string description;
    std::string terrain;
    std::optional<ServerId> serverId;
    std::array<ExitInfo, NUM_DIRS> exits{};
};

class VectorMap final : public MapView
{
public:
    std::vector<MapRoom> rooms;

    size_t roomCount() const override { return rooms.size(); }
    std::string_view name(const RoomIndex r) const override { return rooms.at(r).name; }
    std::string_view description(const RoomIndex r) const override
    {
        return rooms.at(r).description;
    }
    std::string_view terrain(const RoomIndex r) const override { return rooms.at(r).terrain; }
    std::optional<ServerId> serverId(const RoomIndex r) const override
    {
        return rooms.at(r).serverId;
    }
    ExitInfo exit(const RoomIndex r, const Dir d) const override
    {
        return rooms.at(r).exits.at(static_cast<size_t>(d));
    }
};

} // namespace mumesync
