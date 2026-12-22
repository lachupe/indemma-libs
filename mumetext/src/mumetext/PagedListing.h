#pragma once
// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 The MMapper Authors

#include "support/macros.h"

#include <cstdint>

class NODISCARD PagedListing final
{
private:
    enum class NODISCARD StateEnum : uint8_t { ROWS, BLANK, PAGER };
    StateEnum m_state = StateEnum::ROWS;

public:
    void receiveRow() { m_state = StateEnum::ROWS; }
    void receiveBlank()
    {
        if (m_state == StateEnum::ROWS) {
            m_state = StateEnum::BLANK;
        }
    }
    void receivePager() { m_state = StateEnum::PAGER; }

    NODISCARD bool ended() const { return m_state == StateEnum::BLANK; }
    NODISCARD bool waiting() const { return m_state == StateEnum::PAGER; }
};
