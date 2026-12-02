#pragma once
// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 The MMapper Authors

// A compiled tt++ pattern (TtPattern.h) as a QRegularExpression: the check of its embedded
// `{regex}` parts, and the reference match the line engine's own matcher is tested against
// (ADR 0213 item 1: "0 wrong against PCRE2").

#include "TtPattern.h"

#include <optional>
#include <string>

#include <QRegularExpression>
#include <QString>
#include <QStringList>

namespace mumeproto {

/// Every embedded `{regex}` of the pattern compiles; else the first error, naming the part.
[[nodiscard]] std::optional<std::string> checkTtPatternRegexes(const TtPattern &pattern);

/// The whole pattern as one QRegularExpression (case-insensitive with `%i`). Invalid when an
/// embedded regex is bad (see checkTtPatternRegexes()).
[[nodiscard]] QRegularExpression toQRegularExpression(const TtPattern &pattern);

/// A reference match: the arguments (`[0]` the whole match, `[N]` the text of %N or of the
/// N-th stored wildcard; `maxArg + 1` entries) or nothing.
[[nodiscard]] std::optional<QStringList> matchTtPatternReference(const TtPattern &pattern,
                                                                 const QRegularExpression &re,
                                                                 const QString &text);

} // namespace mumeproto
