#pragma once
// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 The MMapper Authors

#include "mumetext/support/macros.h"

#include <QObject>

class NODISCARD_QOBJECT TestWhoisLines final : public QObject
{
    Q_OBJECT

public:
    TestWhoisLines() = default;
    ~TestWhoisLines() override = default;

private Q_SLOTS:
    static void commandTest();
    static void levelHeadTest();
    static void raceHeadTest();
    static void descriptionTest();
    static void sheetTest();
    static void unknownLinesTest();
    static void pairingTest();
    static void headTest();
    static void pagedTest();
};
