// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 The MMapper Authors

#include "FrontendSync.h"

#include "../global/TextUtils.h"
#include "../map/mmapper2room.h"

#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>

namespace {

/// How many candidates `sync.candidates` lists (best first).
constexpr size_t SHOWN_CANDIDATES = 5;

constexpr const char *DIR_KEYS[mumesync::NUM_DIRS] = {"n", "e", "s", "w", "u", "d"};
/// MMapper's direction for each of mumesync's: ExitDirEnum counts N, S, E, W, U, D, mumesync N, E, S, W, U, D.
constexpr ExitDirEnum EXIT_DIRS[mumesync::NUM_DIRS] = {ExitDirEnum::NORTH,
                                                       ExitDirEnum::EAST,
                                                       ExitDirEnum::SOUTH,
                                                       ExitDirEnum::WEST,
                                                       ExitDirEnum::UP,
                                                       ExitDirEnum::DOWN};

mumesync::Move moveOf(const CommandEnum move)
{
    switch (move) {
    case CommandEnum::NORTH:
        return mumesync::Move::North;
    case CommandEnum::EAST:
        return mumesync::Move::East;
    case CommandEnum::SOUTH:
        return mumesync::Move::South;
    case CommandEnum::WEST:
        return mumesync::Move::West;
    case CommandEnum::UP:
        return mumesync::Move::Up;
    case CommandEnum::DOWN:
        return mumesync::Move::Down;
    case CommandEnum::LOOK:
        return mumesync::Move::None;
    default:
        // UNKNOWN, NONE ("moved, no direction"), FLEE without a direction.
        return mumesync::Move::Unknown;
    }
}

std::string utf8(const QString &s)
{
    return s.toUtf8().toStdString();
}

} // namespace

mumesync::Observation FrontendSync::observationOf(const RoomPosition &position)
{
    mumesync::Observation o;
    if (position.serverId != INVALID_SERVER_ROOMID) {
        o.serverId = static_cast<mumesync::ServerId>(position.serverId.asUint32());
    }
    if (!position.name.isEmpty()) {
        o.name = utf8(position.name);
    }
    if (position.descriptionShown && !position.description.isEmpty()) {
        o.description = utf8(position.description);
    }
    if (position.terrain != RoomTerrainEnum::UNDEFINED) {
        o.terrain = std::string(to_string_view(position.terrain));
    }
    o.canSee = position.canSee;
    for (size_t i = 0; i < mumesync::NUM_DIRS; ++i) {
        const RoomInfoExit &exit = position.exits[EXIT_DIRS[i]];
        mumesync::SeenExit &seen = o.exits[i];
        seen.shown = exit.exists;
        seen.hidden = exit.hidden;
        if (exit.to != INVALID_SERVER_ROOMID) {
            seen.to = static_cast<mumesync::ServerId>(exit.to.asUint32());
        }
        o.exitsKnown = o.exitsKnown || exit.exists;
    }
    // Only a room that can be seen lists its exits; one that lists none tells nothing.
    o.exitsKnown = o.exitsKnown && o.canSee;
    o.move = moveOf(position.moved);
    return o;
}

bool FrontendSync::load(const QString &path, QString &error)
{
    QFile file{path};
    if (!file.open(QIODevice::ReadOnly)) {
        error = QStringLiteral("cannot read %1: %2").arg(path, file.errorString());
        return false;
    }
    return loadJson(file.readAll(), error);
}

bool FrontendSync::loadJson(const QByteArray &json, QString &error)
{
    QJsonParseError parseError{};
    const QJsonDocument doc = QJsonDocument::fromJson(json, &parseError);
    if (doc.isNull() || !doc.isObject()) {
        error = QStringLiteral("not a sync map: %1").arg(parseError.errorString());
        return false;
    }
    const QJsonArray rooms = doc.object().value("rooms").toArray();
    auto map = std::make_unique<mumesync::VectorMap>();
    std::vector<QString> keys;
    map->rooms.reserve(static_cast<size_t>(rooms.size()));
    keys.reserve(static_cast<size_t>(rooms.size()));
    const auto count = static_cast<qint64>(rooms.size());
    for (const QJsonValue &value : rooms) {
        const QJsonObject r = value.toObject();
        mumesync::MapRoom room;
        room.name = utf8(r.value("name").toString());
        room.description = utf8(r.value("desc").toString());
        room.terrain = utf8(r.value("terrain").toString());
        if (r.value("id").isDouble()) {
            room.serverId = static_cast<mumesync::ServerId>(r.value("id").toInteger());
        }
        const QJsonObject exits = r.value("exits").toObject();
        for (size_t i = 0; i < mumesync::NUM_DIRS; ++i) {
            const QJsonValue v = exits.value(DIR_KEYS[i]);
            if (!v.isObject()) {
                continue;
            }
            const QJsonObject e = v.toObject();
            mumesync::ExitInfo &exit = room.exits[i];
            exit.exists = true;
            exit.hidden = e.value("hidden").toBool();
            exit.door = e.value("door").toBool();
            exit.random = e.value("random").toBool();
            for (const QJsonValue &to : e.value("to").toArray()) {
                const qint64 index = to.toInteger(-1);
                if (index < 0 || index >= count) {
                    error = QStringLiteral("room %1: exit %2 leads to %3, out of range")
                                .arg(keys.size())
                                .arg(DIR_KEYS[i])
                                .arg(index);
                    return false;
                }
                exit.to.push_back(static_cast<mumesync::RoomIndex>(index));
            }
        }
        map->rooms.push_back(std::move(room));
        keys.push_back(r.value("key").toString());
    }
    m_sync.reset();
    m_map = std::move(map);
    m_keys = std::move(keys);
    m_sync = std::make_unique<mumesync::Sync>(*m_map);
    return true;
}

std::optional<QJsonObject> FrontendSync::onPosition(const RoomPosition &position)
{
    if (!m_sync) {
        return std::nullopt;
    }
    const mumesync::Result &r = m_sync->onRoom(observationOf(position));
    const auto keyOf = [this](const mumesync::RoomIndex room) {
        return room < m_keys.size() ? m_keys[room] : QString{};
    };
    QJsonObject obj;
    obj["how"] = QString::fromLatin1(mumesync::toString(r.how));
    obj["room"] = keyOf(r.room);
    QJsonArray candidates;
    for (size_t i = 0; i < r.candidates.size() && i < SHOWN_CANDIDATES; ++i) {
        candidates.append(keyOf(r.candidates[i].room));
    }
    obj["candidates"] = candidates;
    obj["count"] = static_cast<qint64>(r.candidates.size());
    obj["steps"] = r.stepsSinceConfirmed;
    return obj;
}

void FrontendSync::onRefused()
{
    if (m_sync) {
        m_sync->onRefused();
    }
}

void FrontendSync::onStepSent(const mumesync::Dir dir)
{
    if (m_sync) {
        m_sync->onStepSent(dir);
    }
}

void FrontendSync::reset()
{
    if (m_sync) {
        m_sync->reset();
    }
}
