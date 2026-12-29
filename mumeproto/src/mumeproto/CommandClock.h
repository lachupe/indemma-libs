#pragma once
// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 The MMapper Authors

#include <cstdint>

namespace command_clock {

/// A test's clock for a CommandList built without one, which the core's is: the 5 s of quiet and
/// a step's timeout then pass when the test says so. Null, as in every program, is the steady
/// clock.
inline int64_t (*g_forTests)() = nullptr;

} // namespace command_clock
