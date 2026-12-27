#pragma once
// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 The MMapper Authors

#include "mumesync/PackedMap.h"

#include <cassert>
#include <string>
#include <unordered_map>
#include <vector>

/// The file a host writes for `map`, its rooms' keys being `keys`.
inline std::string packMap(const mumesync::VectorMap &map, const std::vector<std::string> &keys)
{
    using mumesync::PackedMap;
    assert(keys.size() == map.rooms.size());
    const auto put = [](std::string &out, const uint64_t value, const int width) {
        for (int i = 0; i < width; ++i) {
            out.push_back(static_cast<char>((value >> (8 * i)) & 0xffu));
        }
    };
    std::unordered_map<std::string, uint32_t> numbers;
    std::string text;
    std::string textStarts;
    put(textStarts, 0, 4);
    std::string texts;
    std::string serverIds;
    std::string exitFlags;
    std::string exitStarts;
    put(exitStarts, 0, 4);
    std::string targets;
    const auto putText = [&](const std::string &value) {
        const auto [it, added] = numbers.emplace(value, static_cast<uint32_t>(numbers.size()));
        if (added) {
            text += value;
            put(textStarts, text.size(), 4);
        }
        put(texts, it->second, 4);
    };
    for (size_t i = 0; i < map.rooms.size(); ++i) {
        const mumesync::MapRoom &room = map.rooms[i];
        putText(keys[i]);
        putText(room.name);
        putText(room.description);
        putText(room.terrain);
        put(serverIds, static_cast<uint64_t>(room.serverId.value_or(0)), 8);
        for (const mumesync::ExitInfo &exit : room.exits) {
            put(exitFlags,
                (exit.exists ? PackedMap::EXISTS : 0u) | (exit.hidden ? PackedMap::HIDDEN : 0u)
                    | (exit.door ? PackedMap::DOOR : 0u) | (exit.random ? PackedMap::RANDOM : 0u),
                1);
            for (const mumesync::RoomIndex to : exit.to) {
                put(targets, to, 4);
            }
            put(exitStarts, targets.size() / 4, 4);
        }
    }
    std::string out{PackedMap::MAGIC};
    put(out, PackedMap::VERSION, 4);
    put(out, map.rooms.size(), 4);
    put(out, numbers.size(), 4);
    put(out, targets.size() / 4, 4);
    put(out, text.size(), 4);
    return out + textStarts + texts + serverIds + exitFlags + exitStarts + targets + text;
}
