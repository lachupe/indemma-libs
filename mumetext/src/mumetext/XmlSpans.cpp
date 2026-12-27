// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 The MMapper Authors

#include "XmlSpans.h"

#include "support/Text.h"

#include <algorithm>
#include <iterator>
#include <utility>

#include <QRegularExpression>

void RemovedRanges::remove(const qsizetype start, const qsizetype length)
{
    const qsizetype before = m_ranges.empty() ? 0
                                              : m_ranges.back().removedBefore + m_ranges.back().end
                                                    - m_ranges.back().start;
    m_ranges.push_back(Range{start, start + length, before});
}

qsizetype RemovedRanges::positionAfter(const qsizetype position) const
{
    const auto next = std::upper_bound(m_ranges.begin(),
                                       m_ranges.end(),
                                       position,
                                       [](const qsizetype at, const Range &range) {
                                           return at < range.start;
                                       });
    if (next == m_ranges.begin()) {
        return position;
    }
    const Range &last = *std::prev(next);
    return position - last.removedBefore - (std::min(position, last.end) - last.start);
}

void RemovedRanges::applyTo(std::vector<XmlSpan> &spans) const
{
    if (empty()) {
        return;
    }
    for (XmlSpan &span : spans) {
        span.start = positionAfter(span.start);
        span.end = positionAfter(span.end);
    }
}

void clipXmlSpans(std::vector<XmlSpan> &spans, const qsizetype start, const qsizetype length)
{
    for (XmlSpan &span : spans) {
        span.start = std::clamp<qsizetype>(span.start - start, 0, length);
        span.end = std::clamp<qsizetype>(span.end - start, 0, length);
    }
}

std::vector<XmlSpan> plainXmlSpans(std::vector<XmlSpan> spans, const QString &line)
{
    if (spans.empty() || !line.contains(QChar{0x1B})) {
        return spans;
    }
    RemovedRanges marks;
    QRegularExpressionMatchIterator found = mumetext::text::ansiMarks().globalMatch(line);
    while (found.hasNext()) {
        const QRegularExpressionMatch mark = found.next();
        marks.remove(mark.capturedStart(), mark.capturedLength());
    }
    marks.applyTo(spans);
    return spans;
}

std::vector<XmlSpan> tailXmlSpans(std::vector<XmlSpan> spans,
                                  const QString &plain,
                                  const qsizetype tailLength)
{
    qsizetype end = plain.size();
    while (end > 0 && plain.at(end - 1).isSpace()) {
        --end;
    }
    clipXmlSpans(spans, end - tailLength, tailLength);
    return spans;
}

void joinXmlSpans(std::vector<XmlSpan> &held, std::vector<XmlSpan> next, const qsizetype shift)
{
    for (XmlSpan &span : next) {
        span.start += shift;
        span.end += shift;
        if (span.continued) {
            const auto same = std::lower_bound(held.begin(),
                                               held.end(),
                                               span.element,
                                               [](const XmlSpan &one, const int64_t element) {
                                                   return one.element < element;
                                               });
            if (same != held.end() && same->element == span.element) {
                if (!span.empty()) {
                    same->start = same->empty() ? span.start : same->start;
                    same->end = span.end;
                }
                same->open = span.open;
                same->truncated = same->truncated || span.truncated;
                continue;
            }
        }
        held.push_back(std::move(span));
    }
}

const XmlSpan *innermostXmlSpan(const std::vector<XmlSpan> &spans,
                                const qsizetype start,
                                const qsizetype end)
{
    const auto found = std::find_if(spans.rbegin(), spans.rend(), [start, end](const XmlSpan &span) {
        return !span.empty() && span.start <= start && end <= span.end;
    });
    return found == spans.rend() ? nullptr : &*found;
}
