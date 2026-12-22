// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 The MMapper Authors

#include "mumeproto/LinkPing.h"

#include <algorithm>
#include <utility>

#include <QJsonDocument>
#include <QJsonObject>

namespace mumeproto {

namespace {

NODISCARD GmcpMessage makeLinkPing(const QJsonObject &payload)
{
    return GmcpMessage{GmcpMessageTypeEnum::MMAPPER_LINK_PING,
                       GmcpJson{QString::fromUtf8(
                           QJsonDocument(payload).toJson(QJsonDocument::Compact))}};
}

} // namespace

LinkPing::LinkPing(const HostTimerFactory &timerFactory, NowMs nowMs)
    : m_nowMs{std::move(nowMs)}
    , m_timer{timerFactory([this]() { onTimeout(); })}
{}

LinkPing::~LinkPing() = default;

std::optional<int64_t> LinkPing::averageMs() const
{
    if (m_samples == 0) {
        return std::nullopt;
    }
    return (m_sumMs + m_samples / 2) / m_samples;
}

void LinkPing::request()
{
    if (inFlight() || !m_sendToMud) {
        return;
    }
    const std::optional<int64_t> average = averageMs();
    const GmcpMessage ping = average.has_value() ? GmcpMessage{GmcpMessageTypeEnum::CORE_PING,
                                                               GmcpJson{QString::number(*average)}}
                                                 : GmcpMessage{GmcpMessageTypeEnum::CORE_PING};
    if (!m_sendToMud(ping)) {
        return;
    }
    m_sentAtMs = m_nowMs();
    m_lostAnswerTaken = false;
    m_pending.push_back(PendingEnum::OURS);
    while (m_pending.size() > MAX_PENDING) {
        m_pending.pop_front();
    }
    m_timer->start(m_timeoutMs);
}

void LinkPing::noteUserPing()
{
    m_pending.push_back(PendingEnum::USER);
    while (m_pending.size() > MAX_PENDING) {
        m_pending.pop_front();
    }
}

bool LinkPing::claimAnswer()
{
    if (m_pending.empty()) {
        // Nobody's that we know of: relayed, as MMapper always did.
        return false;
    }
    const PendingEnum who = m_pending.front();
    m_pending.pop_front();
    switch (who) {
    case PendingEnum::USER:
        return false;
    case PendingEnum::OURS_LOST:
        m_lostAnswerTaken = inFlight();
        return true;
    case PendingEnum::OURS:
        break;
    }

    m_timer->stop();
    const int64_t rttMs = std::max<int64_t>(0, m_nowMs() - m_sentAtMs.value_or(m_nowMs()));
    m_sentAtMs.reset();
    m_sumMs += rttMs;
    ++m_samples;
    QJsonObject payload;
    payload.insert("rttMs", static_cast<qint64>(rttMs));
    publish(makeLinkPing(payload));
    return true;
}

void LinkPing::reset()
{
    m_pending.clear();
    m_sumMs = 0;
    m_samples = 0;
    if (inFlight()) {
        // Its answer will never come on the new connection.
        m_timer->stop();
        m_sentAtMs.reset();
        publishLost();
    }
}

void LinkPing::onTimeout()
{
    m_timer->stop();
    if (!inFlight()) {
        return;
    }
    m_sentAtMs.reset();
    if (m_lostAnswerTaken) {
        std::erase(m_pending, PendingEnum::OURS);
    } else {
        std::replace(m_pending.begin(), m_pending.end(), PendingEnum::OURS, PendingEnum::OURS_LOST);
    }
    publishLost();
}

void LinkPing::publishLost() const
{
    QJsonObject payload;
    payload.insert("lost", true);
    publish(makeLinkPing(payload));
}

void LinkPing::publish(const GmcpMessage &msg) const
{
    if (m_publish) {
        m_publish(msg);
    }
}

} // namespace mumeproto
