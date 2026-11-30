#pragma once
// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 The MMapper Authors

// MMapper's core runs without a Qt event loop: a program that embeds it (a game, as a library)
// owns the clock and calls core_timers::advanceTo() with its own time, and every timer the core
// uses fires from there. CoreTimer has the part of QTimer's interface the core uses, so a QTimer
// member becomes a CoreTimer by its type alone; core_timers::deleteLater() stands in for
// QObject::deleteLater(), and CoreTimer::singleShot() for QTimer::singleShot().
//
// The timers of a thread form one schedule (thread_local): a core is used from the thread that
// made it. A program with a Qt event loop of its own (the standalone mmapper-core) drives the
// schedule from a QTimer, woken through core_timers::setWakeHook().

#include "macros.h"

#include <cstdint>
#include <functional>
#include <optional>

#include <QObject>

class NODISCARD_QOBJECT CoreTimer final : public QObject
{
    Q_OBJECT

private:
    int m_intervalMs = 0;
    bool m_singleShot = false;
    bool m_active = false;
    int64_t m_dueMs = 0;
    uint64_t m_order = 0;
    uint64_t m_firedInPass = 0;

public:
    explicit CoreTimer(QObject *parent = nullptr);
    ~CoreTimer() final;

public:
    void setInterval(int ms) { m_intervalMs = ms < 0 ? 0 : ms; }
    NODISCARD int interval() const { return m_intervalMs; }
    void setSingleShot(bool singleShot) { m_singleShot = singleShot; }
    NODISCARD bool isSingleShot() const { return m_singleShot; }
    NODISCARD bool isActive() const { return m_active; }

    /// (Re)starts the timer: it fires interval() ms after the schedule's present time.
    void start();
    void start(int ms);
    void stop();

    /// Calls `fn` once, `ms` after the present time, unless `context` (if given) is gone by then.
    static void singleShot(int ms, QObject *context, std::function<void()> fn);

signals:
    void timeout();

private:
    friend struct CoreTimerSchedule;
};

namespace core_timers {

/// Moves the schedule's present time to `nowMs` (the caller's clock, any monotonic
/// milliseconds) and fires every timer that is due, in order. The first call only sets the time:
/// timers started before it count from it. Time never runs backwards here.
void advanceTo(int64_t nowMs);
/// Fires what is due at the present time (zero-delay single shots, deferred deletes).
void runDue();
/// The schedule's present time: the last advanceTo().
NODISCARD int64_t now();
/// When the next timer is due, if one runs.
NODISCARD std::optional<int64_t> nextDue();
/// Called with the due time whenever a timer or single shot is started, so that a program with
/// an event loop of its own can arrange to call advanceTo() then.
void setWakeHook(std::function<void(int64_t dueMs)> hook);
/// Deletes `obj` at the next runDue() or advanceTo(): QObject::deleteLater() without an event
/// loop.
void deleteLater(QObject *obj);

} // namespace core_timers
