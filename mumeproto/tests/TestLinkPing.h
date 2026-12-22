#pragma once
// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 The MMapper Authors

#include "global/macros.h"

#include <QObject>

class NODISCARD_QOBJECT TestLinkPing final : public QObject
{
    Q_OBJECT

public:
    TestLinkPing() = default;
    ~TestLinkPing() override = default;

private Q_SLOTS:
    static void pingAndAnswerTest();
    static void inFlightTest();
    static void timeoutTest();
    static void neverAnsweredTest();
    static void userPingTest();
    static void noConnectionTest();
    static void resetTest();
};
