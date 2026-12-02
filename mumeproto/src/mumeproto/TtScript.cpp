// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 The MMapper Authors

#include "TtScript.h"

#include "TtKeys.h"
#include "TtRegex.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <string>
#include <vector>

namespace mumeproto {

namespace {

bool isWs(const char c)
{
    return c == ' ' || c == '\t' || c == '\n' || c == '\r';
}

std::string lower(const std::string_view s)
{
    std::string out{s};
    for (char &c : out) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return out;
}

std::string_view trim(std::string_view s)
{
    while (!s.empty() && isWs(s.front())) {
        s.remove_prefix(1);
    }
    while (!s.empty() && isWs(s.back())) {
        s.remove_suffix(1);
    }
    return s;
}

bool startsWith(const std::string_view s, const std::string_view prefix)
{
    return s.substr(0, prefix.size()) == prefix;
}

/// Every tt++ command (2.02), alphabetical: tt++ resolves an abbreviation to the first name in
/// this order that starts with it, so the inert ones are listed too (`#re` is #read).
const std::vector<std::string> kTinTin = {
    "action",     "alias",      "all",      "banner",       "bell",     "break",
    "buffer",     "button",     "case",     "cat",          "chat",     "class",
    "commands",   "config",     "continue", "cr",           "cursor",   "daemon",
    "debug",      "default",    "delay",    "dictionary",   "draw",     "echo",
    "edit",       "else",       "elseif",   "end",          "event",    "foreach",
    "format",     "function",   "gag",      "grep",         "gts",      "help",
    "highlight",  "history",    "if",       "ignore",       "info",     "kill",
    "line",       "list",       "local",    "log",          "loop",     "lua",
    "macro",      "map",        "math",     "message",      "nop",      "parse",
    "path",       "pathdir",    "port",     "prompt",       "read",     "regexp",
    "replace",    "return",     "run",      "scan",         "screen",   "script",
    "send",       "session",    "showme",   "snoop",        "split",    "ssl",
    "substitute", "switch",     "system",   "tab",          "test",     "textin",
    "ticker",     "time",       "unaction", "unalias",      "unbutton", "undelay",
    "unevent",    "unfunction", "ungag",    "unhighlight",  "unlocal",  "unmacro",
    "unpathdir",  "unprompt",   "unsplit",  "unsubstitute", "untab",    "unticker",
    "unvariable", "variable",   "while",    "write",        "zap",
};

/// Indemma's rule verbs (ADR 0213 items 5-6): full names only.
const std::vector<std::string> kIndemma = {"route", "sound", "unroute", "unsound"};

const std::vector<std::string> kImplemented = {
    "action",
    "alias",
    "class",
    "gag",
    "highlight",
    "macro",
    "nop",
    "substitute",
    "unaction",
    "unalias",
    "ungag",
    "unhighlight",
    "unmacro",
    "unsubstitute",
    "unvariable",
    "variable",
};

size_t scanToEnd(const std::string_view text, size_t i, int &depth)
{
    // Returns the index of the `\n` or `;` that ends a top-level command, or text.size().
    depth = 0;
    for (; i < text.size(); ++i) {
        const char c = text[i];
        if (c == '\\') {
            ++i;
        } else if (c == '{') {
            ++depth;
        } else if (c == '}') {
            if (depth > 0) {
                --depth;
            }
        } else if (depth == 0 && (c == '\n' || c == ';')) {
            return i;
        }
    }
    return text.size();
}

void advance(const std::string_view raw, int &line, int &column)
{
    for (const char c : raw) {
        if (c == '\n') {
            ++line;
            column = 1;
        } else {
            ++column;
        }
    }
}

struct Pending final
{
    TtRuleKind kind;
    const char *usage;
};

std::optional<Pending> defineVerb(const std::string &verb)
{
    if (verb == "action") {
        return Pending{TtRuleKind::Action, "#action {pattern} {commands} {priority}"};
    }
    if (verb == "alias") {
        return Pending{TtRuleKind::Alias, "#alias {name} {commands} {priority}"};
    }
    if (verb == "gag") {
        return Pending{TtRuleKind::Gag, "#gag {pattern}"};
    }
    if (verb == "highlight") {
        return Pending{TtRuleKind::Highlight, "#highlight {pattern} {style} {priority}"};
    }
    if (verb == "substitute") {
        return Pending{TtRuleKind::Substitute, "#substitute {pattern} {text} {priority}"};
    }
    if (verb == "variable") {
        return Pending{TtRuleKind::Variable, "#variable {name} {value}"};
    }
    if (verb == "macro") {
        return Pending{TtRuleKind::Macro, "#macro {key} {commands}"};
    }
    if (verb == "route") {
        return Pending{TtRuleKind::Route, "#route {pattern} {places} {priority}"};
    }
    if (verb == "sound") {
        return Pending{TtRuleKind::Sound, "#sound {pattern} {sound id} {priority}"};
    }
    return std::nullopt;
}

bool hasPriority(const TtRuleKind k)
{
    return k == TtRuleKind::Action || k == TtRuleKind::Alias || k == TtRuleKind::Highlight
           || k == TtRuleKind::Substitute || k == TtRuleKind::Route || k == TtRuleKind::Sound;
}

bool hasBody(const TtRuleKind k)
{
    return k != TtRuleKind::Gag;
}

class RuleReader final
{
private:
    const TtDocument &m_doc;
    TtRuleSet m_set;
    std::vector<std::string> m_open; // the #class stack
    int m_order = 0;

public:
    explicit RuleReader(const TtDocument &doc)
        : m_doc{doc}
    {
        m_set.diagnostics = doc.diagnostics();
    }

    TtRuleSet run()
    {
        const auto &nodes = m_doc.nodes();
        for (size_t i = 0; i < nodes.size(); ++i) {
            const TtNode &n = nodes[i];
            if (n.kind != TtNodeKind::Command || n.unclosed || n.verb.empty()) {
                continue;
            }
            command(i, n);
        }
        for (auto &c : m_set.classes) {
            c.open = std::find(m_open.begin(), m_open.end(), c.name) != m_open.end();
        }
        std::stable_sort(m_set.diagnostics.begin(),
                         m_set.diagnostics.end(),
                         [](const TtDiagnostic &a, const TtDiagnostic &b) {
                             return a.line < b.line;
                         });
        return std::move(m_set);
    }

private:
    void diag(const TtNode &n, const TtSeverity s, std::string msg)
    {
        m_set.diagnostics.push_back(TtDiagnostic{n.line, n.column, s, std::move(msg)});
    }

    std::string currentGroup() const { return m_open.empty() ? std::string{} : m_open.back(); }

    void noteClass(const std::string &name, const int line)
    {
        for (const auto &c : m_set.classes) {
            if (c.name == name) {
                return;
            }
        }
        m_set.classes.push_back(TtClass{name, line, false});
    }

    static bool sameKey(const TtRule &r, const TtRuleKind kind, const std::string_view name)
    {
        if (r.kind != kind) {
            return false;
        }
        if (r.name == name) {
            return true;
        }
        if (kind == TtRuleKind::Macro && !r.patterns.empty() && !r.patterns.front().key.empty()) {
            const auto k = normalizeTtKey(name);
            return k && *k == r.patterns.front().key;
        }
        return false;
    }

    /// Removes the rules of `kind` keyed `name`; how many.
    size_t remove(const TtRuleKind kind, const std::string_view name)
    {
        auto &rules = m_set.rules;
        const auto before = rules.size();
        rules.erase(std::remove_if(rules.begin(),
                                   rules.end(),
                                   [&](const TtRule &r) { return sameKey(r, kind, name); }),
                    rules.end());
        return before - rules.size();
    }

    void command(const size_t index, const TtNode &n)
    {
        const std::string &verb = n.verb;
        if (verb == "class") {
            classCommand(n);
            return;
        }
        if (auto p = defineVerb(verb)) {
            define(index, n, *p);
            return;
        }
        if (startsWith(verb, "un")) {
            if (auto p = defineVerb(verb.substr(2))) {
                TtArgReader r{n.args};
                const std::string name{r.next(TtArgReader::Mode::All)};
                if (name.empty()) {
                    diag(n,
                         TtSeverity::Error,
                         "#" + verb + " needs the rule's {"
                             + (p->kind == TtRuleKind::Macro ? "key" : "pattern") + "}");
                    return;
                }
                if (remove(p->kind, name) == 0) {
                    diag(n, TtSeverity::Info, "#" + verb + " {" + name + "}: no such rule");
                }
            }
        }
        // Other known commands (#nop, #showme, ...) define nothing; they are kept as written.
    }

    void classCommand(const TtNode &n)
    {
        TtArgReader r{n.args};
        const std::string name{r.next()};
        const std::string op = lower(r.next());
        if (name.empty()) {
            diag(n, TtSeverity::Error, "#class needs {name} {open|close|kill}");
            return;
        }
        noteClass(name, n.line);
        if (op == "open") {
            m_open.erase(std::remove(m_open.begin(), m_open.end(), name), m_open.end());
            m_open.push_back(name);
        } else if (op == "close") {
            const auto it = std::find(m_open.begin(), m_open.end(), name);
            if (it == m_open.end()) {
                diag(n, TtSeverity::Info, "#class {" + name + "} {close}: the class is not open");
            } else {
                m_open.erase(it);
            }
        } else if (op == "kill" || op == "clear") {
            auto &rules = m_set.rules;
            rules.erase(std::remove_if(rules.begin(),
                                       rules.end(),
                                       [&](const TtRule &x) { return x.group == name; }),
                        rules.end());
            if (op == "kill") {
                m_open.erase(std::remove(m_open.begin(), m_open.end(), name), m_open.end());
            }
        } else if (op.empty()) {
            diag(n,
                 TtSeverity::Info,
                 "#class {" + name + "} without {open|close|kill} defines nothing");
        } else {
            diag(n,
                 TtSeverity::Warning,
                 "#class {" + name + "} {" + op
                     + "}: only open, close and kill act here; kept as written");
        }
    }

    void define(const size_t index, const TtNode &n, const Pending &p)
    {
        TtArgReader r{n.args};
        const std::string name{r.next()};
        if (name.empty()) {
            diag(n,
                 TtSeverity::Warning,
                 "#" + n.verb + " without a "
                     + std::string{p.kind == TtRuleKind::Macro ? "key" : "pattern"}
                     + " lists the rules and defines nothing; the form is " + p.usage);
            return;
        }
        TtRule rule;
        rule.kind = p.kind;
        rule.name = name;
        rule.group = currentGroup();
        rule.node = index;
        rule.line = n.line;
        if (hasBody(p.kind)) {
            if (r.done()) {
                diag(n,
                     TtSeverity::Warning,
                     "#" + n.verb + " {" + name
                         + "} without its second argument shows the rule and defines nothing; the form is "
                         + p.usage);
                return;
            }
            const std::string body{r.next(TtArgReader::Mode::All)};
            switch (p.kind) {
            case TtRuleKind::Action:
            case TtRuleKind::Alias:
            case TtRuleKind::Macro:
                rule.commands = body;
                break;
            case TtRuleKind::Highlight:
                rule.style = body;
                break;
            case TtRuleKind::Substitute:
                rule.replace = body;
                break;
            case TtRuleKind::Variable:
                rule.value = body;
                break;
            case TtRuleKind::Route:
                rule.places = body;
                break;
            case TtRuleKind::Sound:
                rule.sound = body;
                break;
            case TtRuleKind::Gag:
                break;
            }
        }
        if (hasPriority(p.kind)) {
            rule.priorityText = std::string{r.next()};
            if (!rule.priorityText.empty()) {
                const std::string &t = rule.priorityText;
                char *end = nullptr;
                const double v = std::strtod(t.c_str(), &end);
                if (end == t.c_str() || *end != '\0') {
                    diag(n,
                         TtSeverity::Warning,
                         "#" + n.verb + " {" + name + "}: the priority {" + t
                             + "} is not a number; 5 is used");
                } else {
                    rule.priority = v;
                }
            }
        }
        if (!r.done()) {
            diag(n,
                 TtSeverity::Info,
                 "#" + n.verb + " {" + name + "}: extra text {" + std::string{r.rest()}
                     + "} is ignored");
        }

        TtRulePattern pat;
        pat.source = name;
        if (p.kind == TtRuleKind::Variable) {
            pat.kind = TtPatternKind::Name;
        } else if (p.kind == TtRuleKind::Macro) {
            pat.kind = TtPatternKind::Key;
            if (auto k = normalizeTtKey(name)) {
                pat.key = *k;
            } else {
                diag(n,
                     TtSeverity::Info,
                     "#macro {" + name + "}: not a keyboard key name; kept for the client");
            }
        } else {
            pat.kind = TtPatternKind::Text;
            pat.compiled = compileTtPattern(name);
            if (auto err = checkTtPatternRegexes(pat.compiled)) {
                diag(n, TtSeverity::Error, "#" + n.verb + " {" + name + "}: " + *err);
                return;
            }
        }
        rule.patterns.push_back(std::move(pat));

        remove(p.kind, name);
        if (p.kind == TtRuleKind::Macro && !rule.patterns.front().key.empty()) {
            remove(p.kind, rule.patterns.front().key);
        }
        rule.order = m_order++;
        m_set.rules.push_back(std::move(rule));
    }
};

std::string_view nextToken(const std::string_view t, size_t &pos, const TtArgReader::Mode mode)
{
    while (pos < t.size() && isWs(t[pos])) {
        ++pos;
    }
    if (pos >= t.size()) {
        return {};
    }
    if (t[pos] == '{') {
        const size_t end = matchTtBrace(t, pos);
        if (end == std::string::npos) {
            const auto s = t.substr(pos + 1);
            pos = t.size();
            return s;
        }
        const auto s = t.substr(pos + 1, end - pos - 1);
        pos = end + 1;
        return s;
    }
    if (mode == TtArgReader::Mode::All) {
        const auto s = trim(t.substr(pos));
        pos = t.size();
        return s;
    }
    const size_t start = pos;
    while (pos < t.size() && !isWs(t[pos])) {
        if (t[pos] == '\\') {
            ++pos;
        }
        ++pos;
    }
    pos = std::min(pos, t.size());
    return t.substr(start, pos - start);
}

} // namespace

// ---------------------------------------------------------------------------------------------

const std::vector<std::string> &ttTinTinCommands()
{
    return kTinTin;
}

const std::vector<std::string> &ttIndemmaCommands()
{
    return kIndemma;
}

const std::vector<std::string> &ttImplementedTinTinCommands()
{
    return kImplemented;
}

std::string resolveTtCommand(const std::string_view word)
{
    if (word.empty()) {
        return {};
    }
    const std::string w = lower(word);
    for (const auto &name : kIndemma) {
        if (name == w) {
            return name;
        }
    }
    const std::string *first = nullptr;
    for (const auto &name : kTinTin) {
        if (name == w) {
            return name;
        }
        if (!first && startsWith(name, w)) {
            first = &name;
        }
    }
    return first ? *first : std::string{};
}

std::optional<std::string> checkIndemmaVerbName(const std::string_view name)
{
    const std::string n = lower(name);
    if (n.empty()) {
        return std::string{"an empty name"};
    }
    for (const auto &t : kTinTin) {
        if (t == n) {
            return "#" + n + " is a tt++ command";
        }
        if (startsWith(t, n)) {
            return "#" + n + " is an abbreviation of tt++'s #" + t;
        }
    }
    return std::nullopt;
}

size_t matchTtBrace(const std::string_view text, const size_t open)
{
    int depth = 0;
    for (size_t i = open; i < text.size(); ++i) {
        const char c = text[i];
        if (c == '\\') {
            ++i;
        } else if (c == '{') {
            ++depth;
        } else if (c == '}' && --depth == 0) {
            return i;
        }
    }
    return std::string::npos;
}

std::vector<std::string> splitTtCommands(const std::string_view text)
{
    std::vector<std::string> out;
    int depth = 0;
    size_t start = 0;
    const auto push = [&](const size_t end) {
        const auto part = trim(text.substr(start, end - start));
        if (!part.empty()) {
            out.emplace_back(part);
        }
    };
    for (size_t i = 0; i < text.size(); ++i) {
        const char c = text[i];
        if (c == '\\') {
            ++i;
        } else if (c == '{') {
            ++depth;
        } else if (c == '}') {
            if (depth > 0) {
                --depth;
            }
        } else if (c == ';' && depth == 0) {
            push(i);
            start = i + 1;
        }
    }
    if (start <= text.size()) {
        push(text.size());
    }
    return out;
}

std::string_view TtArgReader::next(const Mode mode)
{
    return nextToken(m_text, m_pos, mode);
}

bool TtArgReader::done()
{
    while (m_pos < m_text.size() && isWs(m_text[m_pos])) {
        ++m_pos;
    }
    return m_pos >= m_text.size();
}

bool TtArgReader::nextIsBraced()
{
    return !done() && m_text[m_pos] == '{';
}

std::string_view TtArgReader::rest()
{
    const auto s = trim(m_text.substr(std::min(m_pos, m_text.size())));
    m_pos = m_text.size();
    return s;
}

// ---------------------------------------------------------------------------------------------

TtDocument TtDocument::parse(const std::string_view text)
{
    TtDocument doc;
    int line = 1;
    int column = 1;
    size_t i = 0;
    while (i < text.size()) {
        TtNode n;
        n.line = line;
        n.column = column;
        const char c = text[i];
        size_t end = i;
        if (isWs(c) || c == ';') {
            n.kind = TtNodeKind::Space;
            while (end < text.size() && (isWs(text[end]) || text[end] == ';')) {
                ++end;
            }
        } else {
            int depth = 0;
            end = scanToEnd(text, i, depth);
            n.unclosed = depth > 0;
            if (c == '#') {
                n.kind = TtNodeKind::Command;
                size_t w = i + 1;
                while (w < end && !isWs(text[w]) && text[w] != '{' && text[w] != ';') {
                    ++w;
                }
                n.word = std::string{text.substr(i + 1, w - i - 1)};
                n.args = std::string{text.substr(w, end - w)};
                n.verb = resolveTtCommand(n.word);
                if (n.word.empty()) {
                    doc.m_diagnostics.push_back(
                        TtDiagnostic{line, column, TtSeverity::Info, "a # without a command word"});
                } else if (n.verb.empty()) {
                    doc.m_diagnostics.push_back(
                        TtDiagnostic{line,
                                     column,
                                     TtSeverity::Info,
                                     "#" + n.word
                                         + " is no command this reader knows; kept as written"});
                }
            } else {
                n.kind = TtNodeKind::Text;
            }
            if (n.unclosed) {
                doc.m_diagnostics.push_back(TtDiagnostic{
                    line,
                    column,
                    TtSeverity::Error,
                    "a { here is never closed: the rest of the text belongs to this line"});
            }
        }
        n.raw = std::string{text.substr(i, end - i)};
        advance(n.raw, line, column);
        doc.m_nodes.push_back(std::move(n));
        i = end;
    }
    return doc;
}

std::string TtDocument::text() const
{
    std::string out;
    for (const auto &n : m_nodes) {
        out += n.raw;
    }
    return out;
}

void TtDocument::replaceNode(const size_t index, const std::string_view raw)
{
    if (index >= m_nodes.size()) {
        return;
    }
    std::string out;
    for (size_t i = 0; i < m_nodes.size(); ++i) {
        out += i == index ? std::string{raw} : m_nodes[i].raw;
    }
    *this = parse(out);
}

void TtDocument::removeNode(const size_t index)
{
    if (index >= m_nodes.size()) {
        return;
    }
    std::string out;
    for (size_t i = 0; i < m_nodes.size(); ++i) {
        if (i == index) {
            continue;
        }
        if (i == index + 1 && m_nodes[i].kind == TtNodeKind::Space) {
            const std::string &s = m_nodes[i].raw;
            const size_t nl = s.find('\n');
            out += nl == std::string::npos ? std::string{} : s.substr(nl + 1);
            continue;
        }
        out += m_nodes[i].raw;
    }
    *this = parse(out);
}

void TtDocument::appendLine(const std::string_view raw)
{
    std::string out = text();
    if (!out.empty() && out.back() != '\n') {
        out += '\n';
    }
    out += raw;
    out += '\n';
    *this = parse(out);
}

// ---------------------------------------------------------------------------------------------

const char *ttRuleVerb(const TtRuleKind kind)
{
    switch (kind) {
    case TtRuleKind::Action:
        return "action";
    case TtRuleKind::Alias:
        return "alias";
    case TtRuleKind::Gag:
        return "gag";
    case TtRuleKind::Highlight:
        return "highlight";
    case TtRuleKind::Substitute:
        return "substitute";
    case TtRuleKind::Variable:
        return "variable";
    case TtRuleKind::Macro:
        return "macro";
    case TtRuleKind::Route:
        return "route";
    case TtRuleKind::Sound:
        return "sound";
    }
    return "action";
}

std::vector<const TtRule *> TtRuleSet::ordered(const TtRuleKind kind) const
{
    std::vector<const TtRule *> out;
    for (const auto &r : rules) {
        if (r.kind == kind) {
            out.push_back(&r);
        }
    }
    std::stable_sort(out.begin(), out.end(), [](const TtRule *a, const TtRule *b) {
        if (a->priority != b->priority) {
            return a->priority < b->priority;
        }
        return a->order < b->order;
    });
    return out;
}

const TtRule *TtRuleSet::find(const TtRuleKind kind, const std::string_view name) const
{
    std::optional<std::string> key;
    if (kind == TtRuleKind::Macro) {
        key = normalizeTtKey(name);
    }
    for (const auto &r : rules) {
        if (r.kind != kind) {
            continue;
        }
        if (r.name == name) {
            return &r;
        }
        if (key && !r.patterns.empty() && r.patterns.front().key == *key) {
            return &r;
        }
    }
    return nullptr;
}

bool TtRuleSet::hasErrors() const
{
    return std::any_of(diagnostics.begin(), diagnostics.end(), [](const TtDiagnostic &d) {
        return d.severity == TtSeverity::Error;
    });
}

TtRuleSet readTtRules(const TtDocument &doc)
{
    return RuleReader{doc}.run();
}

TtRuleSet readTtRules(const std::string_view text)
{
    return readTtRules(TtDocument::parse(text));
}

bool ttBracesBalanced(const std::string_view text)
{
    int depth = 0;
    for (size_t i = 0; i < text.size(); ++i) {
        const char c = text[i];
        if (c == '\\') {
            ++i;
        } else if (c == '{') {
            ++depth;
        } else if (c == '}' && --depth < 0) {
            return false;
        }
    }
    // A trailing lone `\` would escape the closing brace written after it.
    if (!text.empty() && text.back() == '\\') {
        size_t n = 0;
        for (size_t i = text.size(); i > 0 && text[i - 1] == '\\'; --i) {
            ++n;
        }
        if (n % 2 == 1) {
            return false;
        }
    }
    return depth == 0;
}

std::optional<std::string> formatTtCommand(const std::string_view verb,
                                           const std::vector<std::string> &args)
{
    std::string out = "#" + std::string{verb};
    for (const auto &a : args) {
        if (!ttBracesBalanced(a)) {
            return std::nullopt;
        }
        out += " {" + a + "}";
    }
    return out;
}

std::optional<std::string> formatTtRule(const TtRule &rule)
{
    const std::string name = rule.patterns.empty() ? rule.name : rule.patterns.front().source;
    std::vector<std::string> args{name};
    switch (rule.kind) {
    case TtRuleKind::Action:
    case TtRuleKind::Alias:
    case TtRuleKind::Macro:
        args.push_back(rule.commands);
        break;
    case TtRuleKind::Highlight:
        args.push_back(rule.style);
        break;
    case TtRuleKind::Substitute:
        args.push_back(rule.replace);
        break;
    case TtRuleKind::Variable:
        args.push_back(rule.value);
        break;
    case TtRuleKind::Route:
        args.push_back(rule.places);
        break;
    case TtRuleKind::Sound:
        args.push_back(rule.sound);
        break;
    case TtRuleKind::Gag:
        break;
    }
    if (hasPriority(rule.kind) && !rule.priorityText.empty()) {
        args.push_back(rule.priorityText);
    }
    return formatTtCommand(ttRuleVerb(rule.kind), args);
}

} // namespace mumeproto
