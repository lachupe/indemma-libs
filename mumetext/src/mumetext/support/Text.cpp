// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2019 The MMapper Authors

#include "Text.h"

#include <QRegularExpression>

namespace mumetext::text {

QString &removeAnsiMarksInPlace(QString &str)
{
    static const QRegularExpression ansi("\x1B\\[[0-9;:]*[A-Za-z]");
    str.remove(ansi);
    return str;
}

std::string toStdStringUtf8(const QString &qs)
{
    return qs.toUtf8().toStdString();
}

QString toQStringUtf8(const std::string_view sv)
{
    return QString::fromUtf8(sv.data(), static_cast<qsizetype>(sv.size()));
}

} // namespace mumetext::text
