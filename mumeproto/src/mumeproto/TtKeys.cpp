// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 The MMapper Authors

#include "TtKeys.h"

#include <cctype>
#include <map>
#include <string>
#include <vector>

namespace mumeproto {

namespace {

struct Mods final
{
    bool ctrl = false;
    bool alt = false;
    bool shift = false;
    bool meta = false;
};

std::string lower(const std::string_view s)
{
    std::string out{s};
    for (char &c : out) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return out;
}

std::string collapseSpaces(const std::string_view s)
{
    std::string out;
    bool space = false;
    for (const char c : s) {
        if (c == ' ' || c == '\t') {
            space = true;
            continue;
        }
        if (space && !out.empty()) {
            out += ' ';
        }
        space = false;
        out += c;
    }
    return out;
}

/// Lower-case alias (and canonical name) -> canonical key part.
class KeyTable final
{
private:
    std::map<std::string, std::string> m_alias;

    void add(const std::string &name, const std::vector<std::string> &aliases = {})
    {
        m_alias[lower(name)] = name;
        for (const auto &a : aliases) {
            m_alias[lower(a)] = name;
        }
    }

public:
    KeyTable()
    {
        for (int i = 1; i <= 24; ++i) {
            add("F" + std::to_string(i));
        }
        for (int i = 0; i <= 9; ++i) {
            const std::string d = std::to_string(i);
            add("Numpad" + d, {"Numpad " + d, "kp" + d, "Keypad " + d, "Keypad" + d});
        }
        add("NumpadDecimal", {"Numpad .", "Numpad.", "Keypad ."});
        add("NumpadEnter", {"Numpad Enter", "Keypad Enter"});
        add("NumpadMultiply", {"Numpad *", "Numpad*", "Keypad *"});
        add("NumpadAdd", {"Numpad +", "Numpad+", "Keypad +"});
        add("NumpadSubtract", {"Numpad -", "Numpad-", "Keypad -"});
        add("NumpadDivide", {"Numpad /", "Numpad/", "Keypad /"});
        add("NumpadEqual", {"Numpad =", "Numpad="});
        add("NumpadComma", {"Numpad ,", "Numpad,"});
        for (char c = 'A'; c <= 'Z'; ++c) {
            const std::string l(1, c);
            add(l, {"Key" + l});
        }
        for (int i = 0; i <= 9; ++i) {
            const std::string d = std::to_string(i);
            add(d, {"Digit" + d});
        }
        add("ArrowUp", {"Up", "Arrow Up"});
        add("ArrowDown", {"Down", "Arrow Down"});
        add("ArrowLeft", {"Left", "Arrow Left"});
        add("ArrowRight", {"Right", "Arrow Right"});
        add("Home");
        add("End");
        add("PageUp", {"PgUp", "Page Up"});
        add("PageDown", {"PgDn", "Page Down"});
        add("Insert", {"Ins"});
        add("Delete", {"Del"});
        add("Tab");
        add("Backspace", {"BS"});
        add("Enter", {"Return"});
        add("Escape", {"Esc"});
        add("Space");
        add("Minus", {"-"});
        add("Equal", {"="});
        add("BracketLeft", {"["});
        add("BracketRight", {"]"});
        add("Backslash", {"\\"});
        add("Semicolon", {";"});
        add("Quote", {"'"});
        add("Backquote", {"`"});
        add("Comma", {","});
        add("Period", {"."});
        add("Slash", {"/"});
        add("IntlBackslash");
        add("IntlRo");
        add("IntlYen");
        add("Pause");
        add("ScrollLock");
        add("PrintScreen");
        add("ContextMenu", {"Menu"});
    }

    const std::string *find(const std::string_view text) const
    {
        auto it = m_alias.find(lower(text));
        if (it == m_alias.end()) {
            it = m_alias.find(lower(collapseSpaces(text)));
        }
        return it == m_alias.end() ? nullptr : &it->second;
    }
};

const KeyTable &table()
{
    static const KeyTable t;
    return t;
}

std::string build(const Mods &m, const std::string &key)
{
    std::string s;
    if (m.ctrl) {
        s += "Ctrl+";
    }
    if (m.alt) {
        s += "Alt+";
    }
    if (m.shift) {
        s += "Shift+";
    }
    if (m.meta) {
        s += "Meta+";
    }
    return s + key;
}

/// xterm's modifier parameter: 1 + Shift(1) + Alt(2) + Ctrl(4) + Meta(8).
std::optional<std::string> withXtermMods(const std::string &key, const int param)
{
    const int m = param - 1;
    if (m < 0 || m > 15) {
        return std::nullopt;
    }
    Mods mods;
    mods.shift = (m & 1) != 0;
    mods.alt = (m & 2) != 0;
    mods.ctrl = (m & 4) != 0;
    mods.meta = (m & 8) != 0;
    return build(mods, key);
}

const char *ss3Key(const char c)
{
    switch (c) {
    case 'p':
        return "Numpad0";
    case 'q':
        return "Numpad1";
    case 'r':
        return "Numpad2";
    case 's':
        return "Numpad3";
    case 't':
        return "Numpad4";
    case 'u':
        return "Numpad5";
    case 'v':
        return "Numpad6";
    case 'w':
        return "Numpad7";
    case 'x':
        return "Numpad8";
    case 'y':
        return "Numpad9";
    case 'n':
        return "NumpadDecimal";
    case 'M':
        return "NumpadEnter";
    case 'j':
        return "NumpadMultiply";
    case 'k':
        return "NumpadAdd";
    case 'l':
        return "NumpadComma";
    case 'm':
        return "NumpadSubtract";
    case 'o':
        return "NumpadDivide";
    case 'X':
        return "NumpadEqual";
    default:
        return nullptr;
    }
}

/// CSI and SS3 final letters shared by both forms.
const char *finalKey(const char c)
{
    switch (c) {
    case 'A':
        return "ArrowUp";
    case 'B':
        return "ArrowDown";
    case 'C':
        return "ArrowRight";
    case 'D':
        return "ArrowLeft";
    case 'H':
        return "Home";
    case 'F':
        return "End";
    case 'P':
        return "F1";
    case 'Q':
        return "F2";
    case 'R':
        return "F3";
    case 'S':
        return "F4";
    default:
        return nullptr;
    }
}

const char *tildeKey(const int n)
{
    switch (n) {
    case 1:
        return "Home";
    case 2:
        return "Insert";
    case 3:
        return "Delete";
    case 4:
        return "End";
    case 5:
        return "PageUp";
    case 6:
        return "PageDown";
    case 11:
        return "F1";
    case 12:
        return "F2";
    case 13:
        return "F3";
    case 14:
        return "F4";
    case 15:
        return "F5";
    case 17:
        return "F6";
    case 18:
        return "F7";
    case 19:
        return "F8";
    case 20:
        return "F9";
    case 21:
        return "F10";
    case 23:
        return "F11";
    case 24:
        return "F12";
    default:
        return nullptr;
    }
}

bool readInt(const std::string_view s, size_t &i, int &out)
{
    const size_t from = i;
    int v = 0;
    while (i < s.size() && std::isdigit(static_cast<unsigned char>(s[i])) && i - from < 4) {
        v = v * 10 + (s[i] - '0');
        ++i;
    }
    out = v;
    return i > from;
}

/// The key after an ESC prefix.
std::optional<std::string> fromEscape(const std::string_view rest)
{
    if (rest.size() == 2 && rest[0] == 'O') {
        if (const char *k = ss3Key(rest[1])) {
            return std::string{k};
        }
        if (const char *k = finalKey(rest[1])) {
            return std::string{k};
        }
        return std::nullopt;
    }
    if (rest.size() >= 3 && rest[0] == 'O') { // \eO2P: Shift+F1 on some terminals
        size_t i = 1;
        int mod = 0;
        if (readInt(rest, i, mod) && i + 1 == rest.size()) {
            const char f = rest[i];
            if (f == 'P' || f == 'Q' || f == 'R' || f == 'S') {
                return withXtermMods(finalKey(f), mod);
            }
        }
        return std::nullopt;
    }
    if (!rest.empty() && rest[0] == '[') {
        size_t i = 1;
        int n = 0;
        if (readInt(rest, i, n)) {
            int mod = 0;
            bool hasMod = false;
            if (i < rest.size() && rest[i] == ';') {
                ++i;
                hasMod = readInt(rest, i, mod);
                if (!hasMod) {
                    return std::nullopt;
                }
            }
            if (i + 1 != rest.size()) {
                return std::nullopt;
            }
            const char f = rest[i];
            if (f == '~') {
                const char *k = tildeKey(n);
                if (!k) {
                    return std::nullopt;
                }
                return hasMod ? withXtermMods(k, mod) : std::optional<std::string>{k};
            }
            // \e[1;5A: CSI 1 ; mod final.
            const char *k = finalKey(f);
            if (!k || n != 1 || !hasMod) {
                return std::nullopt;
            }
            return withXtermMods(k, mod);
        }
        if (rest.size() == 2) {
            if (rest[1] == 'Z') {
                Mods m;
                m.shift = true;
                return build(m, "Tab");
            }
            if (const char *k = finalKey(rest[1])) {
                return std::string{k};
            }
        }
        return std::nullopt;
    }
    if (rest.size() == 1) {
        const char c = rest[0];
        Mods m;
        m.alt = true;
        if (c >= 'a' && c <= 'z') {
            return build(m, std::string(1, static_cast<char>(c - 'a' + 'A')));
        }
        if (c >= 'A' && c <= 'Z') {
            m.shift = true;
            return build(m, std::string(1, c));
        }
        if (c >= '0' && c <= '9') {
            return build(m, std::string(1, c));
        }
    }
    return std::nullopt;
}

/// Length of an ESC prefix at the start of `s`, or 0.
size_t escPrefix(const std::string_view s)
{
    if (!s.empty() && s[0] == '\x1b') {
        return 1;
    }
    const std::string l = lower(s.substr(0, 4));
    if (l.rfind("\\e", 0) == 0) {
        return 2;
    }
    if (l.rfind("\\x1b", 0) == 0) {
        return 4;
    }
    if (l.rfind("\\033", 0) == 0) {
        return 4;
    }
    return 0;
}

bool modWord(const std::string &w, Mods &m)
{
    if (w == "ctrl" || w == "control" || w == "ctl") {
        m.ctrl = true;
    } else if (w == "alt" || w == "option") {
        m.alt = true;
    } else if (w == "shift") {
        m.shift = true;
    } else if (w == "meta" || w == "cmd" || w == "super" || w == "win") {
        m.meta = true;
    } else {
        return false;
    }
    return true;
}

std::string_view trim(std::string_view s)
{
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t')) {
        s.remove_prefix(1);
    }
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t')) {
        s.remove_suffix(1);
    }
    return s;
}

std::optional<std::string> parseName(std::string_view text)
{
    Mods m;
    std::string_view rest = trim(text);
    // Modifier words before a `+`; the last part is the key (which may itself be `+`).
    for (;;) {
        size_t i = 0;
        while (i < rest.size() && std::isalpha(static_cast<unsigned char>(rest[i]))) {
            ++i;
        }
        size_t j = i;
        while (j < rest.size() && rest[j] == ' ') {
            ++j;
        }
        if (i == 0 || j >= rest.size() || rest[j] != '+') {
            break;
        }
        size_t k = j + 1;
        while (k < rest.size() && rest[k] == ' ') {
            ++k;
        }
        if (k >= rest.size() || !modWord(lower(rest.substr(0, i)), m)) {
            break;
        }
        rest = rest.substr(k);
    }
    const std::string *key = table().find(rest);
    if (!key) {
        return std::nullopt;
    }
    return build(m, *key);
}

} // namespace

std::optional<std::string> normalizeTtKey(const std::string_view written)
{
    if (const size_t n = escPrefix(written)) {
        return fromEscape(written.substr(n));
    }
    if (written.size() == 2 && written[0] == '^'
        && std::isalpha(static_cast<unsigned char>(written[1]))) {
        Mods m;
        m.ctrl = true;
        return build(m,
                     std::string(1,
                                 static_cast<char>(
                                     std::toupper(static_cast<unsigned char>(written[1])))));
    }
    return parseName(written);
}

bool isCanonicalTtKey(const std::string_view name)
{
    const auto c = normalizeTtKey(name);
    return c && *c == name;
}

} // namespace mumeproto
