// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2019 The MMapper Authors

#include "Text.h"

#include <QRegularExpression>

namespace mumetext::text {

const QRegularExpression &ansiMarks()
{
    static const QRegularExpression ansi(
        R"(\x1B\[[0-9;:]*[A-Za-z]|\x1B\][^\x07\x1B]*(?:\x07|\x1B\\))");
    return ansi;
}

QString &removeAnsiMarksInPlace(QString &str)
{
    str.remove(ansiMarks());
    return str;
}

namespace {

NODISCARD constexpr char16_t foldTypography(const char16_t c)
{
    switch (c) {
    case 0x0096:
    case 0x0097:
    case 0x2013:
    case 0x2014:
        return u'-';
    case 0x0082:
    case 0x0091:
    case 0x0092:
    case 0x2018:
    case 0x2019:
    case 0x201A:
    case 0x201B:
        return u'\'';
    case 0x0084:
    case 0x0093:
    case 0x0094:
    case 0x201C:
    case 0x201D:
    case 0x201E:
    case 0x201F:
        return u'"';
    case 0x0095:
    case 0x2022:
        return u'*';
    case 0x202F:
        return 0x00A0;
    case 0x008B:
    case 0x2039:
        return u'<';
    case 0x009B:
    case 0x203A:
        return u'>';
    default:
        return c;
    }
}

} // namespace

QString &foldTypographyInPlace(QString &str)
{
    for (qsizetype i = 0; i < str.size(); ++i) {
        const char16_t c = str.at(i).unicode();
        if (const char16_t folded = foldTypography(c); folded != c) {
            str[i] = QChar{folded};
        }
    }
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
