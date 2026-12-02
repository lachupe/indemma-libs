#pragma once
// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 The MMapper Authors

// Key names of `#macro {KEY} {COMMANDS}` (Indemma ADR 0214 item 5; the user, 2026-12-02: "We shall
// also use exactly the same keys names, at least the base"). The names are webcockpit's, which
// are tt++ veterans' readable names and Mudlet's: modifiers in the order Ctrl+Alt+Shift+Meta,
// then the key: `F5`, `Numpad0`-`Numpad9`, `NumpadAdd`, `A`, `1`, `ArrowUp`, `PageDown`,
// `Minus`, `Ctrl+Shift+A`, `Alt+Left` (read as `Alt+ArrowLeft`).
//
// Read, besides the canonical names (any case): display names (`Numpad 0`, `Numpad +`, `Up`,
// `PgUp`, `Esc`), browser codes (`KeyA`, `Digit1`), `kp0` and the client's old `Keypad 0`
// (the one conversion's input), modifier words `Control`/`Ctl`, `Option`, `Cmd`/`Super`/`Win`;
// and tt++'s escape forms: `\eOp`-`\eOy` the numpad, `\eOP`-`\eOS` and `\e[11~`-`\e[14~`
// F1-F4, `\e[15~`-`\e[24~` F5-F12, xterm modifiers (`\e[15;5~`, `\e[1;2P`, `\eO2P`), cursor
// keys (`\e[A`, `\eOA`), `\e[Z` Shift+Tab, `\ea` Alt+A, `^G` Ctrl+G; `\x1b`, `\033` and a
// raw ESC byte count as `\e`. The written form is always kept; the canonical one is what a
// key press is compared with.

#include <optional>
#include <string>
#include <string_view>

namespace mumeproto {

/// The canonical name of a key as written, or nothing when it is not a keyboard key we know
/// (a mouse click, a chord of two keys: the client's own names, kept as written).
[[nodiscard]] std::optional<std::string> normalizeTtKey(std::string_view written);

/// True when `name` is already canonical (normalizeTtKey(name) == name).
[[nodiscard]] bool isCanonicalTtKey(std::string_view name);

} // namespace mumeproto
