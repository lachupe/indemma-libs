#pragma once
// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 The MMapper Authors

#include "XmlElement.h"
#include "support/macros.h"

#include <cstdint>
#include <string>
#include <vector>

#include <QString>

struct NODISCARD XmlSpan final
{
    int64_t element = 0;
    int64_t parent = 0;
    std::string name;
    qsizetype start = 0;
    qsizetype end = 0;
    bool continued = false;
    bool open = false;
    bool truncated = false;

    NODISCARD bool empty() const { return start >= end; }
};

class NODISCARD RemovedRanges final
{
private:
    struct NODISCARD Range final
    {
        qsizetype start = 0;
        qsizetype end = 0;
        qsizetype removedBefore = 0;
    };
    std::vector<Range> m_ranges;

public:
    void remove(qsizetype start, qsizetype length);
    NODISCARD bool empty() const { return m_ranges.empty(); }
    NODISCARD qsizetype positionAfter(qsizetype position) const;
    void applyTo(std::vector<XmlSpan> &spans) const;
};

void clipXmlSpans(std::vector<XmlSpan> &spans, qsizetype start, qsizetype length);

NODISCARD std::vector<XmlSpan> plainXmlSpans(std::vector<XmlSpan> spans, const QString &line);

NODISCARD std::vector<XmlSpan> tailXmlSpans(std::vector<XmlSpan> spans,
                                            const QString &plain,
                                            qsizetype tailLength);

void joinXmlSpans(std::vector<XmlSpan> &held, std::vector<XmlSpan> next, qsizetype shift);

NODISCARD const XmlSpan *innermostXmlSpan(const std::vector<XmlSpan> &spans,
                                          qsizetype start,
                                          qsizetype end);
