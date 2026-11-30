// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 The MMapper Authors

#include "ObserverAdapters.h"

void publishTradeReplies(GameObserver &observer, const TradeReplies &replies)
{
    for (const ShopList &list : replies.lists) {
        observer.observeShopList(list);
    }
    for (const ShopDeal &deal : replies.deals) {
        observer.observeShopDeal(deal);
    }
    for (const GuildTeacher &teacher : replies.teachers) {
        observer.observeGuildTeacher(teacher);
    }
    for (const GuildPractised &practised : replies.practised) {
        observer.observeGuildPractised(practised);
    }
    for (const CharSkills &skills : replies.skills) {
        observer.observeCharSkills(skills);
    }
    for (const InnOffer &offer : replies.inns) {
        observer.observeInnOffer(offer);
    }
    for (const CharTrophies &trophies : replies.trophies) {
        observer.observeCharTrophies(trophies);
    }
}

void ObserverChunkListener::onPager(const PagerLine &pager)
{
    m_observer.observePager(pager);
}

void ObserverChunkListener::onQuietEnded()
{
    m_observer.observeQuietEnded();
}

void ObserverChunkListener::onRealPrompt()
{
    m_observer.observeRealPrompt();
}
