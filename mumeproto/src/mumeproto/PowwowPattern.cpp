// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 The MMapper Authors

#include "PowwowPattern.h"

#include "mumetext/support/Text.h"

#include <algorithm>

namespace mumeproto {

namespace {

NODISCARD bool isSlotDigit(const QChar c)
{
    return c >= QLatin1Char('1') && c <= QLatin1Char('9');
}

NODISCARD const QRegularExpression &promptPattern()
{
    static const QRegularExpression pattern(
        QStringLiteral(R"(^[*o!)][\[#.f(<%~WU+=O:]?(?: [^>\n]{0,160})?>)"));
    return pattern;
}

} // namespace

PowwowPattern PowwowPattern::compile(const QString &text)
{
    PowwowPattern out;
    QString expression;
    QString piece;
    QString longest;
    int at = 0;
    if (text.startsWith(QLatin1Char('^'))) {
        expression = QStringLiteral("^");
        at = 1;
    }
    if (text.mid(at).trimmed().isEmpty()) {
        out.m_error = QStringLiteral("an empty pattern");
        return out;
    }
    const int size = static_cast<int>(text.size());
    while (at < size) {
        const QChar c = text[at];
        if (c == QLatin1Char('\\') && at + 1 < size) {
            piece += text[at + 1];
            expression += QRegularExpression::escape(QString(text[at + 1]));
            at += 2;
            continue;
        }
        if ((c == QLatin1Char('$') || c == QLatin1Char('&')) && at + 1 < size
            && isSlotDigit(text[at + 1])) {
            const int slot = text[at + 1].digitValue();
            if (std::find(out.m_slotOrder.begin(), out.m_slotOrder.end(), slot)
                != out.m_slotOrder.end()) {
                out.m_error = QStringLiteral("%1%2 stands twice").arg(c).arg(slot);
                out.m_slotOrder.clear();
                return out;
            }
            out.m_slotOrder.push_back(slot);
            if (piece.size() > longest.size()) {
                longest = piece;
            }
            piece.clear();
            const bool last = at + 2 >= size;
            if (c == QLatin1Char('$')) {
                expression += QStringLiteral("(\\S+)");
            } else {
                expression += last ? QStringLiteral("(.*)") : QStringLiteral("(.*?)");
            }
            at += 2;
            continue;
        }
        piece += c;
        expression += QRegularExpression::escape(QString(c));
        at += 1;
    }
    if (piece.size() > longest.size()) {
        longest = piece;
    }
    out.m_literal = longest;
    out.m_regex = QRegularExpression(expression);
    if (!out.m_regex.isValid()) {
        out.m_error = out.m_regex.errorString();
    } else {
        out.m_regex.optimize();
    }
    return out;
}

QString PowwowPattern::literalText(const QString &text)
{
    QString out;
    const int size = static_cast<int>(text.size());
    for (int i = 0; i < size; ++i) {
        const QChar c = text[i];
        const QChar next = i + 1 < size ? text[i + 1] : QChar();
        if (c == QLatin1Char('\\')
            || ((c == QLatin1Char('$') || c == QLatin1Char('&')) && isSlotDigit(next))
            || (i == 0 && c == QLatin1Char('^'))) {
            out += QLatin1Char('\\');
        }
        out += c;
    }
    return out;
}

bool PowwowPattern::matches(const QString &line) const
{
    if (!valid()) {
        return false;
    }
    if (!m_literal.isEmpty() && !line.contains(m_literal)) {
        return false;
    }
    return m_regex.match(line).hasMatch();
}

std::optional<PowwowCaptures> PowwowPattern::captures(const QString &line) const
{
    return captures(line, nullptr);
}

std::optional<PowwowCaptures> PowwowPattern::captures(const QString &line,
                                                      std::array<PowwowSpan, 10> *const spans) const
{
    if (!valid()) {
        return std::nullopt;
    }
    if (!m_literal.isEmpty() && !line.contains(m_literal)) {
        return std::nullopt;
    }
    const QRegularExpressionMatch found = m_regex.match(line);
    if (!found.hasMatch()) {
        return std::nullopt;
    }
    PowwowCaptures out;
    out[0] = line;
    if (spans != nullptr) {
        spans->fill(PowwowSpan{});
        (*spans)[0] = PowwowSpan{0, static_cast<int>(line.size())};
    }
    for (size_t i = 0; i < m_slotOrder.size(); ++i) {
        const int group = static_cast<int>(i) + 1;
        const size_t slot = static_cast<size_t>(m_slotOrder[i]);
        out[slot] = found.captured(group);
        if (spans != nullptr) {
            (*spans)[slot] = PowwowSpan{static_cast<int>(found.capturedStart(group)),
                                        static_cast<int>(found.capturedEnd(group))};
        }
    }
    return out;
}

QString cleanLine(const QString &plain)
{
    QString line = plain;
    mumetext::text::foldTypographyInPlace(line);
    line.remove(QLatin1Char('\r'));
    line = line.trimmed();
    if (line.isEmpty()) {
        return line;
    }
    const QChar first = line[0];
    if (first != QLatin1Char('*') && first != QLatin1Char('o') && first != QLatin1Char('!')
        && first != QLatin1Char(')')) {
        return line;
    }
    QRegularExpressionMatch found = promptPattern().match(line);
    while (found.hasMatch() && found.capturedEnd() < line.size()) {
        line = line.mid(found.capturedEnd());
        int skip = 0;
        while (skip < line.size() && line[skip].isSpace()) {
            ++skip;
        }
        line = line.mid(skip);
        found = promptPattern().match(line);
    }
    return line;
}

} // namespace mumeproto
