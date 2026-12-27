// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 The MMapper Authors

#include "SpeechParts.h"

#include <algorithm>
#include <cstdint>
#include <span>
#include <utility>

namespace {

struct NODISCARD Cut final
{
    int64_t element = 0;
    qsizetype line = 0;
    qsizetype plain = 0;
};

NODISCARD const XmlSpan *spanOf(const std::vector<XmlSpan> &spans, const int64_t element)
{
    const auto found = std::lower_bound(spans.begin(),
                                        spans.end(),
                                        element,
                                        [](const XmlSpan &span, const int64_t wanted) {
                                            return span.element < wanted;
                                        });
    return found != spans.end() && found->element == element ? &*found : nullptr;
}

NODISCARD bool isBlank(const QString &plain, const qsizetype start, const qsizetype end)
{
    return std::all_of(plain.begin() + start, plain.begin() + end, [](const QChar c) {
        return c.isSpace();
    });
}

NODISCARD std::vector<Cut> speechEnds(const LineFacts &read,
                                      const std::vector<XmlSpan> &spans,
                                      const std::vector<XmlSpan> &places)
{
    std::vector<Cut> cuts;
    std::vector<char> inSpeech(spans.size(), 0);
    for (size_t i = 0; i < spans.size(); ++i) {
        const XmlSpan &span = spans[i];
        const XmlSpan *const parent = spanOf(spans, span.parent);
        if (parent != nullptr && inSpeech[static_cast<size_t>(parent - spans.data())] != 0) {
            inSpeech[i] = 1;
            continue;
        }
        if (toXmlCategory(toXmlTag(span.name)) != XmlCategoryEnum::COMMUNICATION) {
            continue;
        }
        inSpeech[i] = 1;
        if (span.open) {
            continue;
        }
        const bool endedByPrompt = read.tags.contains(LineTagEnum::PROMPT) && span.continued
                                   && span.truncated && span.end == read.text.size();
        cuts.push_back(endedByPrompt ? Cut{span.element, span.start, places[i].start}
                                     : Cut{span.element, span.end, places[i].end});
    }
    return cuts;
}

NODISCARD std::vector<XmlSpan> spansWithin(const std::vector<XmlSpan> &places,
                                           const qsizetype from,
                                           const qsizetype to,
                                           const qsizetype wordsFrom,
                                           const qsizetype wordsLength)
{
    std::vector<XmlSpan> spans = places;
    for (XmlSpan &span : spans) {
        span.continued = span.continued || span.start < from;
        span.open = span.open || span.end > to;
    }
    clipXmlSpans(spans, wordsFrom, wordsLength);
    return spans;
}

} // namespace

std::vector<SpeechPart> splitAfterSpeech(const LineFacts &read,
                                         const QString &plain,
                                         const std::vector<XmlSpan> &spans,
                                         const std::vector<XmlElement> &elements,
                                         const bool commOpen)
{
    const std::vector<XmlSpan> places = plainXmlSpans(spans, read.text);
    std::vector<Cut> cuts = speechEnds(read, spans, places);
    const size_t closed = cuts.size();
    if (cuts.empty() || commOpen || !isBlank(plain, cuts.back().plain, plain.size())) {
        cuts.push_back(Cut{0, read.text.size(), plain.size()});
    } else {
        cuts.back().line = read.text.size();
        cuts.back().plain = plain.size();
    }

    qsizetype lineEnd = read.text.size();
    while (lineEnd > 0
           && (read.text.at(lineEnd - 1) == QLatin1Char('\n')
               || read.text.at(lineEnd - 1) == QLatin1Char('\r'))) {
        --lineEnd;
    }

    std::vector<SpeechPart> parts(cuts.size());
    const qsizetype readFrom = plain.size() - read.plain.size();
    Cut from;
    for (size_t i = 0; i < cuts.size(); ++i) {
        const Cut &to = cuts[i];
        const bool last = i + 1 == cuts.size();
        SpeechPart &part = parts[i];
        qsizetype start = std::min(std::max(from.plain, readFrom), to.plain);
        qsizetype end = to.plain;
        while (start < end && plain.at(start).isSpace()) {
            ++start;
        }
        while (end > start && plain.at(end - 1).isSpace()) {
            --end;
        }
        if (last && start < end) {
            part.facts = read;
        }
        part.facts.from = read.from;
        part.facts.to = read.to;
        part.facts.plain = plain.mid(start, end - start);
        part.facts.text = read.text.mid(from.line, to.line - from.line);
        if (!last) {
            part.facts.text += read.text.mid(lineEnd);
        }
        part.facts.xml = spansWithin(places, from.plain, to.plain, start, end - start);
        part.commOpen = last && commOpen;
        part.always = i < closed && (!last || start == end);
        from = to;
    }

    size_t at = 0;
    for (const XmlElement &element : elements) {
        const XmlSpan *const span = spanOf(spans, element.id);
        while (at + 1 < parts.size() && span != nullptr && element.id != cuts[at].element
               && span->end > cuts[at].line) {
            ++at;
        }
        tagElements(parts[at].facts, std::span{&element, 1});
        if (at + 1 < parts.size() && element.id == cuts[at].element) {
            ++at;
        }
    }
    return parts;
}
