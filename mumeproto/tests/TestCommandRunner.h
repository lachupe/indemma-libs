#pragma once
// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 The MMapper Authors

#include "global/macros.h"

#include <QObject>

class NODISCARD_QOBJECT TestCommandRunner final : public QObject
{
    Q_OBJECT

public:
    TestCommandRunner() = default;
    ~TestCommandRunner() override = default;

private Q_SLOTS:
    static void operationMessageTest();
    static void shopListTest();
    static void shopBuyTest();
    static void shopSellTest();
    static void shopValueMendResizeTest();
    static void guildListTest();
    static void practiseTimesTest();
    static void practiseLimitTest();
    static void practiseRefusalTest();
    static void dialogReplyParsingTest();
    static void innOfferAndRentTest();
    static void innRetireTest();
    static void trophiesPagerTest();
    static void quietReplyMessageTest();
    static void quietHiddenTest();
    static void quietCommandTest();
    static void quietAllowedTest();
    static void quietIdleTest();
    static void quietPagerTest();
    static void quietOverlapTest();
    static void quietFailuresTest();
    static void markedInfoTest();
    static void markedUnknownWordTest();
    static void markedLateAnswerTest();
    static void markedListingTest();
    static void markedTradeTest();
    static void markedDetailTest();
    static void markedCheckpointTest();
    static void quietWholeTest();
    void quietSpamTest_data();
    void quietSpamTest();
    static void tooManyPagesTest();
    static void playerPreemptionTest();
    static void foreignLineTest();
    static void timeoutTest();
    static void seriesInTheListTest();
    static void typedLineBetweenStepsTest();
    static void lateAnswerAfterTheOperationTest();
    static void linkLostInASeriesTest();
    static void stepTakenBackTest();
    static void hiddenReadInTheListTest();
    static void hiddenReadWithoutItsEndTest();
    static void strayLineInASeriesTest();
    static void refusalInASeriesTest();
    static void earlierWordsInTheEndTest();
    static void pagerAfterAStrayLineTest();
    static void emptyLineInAHiddenReadTest();
    static void buyBehindTypedLineTest();
    static void buyBehindTwoTypedLinesTest();
    static void earlierAnswerIsNotTheStepsTest();
    static void arrivalDuringStepTest();
    static void answerNeverComesTest();
    static void unclearAnswerTest();
    static void silentLineIsNotOwedTest();
    static void unansweredTest();
    static void refusalsTest();
    static void cancelTest();
    static void abortTest();
    static void viewerClaimTest();
    static void viewerSettingTest();
    static void pretypeSettingTest();
    static void playerSpeechTest();
    static void dialogHarmlessAndHarmfulTest();
    static void fightStopsDialogTest();
    static void queuedReadsRulesTest();
    static void combatReadsTest();
    static void openQuestionTest();
    static void unclearCostlyCheckTest();
    static void checkEvictionTest();
    static void scriptLimitInteractionTest();
};
