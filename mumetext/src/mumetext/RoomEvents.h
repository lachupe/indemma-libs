#pragma once
// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 The MMapper Authors

#include "support/macros.h"

#include <cstdint>
#include <optional>
#include <string_view>

#include <QString>

enum class NODISCARD RoomEventKindEnum : uint8_t { TRAVEL, CREATE, STEALTH, WARD };

enum class NODISCARD RoomEventPhaseEnum : uint8_t {
    PORTAL_OPEN,
    PORTAL,
    PORTAL_SENSE,
    DEPART,
    ARRIVE,
    SUMMONED,
    TRANSFERRED,
    RECALLED,
    MUSHROOM,
    SNEAK_MOVE,
    SNEAK_ARRIVE,
    HIDE_LEAVE,
    THINNER,
    SHATTER
};

struct NODISCARD RoomEvent final
{
    RoomEventKindEnum kind = RoomEventKindEnum::TRAVEL;
    RoomEventPhaseEnum phase = RoomEventPhaseEnum::ARRIVE;
    QString actor;
    QString target;
    QString detail;
    QString text;
};

NODISCARD std::optional<RoomEvent> parseRoomEventLine(const QString &line);

NODISCARD QString createdObjectLine(const RoomEvent &event);

NODISCARD std::string_view to_string_view(RoomEventKindEnum kind);
NODISCARD std::string_view to_string_view(RoomEventPhaseEnum phase);
