#pragma once
// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 The MMapper Authors

#include "mumetext/support/macros.h"

#include <QObject>

class NODISCARD_QOBJECT TestCharLines final : public QObject
{
    Q_OBJECT

public:
    TestCharLines() = default;
    ~TestCharLines() override = default;

private Q_SLOTS:
    static void statCurrentTest();
    static void statEmptyAffectsTest();
    static void statOldWordingTest();
    static void statVariantsTest();
    static void statProxyAdditionsTest();
    static void statBlankAndPromptTest();
    static void scoreLineTest();
    static void infoSheetTest();
    static void infoNoArmourTest();
    static void infoWrappedTest();
    static void statWrappedTest();
    static void infoMissingArmourTest();
    static void infoOldWordingTest();
    static void infoHighestLevelTest();
    static void infoLiveTest();
    static void improvedTest();
    static void languagesTest();
    static void infoHeadLinesTest();
    static void burdenTest();
    static void numberWordsTest();
    static void levelLineTest();
    static void abilitiesLineTest();
    static void wimpyTest();
    static void notCharTest();
    static void resetTest();
    static void statCutShortTest();
    static void statThenInfoTest();
    static void affectBehindListTest();
    static void statPagerAffectTest();
    static void infoPagerAffectTest();
    static void wimpyBehindListTest();
    static void scoreBehindInfoTest();
    static void infoCutShortTest();
};
