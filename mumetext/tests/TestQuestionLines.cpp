// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 The MMapper Authors

#include "TestQuestionLines.h"

#include "mumetext/QuestionLines.h"

#include <QtTest/QtTest>

namespace {

const QString RETIRE = QStringLiteral("Are you sure you want to leave retirement? [yes/no]");
const QString GAME_PROMPT = QStringLiteral("* HP:Fine>");

void ask(QuestionTracker &tracker)
{
    tracker.receiveLine(RETIRE + QStringLiteral("\r\n"), true);
    QVERIFY(!tracker.isOpen());
    QVERIFY(tracker.receivePrompt(GAME_PROMPT, true).has_value());
    QVERIFY(tracker.isOpen());
}

} // namespace

void TestQuestionLines::parseTest()
{
    const auto expect =
        [](const char *const line, const char *const text, const QStringList &choices) {
            const auto question = parseQuestionLine(QString::fromUtf8(line));
            QVERIFY2(question.has_value(), line);
            QCOMPARE(question->text, QString::fromUtf8(text));
            QCOMPARE(question->choices, choices);
        };
    // As a player reported it; the raw bytes were not recorded.
    expect("Are you sure you want to leave retirement? [yes/no]",
           "Are you sure you want to leave retirement?",
           {"yes", "no"});
    // Shapes made up here.
    expect("Really? (Y/n) \r\n", "Really?", {"Y", "n"});
    expect("What is your race? [human/half-elf/dwarf]:",
           "What is your race?",
           {"human", "half-elf", "dwarf"});
    expect("Sure?[yes / no] :", "Sure?", {"yes", "no"});
    expect("Lost? Or found? [lost/found]", "Lost? Or found?", {"lost", "found"});
}

void TestQuestionLines::notQuestionsTest()
{
    for (const char *const line : {"",
                                   "What is your name?",
                                   "Are you sure? [yes]",
                                   "Are you sure? [yes/]",
                                   "Are you sure? [yes/no",
                                   "Are you sure? [yes, please/no]",
                                   "Are you sure? [yes/no) ",
                                   "Your choice [yes/no]",
                                   "Are you sure? [yes/no] Think well.",
                                   "Bob says 'Ready? [yes/no]'",
                                   "? [yes/no]",
                                   "[yes/no]"}) {
        QVERIFY2(!parseQuestionLine(QString::fromUtf8(line)).has_value(), line);
    }
}

void TestQuestionLines::raisedAtThePromptTest()
{
    QuestionTracker line;
    ask(line);

    QuestionTracker blank;
    blank.receiveLine(RETIRE, true);
    blank.receiveLine(QStringLiteral("\r\n"), true);
    QVERIFY(blank.receivePrompt(GAME_PROMPT, true).has_value());

    QuestionTracker prompt;
    const auto question = prompt.receivePrompt(RETIRE + QLatin1Char(' '), true);
    QVERIFY(question.has_value());
    QCOMPARE(question->choices, (QStringList{"yes", "no"}));
}

void TestQuestionLines::droppedCandidateTest()
{
    QuestionTracker later;
    later.receiveLine(RETIRE, true);
    later.receiveLine(QStringLiteral("The rain stops."), true);
    QVERIFY(!later.receivePrompt(GAME_PROMPT, true).has_value());

    QuestionTracker speech;
    speech.receiveLine(RETIRE, false);
    QVERIFY(!speech.receivePrompt(GAME_PROMPT, true).has_value());
    QVERIFY(!speech.receivePrompt(RETIRE, false).has_value());

    QuestionTracker pager;
    pager.receiveLine(RETIRE, true);
    pager.receivePager();
    QVERIFY(!pager.receivePrompt(GAME_PROMPT, true).has_value());

    QuestionTracker answered;
    answered.receiveLine(RETIRE, true);
    answered.receiveCommand(SentCommand{"yes"});
    QVERIFY(!answered.receivePrompt(GAME_PROMPT, true).has_value());
}

void TestQuestionLines::closedTest()
{
    for (const char *const line : {"yes", "no", "look", ""}) {
        QuestionTracker tracker;
        ask(tracker);
        tracker.receiveCommand(SentCommand{line});
        QVERIFY2(!tracker.isOpen(), line);
        ask(tracker);
    }
}

void TestQuestionLines::drawnAgainTest()
{
    // On a line of its own, MUME's usual prompt says nothing of the question.
    QuestionTracker line;
    ask(line);
    line.receiveLine(QStringLiteral("Bob arrives."), true);
    QVERIFY(!line.receivePrompt(GAME_PROMPT, true).has_value());
    QVERIFY(line.isOpen());
    line.receiveLine(RETIRE, true);
    QVERIFY(!line.receivePrompt(GAME_PROMPT, true).has_value());
    QVERIFY(line.isOpen());
    const auto other = line.receivePrompt(QStringLiteral("Really? [y/n]"), true);
    QVERIFY(other.has_value());
    QCOMPARE(other->text, QStringLiteral("Really?"));

    // On the prompt itself, another prompt says that it is over, and an empty one nothing.
    QuestionTracker prompt;
    QVERIFY(prompt.receivePrompt(RETIRE, true).has_value());
    QVERIFY(!prompt.receivePrompt(RETIRE, true).has_value());
    QVERIFY(!prompt.receivePrompt(QStringLiteral(" "), true).has_value());
    QVERIFY(prompt.isOpen());
    QVERIFY(!prompt.receivePrompt(GAME_PROMPT, true).has_value());
    QVERIFY(!prompt.isOpen());
}

void TestQuestionLines::resetTest()
{
    QuestionTracker tracker;
    for (const ResetReason reason : {ResetReason::DISCONNECTED,
                                     ResetReason::CONNECTED,
                                     ResetReason::ECHO_OFF,
                                     ResetReason::XML_LOST}) {
        QVERIFY(tracker.resetsOn().has(reason));
    }
    QVERIFY(!tracker.resetsOn().has(ResetReason::LEFT_GAME));
    QVERIFY(!tracker.resetsOn().has(ResetReason::ENTERED_GAME));

    ask(tracker);
    tracker.reset();
    QVERIFY(!tracker.isOpen());
    tracker.receiveLine(RETIRE, true);
    tracker.reset();
    QVERIFY(!tracker.receivePrompt(GAME_PROMPT, true).has_value());
}

QTEST_MAIN(TestQuestionLines)
