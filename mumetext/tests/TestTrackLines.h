#pragma once
// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 The MMapper Authors

#include "mumetext/support/macros.h"

#include <QObject>

class NODISCARD_QOBJECT TestTrackLines final : public QObject
{
    Q_OBJECT

public:
    TestTrackLines() = default;
    ~TestTrackLines() override = default;

private Q_SLOTS:
    static void bulletTest();
    static void trailTest();
    static void followTest();
    static void endTest();
    static void readerRoomScanTest();
    static void readerDelayedPromptAndRoomTest();
    static void readerWrappedLinesTest();
    static void readerIgnoredLinesTest();
    static void readerCapAndResetTest();
};
