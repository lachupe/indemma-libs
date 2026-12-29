// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 The MMapper Authors

#include "PowwowPattern.h"

#include "mumetext/XmlElement.h"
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

std::optional<PowwowPattern::Pieces> PowwowPattern::piecesIn(const QString &line) const
{
    if (!valid() || (!m_literal.isEmpty() && !line.contains(m_literal))) {
        return std::nullopt;
    }
    return m_pattern.match(line);
}

PowwowCaptures PowwowPattern::capturesOf(const Pieces &pieces,
                                         const QString &line,
                                         std::array<PowwowSpan, 10> *const spans) const
{
    PowwowCaptures out;
    out[0] = line;
    if (spans != nullptr) {
        spans->fill(PowwowSpan{});
        (*spans)[0] = PowwowSpan{0, static_cast<int>(line.size())};
    }
    for (size_t i = 0; i < m_slotOrder.size(); ++i) {
        const size_t slot = static_cast<size_t>(m_slotOrder[i]);
        const WildcardPattern::Span span = pieces[m_slotPieces[i]];
        out[slot] = line.mid(span.start, span.end - span.start);
        if (spans != nullptr) {
            (*spans)[slot] = PowwowSpan{static_cast<int>(span.start), static_cast<int>(span.end)};
        }
    }
    return out;
}

std::optional<PowwowCaptures> PowwowPattern::captures(const QString &line,
                                                      std::array<PowwowSpan, 10> *const spans,
                                                      int *const from) const
{
    const std::optional<Pieces> pieces = piecesIn(line);
    if (!pieces.has_value()) {
        return std::nullopt;
    }
    if (from != nullptr) {
        *from = static_cast<int>(pieces->front().start);
    }
    return capturesOf(*pieces, line, spans);
}

bool PowwowPattern::namesUnsaid(const Pieces &pieces, const SpokenLine &spoken) const
{
    for (size_t i = 0; i < pieces.size(); ++i) {
        if (std::find(m_slotPieces.begin(), m_slotPieces.end(), i) != m_slotPieces.end()) {
            continue;
        }
        for (qsizetype at = pieces[i].start; at < pieces[i].end; ++at) {
            if (spoken.line().at(at).isLetter() && !spoken.isSaid(static_cast<int>(at))) {
                return true;
            }
        }
    }
    return false;
}

std::optional<PowwowCaptures> PowwowPattern::capturesUnsaid(
    const SpokenLine &spoken, std::array<PowwowSpan, 10> *const spans) const
{
    if (!spoken.hasWords()) {
        return captures(spoken.line(), spans);
    }
    for (const QString *const seen : {&spoken.line(), &spoken.masked()}) {
        const std::optional<Pieces> pieces = piecesIn(*seen);
        if (pieces.has_value() && namesUnsaid(*pieces, spoken)) {
            return capturesOf(*pieces, spoken.line(), spans);
        }
    }
    return std::nullopt;
}

SpokenLine::SpokenLine(const QString &line, const std::vector<XmlSpan> &xml)
    : m_line{line}
{
    for (const XmlSpan &span : xml) {
        const XmlTagEnum tag = toXmlTag(span.name);
        if (span.empty() || toXmlCategory(tag) != XmlCategoryEnum::COMMUNICATION
            || tag == XmlTagEnum::SOCIAL) {
            continue;
        }
        qsizetype start = span.start;
        if (!span.continued && tag != XmlTagEnum::EMOTE) {
            const QStringView said = QStringView{m_line}.sliced(span.start, span.end - span.start);
            const qsizetype single = said.indexOf(QLatin1String(" '"));
            const qsizetype twice = said.indexOf(QLatin1String(" \""));
            const qsizetype quote = single < 0 ? twice
                                               : (twice < 0 ? single : std::min(single, twice));
            if (quote < 0) {
                continue;
            }
            start += quote + 1;
        }
        m_words.push_back(PowwowSpan{static_cast<int>(start), static_cast<int>(span.end)});
    }
    if (m_words.empty()) {
        return;
    }
    m_masked = m_line;
    for (const PowwowSpan &words : m_words) {
        for (int at = words.start; at < words.end; ++at) {
            if (m_masked.at(at).isLetterOrNumber()) {
                m_masked[at] = QChar{0xE000};
            }
        }
    }
}

bool SpokenLine::isSaid(const int at) const
{
    return std::any_of(m_words.begin(), m_words.end(), [at](const PowwowSpan &words) {
        return words.start <= at && at < words.end;
    });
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
