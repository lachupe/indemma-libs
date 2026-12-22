#pragma once
// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 The MMapper Authors

#include "global/macros.h"

#include <cstdint>
#include <optional>
#include <vector>

#include <QString>

namespace mumeproto {

class NODISCARD WildcardPattern final
{
public:
    enum class NODISCARD PieceEnum : uint8_t {
        LITERAL,
        SPACES,
        SHORTEST,
        SHORTEST_SOME,
        LONGEST,
        NOT_QUOTE,
        NUMBER,
        WORD
    };
    struct NODISCARD Span final
    {
        qsizetype start = 0;
        qsizetype end = 0;
    };

private:
    struct NODISCARD Piece final
    {
        PieceEnum kind = PieceEnum::LITERAL;
        QString text;
    };
    class Match;

    std::vector<Piece> m_pieces;
    bool m_fromStart = false;
    bool m_toEnd = false;

public:
    void setFromStart() { m_fromStart = true; }
    void setToEnd() { m_toEnd = true; }
    void addLiteral(const QString &text);
    size_t addWildcard(PieceEnum kind);

    NODISCARD std::optional<std::vector<Span>> match(const QString &line) const;
};

} // namespace mumeproto
