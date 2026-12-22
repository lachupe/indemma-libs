#pragma once
// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 The MMapper Authors

#include "RoomContents.h"
#include "XmlElement.h"
#include "support/macros.h"

#include <vector>

#include <QString>

NODISCARD bool isKeeperTell(const QString &line,
                            const std::vector<XmlElement> &closed,
                            const std::vector<XmlElement> &open,
                            const RoomContentsTracker &room);
