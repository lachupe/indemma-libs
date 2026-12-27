// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 The MMapper Authors

#include "XmlElementTracker.h"

#include "LineText.h"
#include "support/Text.h"

#include <algorithm>
#include <utility>

namespace {

/// The tag name is whatever precedes the first space or slash.
NODISCARD QString tagNameOf(const QString &tagBody)
{
    qsizetype end = 0;
    while (end < tagBody.length()) {
        const QChar c = tagBody.at(end);
        if (c.isSpace() || c == QChar{'/'}) {
            break;
        }
        ++end;
    }
    return tagBody.left(end).toLower();
}

NODISCARD bool hasWords(const QString &text)
{
    return !line_text::plainOf(text).trimmed().isEmpty();
}

} // namespace

void XmlElementTracker::receiveTag(const QString &rawTagBody)
{
    QString tagBody = rawTagBody.trimmed();
    mumetext::text::foldTypographyInPlace(tagBody);
    if (tagBody.isEmpty()) {
        return;
    }

    if (tagBody.startsWith(QChar{'/'})) {
        closeElement(tagNameOf(tagBody.mid(1)));
        return;
    }

    // <exit dir=north/> opens and closes in one tag, and carries no text.
    const bool selfClosing = tagBody.endsWith(QChar{'/'});
    const QString name = tagNameOf(tagBody);
    if (name.isEmpty()) {
        return;
    }
    if (name == QStringLiteral("prompt")) {
        endSpeech();
    }
    openElement(tagBody, name);
    if (selfClosing) {
        closeElement(name);
    }
}

void XmlElementTracker::receiveText(const QString &rawText)
{
    if (rawText.isEmpty() || m_open.empty()) {
        // Text outside every tag belongs to no element. It still reaches the user through
        // the ordinary terminal stream.
        return;
    }
    QString text = rawText;
    mumetext::text::foldTypographyInPlace(text);
    if (const size_t speech = firstSpeech();
        speech < m_open.size() && !m_speech.spoken && !line_text::plainOf(text).isEmpty()) {
        m_speech = {true, !hasWords(m_open[speech].text), m_open[speech].tag};
    }
    // Appended to every open element rather than folded in when a child closes, so that an
    // element's text is complete the moment it is handed over, children included.
    for (XmlElement &element : m_open) {
        const int room = MAX_TEXT_LENGTH - static_cast<int>(element.text.length());
        if (room <= 0) {
            element.truncated = true;
            continue;
        }
        if (text.length() > room) {
            element.text.append(text.left(room));
            element.truncated = true;
        } else {
            element.text.append(text);
        }
    }
}

std::vector<XmlElement> XmlElementTracker::take()
{
    return std::exchange(m_completed, {});
}

void XmlElementTracker::reset()
{
    discardOpen();
    m_completed.clear();
    m_speech = {};
    m_spans.clear();
    m_lineAt = 0;
}

void XmlElementTracker::discardOpen()
{
    while (!m_openSpans.empty()) {
        closeSpan(true);
    }
    m_open.clear();
    m_suppressed = 0;
}

std::vector<XmlSpan> XmlElementTracker::takeSpans()
{
    for (size_t i = 0; i < m_openSpans.size(); ++i) {
        if (m_openSpans[i] != NO_SPAN) {
            XmlSpan &span = m_spans[m_openSpans[i]];
            span.end = m_lineAt;
            span.truncated = m_open[i].truncated;
        }
    }
    std::vector<XmlSpan> taken = std::exchange(m_spans, {});
    m_lineAt = 0;
    m_openSpans.clear();
    int64_t parent = 0;
    for (const XmlElement &element : m_open) {
        openSpan(true, element, parent);
        parent = element.id;
    }
    taken.erase(std::remove_if(taken.begin(),
                               taken.end(),
                               [](const XmlSpan &span) {
                                   return span.empty() && !span.continued && !span.open;
                               }),
                taken.end());
    return taken;
}

void XmlElementTracker::openSpan(const bool continued,
                                 const XmlElement &element,
                                 const int64_t parent)
{
    if (!m_recordsSpans) {
        m_openSpans.push_back(NO_SPAN);
        return;
    }
    XmlSpan span;
    span.element = element.id;
    span.parent = parent;
    span.name = element.name;
    span.start = m_lineAt;
    span.end = m_lineAt;
    span.continued = continued;
    span.open = true;
    m_openSpans.push_back(m_spans.size());
    m_spans.push_back(std::move(span));
}

void XmlElementTracker::closeSpan(const bool truncated)
{
    const size_t index = m_openSpans.back();
    m_openSpans.pop_back();
    if (index == NO_SPAN) {
        return;
    }
    XmlSpan &span = m_spans[index];
    span.end = m_lineAt;
    span.open = false;
    span.truncated = truncated;
}

ChunkSpeech XmlElementTracker::takeSpeech()
{
    return std::exchange(m_speech, {});
}

void XmlElementTracker::endSpeech()
{
    const size_t speech = firstSpeech();
    if (speech == m_open.size()) {
        return;
    }
    m_suppressed = 0;
    while (m_open.size() > speech) {
        popTop(true);
    }
}

size_t XmlElementTracker::firstSpeech() const
{
    size_t index = 0;
    while (index < m_open.size()
           && toXmlCategory(m_open[index].tag) != XmlCategoryEnum::COMMUNICATION) {
        ++index;
    }
    return index;
}

void XmlElementTracker::openElement(const QString &tagBody, const QString &name)
{
    if (m_open.size() >= MAX_DEPTH) {
        // Refused, and counted so that the matching close is refused too. Letting the close
        // through would otherwise shut an element further out that is still legitimately
        // open.
        ++m_suppressed;
        if (!m_open.empty()) {
            m_open.back().truncated = true;
        }
        return;
    }

    XmlElement element;
    element.name = mumetext::text::toStdStringUtf8(name);
    element.tag = toXmlTag(element.name);
    element.attributes = parseXmlAttributes(tagBody);
    element.id = ++m_lastId;
    openSpan(false, element, m_open.empty() ? 0 : m_open.back().id);
    m_open.emplace_back(std::move(element));
}

void XmlElementTracker::closeElement(const QString &name)
{
    if (m_suppressed > 0) {
        --m_suppressed;
        return;
    }
    if (name.isEmpty() || m_open.empty()) {
        return;
    }

    const std::string wanted = mumetext::text::toStdStringUtf8(name);
    size_t index = m_open.size();
    for (size_t i = m_open.size(); i-- > 0;) {
        if (m_open[i].name == wanted) {
            index = i;
            break;
        }
    }
    if (index == m_open.size()) {
        // A closing tag for something that was never opened. MUME's XML is not strict, and
        // a client that resubscribes mid-element sees exactly this.
        return;
    }

    // Anything still open inside the element being closed never got its own closing tag.
    while (m_open.size() > index + 1) {
        popTop(true);
    }
    popTop(false);
}

void XmlElementTracker::popTop(const bool implicit)
{
    XmlElement element = std::move(m_open.back());
    m_open.pop_back();
    if (implicit) {
        element.truncated = true;
    }
    closeSpan(element.truncated);
    // Complete now, children and all, so its line can be read for who went and which way.
    completeMovementElement(element);

    if (!m_open.empty()) {
        XmlElement &parent = m_open.back();
        // Loss anywhere inside an element is loss of that element: a consumer walking the
        // children would otherwise see a complete-looking tree with levels missing.
        if (implicit || element.truncated) {
            parent.truncated = true;
        }
        if (parent.children.size() >= MAX_CHILDREN) {
            parent.truncated = true;
            return;
        }
        parent.children.emplace_back(std::move(element));
        return;
    }

    if (m_completed.size() >= MAX_PENDING) {
        // Nobody is draining. Dropping the newest keeps the oldest, which is the half more
        // likely to still be worth reading in order.
        return;
    }
    m_completed.emplace_back(std::move(element));
}
