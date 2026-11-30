#pragma once
// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 The MMapper Authors

#include "../global/macros.h"
#include "mumeproto/Host.h"
#include "mumeproto/RoomPosition.h"

#include <optional>

#include <QJsonObject>

namespace frontend_host {

/// The room as mumeproto's packages send it (mumeproto/Host.h), from what MUME said at the end of a
/// room display: its id where it gave one, the name, area and terrain, and each exit Room.Info
/// listed with MUME's id of the room beyond and its flag "hidden". The core has no map, so the map's
/// fields (id, externalId, ridable, fingerprint, grid) stay empty; `sync` is the position sync's
/// answer for this position (FrontendSync::onPosition()), where it runs.
NODISCARD mumeproto::HostRoom hostRoom(const RoomPosition &position,
                                       const std::optional<QJsonObject> &sync = std::nullopt);

} // namespace frontend_host
