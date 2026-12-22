// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 The MMapper Authors

#include "CoreTimer.h"

#include "RAII.h"

#include <algorithm>
#include <utility>
#include <vector>

#include <QPointer>

struct NODISCARD CoreTimerSchedule final
{
    struct NODISCARD Shot final
    {
        int64_t dueMs = 0;
        uint64_t order = 0;
        bool hasContext = false;
        QPointer<QObject> context;
        std::function<void()> fn;
    };

    int64_t nowMs = 0;
    bool started = false;
    bool running = false;
    uint64_t order = 0;
    uint64_t pass = 0;
    std::vector<CoreTimer *> timers;
    std::vector<Shot> shots;
    std::function<void(int64_t)> wakeHook;

    NODISCARD static CoreTimerSchedule &get()
    {
        thread_local CoreTimerSchedule schedule;
        return schedule;
    }

    void wake(const int64_t dueMs) const
    {
        if (wakeHook) {
            wakeHook(dueMs);
        }
    }

    void add(CoreTimer &timer)
    {
        if (std::find(timers.begin(), timers.end(), &timer) == timers.end()) {
            timers.push_back(&timer);
        }
    }

    void remove(CoreTimer &timer) { std::erase(timers, &timer); }

    void setNow(const int64_t ms)
    {
        if (!started) {
            // What was started before the first time was known counts from it.
            const int64_t delta = ms - nowMs;
            for (CoreTimer *const timer : timers) {
                timer->m_dueMs += delta;
            }
            for (auto &shot : shots) {
                shot.dueMs += delta;
            }
            nowMs = ms;
            started = true;
        } else if (ms > nowMs) {
            nowMs = ms;
        }
    }

    NODISCARD std::optional<int64_t> nextDue() const
    {
        std::optional<int64_t> due;
        for (const CoreTimer *const timer : timers) {
            if (!due || timer->m_dueMs < *due) {
                due = timer->m_dueMs;
            }
        }
        for (const auto &shot : shots) {
            if (!due || shot.dueMs < *due) {
                due = shot.dueMs;
            }
        }
        return due;
    }

    /// Fires every timer and single shot that is due, earliest first. A repeating timer fires
    /// at most once per pass, so that one with no interval cannot keep the pass going; single
    /// shots started by what fires (a chain of deferred work) run in the same pass.
    void fireDue()
    {
        if (running) {
            return; // The pass under way picks up whatever became due.
        }
        running = true;
        const RAIICallback stopRunning{[this]() { running = false; }};
        ++pass;
        for (int guard = 0; guard < 100000; ++guard) {
            CoreTimer *bestTimer = nullptr;
            for (CoreTimer *const timer : timers) {
                if (timer->m_dueMs > nowMs || timer->m_firedInPass == pass) {
                    continue;
                }
                if (bestTimer == nullptr || timer->m_dueMs < bestTimer->m_dueMs
                    || (timer->m_dueMs == bestTimer->m_dueMs
                        && timer->m_order < bestTimer->m_order)) {
                    bestTimer = timer;
                }
            }
            auto bestShot = shots.end();
            for (auto it = shots.begin(); it != shots.end(); ++it) {
                if (it->dueMs > nowMs) {
                    continue;
                }
                if (bestShot == shots.end() || it->dueMs < bestShot->dueMs
                    || (it->dueMs == bestShot->dueMs && it->order < bestShot->order)) {
                    bestShot = it;
                }
            }
            const bool haveShot = bestShot != shots.end();
            if (bestTimer == nullptr && !haveShot) {
                break;
            }
            const bool timerFirst = bestTimer != nullptr
                                    && (!haveShot || bestTimer->m_dueMs < bestShot->dueMs
                                        || (bestTimer->m_dueMs == bestShot->dueMs
                                            && bestTimer->m_order < bestShot->order));
            if (timerFirst) {
                CoreTimer &timer = *bestTimer;
                timer.m_firedInPass = pass;
                if (timer.m_singleShot) {
                    timer.m_active = false;
                    remove(timer);
                } else {
                    timer.m_dueMs += timer.m_intervalMs;
                    if (timer.m_dueMs <= nowMs) {
                        timer.m_dueMs = nowMs + timer.m_intervalMs;
                    }
                }
                emit timer.timeout();
            } else {
                Shot shot = std::move(*bestShot);
                shots.erase(bestShot);
                if ((!shot.hasContext || shot.context != nullptr) && shot.fn) {
                    shot.fn();
                }
            }
        }
    }
};

CoreTimer::CoreTimer(QObject *const parent)
    : QObject(parent)
{}

CoreTimer::~CoreTimer()
{
    CoreTimerSchedule::get().remove(*this);
}

void CoreTimer::start()
{
    auto &schedule = CoreTimerSchedule::get();
    m_active = true;
    m_dueMs = schedule.nowMs + m_intervalMs;
    m_order = ++schedule.order;
    schedule.add(*this);
    schedule.wake(m_dueMs);
}

void CoreTimer::start(const int ms)
{
    setInterval(ms);
    start();
}

void CoreTimer::stop()
{
    m_active = false;
    CoreTimerSchedule::get().remove(*this);
}

void CoreTimer::singleShot(const int ms, QObject *const context, std::function<void()> fn)
{
    auto &schedule = CoreTimerSchedule::get();
    CoreTimerSchedule::Shot shot;
    shot.dueMs = schedule.nowMs + std::max(ms, 0);
    shot.order = ++schedule.order;
    shot.hasContext = context != nullptr;
    shot.context = context;
    shot.fn = std::move(fn);
    const int64_t due = shot.dueMs;
    schedule.shots.push_back(std::move(shot));
    schedule.wake(due);
}

namespace core_timers {

void advanceTo(const int64_t nowMs)
{
    auto &schedule = CoreTimerSchedule::get();
    schedule.setNow(nowMs);
    schedule.fireDue();
}

void runDue()
{
    CoreTimerSchedule::get().fireDue();
}

int64_t now()
{
    return CoreTimerSchedule::get().nowMs;
}

std::optional<int64_t> nextDue()
{
    return CoreTimerSchedule::get().nextDue();
}

void setWakeHook(std::function<void(int64_t)> hook)
{
    CoreTimerSchedule::get().wakeHook = std::move(hook);
}

void deleteLater(QObject *const obj)
{
    if (obj == nullptr) {
        return;
    }
    CoreTimer::singleShot(0, obj, [p = QPointer<QObject>(obj)]() { delete p.data(); });
}

} // namespace core_timers
