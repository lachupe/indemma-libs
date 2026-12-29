// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 The MMapper Authors

#include "QuestionLines.h"

#include <utility>

#include <QRegularExpression>

std::optional<Question> parseQuestionLine(const QString &line)
{
    static const QRegularExpression questionRe{
        QStringLiteral(R"(^(\S.*\?)\s*(?:\[([^\[\]]+)\]|\(([^()]+)\))\s*:?$)")};
    static const QRegularExpression wordRe{QStringLiteral(R"(^[\w'-]+$)"),
                                           QRegularExpression::UseUnicodePropertiesOption};
    const QRegularExpressionMatch m = questionRe.match(line.trimmed());
    if (!m.hasMatch()) {
        return std::nullopt;
    }
    Question question;
    question.text = m.captured(1);
    const QString choices = m.captured(2).isEmpty() ? m.captured(3) : m.captured(2);
    for (const QString &choice : choices.split(QLatin1Char('/'))) {
        const QString word = choice.trimmed();
        if (!wordRe.match(word).hasMatch()) {
            return std::nullopt;
        }
        question.choices << word;
    }
    if (question.choices.size() < 2) {
        return std::nullopt;
    }
    return question;
}

void QuestionTracker::receiveLine(const QString &plain, const bool asks)
{
    if (plain.trimmed().isEmpty()) {
        return;
    }
    m_candidate = asks ? parseQuestionLine(plain) : std::nullopt;
}

std::optional<Question> QuestionTracker::receivePrompt(const QString &plain, const bool asks)
{
    std::optional<Question> asked = std::exchange(m_candidate, std::nullopt);
    std::optional<Question> prompt = asks ? parseQuestionLine(plain) : std::nullopt;
    const bool onPrompt = prompt.has_value();
    if (onPrompt) {
        asked = std::move(prompt);
    }
    if (!asked.has_value()) {
        if (m_onPrompt && !plain.trimmed().isEmpty()) {
            reset();
        }
        return std::nullopt;
    }
    m_onPrompt = onPrompt;
    if (m_open == asked) {
        return std::nullopt;
    }
    m_open = asked;
    return asked;
}

void QuestionTracker::reset()
{
    m_candidate.reset();
    m_open.reset();
    m_onPrompt = false;
}
