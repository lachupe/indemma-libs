#pragma once
// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2019 The MMapper Authors
// Author: Nils Schimmelmann <nschimme@gmail.com> (Jahara)

#include "../global/TaggedInt.h"
#include "../global/macros.h"

#include <cstdint>
#include <ostream>

namespace tags {
struct NODISCARD RemoteSessionIdTag final
{};
} // namespace tags

/// The number MUME gives an edit or view session (MPI and GMCP MUME.Client).
struct NODISCARD RemoteSessionId final
    : public TaggedInt<RemoteSessionId, tags::RemoteSessionIdTag, int32_t>
{
    using TaggedInt::TaggedInt;
    constexpr RemoteSessionId()
        : RemoteSessionId{-1}
    {}
    NODISCARD constexpr int32_t asInt32() const { return value(); }
    friend std::ostream &operator<<(std::ostream &os, const RemoteSessionId id)
    {
        return os << id.asInt32();
    }
};

// Internally shared across all view sessions
static inline const RemoteSessionId REMOTE_VIEW_SESSION_ID = RemoteSessionId(-1);
