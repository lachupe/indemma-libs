#pragma once
// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2019 The MMapper Authors

// The few text helpers of MMapper's src/global the readers use, under mumetext's own names so
// that a program linking MMapper's helpers as well has one definition of each.

#include "macros.h"

#include <string>
#include <string_view>

#include <QRegularExpression>
#include <QString>

namespace mumetext::text {

NODISCARD const QRegularExpression &ansiMarks();
/// MUME's ANSI colour marks taken out (MMapper's ParserUtils::removeAnsiMarksInPlace).
QString &removeAnsiMarksInPlace(QString &str);
QString &foldTypographyInPlace(QString &str);
NODISCARD std::string toStdStringUtf8(const QString &qs);
NODISCARD QString toQStringUtf8(std::string_view sv);
/// ' ', \t, \n, \v, \f or \r.
NODISCARD constexpr bool isAsciiSpace(const char c)
{
    return c == ' ' || (c >= '\t' && c <= '\r');
}

} // namespace mumetext::text
