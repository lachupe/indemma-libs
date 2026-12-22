#pragma once
// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 The MMapper Authors

#include "mumetext/ChunkFrame.h"
#include "mumetext/TradeLines.h"

#include <functional>
#include <vector>

#include <QString>

/// Stands in for MMapper's Signal2Lifetime: the tests' signals live as long as their observer.
struct NODISCARD TestLifetime final
{};

/// Stands in for one of MMapper's Signal2 signals: connect() adds a listener, fire() calls each.
template<typename... Args>
class NODISCARD TestSignal final
{
private:
    std::vector<std::function<void(Args...)>> m_listeners;

public:
    template<typename F>
    void connect(TestLifetime &, F &&f)
    {
        m_listeners.emplace_back(std::forward<F>(f));
    }
    void fire(Args... args) const
    {
        for (const auto &listener : m_listeners) {
            listener(args...);
        }
    }
};

/// The part of MMapper's GameObserver the trade readers and the chunk frame publish to, with the
/// same signal names, so that the tests read as MMapper's did.
struct NODISCARD TradeObserver final : public ChunkFrameListener
{
    TestSignal<const ShopList &> sig2_shopList;
    TestSignal<const ShopDeal &> sig2_shopDeal;
    TestSignal<const GuildTeacher &> sig2_guildTeacher;
    TestSignal<const GuildPractised &> sig2_guildPractised;
    TestSignal<const CharSkills &> sig2_charSkills;
    TestSignal<const InnOffer &> sig2_innOffer;
    TestSignal<const CharTrophies &> sig2_charTrophies;
    TestSignal<const PagerLine &> sig2_pager;
    TestSignal<> sig2_quietEnded;
    TestSignal<> sig2_realPrompt;
    TestSignal<const QString &> sig2_quietLine;
    TestSignal<QuietCommandEnum, const QString &> sig2_quietCommand;

    void onPager(const PagerLine &pager) override { sig2_pager.fire(pager); }
    void onQuietEnded() override { sig2_quietEnded.fire(); }
    void onRealPrompt() override { sig2_realPrompt.fire(); }
    void observeQuietLine(const QString &line) { sig2_quietLine.fire(line); }
    void observeQuietCommand(const QuietCommandEnum what, const QString &line = {})
    {
        sig2_quietCommand.fire(what, line);
    }

    /// What MMapper's publishTradeReplies does: each reply, in the order of the packages.
    void publish(const TradeReplies &replies)
    {
        for (const ShopList &list : replies.lists) {
            sig2_shopList.fire(list);
        }
        for (const ShopDeal &deal : replies.deals) {
            sig2_shopDeal.fire(deal);
        }
        for (const GuildTeacher &teacher : replies.teachers) {
            sig2_guildTeacher.fire(teacher);
        }
        for (const GuildPractised &practised : replies.practised) {
            sig2_guildPractised.fire(practised);
        }
        for (const CharSkills &skills : replies.skills) {
            sig2_charSkills.fire(skills);
        }
        for (const InnOffer &offer : replies.inns) {
            sig2_innOffer.fire(offer);
        }
        for (const CharTrophies &trophies : replies.trophies) {
            sig2_charTrophies.fire(trophies);
        }
    }
};

/// What MumeXmlParser does with the trade tracker and its chunk frame, for the tests that drive
/// them without a parser: begin the chunk, the line readers, the prompt readers, end the chunk.
class TradeReaders final
{
private:
    TradeObserver &m_observer;
    TradeLinesTracker m_tracker;
    ChunkFrame m_frame;
    MudChunkKindEnum m_chunk = MudChunkKindEnum::LINE;

public:
    explicit TradeReaders(TradeObserver &observer)
        : m_observer{observer}
        , m_frame{observer}
    {}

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
    void receiveLine(const QString &plain) { m_observer.publish(m_tracker.receiveLine(plain)); }
    NODISCARD TradeLineKindEnum lastLineKind() const { return m_tracker.lastLineKind(); }
    void receivePrompt()
    {
        if (m_chunk == MudChunkKindEnum::PROMPT) {
            m_observer.publish(m_tracker.receivePrompt());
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
