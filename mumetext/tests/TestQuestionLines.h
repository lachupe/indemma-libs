#pragma once
// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 The MMapper Authors

#include "mumetext/support/macros.h"

#include <QObject>

class NODISCARD_QOBJECT TestQuestionLines final : public QObject
{
    Q_OBJECT

public:
    TestQuestionLines() = default;
    ~TestQuestionLines() override = default;

private Q_SLOTS:
    static void parseTest();
    static void notQuestionsTest();
    static void raisedAtThePromptTest();
    static void droppedCandidateTest();
    static void closedTest();
    static void drawnAgainTest();
    static void resetTest();
};
