#pragma once
// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 The MMapper Authors

// Input from the network that the core does not understand is ignored and counted, never a
// crash (Indemma ADR 0223: "No unknown kind of message should be able to shake and break the
// engine, the game and the renderer"). One log line for the first of each kind, then one at
// every power of two, so a server repeating it cannot flood the log.
//
// Header only, so a copy of a file that uses it (MMapper's own proxy) needs nothing else.

#include "macros.h"

#include <cstdint>
#include <map>
#include <mutex>
#include <string>
#include <string_view>

#include <QDebug>
#include <QString>

namespace ignored_input {

namespace detail {
struct NODISCARD Counts final
{
    std::mutex mutex;
    std::map<std::string, uint64_t, std::less<>> byKind;
    uint64_t total = 0;
};
inline Counts &counts()
{
    static Counts c;
    return c;
}
} // namespace detail

/// Notes one ignored input of `kind` ("telnet CHARSET TTABLE-IS"); `detail` goes in the log line.
inline void note(const std::string_view kind, const std::string_view detail = {})
{
    auto &c = detail::counts();
    uint64_t n = 0;
    {
        std::lock_guard<std::mutex> lock{c.mutex};
        auto it = c.byKind.find(kind);
        if (it == c.byKind.end()) {
            it = c.byKind.emplace(std::string{kind}, 0).first;
        }
        n = ++it->second;
        ++c.total;
    }
    if ((n & (n - 1)) == 0) { // 1, 2, 4, 8, ...
        const auto text = [](const std::string_view sv) {
            return QString::fromUtf8(sv.data(), static_cast<qsizetype>(sv.size()));
        };
        qWarning().noquote() << QStringLiteral("Ignored input: %1 (%2 so far)%3")
                                    .arg(text(kind))
                                    .arg(n)
                                    .arg(detail.empty() ? QString{} : ": " + text(detail));
    }
}

/// How often `kind` was ignored in this process.
NODISCARD inline uint64_t count(const std::string_view kind)
{
    auto &c = detail::counts();
    std::lock_guard<std::mutex> lock{c.mutex};
    const auto it = c.byKind.find(kind);
    return it == c.byKind.end() ? 0 : it->second;
}

/// How many inputs were ignored in this process, every kind together.
NODISCARD inline uint64_t total()
{
    auto &c = detail::counts();
    std::lock_guard<std::mutex> lock{c.mutex};
    return c.total;
}

} // namespace ignored_input
