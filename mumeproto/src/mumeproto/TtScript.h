#pragma once
// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 The MMapper Authors

// The reader of the client language (Indemma ADR 0214, FEAT.457): tt++ (TinTin++) syntax as MUME
// Cockpit and webcockpit write it, read into Mudlet-shaped rule records. Plain C++17 (the
// embedded regexes are checked with QRegularExpression, TtRegex.h).
//
// Two layers:
// - TtDocument: the text as nodes, kept losslessly. A node is a top-level command (`#verb
//   {arg} {arg} ...`, ending at a newline or `;` outside braces; braces may span lines), a
//   run of whitespace and `;` separators, or a text line (what tt++ would send to the game).
//   Comments (`#nop`), blank lines, order and unknown commands survive byte for byte:
//   text() == the input, always. An edit replaces one node's text.
// - TtRuleSet (readTtRules()): the rule records the document defines, read in order as tt++
//   would: `#action #alias #gag #highlight #substitute #variable #macro #class` with their
//   `#un...` forms, and Indemma's own `#route` and `#sound` (with `#unroute`, `#unsound`) in
//   the same brace form. A rule defined again with the same key replaces the earlier one; an
//   `#un...` removes it; `#class {name} {open}` ... `{close}` puts rules in a group, `{kill}`
//   removes the group's rules. Commands' bodies are opaque strings: nothing is expanded.
//
// Command words are case-insensitive and may be shortened to a unique prefix, resolved as tt++
// resolves them (the first command in alphabetical order that starts with the word; an exact
// name always wins; `#a` is #action, `#s` #scan, as in tt++). Indemma's own
// verbs resolve only by their full name and never take a tt++ name or a prefix of one (ADR
// 0214 item 6).
//
// Malformed input never stops the reader: every problem is a diagnostic with its line.

#include "TtPattern.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace mumeproto {

// ---------------------------------------------------------------------------------------------
// Diagnostics
// ---------------------------------------------------------------------------------------------

enum class TtSeverity : uint8_t {
    Info,    ///< kept and harmless (an unknown command, a listing command in a file)
    Warning, ///< kept, but probably not what was meant (a bad priority, an unknown #class option)
    Error,   ///< the line defines nothing (an unclosed brace, a bad regex, a missing pattern)
};

struct TtDiagnostic final
{
    int line = 0;   ///< 1-based
    int column = 0; ///< 1-based, in bytes
    TtSeverity severity = TtSeverity::Info;
    std::string message;
};

// ---------------------------------------------------------------------------------------------
// Commands
// ---------------------------------------------------------------------------------------------

/// The canonical (lower-case, full) name a command word resolves to, or empty when the word is
/// no command we know (it is kept as written). `word` is without the `#`.
[[nodiscard]] std::string resolveTtCommand(std::string_view word);

/// Every tt++ command name, alphabetical: the resolution order.
[[nodiscard]] const std::vector<std::string> &ttTinTinCommands();

/// Indemma's own verbs this reader knows (`route`, `sound`, `unroute`, `unsound`).
[[nodiscard]] const std::vector<std::string> &ttIndemmaCommands();

/// The tt++ verbs this reader turns into rules or groups.
[[nodiscard]] const std::vector<std::string> &ttImplementedTinTinCommands();

/// Whether `name` may be an Indemma verb (the client's registry asks it for each of its own,
/// `#window`, `#target`, ...): empty when it may, else why not (it is a tt++ command, or a
/// prefix of one, so it would take a tt++ abbreviation).
[[nodiscard]] std::optional<std::string> checkIndemmaVerbName(std::string_view name);

// ---------------------------------------------------------------------------------------------
// Arguments
// ---------------------------------------------------------------------------------------------

/// Index of the `}` matching the `{` at `open`, or npos. Honours `\` escapes and nesting.
[[nodiscard]] size_t matchTtBrace(std::string_view text, size_t open);

/// Splits a command list at `;` outside braces (a `\` protects the next character). Parts are
/// trimmed; empty parts dropped. For a command's body, which stays opaque to this reader.
[[nodiscard]] std::vector<std::string> splitTtCommands(std::string_view text);

/// A cursor over a command's argument text, as tt++ reads it.
class TtArgReader final
{
private:
    std::string_view m_text;
    size_t m_pos = 0;

public:
    enum class Mode : uint8_t {
        One, ///< an unbraced argument is one word
        All, ///< an unbraced argument is the rest of the text, trimmed
    };

    explicit TtArgReader(std::string_view text)
        : m_text{text}
    {}

    /// The next argument: the inside of `{...}`, or else a word (One) or the rest (All). Empty
    /// at the end. An unclosed `{` takes the rest.
    std::string_view next(Mode mode = Mode::One);
    /// Only whitespace is left.
    [[nodiscard]] bool done();
    /// The next argument is braced.
    [[nodiscard]] bool nextIsBraced();
    /// The unread rest, trimmed.
    std::string_view rest();
};

// ---------------------------------------------------------------------------------------------
// The document
// ---------------------------------------------------------------------------------------------

enum class TtNodeKind : uint8_t {
    Space,   ///< whitespace, newlines and `;` between commands
    Command, ///< `#word args...`
    Text,    ///< a line without `#` (sent to the game by tt++)
};

struct TtNode final
{
    TtNodeKind kind = TtNodeKind::Space;
    /// The exact bytes.
    std::string raw;
    int line = 1;   ///< where `raw` starts, 1-based
    int column = 1; ///< 1-based, in bytes
    /// Command: the word as written, without `#`.
    std::string word;
    /// Command: the canonical name, empty when unknown.
    std::string verb;
    /// Command: the text after the word (untrimmed).
    std::string args;
    /// Command or text: a `{` is not closed before the end of the text.
    bool unclosed = false;
};

class TtDocument final
{
private:
    std::vector<TtNode> m_nodes;
    std::vector<TtDiagnostic> m_diagnostics;

public:
    /// Reads `text`; never fails (see diagnostics()).
    [[nodiscard]] static TtDocument parse(std::string_view text);

    [[nodiscard]] const std::vector<TtNode> &nodes() const { return m_nodes; }
    /// The syntax problems (unclosed braces, unknown commands).
    [[nodiscard]] const std::vector<TtDiagnostic> &diagnostics() const { return m_diagnostics; }
    /// The text back, byte for byte as read (and edited).
    [[nodiscard]] std::string text() const;

    /// Replaces node `index`'s text (a command such as formatTtRule() writes, or anything):
    /// the document is read again, so the new text may become several nodes. Out of range: no-op.
    void replaceNode(size_t index, std::string_view raw);
    /// Removes node `index` and the separator after it up to and including its newline.
    void removeNode(size_t index);
    /// Appends `raw` as a new line (a newline is put before it when the text does not end in one).
    void appendLine(std::string_view raw);
};

// ---------------------------------------------------------------------------------------------
// Rules
// ---------------------------------------------------------------------------------------------

enum class TtRuleKind : uint8_t {
    Action,     ///< #action {pattern} {commands} {priority}
    Alias,      ///< #alias {name} {commands} {priority}
    Gag,        ///< #gag {pattern}
    Highlight,  ///< #highlight {pattern} {style} {priority}
    Substitute, ///< #substitute {pattern} {text} {priority}
    Variable,   ///< #variable {name} {value}
    Macro,      ///< #macro {key} {commands}
    Route,      ///< #route {pattern} {places} {priority} (Indemma)
    Sound,      ///< #sound {pattern} {sound id} {priority} (Indemma)
};

/// The verb that defines rules of a kind ("action", ..., "route").
[[nodiscard]] const char *ttRuleVerb(TtRuleKind kind);

enum class TtPatternKind : uint8_t {
    Text, ///< a tt++ pattern (TtPattern.h): actions, aliases, gags, highlights, ...
    Key,  ///< a #macro key (TtKeys.h)
    Name, ///< a variable's name
};

/// One pattern of a rule, tagged with its kind (Mudlet's shape: a rule may hold several; the
/// tt++ text form writes one).
struct TtRulePattern final
{
    TtPatternKind kind = TtPatternKind::Text;
    /// As written.
    std::string source;
    /// Text: the compiled pattern.
    TtPattern compiled;
    /// Key: the canonical key name (TtKeys.h), empty when it is not a keyboard key we know.
    std::string key;
};

/// A rule record (Mudlet's shape): what the UI edits and the text form writes.
struct TtRule final
{
    TtRuleKind kind = TtRuleKind::Action;
    /// The rule's key: the pattern, alias name, key or variable name as written.
    std::string name;
    /// The #class it was defined in, empty for none.
    std::string group;
    /// The text form has no switch: always true when read. A store toggles it.
    bool enabled = true;
    /// The priority as written (empty: none given) and its value (tt++'s default 5; lower first).
    std::string priorityText;
    double priority = 5.0;
    /// Definition order in the document (later definitions are later).
    int order = 0;
    std::vector<TtRulePattern> patterns;
    /// Fields: which are used depends on the kind.
    std::string commands; ///< action, alias, macro: opaque
    std::string style;    ///< highlight: the colour/style text as written
    std::string replace;  ///< substitute: the new text
    std::string places;   ///< route: the places text as written (ADR 0213 item 5)
    std::string sound;    ///< sound: the sound id
    std::string value;    ///< variable: the value
    /// The node of the document that defined it, and its line.
    size_t node = 0;
    int line = 0;
};

struct TtClass final
{
    std::string name;
    int line = 0;      ///< first named
    bool open = false; ///< still open at the end of the text
};

struct TtRuleSet final
{
    /// In definition order (a replaced rule takes its new place).
    std::vector<TtRule> rules;
    /// Every #class named, in order of first mention.
    std::vector<TtClass> classes;
    std::vector<TtDiagnostic> diagnostics;

    /// The rules of a kind in firing order: priority (lower first), then definition order.
    [[nodiscard]] std::vector<const TtRule *> ordered(TtRuleKind kind) const;
    /// The rule of a kind with that key (for a macro the canonical key also matches).
    [[nodiscard]] const TtRule *find(TtRuleKind kind, std::string_view name) const;
    /// True when a diagnostic is an Error.
    [[nodiscard]] bool hasErrors() const;
};

/// Reads the rules a document defines (its syntax diagnostics included).
[[nodiscard]] TtRuleSet readTtRules(const TtDocument &doc);
/// Shorthand: parse and read.
[[nodiscard]] TtRuleSet readTtRules(std::string_view text);

/// True when every `{` in `text` has its `}` (and no `}` is stray), so it can stand in braces.
[[nodiscard]] bool ttBracesBalanced(std::string_view text);

/// `#verb {arg} {arg} ...`; nothing when an argument's braces are not balanced.
[[nodiscard]] std::optional<std::string> formatTtCommand(std::string_view verb,
                                                         const std::vector<std::string> &args);

/// The rule's line in the text form (its first pattern; the priority only when one is given).
[[nodiscard]] std::optional<std::string> formatTtRule(const TtRule &rule);

} // namespace mumeproto
