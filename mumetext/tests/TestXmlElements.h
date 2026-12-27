#pragma once
// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 The MMapper Authors

#include "mumetext/support/macros.h"

#include <QObject>

class NODISCARD_QOBJECT TestXmlElements final : public QObject
{
    Q_OBJECT

public:
    TestXmlElements() = default;
    ~TestXmlElements() override = default;

private Q_SLOTS:
    static void tagNamesTest();
    static void simpleElementTest();
    static void manyChildrenTest();
    static void nestedElementTest();
    static void attributesTest();
    static void selfClosingTest();
    static void unknownTagTest();
    static void strayCloseTest();
    static void mismatchedCloseTest();
    static void textOutsideElementsTest();
    static void multiLineElementTest();
    static void resetTest();
    static void depthLimitTest();
    static void textLimitTest();
    static void movementDirectionTest();
    static void moverNameTest();
    static void plainMovementTest();
    static void speechTest();
    static void promptEndsSpeechTest();
    static void spanRepeatedWordsTest();
    static void spanLinesTest();
    static void spanLossTest();
    static void spanLimitsTest();
    static void spanAnsiTest();
    static void spanTailTest();
    static void spanJoinTest();
    static void spanUnrecordedTest();
};
