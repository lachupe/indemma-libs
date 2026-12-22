#pragma once
// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 The MMapper Authors

#include "mumetext/support/macros.h"

#include <QObject>

class NODISCARD_QOBJECT TestRoomEvents final : public QObject
{
    Q_OBJECT

public:
    TestRoomEvents() = default;
    ~TestRoomEvents() override = default;

private Q_SLOTS:
    static void travelTest();
    static void mushroomBeforeArrivalTest();
    static void stealthTest();
    static void icyRingTest();
    static void notRoomEventTest();
    static void mushroomJoinsContentsTest();
    static void watchRoomTest();
    static void watchRoomEndTest();
    static void watchRoomEndAnyCaseTest();
};
