#pragma once
// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2019 The MMapper Authors
// Author: Ulf Hermann <ulfonk_mennhar@gmx.de> (Alve)
// Author: Marek Krejza <krejza@gmail.com> (Caligor)

#include "../global/Flags.h"
#include "../global/TaggedString.h"

#include <stdexcept>

#include <QtGlobal>

namespace tags {
struct NODISCARD RoomAreaTag final
{
    NODISCARD static bool isValid(std::string_view sv);
};
struct NODISCARD RoomNameTag final
{
    NODISCARD static bool isValid(std::string_view sv);
};
struct NODISCARD RoomDescTag final
{
    NODISCARD static bool isValid(std::string_view sv);
};
struct NODISCARD RoomContentsTag final
{
    NODISCARD static bool isValid(std::string_view sv);
};
} // namespace tags

using RoomArea = TaggedBoxedStringUtf8<tags::RoomAreaTag>;
using RoomName = TaggedBoxedStringUtf8<tags::RoomNameTag>;
using RoomDesc = TaggedBoxedStringUtf8<tags::RoomDescTag>;
using RoomContents = TaggedBoxedStringUtf8<tags::RoomContentsTag>;

#define XFOREACH_RoomTerrainEnum(X) \
    X(UNDEFINED) \
    X(INDOORS) \
    X(CITY) \
    X(FIELD) \
    X(FOREST) \
    X(HILLS) \
    X(MOUNTAINS) \
    X(SHALLOW) \
    X(WATER) \
    X(RAPIDS) \
    X(UNDERWATER) \
    X(ROAD) \
    X(BRUSH) \
    X(TUNNEL) \
    X(CAVERN)

#define X_DECL(X) X,
enum class NODISCARD RoomTerrainEnum : uint8_t { XFOREACH_RoomTerrainEnum(X_DECL) };
#undef X_DECL
static_assert(RoomTerrainEnum::UNDEFINED == RoomTerrainEnum{0});
#define X_ADD(X) +1
static constexpr const size_t NUM_ROOM_TERRAIN_TYPES = (XFOREACH_RoomTerrainEnum(X_ADD));
#undef X_ADD
static_assert(RoomTerrainEnum::CAVERN == RoomTerrainEnum{NUM_ROOM_TERRAIN_TYPES - 1});
static_assert(NUM_ROOM_TERRAIN_TYPES == 15);
DEFINE_ENUM_COUNT(RoomTerrainEnum, NUM_ROOM_TERRAIN_TYPES)

NODISCARD extern std::string_view to_string_view(RoomTerrainEnum);

void sanitizeRoomArea(std::string &area);
void sanitizeRoomName(std::string &name);
void sanitizeRoomDesc(std::string &desc);
void sanitizeRoomContents(std::string &contents);

NODISCARD extern RoomArea makeRoomArea(std::string area);
NODISCARD extern RoomName makeRoomName(std::string name);
NODISCARD extern RoomDesc makeRoomDesc(std::string desc);
NODISCARD extern RoomContents makeRoomContents(std::string desc);

namespace mmqt {
NODISCARD extern RoomArea makeRoomArea(const QString &area);
NODISCARD extern RoomName makeRoomName(const QString &name);
NODISCARD extern RoomDesc makeRoomDesc(const QString &desc);
NODISCARD extern RoomContents makeRoomContents(const QString &desc);
} // namespace mmqt
