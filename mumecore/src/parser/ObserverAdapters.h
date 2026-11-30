#pragma once
// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 The MMapper Authors

// The parsers small adapters from mumetexts readers to the GameObserver, apart from
// MumeXmlParser so the tests that drive the readers without a parser can link them.

#include "../global/macros.h"
#include "../observer/gameobserver.h"
#include "mumetext/ChunkFrame.h"
#include "mumetext/TradeLines.h"

/// Publishes what a TradeLinesTracker read, in the order of the packages: the shops' lists and
/// deals, the guilds, the inns, the trophies.
void publishTradeReplies(GameObserver &observer, const TradeReplies &replies);

/// mumetext's ChunkFrame reports the pager, the end of a quiet command's window and the real
/// prompt to a listener; this one passes them to the GameObserver (sig2_pager, sig2_quietEnded,
/// sig2_realPrompt).
class NODISCARD ObserverChunkListener final : public ChunkFrameListener
{
private:
    GameObserver &m_observer;

public:
    explicit ObserverChunkListener(GameObserver &observer)
        : m_observer{observer}
    {}
    void onPager(const PagerLine &pager) override;
    void onQuietEnded() override;
    void onRealPrompt() override;
};
