#pragma once
// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 The MMapper Authors

#include "global/macros.h"
#include "mumeproto/WildcardPattern.h"
#include "mumetext/XmlSpans.h"

#include <array>
#include <optional>
#include <vector>

#include <QString>

namespace mumeproto {

using PowwowCaptures = std::array<QString, 10>;

struct NODISCARD PowwowSpan final
{
    int start = -1;
    int end = -1;
    NODISCARD bool valid() const { return start >= 0 && end > start; }
};

class NODISCARD SpokenLine final
{
private:
    QString m_line;
    QString m_masked;
    std::vector<PowwowSpan> m_words;

public:
    SpokenLine(const QString &line, const std::vector<XmlSpan> &xml);

    NODISCARD const QString &line() const { return m_line; }
    NODISCARD const QString &masked() const { return m_masked; }
    NODISCARD bool hasWords() const { return !m_words.empty(); }
    NODISCARD bool isSaid(int at) const;
};

class NODISCARD PowwowPattern final
{
private:
    WildcardPattern m_pattern;
    QString m_literal;
    std::vector<int> m_slotOrder;
    std::vector<size_t> m_slotPieces;
    QString m_error;

public:
    NODISCARD static PowwowPattern compile(const QString &text);
    NODISCARD static QString literalText(const QString &text);

    NODISCARD bool valid() const { return m_error.isEmpty(); }
    NODISCARD const QString &error() const { return m_error; }
    NODISCARD const QString &literal() const { return m_literal; }
    NODISCARD const std::vector<int> &slotOrder() const { return m_slotOrder; }

    NODISCARD bool matches(const QString &line) const;
    NODISCARD std::optional<PowwowCaptures> captures(const QString &line) const;
    NODISCARD std::optional<PowwowCaptures> captures(const QString &line,
                                                     std::array<PowwowSpan, 10> *spans,
                                                     int *from = nullptr) const;
    NODISCARD std::optional<PowwowCaptures> capturesUnsaid(const SpokenLine &spoken,
                                                           std::array<PowwowSpan, 10> *spans) const;

private:
    using Pieces = std::vector<WildcardPattern::Span>;
    NODISCARD std::optional<Pieces> piecesIn(const QString &line) const;
    NODISCARD PowwowCaptures capturesOf(const Pieces &pieces,
                                        const QString &line,
                                        std::array<PowwowSpan, 10> *spans) const;
    NODISCARD bool namesUnsaid(const Pieces &pieces, const SpokenLine &spoken) const;
};

NODISCARD QString cleanLine(const QString &plain, std::vector<XmlSpan> *xml = nullptr);

} // namespace mumeproto
