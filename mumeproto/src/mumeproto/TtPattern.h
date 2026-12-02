#pragma once
// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 The MMapper Authors

// The tt++ (TinTin++) pattern language of the client language (Indemma ADR 0214, ADR 0213 item 2),
// compiled into a form a matcher can use without a regex engine. Plain C++17, no Qt: the
// `{regex}` parts are kept as source text and compiled by the caller (TtRegex.h does it with
// QRegularExpression).
//
// What a pattern may hold, as tt++, MUME Cockpit and webcockpit write it:
//   ^ at the start, $ at the end     anchors (elsewhere literal)
//   %0-%99                           any text, stored in that argument (%0: not stored apart)
//   %*  %+  %?  %.                   0+ / 1+ / 0-1 / exactly 1 characters
//   %d %D %w %W %s %S %a %u %U       digits, non-digits, word chars, non-word, spaces,
//                                    non-spaces, anything with newlines, any (u/U as %*): each 0+
//   %+min..maxX, %+min..X, %+nX      ranges on X (one of d D w W s S a u U .); %+1..d is one or
//                                    more digits; without `..` the count is exact
//   %!X, %!{...}                     as above, not stored
//   %i / %I                          case-insensitive / sensitive (the whole pattern)
//   {regex}                          an embedded regex (PCRE2 syntax), stored
//   \x                               literal x
//   everything else                  literal
//
// Wildcards other than %N store their text in the next argument after the highest one used so
// far, as tt++ does. A %N, %*, or %+ that ends the pattern (before an ending $) is greedy, any
// other of them lazy; classes and ranges are greedy. Word characters include non-ASCII letters
// (U+00C0 and up), so `é` is a word character.
//
// Text is UTF-8. Counts (%., ranges) are in characters (code points), not bytes.

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace mumeproto {

/// The characters a wildcard takes.
enum class TtCharClass : uint8_t {
    Any,      ///< any character but a newline (`%*`, `%.`, `%u`, `%N`)
    AnyNl,    ///< any character with newlines (`%a`)
    Digit,    ///< `%d`
    NonDigit, ///< `%D`
    Word,     ///< `%w`: letters, digits, `_` and every character from U+00C0
    NonWord,  ///< `%W`
    Space,    ///< `%s`
    NonSpace, ///< `%S`
};

enum class TtSegmentKind : uint8_t {
    Literal,  ///< text to match as is (case-folded when the pattern is case-insensitive)
    Wildcard, ///< a run of `cls` characters, `min` to `max` long
    Regex,    ///< an embedded `{regex}`; `text` is its source
};

/// One piece of a compiled pattern, in order.
struct TtSegment final
{
    TtSegmentKind kind = TtSegmentKind::Literal;
    /// Literal: the bytes (escapes resolved). Regex: the regex source between the braces.
    std::string text;
    TtCharClass cls = TtCharClass::Any;
    /// Wildcard length in characters; `max` < 0 is unbounded.
    int min = 0;
    int max = -1;
    /// Wildcard: takes as much as it can (true) or as little (false).
    bool greedy = false;
    /// The argument (1-99) this segment's text is stored in; 0: not stored apart.
    int arg = 0;

    [[nodiscard]] bool operator==(const TtSegment &o) const
    {
        return kind == o.kind && text == o.text && cls == o.cls && min == o.min && max == o.max
               && greedy == o.greedy && arg == o.arg;
    }
};

/// A compiled tt++ pattern.
struct TtPattern final
{
    /// The pattern as written.
    std::string source;
    std::vector<TtSegment> segments;
    bool anchorStart = false; ///< `^`
    bool anchorEnd = false;   ///< `$`
    bool caseInsensitive = false;
    /// The highest argument a match fills (0: none but the whole match).
    int maxArg = 0;
    /// The longest literal every match contains: the prefilter's key (Aho-Corasick). Empty when
    /// the pattern has no literal. With `caseInsensitive` it must be searched case-folded.
    std::string requiredLiteral;
    /// With `^`: the literal the pattern starts with, else empty.
    std::string lead;
    /// With `$`: the literal the pattern ends with, else empty.
    std::string tail;

    /// One literal, no wildcard, regex, anchor or `%i`: a plain substring.
    [[nodiscard]] bool isPlain() const;
    /// One unanchored `%*` or `%N` (no `%i`): matches every one-line text whole.
    [[nodiscard]] bool isWhole() const;
    /// True when a segment is an embedded regex.
    [[nodiscard]] bool hasRegex() const;
    /// The same pattern as one PCRE2 regex (QRegularExpression's syntax), without flags (add
    /// case-insensitivity from `caseInsensitive`). Capture groups in order; `groupArgs()` says
    /// which argument each fills.
    [[nodiscard]] std::string regexSource() const;
    /// For each capture group of `regexSource()` (index 1 up; index 0 is the whole match), the
    /// argument it fills, or 0.
    [[nodiscard]] std::vector<int> groupArgs() const;
};

/// Compiles a tt++ pattern. Never fails: what is not a wildcard is literal (an unclosed `{`,
/// a `%` before an unknown letter). The embedded regexes are not checked here (TtRegex.h).
/// Linear in the pattern's length.
[[nodiscard]] TtPattern compileTtPattern(std::string_view pattern);

/// The number of capture groups a regex source opens (an approximation that skips escapes and
/// character classes, and counts named groups).
[[nodiscard]] int countRegexGroups(std::string_view regex);

/// A character class's regex text (PCRE2).
[[nodiscard]] const char *ttCharClassRegex(TtCharClass cls);

} // namespace mumeproto
