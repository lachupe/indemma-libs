#pragma once
// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 The MMapper Authors

#include "global/macros.h"

#include <QObject>

class NODISCARD_QOBJECT TestTtScript final : public QObject
{
    Q_OBJECT

public:
    TestTtScript() = default;
    ~TestTtScript() override = default;

private Q_SLOTS:
    static void roundTripLosslessTest();
    static void commandResolutionTest();
    static void verbContractTest();
    static void argReaderTest();
    static void splitCommandsTest();
    static void rulesTest();
    static void priorityTest();
    static void replaceAndRemoveTest();
    static void classTest();
    static void malformedTest();
    static void patternStructureTest();
    static void patternMatchTest();
    static void keyNamesTest();
    static void formatAndEditTest();
    static void fuzzTest();
};
