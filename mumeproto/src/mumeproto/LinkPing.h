#pragma once
// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 The MMapper Authors

#include "global/macros.h"
#include "mumeproto/GmcpMessage.h"
#include "mumeproto/HostTimer.h"

#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <optional>

namespace mumeproto {

/// The link's round trip to MUME, measured with GMCP Core.Ping on a frontend's request (Indemma
/// FEAT.466).
///
/// MUME's GMCP Core module: the client sends `Core.Ping`, with its average ping so far as the
/// optional body (`Core.Ping 120`); MUME answers `Core.Ping` with no body. The Core module is
/// always on in GMCP, so nothing is negotiated for it.
///
/// A frontend sends MMapper.Input.Ping `{}` (request()). Unless a ping of ours is already out, the
/// host sends `Core.Ping <average>` to MUME (the average of this connection's round trips in whole
/// milliseconds, no body before the first) and the clock starts. MUME's answer (claimAnswer())
/// becomes MMapper.Link.Ping `{"rttMs": n}` for every frontend; no answer in TIMEOUT_MS becomes
/// `{"lost": true}`, and the next request sends again.
///
/// MUME's answer to our ping is never relayed to the player's own telnet client: it did not ask.
/// The player's client may send Core.Ping of its own (noteUserPing()); its answer is relayed as
/// before. MUME answers in order, so the pings out are kept in order of sending, and each answer is
/// given to the oldest: ours is taken, the player's is relayed. An answer to a ping of ours that
/// timed out is still taken when it comes late, and is not measured.
class NODISCARD LinkPing final
{
public:
    /// How long an answer may take before the ping counts as lost.
    static constexpr int TIMEOUT_MS = 8000;
    /// The most pings kept in order; past it the oldest is forgotten (a MUME that never answers).
    static constexpr size_t MAX_PENDING = 16;

    /// The host's monotonic clock in milliseconds: steady_clock in the GUI, the caller's clock in
    /// the core (core_timers::now()).
    using NowMs = std::function<int64_t()>;
    /// Sends one GMCP message to MUME; false when there is no connection to MUME with GMCP on.
    using SendToMud = std::function<bool(const GmcpMessage &)>;
    /// Gives one package to every frontend.
    using Publish = std::function<void(const GmcpMessage &)>;

private:
    enum class NODISCARD PendingEnum : uint8_t { OURS, OURS_LOST, USER };

    NowMs m_nowMs;
    std::unique_ptr<HostTimer> m_timer;
    SendToMud m_sendToMud;
    Publish m_publish;
    int m_timeoutMs = TIMEOUT_MS;

    std::deque<PendingEnum> m_pending;
    /// When our ping in flight was sent; empty while none is.
    std::optional<int64_t> m_sentAtMs;
    bool m_lostAnswerTaken = false;
    int64_t m_sumMs = 0;
    int64_t m_samples = 0;

public:
    LinkPing(const HostTimerFactory &timerFactory, NowMs nowMs);
    ~LinkPing();
    DELETE_CTORS_AND_ASSIGN_OPS(LinkPing);

public:
    void setSendToMud(SendToMud sendToMud) { m_sendToMud = std::move(sendToMud); }
    void setPublish(Publish publish) { m_publish = std::move(publish); }
    /// For tests: a shorter wait than TIMEOUT_MS.
    void setTimeoutMs(int ms) { m_timeoutMs = ms; }

public:
    /// MMapper.Input.Ping: sends Core.Ping to MUME unless ours is already out (its answer will
    /// come) or there is no connection to MUME (nothing is sent and nothing is published).
    void request();
    NODISCARD bool inFlight() const { return m_sentAtMs.has_value(); }
    /// The average round trip of this connection in whole milliseconds, once there is one.
    NODISCARD std::optional<int64_t> averageMs() const;

public:
    // The host's proxy.

    /// The player's own client sent Core.Ping to MUME (it is relayed as before).
    void noteUserPing();
    /// MUME sent Core.Ping. True if it answers a ping of ours: it is taken here and must not be
    /// relayed to the player's client. False if it is the player's (or nobody's): relay it.
    NODISCARD bool claimAnswer();
    /// A new connection to MUME: answers still owed on the old one never come, and the average
    /// starts again. A ping of ours still out is lost (MMapper.Link.Ping `{"lost": true}`).
    void reset();

private:
    void onTimeout();
    void publish(const GmcpMessage &msg) const;
    void publishLost() const;
};

} // namespace mumeproto
