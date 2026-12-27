#pragma once
// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 The MMapper Authors

#include "LineTags.h"
#include "XmlElement.h"
#include "XmlSpans.h"
#include "support/macros.h"

#include <vector>

#include <QString>

struct NODISCARD SpeechPart final
{
    LineFacts facts;
    bool commOpen = false;
    bool always = false;

    NODISCARD bool isLogged(bool wanted) const
    {
        return always || (wanted && !facts.plain.isEmpty());
    }
};

NODISCARD std::vector<SpeechPart> splitAfterSpeech(const LineFacts &read,
                                                   const QString &plain,
                                                   const std::vector<XmlSpan> &spans,
                                                   const std::vector<XmlElement> &elements,
                                                   bool commOpen);
