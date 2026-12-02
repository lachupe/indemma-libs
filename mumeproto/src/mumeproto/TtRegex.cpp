// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 The MMapper Authors

#include "TtRegex.h"

#include <vector>

namespace mumeproto {

std::optional<std::string> checkTtPatternRegexes(const TtPattern &pattern)
{
    for (const auto &s : pattern.segments) {
        if (s.kind != TtSegmentKind::Regex) {
            continue;
        }
        const QRegularExpression re{QString::fromStdString(s.text)};
        if (!re.isValid()) {
            return "bad regex {" + s.text + "}: " + re.errorString().toStdString() + " at "
                   + std::to_string(re.patternErrorOffset());
        }
    }
    return std::nullopt;
}

QRegularExpression toQRegularExpression(const TtPattern &pattern)
{
    QRegularExpression::PatternOptions opts = QRegularExpression::NoPatternOption;
    if (pattern.caseInsensitive) {
        opts |= QRegularExpression::CaseInsensitiveOption;
    }
    return QRegularExpression{QString::fromStdString(pattern.regexSource()), opts};
}

std::optional<QStringList> matchTtPatternReference(const TtPattern &pattern,
                                                   const QRegularExpression &re,
                                                   const QString &text)
{
    if (!re.isValid()) {
        return std::nullopt;
    }
    const QRegularExpressionMatch m = re.match(text);
    if (!m.hasMatch()) {
        return std::nullopt;
    }
    const std::vector<int> groupArg = pattern.groupArgs();
    QStringList args;
    for (int a = 0; a <= pattern.maxArg; ++a) {
        args.append(QString{});
    }
    args[0] = m.captured(0);
    for (int g = 1; g <= m.lastCapturedIndex() && g < static_cast<int>(groupArg.size()); ++g) {
        if (const int a = groupArg[static_cast<size_t>(g)]; a > 0) {
            args[a] = m.captured(g);
        }
    }
    return args;
}

} // namespace mumeproto
