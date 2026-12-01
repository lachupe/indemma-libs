#pragma once
// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 The MMapper Authors

// The core's position sync (FEAT.414): mumesync over a map the host gives as a file, fed by the
// room displays (RoomPosition) and MUME's refused moves, read out as MMapper.Map.Position's
// `sync` field. The core has no map of its own; without a loaded map nothing here runs and
// MMapper.Map.Position is as before.
//
// The file (written by the host, Indemma):
//   {"rooms": [{"key": "...", "name": "...", "desc": "...", "terrain": "road", "id": 123,
//               "exits": {"n": {"to": [1, 2], "hidden": false, "door": false, "random": false},
//                         ...}}, ...]}
// `to` are indexes into `rooms`; `id` is MUME's room number or absent; terrain words are
// MMapper's (RoomTerrainEnum's names, any case).

#include "../global/macros.h"
#include "mumeproto/RoomPosition.h"
#include "mumesync/Sync.h"

#include <memory>
#include <optional>
#include <vector>

#include <QJsonObject>
#include <QString>

class NODISCARD FrontendSync final
{
private:
    std::unique_ptr<mumesync::VectorMap> m_map;
    std::vector<QString> m_keys;
    std::unique_ptr<mumesync::Sync> m_sync;

public:
    /// Loads the map at `path` and starts over; false with `error` set (the old map kept).
    NODISCARD bool load(const QString &path, QString &error);
    /// The same from the file's text.
    NODISCARD bool loadJson(const QByteArray &json, QString &error);
    NODISCARD bool isLoaded() const { return m_sync != nullptr; }
    NODISCARD size_t roomCount() const { return m_map ? m_map->roomCount() : 0; }

    /// A room display; nullopt without a map. Otherwise `sync`: how, room, candidates, steps.
    NODISCARD std::optional<QJsonObject> onPosition(const RoomPosition &position);
    /// MUME refused a move.
    void onRefused();
    /// A direction sent ahead.
    void onStepSent(mumesync::Dir dir);
    /// The connection ended, the character died or left: nothing is known.
    void reset();

    /// The observation a room display gives (public for the tests).
    NODISCARD static mumesync::Observation observationOf(const RoomPosition &position);
};
