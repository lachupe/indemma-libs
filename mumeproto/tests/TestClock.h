#pragma once
// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2019 The MMapper Authors

#include "global/macros.h"

#include <QObject>

class NODISCARD_QOBJECT TestClock final : public QObject
{
    Q_OBJECT

public:
    TestClock();
    ~TestClock() final;

private Q_SLOTS:
    // MumeClock
    void mumeClockTest();
    void parseMumeTimeTest();
    void getMumeMonthTest();
    void parseWeatherTest();
    void parseWeatherClockSkewTest();
    void parseWeatherNearestHourTest();
    void parseWeatherOffTickTest();
    void parseClockTimeTest();
    void precsionTimeoutTest();
    void moonClockTest();
};
