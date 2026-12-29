#pragma once
// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 The MMapper Authors

#include "mumeproto/gameobserver.h"
#include "mumetext/ChunkFrame.h"
#include "mumetext/TradeLines.h"
#include "parser/ObserverAdapters.h"

/// What MumeXmlParser does with the trade tracker and its chunk frame, for the tests that drive
/// them without a parser: begin the chunk, the line readers, the prompt readers, end the chunk.
class TradeReaders final
{
private:
    GameObserver &m_observer;
    TradeLinesTracker m_tracker;
    ObserverChunkListener m_listener;
    ChunkFrame m_frame;
    MudChunkKindEnum m_chunk = MudChunkKindEnum::LINE;

public:
    explicit TradeReaders(GameObserver &observer)
        : m_observer{observer}
        , m_listener{observer}
        , m_frame{m_listener}
    {
        m_tracker.setCommandQuery([this](const CommandMatchFn &accepts,
                                         const CommandMatchEnum match) {
            return m_observer.findCommand(accepts, match);
        });
        m_tracker.setCommandPending(
            [this](const QString &id) { return m_observer.commandPending(id); });
        m_frame.setSentMarks(
            [&observer](const QString &token) { return observer.sentQuietMark(token); });
    }

    /// False when the line is the answer to a pager, which is no command for any tracker.
    NODISCARD bool receiveCommand(const QString &line)
    {
        if (m_frame.takesPagerAnswer()) {
            return false;
        }
        m_tracker.receiveCommand(SentCommand{line});
        return true;
    }
    NODISCARD MudChunk beginChunk(const bool goAhead, const bool backspace, const QString &plain)
    {
        MudChunk chunk = m_frame.begin(goAhead, backspace, plain);
        m_chunk = chunk.kind;
        if (chunk.pager.has_value()) {
            m_tracker.receivePager(*chunk.pager);
        }
        return chunk;
    }
    void receiveLine(const QString &plain)
    {
        publishTradeReplies(m_observer, m_tracker.receiveLine(plain));
    }
    NODISCARD TradeLineKindEnum lastLineKind() const { return m_tracker.lastLineKind(); }
    void receivePrompt()
    {
        if (m_chunk == MudChunkKindEnum::PROMPT) {
            publishTradeReplies(m_observer, m_tracker.receivePrompt());
        }
    }
    void endChunk() { m_frame.end(); }
    NODISCARD bool pagerOpen() const { return m_frame.pagerOpen(); }
    void reset()
    {
        m_tracker.reset();
        m_frame.reset();
    }
    void receiveQuietCommand(const QuietCommandEnum what, const QString &line = {})
    {
        m_frame.receiveQuietCommand(what, line);
    }
    NODISCARD bool quietOpen() const { return m_frame.quietOpen(); }
    void hold(const QString &plain, const QuietTrafficEnum traffic, QuietCapture::Release release)
    {
        m_frame.hold(plain, traffic, std::move(release));
    }
    void hold(const MudChunk &chunk, const QuietTrafficEnum traffic, QuietCapture::Release release)
    {
        m_frame.hold(chunk, traffic, std::move(release));
    }
};
