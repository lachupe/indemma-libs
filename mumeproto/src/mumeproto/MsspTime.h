#pragma once
// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2019 The MMapper Authors
// Author: Nils Schimmelmann <nschimme@gmail.com> (Jahara)

#include "global/macros.h"

/// MUME's game time as its MSSP reply states it; -1 where it said nothing. The telnet layer
/// (MudTelnet) reads it, the clock (MumeClock::parseMSSP) takes it.
struct NODISCARD MsspTime final
{
    int year = -1;
    int month = -1;
    int day = -1;
    int hour = -1;
};
