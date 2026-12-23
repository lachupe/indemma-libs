#pragma once
// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 The MMapper Authors

// Which of MUME's bytes a package was made from (Indemma FEAT.747). The core works on one line,
// one telnet sequence, one timer or one command at a time, on one thread, and calls its readers
// directly: whatever is published meanwhile was caused by it. A line that is held back takes its
// origin with it (mud_origin::kept) and puts it back when it is let go.

#include "RuleOf5.h"
#include "macros.h"

#include <cstdint>
#include <utility>
#include <vector>

enum class NODISCARD MudCauseEnum : uint8_t { NOTHING, LINE, TELNET, TIMER, FRONTEND, LINK };

/// Places are counted in MUME's bytes with MCCP undone, `to` one past the last; -1 is unknown.
struct NODISCARD MudOrigin final
{
    MudCauseEnum cause = MudCauseEnum::NOTHING;
    int64_t from = -1;
    int64_t to = -1;
    /// Where the lines since the last real prompt begin: a listing published at the prompt that
    /// ends it was gathered from there on.
    int64_t since = -1;
};

/// The place of each byte of a text whose telnet is taken out, and where the text ends with its
/// GO-AHEAD. Empty while nobody asks for the places.
struct NODISCARD MudPlaces final
{
    std::vector<int64_t> at;
    int64_t end = -1;
};

namespace mud_origin {

namespace detail {
inline MudOrigin &slot()
{
    thread_local MudOrigin origin;
    return origin;
}
} // namespace detail

NODISCARD inline const MudOrigin &current()
{
    return detail::slot();
}

class NODISCARD Scope final
{
private:
    MudOrigin m_before;

public:
    explicit Scope(const MudOrigin &origin)
        : m_before{std::exchange(detail::slot(), origin)}
    {}
    ~Scope() { detail::slot() = m_before; }
    DELETE_CTORS_AND_ASSIGN_OPS(Scope);
};

/// The current origin with other places, for what was made from more than the line being read.
NODISCARD inline MudOrigin placed(const int64_t from, const int64_t to)
{
    MudOrigin origin = current();
    origin.from = from;
    origin.to = to;
    return origin;
}

/// `fn` to be called later, with the origin of now.
template<typename Fn>
NODISCARD auto kept(Fn fn)
{
    return [origin = current(), fn = std::move(fn)](auto &&...args) {
        const Scope scope{origin};
        fn(std::forward<decltype(args)>(args)...);
    };
}

} // namespace mud_origin
