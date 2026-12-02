// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 The MMapper Authors

#include "TtPattern.h"

#include <string>
#include <vector>

namespace mumeproto {

namespace {

bool isDigit(const char c)
{
    return c >= '0' && c <= '9';
}

/// Bytes in the UTF-8 character that starts with `c` (1 for a stray continuation byte).
size_t utf8Length(const unsigned char c)
{
    if (c >= 0xF0) {
        return 4;
    }
    if (c >= 0xE0) {
        return 3;
    }
    if (c >= 0xC0) {
        return 2;
    }
    return 1;
}

/// The class a wildcard letter names, if it names one.
bool classOf(const char c, TtCharClass &out)
{
    switch (c) {
    case 'd':
        out = TtCharClass::Digit;
        return true;
    case 'D':
        out = TtCharClass::NonDigit;
        return true;
    case 'w':
        out = TtCharClass::Word;
        return true;
    case 'W':
        out = TtCharClass::NonWord;
        return true;
    case 's':
        out = TtCharClass::Space;
        return true;
    case 'S':
        out = TtCharClass::NonSpace;
        return true;
    case 'a':
        out = TtCharClass::AnyNl;
        return true;
    case 'u':
    case 'U':
    case '.':
        out = TtCharClass::Any;
        return true;
    default:
        return false;
    }
}

/// For every `{` the index of its `}`, or npos; one pass, honouring `\` escapes and nesting.
std::vector<size_t> matchBraces(const std::string_view p)
{
    std::vector<size_t> close(p.size(), std::string::npos);
    std::vector<size_t> open;
    for (size_t i = 0; i < p.size(); ++i) {
        const char c = p[i];
        if (c == '\\') {
            ++i;
        } else if (c == '{') {
            open.push_back(i);
        } else if (c == '}' && !open.empty()) {
            close[open.back()] = i;
            open.pop_back();
        }
    }
    return close;
}

void appendRegexEscaped(std::string &out, const std::string_view text)
{
    for (const char c : text) {
        switch (c) {
        case '.':
        case '*':
        case '+':
        case '?':
        case '^':
        case '$':
        case '{':
        case '}':
        case '(':
        case ')':
        case '|':
        case '[':
        case ']':
        case '\\':
        case '/':
            out += '\\';
            out += c;
            break;
        default:
            out += c;
        }
    }
}

class Compiler final
{
private:
    std::string_view m_p;
    std::vector<size_t> m_close;
    TtPattern m_out;
    std::string m_lit;

public:
    explicit Compiler(const std::string_view source)
    {
        m_out.source = std::string{source};
        std::string_view p = source;
        if (!p.empty() && p.front() == '^') {
            m_out.anchorStart = true;
            p.remove_prefix(1);
        }
        if (!p.empty() && p.back() == '$' && !(p.size() >= 2 && p[p.size() - 2] == '\\')) {
            m_out.anchorEnd = true;
            p.remove_suffix(1);
        }
        m_p = p;
        m_close = matchBraces(p);
    }

    TtPattern run()
    {
        const std::string_view p = m_p;
        size_t i = 0;
        while (i < p.size()) {
            const char ch = p[i];
            if (ch == '\\' && i + 1 < p.size()) {
                const size_t n = utf8Length(static_cast<unsigned char>(p[i + 1]));
                m_lit.append(p.substr(i + 1, n));
                i += 1 + n;
                continue;
            }
            if (ch == '{') {
                const size_t end = m_close[i];
                if (end == std::string::npos) {
                    m_lit += ch;
                    ++i;
                    continue;
                }
                addRegex(p.substr(i + 1, end - i - 1), true);
                i = end + 1;
                continue;
            }
            if (ch != '%' || i + 1 >= p.size()) {
                m_lit += ch;
                ++i;
                continue;
            }
            i = wildcard(i);
        }
        endLiteral();
        finish();
        return std::move(m_out);
    }

private:
    bool atEnd(const size_t i) const { return i >= m_p.size(); }

    void endLiteral()
    {
        if (m_lit.empty()) {
            return;
        }
        TtSegment s;
        s.kind = TtSegmentKind::Literal;
        s.text = std::move(m_lit);
        m_lit.clear();
        m_out.segments.push_back(std::move(s));
    }

    int nextArg(const bool store) const { return store ? m_out.maxArg + 1 : 0; }

    void addWildcard(
        const TtCharClass cls, const int min, const int max, const bool greedy, const int arg)
    {
        endLiteral();
        TtSegment s;
        s.kind = TtSegmentKind::Wildcard;
        s.cls = cls;
        s.min = min;
        s.max = max;
        s.greedy = greedy;
        s.arg = arg;
        if (arg > m_out.maxArg) {
            m_out.maxArg = arg;
        }
        m_out.segments.push_back(std::move(s));
    }

    void addRegex(const std::string_view inner, const bool store)
    {
        endLiteral();
        TtSegment s;
        s.kind = TtSegmentKind::Regex;
        s.text = std::string{inner};
        s.greedy = true;
        s.arg = nextArg(store);
        if (s.arg > m_out.maxArg) {
            m_out.maxArg = s.arg;
        }
        m_out.segments.push_back(std::move(s));
    }

    /// Reads the wildcard at `i` (a `%`); returns the index after it.
    size_t wildcard(const size_t i)
    {
        const std::string_view p = m_p;
        size_t j = i + 1;
        bool store = true;
        if (j < p.size() && p[j] == '!') {
            store = false;
            ++j;
        }
        const char w = j < p.size() ? p[j] : '\0';
        if (isDigit(w)) {
            size_t k = j + 1;
            if (k < p.size() && isDigit(p[k])) {
                ++k;
            }
            const int n = std::stoi(std::string{p.substr(j, k - j)});
            addWildcard(TtCharClass::Any, 0, -1, atEnd(k), store ? n : 0);
            return k;
        }
        if (w == 'i' || w == 'I') {
            if (w == 'i') {
                m_out.caseInsensitive = true;
            }
            return j + 1;
        }
        if (w == '*') {
            addWildcard(TtCharClass::Any, 0, -1, atEnd(j + 1), nextArg(store));
            return j + 1;
        }
        if (w == '?') {
            addWildcard(TtCharClass::Any, 0, 1, true, nextArg(store));
            return j + 1;
        }
        if (w == '.') {
            addWildcard(TtCharClass::Any, 1, 1, true, nextArg(store));
            return j + 1;
        }
        if (w == '+') {
            return plus(j + 1, store);
        }
        TtCharClass cls{};
        if (w != '\0' && classOf(w, cls)) {
            addWildcard(cls, 0, -1, true, nextArg(store));
            return j + 1;
        }
        if (w == '{' && !store) {
            const size_t end = m_close[j];
            if (end != std::string::npos) {
                addRegex(p.substr(j + 1, end - j - 1), false);
                return end + 1;
            }
        }
        // Not a wildcard: a literal %.
        m_lit += '%';
        return i + 1;
    }

    /// `%+`, `%+n`, `%+nX`, `%+n..mX`, `%+n..X`, `%+..mX`; `k` is just after the `+`.
    size_t plus(size_t k, const bool store)
    {
        const std::string_view p = m_p;
        // Counts beyond 9 digits are capped: the regex engines refuse them anyway.
        const auto readNumber = [&](int &out) {
            const size_t from = k;
            long long v = 0;
            while (k < p.size() && isDigit(p[k])) {
                if (v < 100000000) {
                    v = v * 10 + (p[k] - '0');
                }
                ++k;
            }
            out = static_cast<int>(v);
            return k > from;
        };
        int min = 0;
        int max = -1;
        const bool hasMin = readNumber(min);
        bool range = false;
        if (k + 1 < p.size() && p[k] == '.' && p[k + 1] == '.') {
            range = true;
            k += 2;
            int m = 0;
            if (readNumber(m)) {
                max = m;
            }
        }
        if (!hasMin && !range) {
            addWildcard(TtCharClass::Any, 1, -1, atEnd(k), nextArg(store));
            return k;
        }
        TtCharClass cls = TtCharClass::Any;
        if (k < p.size() && classOf(p[k], cls)) {
            ++k;
        }
        if (!range) {
            max = min;
        }
        addWildcard(cls, min, max, true, nextArg(store));
        return k;
    }

    void finish()
    {
        const auto &segs = m_out.segments;
        size_t best = 0;
        for (const auto &s : segs) {
            if (s.kind == TtSegmentKind::Literal && s.text.size() > best) {
                best = s.text.size();
                m_out.requiredLiteral = s.text;
            }
        }
        if (m_out.anchorStart && !segs.empty() && segs.front().kind == TtSegmentKind::Literal) {
            m_out.lead = segs.front().text;
        }
        if (m_out.anchorEnd && !segs.empty() && segs.back().kind == TtSegmentKind::Literal) {
            m_out.tail = segs.back().text;
        }
    }
};

void appendQuantifier(std::string &out, const TtSegment &s)
{
    if (s.min == 0 && s.max < 0) {
        out += '*';
    } else if (s.min == 1 && s.max < 0) {
        out += '+';
    } else if (s.min == 0 && s.max == 1) {
        out += '?';
    } else if (s.min == 1 && s.max == 1) {
        return;
    } else if (s.max < 0) {
        out += '{' + std::to_string(s.min) + ",}";
    } else if (s.min == s.max) {
        out += '{' + std::to_string(s.min) + '}';
    } else {
        out += '{' + std::to_string(s.min) + ',' + std::to_string(s.max) + '}';
    }
    if (!s.greedy) {
        out += '?';
    }
}

} // namespace

const char *ttCharClassRegex(const TtCharClass cls)
{
    switch (cls) {
    case TtCharClass::Any:
        return ".";
    case TtCharClass::AnyNl:
        return "[\\s\\S]";
    case TtCharClass::Digit:
        return "[0-9]";
    case TtCharClass::NonDigit:
        return "[^0-9]";
    case TtCharClass::Word:
        return "[\\w\\x{00C0}-\\x{10FFFF}]";
    case TtCharClass::NonWord:
        return "[^\\w\\x{00C0}-\\x{10FFFF}]";
    case TtCharClass::Space:
        return "\\s";
    case TtCharClass::NonSpace:
        return "\\S";
    }
    return ".";
}

int countRegexGroups(const std::string_view src)
{
    int n = 0;
    bool inClass = false;
    for (size_t i = 0; i < src.size(); ++i) {
        const char c = src[i];
        if (c == '\\') {
            ++i;
            continue;
        }
        if (inClass) {
            if (c == ']') {
                inClass = false;
            }
            continue;
        }
        if (c == '[') {
            inClass = true;
        } else if (c == '(') {
            if (i + 1 >= src.size() || src[i + 1] != '?') {
                ++n;
            } else if (i + 3 < src.size() && (src[i + 2] == '<' || src[i + 2] == 'P')
                       && src[i + 3] != '=' && src[i + 3] != '!') {
                ++n; // (?<name>...) or (?P<name>...)
            } else if (i + 2 < src.size() && src[i + 2] == '\'') {
                ++n; // (?'name'...)
            }
        }
    }
    return n;
}

bool TtPattern::isPlain() const
{
    return !anchorStart && !anchorEnd && !caseInsensitive && segments.size() == 1
           && segments.front().kind == TtSegmentKind::Literal;
}

bool TtPattern::isWhole() const
{
    if (anchorStart || anchorEnd || caseInsensitive || segments.size() != 1) {
        return false;
    }
    const TtSegment &s = segments.front();
    return s.kind == TtSegmentKind::Wildcard && s.cls == TtCharClass::Any && s.min == 0
           && s.max < 0;
}

bool TtPattern::hasRegex() const
{
    for (const auto &s : segments) {
        if (s.kind == TtSegmentKind::Regex) {
            return true;
        }
    }
    return false;
}

std::string TtPattern::regexSource() const
{
    std::string out;
    if (anchorStart) {
        out += '^';
    }
    for (const auto &s : segments) {
        switch (s.kind) {
        case TtSegmentKind::Literal:
            appendRegexEscaped(out, s.text);
            break;
        case TtSegmentKind::Wildcard:
            out += s.arg > 0 ? "(" : "(?:";
            out += ttCharClassRegex(s.cls);
            appendQuantifier(out, s);
            out += ')';
            break;
        case TtSegmentKind::Regex:
            out += s.arg > 0 ? "(" : "(?:";
            out += s.text;
            out += ')';
            break;
        }
    }
    if (anchorEnd) {
        out += '$';
    }
    return out;
}

std::vector<int> TtPattern::groupArgs() const
{
    std::vector<int> out{0};
    for (const auto &s : segments) {
        if (s.kind == TtSegmentKind::Literal) {
            continue;
        }
        if (s.arg > 0) {
            out.push_back(s.arg);
        }
        if (s.kind == TtSegmentKind::Regex) {
            const int inner = countRegexGroups(s.text);
            for (int g = 0; g < inner; ++g) {
                out.push_back(0);
            }
        }
    }
    return out;
}

TtPattern compileTtPattern(const std::string_view pattern)
{
    return Compiler{pattern}.run();
}

} // namespace mumeproto
