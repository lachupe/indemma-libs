#pragma once
// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 The MMapper Authors

#include "LineReader.h"
#include "support/macros.h"

#include <optional>

#include <QString>
#include <QStringList>

/// A question MUME asks with its answers beside it, "Are you sure you want to leave retirement?
/// [yes/no]": until it is answered, MUME takes the next line sent as the answer.
struct NODISCARD Question final
{
    /// The question, without the choices.
    QString text;
    /// The answers as MUME wrote them, two or more.
    QStringList choices;

    NODISCARD bool operator==(const Question &) const = default;
};

/// "<text>? [a/b]" or "<text>? (a/b/c)", with or without a colon at the end; each choice is one
/// word. Nullopt when `line` is not one.
NODISCARD std::optional<Question> parseQuestionLine(const QString &line);

/// Knows whether MUME waits for the answer to a question with choices.
///
/// A line of that shape is only a candidate: it is a question when MUME's prompt comes right after
/// it, or when it is the prompt. Any line sent answers it, whoever sent it. One that was the
/// prompt is over at a prompt that says something else as well; after one on a line of its own
/// MUME's usual prompt tells nothing, so that stays open.
class NODISCARD QuestionTracker final : public LineReader
{
private:
    std::optional<Question> m_candidate;
    std::optional<Question> m_open;
    bool m_onPrompt = false;

public:
    /// `asks`: the line may ask something. False for speech, a room's text and a hidden reply.
    void receiveLine(const QString &plain, bool asks);
    /// MUME's pager: the text goes on, so nothing before it was asked.
    void receivePager() { m_candidate.reset(); }
    /// The question that begins to wait at this prompt. A question drawn again is not new.
    NODISCARD std::optional<Question> receivePrompt(const QString &plain, bool asks);
    NODISCARD bool isOpen() const { return m_open.has_value(); }

    void receiveCommand(const SentCommand &) override { reset(); }
    /// Not for a change of the game state: MUME may ask on the way in or out of the game.
    NODISCARD ResetSet resetsOn() const override
    {
        return {ResetReason::DISCONNECTED,
                ResetReason::CONNECTED,
                ResetReason::ECHO_OFF,
                ResetReason::XML_LOST};
    }
    void reset() override;
};
