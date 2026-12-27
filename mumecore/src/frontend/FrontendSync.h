#pragma once
// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 The MMapper Authors

// The core's position sync (FEAT.414): mumesync over a map the host gives as a file, fed by the
// room displays (RoomPosition), read out as MMapper.Map.Position's
// `sync` field. The core has no map of its own; without a loaded map nothing here runs and
// MMapper.Map.Position is as before.
//
// The file (written by the host, Indemma; read by mumesync's PackedMap), all numbers little-endian:
//   "MUMESYNC", then u32: version (1), rooms R, texts T, exit targets E, text bytes B
//   u32[T + 1]      where each text starts in the text bytes, and the end of the last
//   u32[R][4]       each room's key, name, description and terrain, as numbers of texts
//   i64[R]          MUME's room number, 0 where the map has none
//   u8[R][6]        each exit (n, e, s, w, u, d): 1 exists, 2 hidden, 4 door, 8 random
//   u32[6 R + 1]    where each exit's targets start, and the end of the last
//   u32[E]          the targets, as numbers of rooms
//   u8[B]           the texts, UTF-8 as the map has them: the core normalizes them itself
// Rooms may share a text. Terrain words are MMapper's (RoomTerrainEnum's names, any case), the
// empty text where unknown. A file of another version or length is refused.

#include "../global/macros.h"
#include "mumeproto/RoomPosition.h"
#include "mumesync/PackedMap.h"
#include "mumesync/Sync.h"

#include <memory>
#include <optional>

#include <QJsonObject>
#include <QString>

class NODISCARD FrontendSync final
{
private:
    std::unique_ptr<mumesync::PackedMap> m_map;
    std::unique_ptr<mumesync::Sync> m_sync;

public:
    /// Loads the map at `path` and starts over; false with `error` set (the old map kept).
    NODISCARD bool load(const QString &path, QString &error);
    NODISCARD bool isLoaded() const { return m_sync != nullptr; }
    NODISCARD size_t roomCount() const { return m_map ? m_map->roomCount() : 0; }

    /// A room display; nullopt without a map. Otherwise `sync`: how, room, candidates, steps.
    NODISCARD std::optional<QJsonObject> onPosition(const RoomPosition &position);
    /// The connection ended, the character died or left: nothing is known.
    void reset();

    /// The observation a room display gives (public for the tests).
    NODISCARD static mumesync::Observation observationOf(const RoomPosition &position);
};
