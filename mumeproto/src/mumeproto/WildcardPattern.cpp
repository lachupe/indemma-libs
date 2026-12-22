// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 The MMapper Authors

#include "WildcardPattern.h"

#include <algorithm>
#include <utility>

namespace mumeproto {

namespace {

using PieceEnum = WildcardPattern::PieceEnum;

NODISCARD bool isSpace(const QChar c)
{
    const char16_t u = c.unicode();
    return u == u' ' || (u >= u'\t' && u <= u'\r');
}

NODISCARD bool isDigit(const QChar c)
{
    return c >= QLatin1Char('0') && c <= QLatin1Char('9');
}

NODISCARD bool splitsPair(const QString &line, const qsizetype at)
{
    return at > 0 && at < line.size() && line[at].isLowSurrogate()
           && line[at - 1].isHighSurrogate();
}

NODISCARD bool runsOver(const PieceEnum kind, const QChar c)
{
    switch (kind) {
    case PieceEnum::SPACES:
        return isSpace(c);
    case PieceEnum::WORD:
        return !isSpace(c);
    case PieceEnum::NOT_QUOTE:
        return c != QLatin1Char('\'');
    case PieceEnum::LONGEST:
        return c != QLatin1Char('\n');
    case PieceEnum::NUMBER:
    case PieceEnum::LITERAL:
    case PieceEnum::SHORTEST:
    case PieceEnum::SHORTEST_SOME:
        break;
    }
    return false;
}

NODISCARD std::vector<qsizetype> endsOfRuns(const PieceEnum kind, const QString &line)
{
    const qsizetype size = line.size();
    std::vector<qsizetype> ends(static_cast<size_t>(size) + 1);
    const auto end = [&ends](const qsizetype at) -> qsizetype & {
        return ends[static_cast<size_t>(at)];
    };
    end(size) = size;
    for (qsizetype at = size - 1; at >= 0; --at) {
        end(at) = at;
        if (kind != PieceEnum::NUMBER) {
            if (runsOver(kind, line[at])) {
                end(at) = end(at + 1);
            }
        } else if (isDigit(line[at])) {
            if (at + 1 < size && isDigit(line[at + 1])) {
                end(at) = end(at + 1);
            } else if (at + 2 < size
                       && (line[at + 1] == QLatin1Char('.') || line[at + 1] == QLatin1Char(','))
                       && isDigit(line[at + 2])) {
                end(at) = end(at + 2);
            } else {
                end(at) = at + 1;
            }
        }
    }
    return ends;
}

} // namespace

class WildcardPattern::Match final
{
private:
    struct NODISCARD Runs final
    {
        std::vector<qsizetype> ends;
        std::vector<qsizetype> failedFrom;
    };

    const std::vector<Piece> &m_pieces;
    const QString &m_line;
    const bool m_toEnd;
    const size_t m_width;
    std::vector<bool> m_failed;
    std::vector<Runs> m_runs;
    std::vector<Span> m_spans;

public:
    Match(const WildcardPattern &pattern, const QString &line)
        : m_pieces{pattern.m_pieces}
        , m_line{line}
        , m_toEnd{pattern.m_toEnd}
        , m_width{static_cast<size_t>(line.size()) + 1}
        , m_failed(m_pieces.size() * m_width)
        , m_runs(m_pieces.size())
        , m_spans(m_pieces.size())
    {}

    NODISCARD bool matches(const size_t index, const qsizetype at)
    {
        if (index == m_pieces.size()) {
            return !m_toEnd || at == m_line.size();
        }
        const Piece &piece = m_pieces[index];
        m_spans[index].start = at;
        switch (piece.kind) {
        case PieceEnum::LITERAL:
            return QStringView{m_line}.sliced(at).startsWith(piece.text)
                   && accept(index, at + piece.text.size());
        case PieceEnum::SHORTEST:
            return matchesShortest(index, at);
        case PieceEnum::SHORTEST_SOME:
            return canStep(at) && matchesShortest(index, step(at));
        case PieceEnum::LONGEST:
        case PieceEnum::NOT_QUOTE:
            return matchesRun(index, at, at);
        case PieceEnum::SPACES:
        case PieceEnum::WORD:
            return matchesRun(index, at, at + 1);
        case PieceEnum::NUMBER: {
            const bool minus = at < m_line.size() && m_line[at] == QLatin1Char('-');
            const qsizetype digits = minus ? at + 1 : at;
            return matchesRun(index, digits, digits + 1);
        }
        }
        return false;
    }

    NODISCARD std::vector<Span> takeSpans() { return std::move(m_spans); }

private:
    NODISCARD bool canStep(const qsizetype at) const
    {
        return at < m_line.size() && m_line[at] != QLatin1Char('\n');
    }
    NODISCARD qsizetype step(const qsizetype at) const
    {
        return splitsPair(m_line, at + 1) ? at + 2 : at + 1;
    }

    NODISCARD bool accept(const size_t index, const qsizetype end)
    {
        if (!matches(index + 1, end)) {
            return false;
        }
        m_spans[index].end = end;
        return true;
    }

    NODISCARD bool matchesShortest(const size_t index, qsizetype at)
    {
        while (true) {
            const size_t state = index * m_width + static_cast<size_t>(at);
            if (m_failed[state]) {
                return false;
            }
            if (accept(index, at)) {
                return true;
            }
            m_failed[state] = true;
            if (!canStep(at)) {
                return false;
            }
            at = step(at);
        }
    }

    NODISCARD bool matchesRun(const size_t index, const qsizetype from, const qsizetype shortest)
    {
        if (from > m_line.size()) {
            return false;
        }
        const PieceEnum kind = m_pieces[index].kind;
        Runs &runs = m_runs[index];
        if (runs.ends.empty()) {
            runs.ends = endsOfRuns(kind, m_line);
            runs.failedFrom.assign(m_width, m_line.size() + 1);
        }
        const qsizetype end = runs.ends[static_cast<size_t>(from)];
        qsizetype &failedFrom = runs.failedFrom[static_cast<size_t>(end)];
        for (qsizetype at = std::min(end, failedFrom - 1); at >= shortest; --at) {
            const bool possible = kind == PieceEnum::NUMBER ? isDigit(m_line[at - 1])
                                                            : !splitsPair(m_line, at);
            if (possible && accept(index, at)) {
                return true;
            }
            failedFrom = at;
        }
        return false;
    }
};

void WildcardPattern::addLiteral(const QString &text)
{
    if (!m_pieces.empty() && m_pieces.back().kind == PieceEnum::LITERAL) {
        m_pieces.back().text += text;
    } else {
        m_pieces.push_back(Piece{PieceEnum::LITERAL, text});
    }
}

size_t WildcardPattern::addWildcard(const PieceEnum kind)
{
    if (kind != PieceEnum::LONGEST || m_pieces.empty()
        || m_pieces.back().kind != PieceEnum::LONGEST) {
        m_pieces.push_back(Piece{kind, QString{}});
    }
    return m_pieces.size() - 1;
}

std::optional<std::vector<WildcardPattern::Span>> WildcardPattern::match(const QString &line) const
{
    if ((m_fromStart && !m_pieces.empty() && m_pieces.front().kind == PieceEnum::LITERAL
         && !line.startsWith(m_pieces.front().text))
        || (m_toEnd && !m_pieces.empty() && m_pieces.back().kind == PieceEnum::LITERAL
            && !line.endsWith(m_pieces.back().text))) {
        return std::nullopt;
    }
    Match match{*this, line};
    const qsizetype last = m_fromStart ? 0 : line.size();
    for (qsizetype at = 0; at <= last; ++at) {
        if (!splitsPair(line, at) && match.matches(0, at)) {
            return match.takeSpans();
        }
    }
    return std::nullopt;
}

} // namespace mumeproto
