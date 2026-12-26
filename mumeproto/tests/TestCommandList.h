#pragma once
// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 The MMapper Authors

#include "global/macros.h"

#include <QObject>

class NODISCARD_QOBJECT TestCommandList final : public QObject
{
    Q_OBJECT

public:
    TestCommandList() = default;
    ~TestCommandList() override = default;

private Q_SLOTS:
    static void typedLineTest();
    static void costsTest_data();
    static void costsTest();
    static void unaskedBlockWaitsTest();
    static void markedLineWaitsTest();
    static void unknownRefusalEndsAtOnceTest();
    static void okIsNoReadingTest();
    static void okGoesToTheOlderLineTest();
    static void okDoesNotGiveTest();
    static void refusalClosesTheCastTest();
    static void unaskedPromptIsNotCountedTest();
    static void silentLineIsPassedOverTest();
    static void lateAnswerCorrectsTest();
    static void lateAnswerTooLateTest();
    static void lineThatNeverLeavesTest();
    static void twoPurchasesOpenTest();
    static void barePromptTest();
    static void readingWordsTest();
    static void itemWordsTest();
    static void keeperMoneyTest();
    static void rentEndsByLeavingTest();
    static void quitRefusedTest();
    static void hiddenTypingTest();
    static void beforeTheGameTest();
    static void linkLostTest();
    static void pagerTest();
    static void spinnerTest();
    static void severalLinesTest();
    static void idsTest();
    static void otherProgramTest();
    static void heldStepsTest();
    static void answerLimitsTest();
    static void memoryTest();
    static void floodTest();
    static void answerThatFitsTwoTest();
    static void offerAfterRentTest();
    static void heardWordsStayTest();
    static void rentOrDeathTest();
    static void fullOfWaitingLinesTest();
    static void settledAfterPagerAnswerTest();
    static void lineOnItsWayTest();
    static void readerLookupTest();
    static void fightAndQuietClockTest();
    static void waitingReadReasonAndDropTest();
    static void commandPendingNonOwedTest();
    static void letsDialogContinueTest();
    static void checkStateAndResolveTest();
    static void scriptAndActionLimitTest();
};
