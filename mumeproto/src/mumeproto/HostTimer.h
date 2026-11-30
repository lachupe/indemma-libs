#pragma once
// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 The MMapper Authors

#include "global/macros.h"

#include <functional>
#include <memory>
#include <utility>

#include <QObject>

namespace mumeproto {

/// A repeating timer of the host's: a QTimer on Qt's event loop in the GUI, a CoreTimer in the
/// core. mumeproto keeps no timer of its own; what needs one (the MUME clock's tick) asks the host
/// for one through a HostTimerFactory.
class NODISCARD HostTimer
{
public:
    virtual ~HostTimer();

    /// (Re)starts the timer: it fires `ms` milliseconds from now, and every `ms` after that.
    virtual void start(int ms) = 0;
    virtual void stop() = 0;
};

/// Makes a stopped timer that calls `onTimeout` each time it fires. The timer is the caller's.
using HostTimerFactory = std::function<std::unique_ptr<HostTimer>(std::function<void()> onTimeout)>;

/// A HostTimer over a QTimer-like class (QTimer, CoreTimer): start(int), stop() and a timeout()
/// signal.
template<typename QtLikeTimer>
class NODISCARD QtLikeHostTimer final : public HostTimer
{
private:
    QtLikeTimer m_timer;

public:
    explicit QtLikeHostTimer(std::function<void()> onTimeout)
    {
        QObject::connect(&m_timer, &QtLikeTimer::timeout, std::move(onTimeout));
    }

    void start(const int ms) final { m_timer.start(ms); }
    void stop() final { m_timer.stop(); }
};

/// The HostTimerFactory a build hands mumeproto: hostTimerFactory<QTimer>() in the GUI,
/// hostTimerFactory<CoreTimer>() in the core.
template<typename QtLikeTimer>
NODISCARD HostTimerFactory hostTimerFactory()
{
    return [](std::function<void()> onTimeout) -> std::unique_ptr<HostTimer> {
        return std::make_unique<QtLikeHostTimer<QtLikeTimer>>(std::move(onTimeout));
    };
}

} // namespace mumeproto
