#pragma once
// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 The MMapper Authors

#include "global/macros.h"

#include <QObject>

class NODISCARD_QOBJECT TestWildcardPattern final : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    static void sameAsRegularExpressionTest();
    static void manyWildcardsTest();
};
