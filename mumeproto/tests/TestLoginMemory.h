#pragma once
// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 The MMapper Authors

#include "global/macros.h"

#include <QObject>

class NODISCARD_QOBJECT TestLoginMemory final : public QObject
{
    Q_OBJECT

public:
    TestLoginMemory() = default;
    ~TestLoginMemory() override = default;

private Q_SLOTS:
    static void rememberLoginTest();
    static void hostStorageTest();
    static void noKeychainTest();
};
