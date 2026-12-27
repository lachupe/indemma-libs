// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 The MMapper Authors

#include "PowwowPattern.h"

#include "mumetext/support/Text.h"

#include <algorithm>

#include <QRegularExpression>

namespace mumeproto {

namespace {

using PieceEnum = WildcardPattern::PieceEnum;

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
    QString piece;
    QString longest;
    int at = 0;
    if (text.startsWith(QLatin1Char('^'))) {
        out.m_pattern.setFromStart();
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
            out.m_pattern.addLiteral(QString(text[at + 1]));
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
            const PieceEnum kind = c == QLatin1Char('$') ? PieceEnum::WORD
                                   : last                ? PieceEnum::LONGEST
                                                         : PieceEnum::SHORTEST;
            out.m_slotPieces.push_back(out.m_pattern.addWildcard(kind));
            at += 2;
            continue;
        }
        piece += c;
        out.m_pattern.addLiteral(QString(c));
        at += 1;
    }
    if (piece.size() > longest.size()) {
        longest = piece;
    }
    out.m_literal = longest;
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
    return m_pattern.match(line).has_value();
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
    const auto found = m_pattern.match(line);
    if (!found.has_value()) {
        return std::nullopt;
    }
    PowwowCaptures out;
    out[0] = line;
    if (spans != nullptr) {
        spans->fill(PowwowSpan{});
        (*spans)[0] = PowwowSpan{0, static_cast<int>(line.size())};
    }
    for (size_t i = 0; i < m_slotOrder.size(); ++i) {
        const size_t slot = static_cast<size_t>(m_slotOrder[i]);
        const WildcardPattern::Span span = (*found)[m_slotPieces[i]];
        out[slot] = line.mid(span.start, span.end - span.start);
        if (spans != nullptr) {
            (*spans)[slot] = PowwowSpan{static_cast<int>(span.start), static_cast<int>(span.end)};
        }
    }
    return out;
}

QString cleanLine(const QString &plain, std::vector<XmlSpan> *const xml)
{
    QString line = plain;
    mumetext::text::foldTypographyInPlace(line);
    const bool placed = xml != nullptr && !xml->empty();
    if (placed) {
        RemovedRanges returns;
        for (qsizetype at = line.indexOf(QLatin1Char('\r')); at >= 0;
             at = line.indexOf(QLatin1Char('\r'), at + 1)) {
            returns.remove(at, 1);
        }
        returns.applyTo(*xml);
    }
    line.remove(QLatin1Char('\r'));
    qsizetype skipped = 0;
    if (placed) {
        while (skipped < line.size() && line[skipped].isSpace()) {
            ++skipped;
        }
    }
    line = line.trimmed();
    const auto finish = [&]() {
        if (placed) {
            clipXmlSpans(*xml, skipped, line.size());
        }
        return line;
    };
    if (line.isEmpty()) {
        return finish();
    }
    const QChar first = line[0];
    if (first != QLatin1Char('*') && first != QLatin1Char('o') && first != QLatin1Char('!')
        && first != QLatin1Char(')')) {
        return finish();
    }
    QRegularExpressionMatch found = promptPattern().match(line);
    while (found.hasMatch() && found.capturedEnd() < line.size()) {
        qsizetype cut = found.capturedEnd();
        while (cut < line.size() && line[cut].isSpace()) {
            ++cut;
        }
        skipped += cut;
        line = line.mid(cut);
        found = promptPattern().match(line);
    }
    return finish();
}

} // namespace mumeproto
