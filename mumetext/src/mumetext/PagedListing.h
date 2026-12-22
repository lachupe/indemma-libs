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
    int m_percent = -1;
    bool m_rowsSincePager = false;
    bool m_shownAgain = false;

public:
    void receiveRow()
    {
        m_state = StateEnum::ROWS;
        m_rowsSincePager = true;
    }
    void receiveBlank()
    {
        if (m_state == StateEnum::ROWS) {
            m_state = StateEnum::BLANK;
        }
    }
    void receivePager(const int percent)
    {
        m_shownAgain = m_shownAgain || (m_rowsSincePager && percent <= m_percent);
        m_percent = percent;
        m_rowsSincePager = false;
        m_state = StateEnum::PAGER;
    }
    void receiveLastRow() { m_state = StateEnum::BLANK; }

    NODISCARD bool ended() const { return m_state == StateEnum::BLANK; }
    NODISCARD bool waiting() const { return m_state == StateEnum::PAGER; }
    NODISCARD bool complete() const { return !waiting() && !m_shownAgain; }
};
