#pragma once
// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 The MMapper Authors

#include "global/macros.h"

#include <QObject>

class NODISCARD_QOBJECT TestLineEngine final : public QObject
{
    Q_OBJECT

public:
    TestLineEngine() = default;
    ~TestLineEngine() override = default;

private Q_SLOTS:
    static void patternSlotsTest();
    static void patternAnchorAndEscapeTest();
    static void patternErrorsTest();
    static void patternLiteralTextTest();
    static void cleanLineTest();
    static void shippedParityTest();
    static void shippedKindIdTest();
    static void reactionOverridesShippedTest();
    static void reactionOffTest();
    static void reactionOffOnlyWhereItMatchesTest();
    static void reactionFieldsTest();
    static void layerOrderTest();
    static void gagIsLevelZeroTest();
    static void ownLinesAreNeverGaggedTest();
    static void levelByKindIdTest();
    static void markPartTest();
    static void markLaterRuleWinsTest();
    static void actionsFanOutTest();
    static void actionsSeeTheLineAsItCameTest();
    static void disabledAndHitsTest();
    static void explainDoesNotCountTest();
    static void explainNamesTheWinnerTest();
    static void badRulesAreReportedTest();
    static void shippedFileTest();
    static void givenRecognitionTest();
    static void ruleAddedLaterMatchesTheNextLineTest();
    static void wantedPartsTest();
    static void kindIdSyntaxTest();
    static void xmlRangesTest();
    static void xmlRangesThroughCleaningTest();
    static void actionsIgnoreSpeechTest();
    static void actionsWrittenForSpeechTest();
    static void actionsAroundSpeechTest();
    static void actionsWithoutRangesTest();
    static void markPartInsideTheMatchTest();
    static void performanceTest();
};
