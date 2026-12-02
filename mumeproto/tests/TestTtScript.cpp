// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 The MMapper Authors

#include "TestTtScript.h"

#include "mumeproto/TtKeys.h"
#include "mumeproto/TtPattern.h"
#include "mumeproto/TtRegex.h"
#include "mumeproto/TtScript.h"

#include <algorithm>
#include <random>
#include <string>
#include <vector>

#include <QElapsedTimer>
#include <QtTest/QtTest>

using namespace mumeproto;

namespace {

NODISCARD QString q(const std::string &s)
{
    return QString::fromStdString(s);
}

NODISCARD bool hasDiag(const std::vector<TtDiagnostic> &ds, const TtSeverity sev, const int line)
{
    return std::any_of(ds.begin(), ds.end(), [&](const TtDiagnostic &d) {
        return d.severity == sev && d.line == line;
    });
}

// A profile as players write them: comments, blank lines, CRLF, tabs, `;`, multi-line bodies,
// unknown and inert commands, a text line, UTF-8.
const char *const kProfile
    = "#nop Indemma profile: core\n"
      "\n"
      "#class {fight} {open}\n"
      "#action {^%1 hits you%*} {#showme {<118>ouch from %1}; flee} {3}\n"
      "#ACT {You are hungry.} {eat bread}\r\n"
      "#alias {k} {kill %0}\n"
      "#alias {gt %1} {\n"
      "    #if {\"%1\" == \"\"} {say ?};\n"
      "    #else {tell %1 ok}\n"
      "}\n"
      "#class {fight} {close}\n"
      "\t#highlight {Éowyn} {bold light green}\n"
      "#gag {^You feel less protected.$};#sub {You gain a level!} {<faa>LEVEL!} 2\n"
      "#variable {target} {orc}\n"
      "#macro {F5} {kill $target}\n"
      "#macro {\\eOx} {north}\n"
      "#route {%1 tells you '%2'} {+comms -log}\n"
      "#sound {You gain a level!} {level_up}\n"
      "#lua {print(1)}\n"
      "#frobnicate {unknown} {kept}\n"
      "say hello there; smile\n"
      "   \n"
      "#nop the end";

} // namespace

void TestTtScript::roundTripLosslessTest()
{
    const std::string text = kProfile;
    const TtDocument doc = TtDocument::parse(text);
    QCOMPARE(q(doc.text()), q(text));

    // Every input byte belongs to exactly one node, in order.
    size_t commands = 0;
    size_t texts = 0;
    for (const auto &n : doc.nodes()) {
        commands += n.kind == TtNodeKind::Command;
        texts += n.kind == TtNodeKind::Text;
    }
    QCOMPARE(commands, size_t{18});
    QCOMPARE(texts, size_t{2}); // "say hello there", "smile"

    // The multi-line alias is one node with its line.
    const auto it = std::find_if(doc.nodes().begin(), doc.nodes().end(), [](const TtNode &n) {
        return n.raw.rfind("#alias {gt", 0) == 0;
    });
    QVERIFY(it != doc.nodes().end());
    QCOMPARE(it->line, 7);
    QCOMPARE(it->verb, std::string{"alias"});

    // The unknown command is kept and noted, not an error.
    QVERIFY(hasDiag(doc.diagnostics(), TtSeverity::Info, 20));
    const TtRuleSet set = readTtRules(doc);
    QVERIFY(!set.hasErrors());

    // Empty text, whitespace only, a lone #, a lone ;.
    for (const char *t : {"", "   \n\n", "#", ";", "\r\n", "#nop", "{", "}"}) {
        QCOMPARE(q(TtDocument::parse(t).text()), q(t));
    }
}

void TestTtScript::commandResolutionTest()
{
    const std::vector<std::pair<const char *, const char *>> cases = {
        {"action", "action"},
        {"a", "action"},
        {"ACT", "action"},
        {"al", "alias"},
        {"hi", "highlight"},
        {"sub", "substitute"},
        {"var", "variable"},
        {"VAR", "variable"},
        {"mac", "macro"},
        {"un", "unaction"},
        {"unal", "unalias"},
        {"g", "gag"},
        {"cl", "class"},
        {"n", "nop"},
        {"re", "read"},
        {"show", "showme"},
        {"s", "scan"},
        {"macros", ""},
        {"route", "route"},
        {"Route", "route"},
        {"ro", ""},
        {"sound", "sound"},
        {"so", ""},
        {"unroute", "unroute"},
        {"unsound", "unsound"},
        {"unsou", ""},
        {"window", ""},
        {"3", ""},
        {"", ""},
    };
    for (const auto &[word, want] : cases) {
        QCOMPARE(q(resolveTtCommand(word)), QString{want});
    }
}

void TestTtScript::verbContractTest()
{
    // ADR 0214 item 6: a tt++ verb keeps tt++'s name; an Indemma verb never takes a tt++ name or
    // a prefix of one (it would steal an abbreviation).
    const auto &tt = ttTinTinCommands();
    QVERIFY(std::is_sorted(tt.begin(), tt.end()));
    for (const auto &v : ttIndemmaCommands()) {
        QVERIFY2(!checkIndemmaVerbName(v).has_value(), v.c_str());
    }
    for (const auto &v : ttImplementedTinTinCommands()) {
        QVERIFY2(std::find(tt.begin(), tt.end(), v) != tt.end(), v.c_str());
    }
    // The client's own verbs pass; tt++ names and their prefixes do not.
    for (const char *ok : {"window", "target", "walk", "ghost", "slot", "route", "sound"}) {
        QVERIFY2(!checkIndemmaVerbName(ok).has_value(), ok);
    }
    for (const char *bad : {"map", "act", "showme", "Show", "ses", "un", ""}) {
        QVERIFY2(checkIndemmaVerbName(bad).has_value(), bad);
    }
}

void TestTtScript::argReaderTest()
{
    {
        TtArgReader r{" {a {b} c}  word {x;y}  rest of  it "};
        QCOMPARE(q(std::string{r.next()}), QString{"a {b} c"});
        QVERIFY(!r.nextIsBraced());
        QCOMPARE(q(std::string{r.next()}), QString{"word"});
        QVERIFY(r.nextIsBraced());
        QCOMPARE(q(std::string{r.next()}), QString{"x;y"});
        QCOMPARE(q(std::string{r.next(TtArgReader::Mode::All)}), QString{"rest of  it"});
        QVERIFY(r.done());
        QCOMPARE(q(std::string{r.next()}), QString{});
    }
    {
        TtArgReader r{"{a\\}b} {unclosed {x}"};
        QCOMPARE(q(std::string{r.next()}), QString{"a\\}b"});
        QCOMPARE(q(std::string{r.next()}), QString{"unclosed {x}"});
        QVERIFY(r.done());
    }
    {
        TtArgReader r{"one\\ word two"};
        QCOMPARE(q(std::string{r.next()}), QString{"one\\ word"});
        QCOMPARE(q(std::string{r.rest()}), QString{"two"});
    }
    QCOMPARE(matchTtBrace("{a{b}c}d", 0), size_t{6});
    QCOMPARE(matchTtBrace("{a{b}c", 0), std::string::npos);
}

void TestTtScript::splitCommandsTest()
{
    const auto parts = splitTtCommands(" a; #if {x;y} {b;c} ;; d\\;e ; ");
    QCOMPARE(parts.size(), size_t{3});
    QCOMPARE(q(parts[0]), QString{"a"});
    QCOMPARE(q(parts[1]), QString{"#if {x;y} {b;c}"});
    QCOMPARE(q(parts[2]), QString{"d\\;e"});
    QVERIFY(splitTtCommands("  ;  ").empty());
}

void TestTtScript::rulesTest()
{
    const TtRuleSet set = readTtRules(kProfile);
    QVERIFY(!set.hasErrors());

    const TtRule *hit = set.find(TtRuleKind::Action, "^%1 hits you%*");
    QVERIFY(hit);
    QCOMPARE(q(hit->commands), QString{"#showme {<118>ouch from %1}; flee"});
    QCOMPARE(q(hit->group), QString{"fight"});
    QCOMPARE(q(hit->priorityText), QString{"3"});
    QCOMPARE(hit->priority, 3.0);
    QCOMPARE(hit->line, 4);
    QVERIFY(hit->enabled);
    QCOMPARE(hit->patterns.size(), size_t{1});
    QVERIFY(hit->patterns[0].kind == TtPatternKind::Text);
    QVERIFY(hit->patterns[0].compiled.anchorStart);

    const TtRule *hungry = set.find(TtRuleKind::Action, "You are hungry.");
    QVERIFY(hungry);
    QCOMPARE(q(hungry->commands), QString{"eat bread"});
    QVERIFY(hungry->priorityText.empty());
    QCOMPARE(hungry->priority, 5.0);

    const TtRule *gt = set.find(TtRuleKind::Alias, "gt %1");
    QVERIFY(gt);
    QVERIFY(gt->commands.find("#else {tell %1 ok}") != std::string::npos);
    QCOMPARE(q(gt->group), QString{"fight"});
    QVERIFY(set.find(TtRuleKind::Alias, "k"));

    const TtRule *hl = set.find(TtRuleKind::Highlight, "Éowyn");
    QVERIFY(hl);
    QCOMPARE(q(hl->style), QString{"bold light green"});
    QVERIFY(hl->group.empty());

    const TtRule *gag = set.find(TtRuleKind::Gag, "^You feel less protected.$");
    QVERIFY(gag);
    QCOMPARE(q(gag->patterns[0].compiled.lead), QString{"You feel less protected."});

    // Joined by `;` on one line; the priority unbraced.
    const TtRule *sub = set.find(TtRuleKind::Substitute, "You gain a level!");
    QVERIFY(sub);
    QCOMPARE(q(sub->replace), QString{"<faa>LEVEL!"});
    QCOMPARE(q(sub->priorityText), QString{"2"});

    const TtRule *var = set.find(TtRuleKind::Variable, "target");
    QVERIFY(var);
    QCOMPARE(q(var->value), QString{"orc"});
    QVERIFY(var->patterns[0].kind == TtPatternKind::Name);

    const TtRule *f5 = set.find(TtRuleKind::Macro, "F5");
    QVERIFY(f5);
    QCOMPARE(q(f5->commands), QString{"kill $target"});
    QCOMPARE(q(f5->patterns[0].key), QString{"F5"});
    const TtRule *kp8 = set.find(TtRuleKind::Macro, "Numpad8");
    QVERIFY(kp8);
    QCOMPARE(q(kp8->name), QString{"\\eOx"}); // kept as written
    QCOMPARE(q(kp8->patterns[0].key), QString{"Numpad8"});

    const TtRule *route = set.find(TtRuleKind::Route, "%1 tells you '%2'");
    QVERIFY(route);
    QCOMPARE(q(route->places), QString{"+comms -log"});
    QCOMPARE(route->patterns[0].compiled.maxArg, 2);

    const TtRule *sound = set.find(TtRuleKind::Sound, "You gain a level!");
    QVERIFY(sound);
    QCOMPARE(q(sound->sound), QString{"level_up"});

    QCOMPARE(set.rules.size(), size_t{12});
    // Definition order follows the text.
    for (size_t i = 1; i < set.rules.size(); ++i) {
        QVERIFY(set.rules[i - 1].order < set.rules[i].order);
        QVERIFY(set.rules[i - 1].line <= set.rules[i].line);
    }
}

void TestTtScript::priorityTest()
{
    const TtRuleSet set = readTtRules("#action {a} {1} {7}\n"
                                      "#action {b} {2}\n"
                                      "#action {c} {3} {1.5}\n"
                                      "#action {d} {4} {5}\n"
                                      "#action {e} {5} {-2}\n"
                                      "#action {f} {6} {high}\n");
    const auto ordered = set.ordered(TtRuleKind::Action);
    QCOMPARE(ordered.size(), size_t{6});
    std::string names;
    for (const TtRule *r : ordered) {
        names += r->name;
    }
    // -2, 1.5, then 5 (b, d, f: f's bad priority is 5) in definition order, then 7.
    QCOMPARE(q(names), QString{"ecbdfa"});
    QVERIFY(hasDiag(set.diagnostics, TtSeverity::Warning, 6));
}

void TestTtScript::replaceAndRemoveTest()
{
    const TtRuleSet set = readTtRules("#action {x} {one}\n"
                                      "#action {y} {two}\n"
                                      "#action {x} {three}\n"
                                      "#gag {x}\n"
                                      "#unaction {y}\n"
                                      "#unaction {nothing}\n"
                                      "#macro {\\e[15~} {a}\n"
                                      "#macro {F5} {b}\n"
                                      "#macro {Ctrl+A} {c}\n"
                                      "#unmacro {ctrl+a}\n"
                                      "#var {hp} {10}\n"
                                      "#variable {hp} {20}\n"
                                      "#unvar {nope}\n");
    const auto actions = set.ordered(TtRuleKind::Action);
    QCOMPARE(actions.size(), size_t{1});
    QCOMPARE(q(actions[0]->commands), QString{"three"});
    QCOMPARE(actions[0]->line, 3);
    QVERIFY(set.find(TtRuleKind::Gag, "x")); // another kind: kept
    QVERIFY(hasDiag(set.diagnostics, TtSeverity::Info, 6));
    const auto macros = set.ordered(TtRuleKind::Macro);
    QCOMPARE(macros.size(), size_t{1}); // \e[15~ and F5 are one key; Ctrl+A removed
    QCOMPARE(q(macros[0]->commands), QString{"b"});
    QCOMPARE(q(set.find(TtRuleKind::Variable, "hp")->value), QString{"20"});
}

void TestTtScript::classTest()
{
    const TtRuleSet set = readTtRules("#class {a} {open}\n"
                                      "#action {1} {x}\n"
                                      "#class {b} {open}\n"
                                      "#action {2} {x}\n"
                                      "#class {b} {close}\n"
                                      "#action {3} {x}\n"
                                      "#class {a} {close}\n"
                                      "#action {4} {x}\n"
                                      "#class {c} {open}\n"
                                      "#gag {5}\n"
                                      "#class {c} {kill}\n"
                                      "#gag {6}\n"
                                      "#class {d} {open}\n"
                                      "#class {z} {close}\n"
                                      "#class {d} {save}\n"
                                      "#class {}\n");
    QCOMPARE(q(set.find(TtRuleKind::Action, "1")->group), QString{"a"});
    QCOMPARE(q(set.find(TtRuleKind::Action, "2")->group), QString{"b"});
    QCOMPARE(q(set.find(TtRuleKind::Action, "3")->group), QString{"a"});
    QVERIFY(set.find(TtRuleKind::Action, "4")->group.empty());
    QVERIFY(!set.find(TtRuleKind::Gag, "5"));               // killed with c
    QVERIFY(set.find(TtRuleKind::Gag, "6")->group.empty()); // kill closes c
    QCOMPARE(set.classes.size(), size_t{5});
    QCOMPARE(q(set.classes[0].name), QString{"a"});
    QVERIFY(!set.classes[0].open);
    QCOMPARE(q(set.classes[3].name), QString{"d"});
    QVERIFY(set.classes[3].open);
    QVERIFY(hasDiag(set.diagnostics, TtSeverity::Info, 14));    // close of a class not open
    QVERIFY(hasDiag(set.diagnostics, TtSeverity::Warning, 15)); // save: not acted on
    QVERIFY(hasDiag(set.diagnostics, TtSeverity::Error, 16));   // no name
}

void TestTtScript::malformedTest()
{
    const std::string text = "#action {ok} {fine}\n"
                             "#action {bad {regex} {x}\n"
                             "#action {fine2} {y}\n";
    const TtDocument doc = TtDocument::parse(text);
    QCOMPARE(q(doc.text()), q(text));
    // The unclosed brace takes the rest of the text, as tt++ reads it: reported at its line.
    QVERIFY(hasDiag(doc.diagnostics(), TtSeverity::Error, 2));
    const TtRuleSet set = readTtRules(doc);
    QVERIFY(set.find(TtRuleKind::Action, "ok"));
    QVERIFY(!set.find(TtRuleKind::Action, "fine2"));

    const TtRuleSet bad = readTtRules("#action {{(unclosed} hits} {x}\n"
                                      "#action\n"
                                      "#action {only a pattern}\n"
                                      "#gag {%!{[z-a]}}\n"
                                      "#unaction\n"
                                      "#action {a} {b} {1} {extra}\n"
                                      "#macro {Double Left on mob} {look}\n"
                                      "}} stray\n");
    QVERIFY(hasDiag(bad.diagnostics, TtSeverity::Error, 1));   // bad regex
    QVERIFY(hasDiag(bad.diagnostics, TtSeverity::Warning, 2)); // lists, defines nothing
    QVERIFY(hasDiag(bad.diagnostics, TtSeverity::Warning, 3));
    QVERIFY(hasDiag(bad.diagnostics, TtSeverity::Error, 4)); // bad regex in %!{}
    QVERIFY(hasDiag(bad.diagnostics, TtSeverity::Error, 5));
    QVERIFY(hasDiag(bad.diagnostics, TtSeverity::Info, 6));
    QVERIFY(hasDiag(bad.diagnostics, TtSeverity::Info, 7)); // a click: kept for the client
    QVERIFY(!bad.find(TtRuleKind::Action, "{(unclosed} hits"));
    QVERIFY(bad.find(TtRuleKind::Action, "a"));
    const TtRule *click = bad.find(TtRuleKind::Macro, "Double Left on mob");
    QVERIFY(click);
    QVERIFY(click->patterns[0].key.empty());
}

void TestTtScript::patternStructureTest()
{
    {
        const TtPattern p = compileTtPattern("^You see %1 here.$");
        QVERIFY(p.anchorStart && p.anchorEnd);
        QCOMPARE(p.segments.size(), size_t{3});
        QCOMPARE(q(p.lead), QString{"You see "});
        QCOMPARE(q(p.tail), QString{" here."});
        QCOMPARE(q(p.requiredLiteral), QString{"You see "});
        QCOMPARE(p.maxArg, 1);
        QVERIFY(!p.segments[1].greedy); // %1 not at the end: lazy
        QCOMPARE(q(p.regexSource()), QString{"^You see (.*?) here\\.$"});
    }
    {
        const TtPattern p = compileTtPattern("%* hits %*");
        QVERIFY(!p.segments[0].greedy);
        QVERIFY(p.segments[2].greedy); // the trailing one
        QCOMPARE(p.segments[0].arg, 1);
        QCOMPARE(p.segments[2].arg, 2);
        QCOMPARE(q(p.requiredLiteral), QString{" hits "});
        QVERIFY(p.lead.empty() && p.tail.empty());
    }
    {
        const TtPattern p = compileTtPattern("%3 and %* and %!* and %1");
        QCOMPARE(p.segments[0].arg, 3);
        QCOMPARE(p.segments[2].arg, 4); // next after the highest so far
        QCOMPARE(p.segments[4].arg, 0); // not stored
        QCOMPARE(p.segments[6].arg, 1);
        QCOMPARE(p.maxArg, 4);
        QVERIFY(p.segments[6].greedy);
        const std::vector<int> want{0, 3, 4, 1};
        QVERIFY(p.groupArgs() == want);
    }
    {
        const TtPattern p = compileTtPattern("%+1..d gold, %+3w, %+2..4s, %+..2D, %+5");
        const auto &s = p.segments;
        QVERIFY(s[0].cls == TtCharClass::Digit && s[0].min == 1 && s[0].max == -1);
        QVERIFY(s[2].cls == TtCharClass::Word && s[2].min == 3 && s[2].max == 3);
        QVERIFY(s[4].cls == TtCharClass::Space && s[4].min == 2 && s[4].max == 4);
        QVERIFY(s[6].cls == TtCharClass::NonDigit && s[6].min == 0 && s[6].max == 2);
        QVERIFY(s[8].cls == TtCharClass::Any && s[8].min == 5 && s[8].max == 5);
        QCOMPARE(p.maxArg, 5);
    }
    {
        const TtPattern p = compileTtPattern("%iHello %!{wor(ld)|there} {(a)(?<n>b)}");
        QVERIFY(p.caseInsensitive);
        QVERIFY(p.hasRegex());
        QCOMPARE(p.maxArg, 1);
        const std::vector<int> want{0, 0, 1, 0, 0};
        QVERIFY(p.groupArgs() == want);
        QCOMPARE(q(p.requiredLiteral), QString{"Hello "});
    }
    {
        const TtPattern p = compileTtPattern("You gain a level!");
        QVERIFY(p.isPlain());
        QVERIFY(!p.isWhole());
        QCOMPARE(q(p.requiredLiteral), QString{"You gain a level!"});
    }
    QVERIFY(compileTtPattern("%*").isWhole());
    QVERIFY(compileTtPattern("%5").isWhole());
    QVERIFY(!compileTtPattern("^%*").isWhole());
    QVERIFY(!compileTtPattern("%i%*").isWhole());
    {
        // Escapes, a literal %, an unclosed brace, ^ and $ inside, a trailing %, an escaped $.
        const TtPattern p = compileTtPattern("\\%1 50% {open a^b %q costs 5\\$");
        QCOMPARE(p.segments.size(), size_t{1});
        QCOMPARE(q(p.segments[0].text), QString{"%1 50% {open a^b %q costs 5$"});
        QVERIFY(!p.anchorEnd);
        QCOMPARE(q(compileTtPattern("100%").segments[0].text), QString{"100%"});
    }
    {
        // An escaped multibyte character stays whole.
        const TtPattern p = compileTtPattern("\\éa");
        QCOMPARE(q(p.segments[0].text), QString{"éa"});
    }
    QCOMPARE(countRegexGroups("(a)(?:b)(?<x>c)(?=d)[(]\\(e(?P<y>f)"), 3);
}

void TestTtScript::patternMatchTest()
{
    struct Case
    {
        const char *pattern;
        const char *text;
        bool match;
        std::vector<const char *> args; // %1.. (empty: not checked)
    };
    const std::vector<Case> cases = {
        {"You gain a level!", "Wow! You gain a level! Yes.", true, {}},
        {"You gain a level!", "you gain a level!", false, {}},
        {"%iYOU GAIN A LEVEL!", "you gain a level!", true, {}},
        {"%IYou", "you", false, {}},
        {"%1 tells you '%2'", "Bob tells you 'hi there'", true, {"Bob", "hi there"}},
        {"^%1 arrives from the %2.$", "An orc arrives from the north.", true, {"An orc", "north"}},
        {"^%1 arrives from the %2.$", "x An orc arrives from the north. y", false, {}},
        {"^You", "You see", true, {}},
        {"^You", "I see You", false, {}},
        {"dead!$", "He is dead!", true, {}},
        {"dead!$", "dead! no", false, {}},
        {"%* hits %*", "orc hits you hard", true, {"orc", "you hard"}},
        {"%+ says", " says", false, {}},
        {"%+ says", "X says", true, {"X"}},
        {"a%?c", "ac", true, {""}},
        {"a%?c", "abc", true, {"b"}},
        {"a%.c", "ac", false, {}},
        {"a%.c", "aéc", true, {"é"}},
        {"%d coins", "You have 123 coins", true, {"123"}},
        {"%+1..d coins", "You have no coins", false, {}},
        {"^%+3d$", "123", true, {"123"}},
        {"^%+3d$", "1234", false, {}},
        {"^%+2..4w!$", "abcde!", false, {}},
        {"^%+2..4w!$", "abc!", true, {"abc"}},
        {"^%w$", "Éowyn", true, {"Éowyn"}},
        {"^%W$", "Éowyn", false, {}},
        {"^a%sb$", "a  b", true, {"  "}},
        {"^a%Sb$", "axyb", true, {"xy"}},
        {"^a%Db$", "axyb", true, {"xy"}},
        {"^a%Db$", "a1b", false, {}},
        {"^a%ab$", "a\nb", true, {"\n"}},
        {"^a%*b$", "a\nb", false, {}},
        {"^a%ub$", "axb", true, {"x"}},
        {"%!* says '%*'", "Bob says 'hi'", true, {"hi"}},
        {"%5 then %3", "x then y", true, {"", "", "y", "", "x"}},
        {"{\\d+|none} left", "none left", true, {"none"}},
        {"^{\\d+} (gold|silver)", "12 (gold|silver)", true, {"12"}},
        {"%!{a|b}c%*", "bcd", true, {"d"}},
        {"\\%1 literal", "%1 literal", true, {}},
        {"cost 5\\$", "cost 5$ ok", true, {}},
        {"a^b", "xa^by", true, {}},
        {"{open", "the {open door", true, {}},
        {"[x] (y) .*+?|", "[x] (y) .*+?|", true, {}},
        {"%*", "anything at all", true, {"anything at all"}},
    };
    for (const auto &c : cases) {
        const TtPattern p = compileTtPattern(c.pattern);
        QVERIFY2(!checkTtPatternRegexes(p).has_value(), c.pattern);
        const QRegularExpression re = toQRegularExpression(p);
        QVERIFY2(re.isValid(), c.pattern);
        const auto args = matchTtPatternReference(p, re, QString::fromUtf8(c.text));
        QVERIFY2(args.has_value() == c.match,
                 qPrintable(QString{"%1 on %2"}.arg(c.pattern, QString::fromUtf8(c.text))));
        if (!args || c.args.empty()) {
            continue;
        }
        QCOMPARE(args->size(), static_cast<qsizetype>(c.args.size() + 1));
        for (size_t i = 0; i < c.args.size(); ++i) {
            QCOMPARE(args->at(static_cast<qsizetype>(i + 1)), QString::fromUtf8(c.args[i]));
        }
        // The required literal is in every match.
        if (!p.requiredLiteral.empty() && !p.caseInsensitive) {
            QVERIFY2(args->at(0).contains(q(p.requiredLiteral)), c.pattern);
        }
    }
}

void TestTtScript::keyNamesTest()
{
    const std::vector<std::pair<const char *, const char *>> cases = {
        {"F5", "F5"},
        {"f5", "F5"},
        {"Numpad0", "Numpad0"},
        {"Numpad 7", "Numpad7"},
        {"kp9", "Numpad9"},
        {"Keypad 8", "Numpad8"},
        {"Shift+Keypad 8", "Shift+Numpad8"},
        {"NumpadAdd", "NumpadAdd"},
        {"Numpad +", "NumpadAdd"},
        {"Ctrl+Shift+A", "Ctrl+Shift+A"},
        {"shift+ctrl+a", "Ctrl+Shift+A"},
        {"Ctrl+KeyA", "Ctrl+A"},
        {"Alt+Left", "Alt+ArrowLeft"},
        {"Alt+ArrowLeft", "Alt+ArrowLeft"},
        {"PgUp", "PageUp"},
        {"Comma", "Comma"},
        {"Ctrl++", ""},
        {"Ctrl+Minus", "Ctrl+Minus"},
        {"Control + Option + Del", "Ctrl+Alt+Delete"},
        {"Cmd+Q", "Meta+Q"},
        {"\\eOp", "Numpad0"},
        {"\\eOy", "Numpad9"},
        {"\\eOk", "NumpadAdd"},
        {"\\eOP", "F1"},
        {"\\eOS", "F4"},
        {"\\e[11~", "F1"},
        {"\\e[15~", "F5"},
        {"\\e[24~", "F12"},
        {"\\e[15;5~", "Ctrl+F5"},
        {"\\e[1;2P", "Shift+F1"},
        {"\\eO2P", "Shift+F1"},
        {"\\e[A", "ArrowUp"},
        {"\\eOD", "ArrowLeft"},
        {"\\e[1;3D", "Alt+ArrowLeft"},
        {"\\e[Z", "Shift+Tab"},
        {"\\ea", "Alt+A"},
        {"\\eA", "Alt+Shift+A"},
        {"\\x1b[15~", "F5"},
        {"\\033OP", "F1"},
        {"\x1b[15~", "F5"},
        {"^G", "Ctrl+G"},
        {"\\e[99~", ""},
        {"\\e[15;99~", ""},
        {"Double Left on mob", ""},
        {"Shift+W+E", ""},
        {"", ""},
        {"Hyper+A", ""},
    };
    for (const auto &[written, want] : cases) {
        const auto got = normalizeTtKey(written);
        QVERIFY2(got.has_value() == (want[0] != '\0'), written);
        if (got) {
            QCOMPARE(q(*got), QString{want});
            QVERIFY(isCanonicalTtKey(*got));
        }
    }
    QVERIFY(!isCanonicalTtKey("f5"));
}

void TestTtScript::formatAndEditTest()
{
    const std::string text = "#nop top\n"
                             "#action {^%1 hits you} {flee} {3}\n"
                             "#gag {spam}\n"
                             "#highlight {x} {red}\n"
                             "#route {%1 tells you '%2'} {+comms}\n";
    TtDocument doc = TtDocument::parse(text);
    const TtRuleSet set = readTtRules(doc);
    // Written in the canonical brace form, a record formats back to its own line.
    for (const auto &r : set.rules) {
        const auto line = formatTtRule(r);
        QVERIFY(line.has_value());
        QCOMPARE(q(*line), q(doc.nodes()[r.node].raw));
    }

    // Edit one rule: only its node changes; the comment and the rest stay byte for byte.
    TtRule edited = *set.find(TtRuleKind::Action, "^%1 hits you");
    edited.commands = "flee; #showme {ouch}";
    edited.priorityText.clear();
    doc.replaceNode(edited.node, *formatTtRule(edited));
    QCOMPARE(q(doc.text()),
             QString{"#nop top\n"
                     "#action {^%1 hits you} {flee; #showme {ouch}}\n"
                     "#gag {spam}\n"
                     "#highlight {x} {red}\n"
                     "#route {%1 tells you '%2'} {+comms}\n"});

    const TtRuleSet after = readTtRules(doc);
    doc.removeNode(after.find(TtRuleKind::Gag, "spam")->node);
    doc.appendLine("#sound {You gain a level!} {level_up}");
    QCOMPARE(q(doc.text()),
             QString{"#nop top\n"
                     "#action {^%1 hits you} {flee; #showme {ouch}}\n"
                     "#highlight {x} {red}\n"
                     "#route {%1 tells you '%2'} {+comms}\n"
                     "#sound {You gain a level!} {level_up}\n"});
    QVERIFY(readTtRules(doc).find(TtRuleKind::Sound, "You gain a level!"));

    // Unbalanced braces cannot be written inside braces.
    TtRule bad;
    bad.kind = TtRuleKind::Action;
    bad.name = "x";
    bad.commands = "say }{";
    QVERIFY(!formatTtRule(bad).has_value());
    bad.commands = "say \\";
    QVERIFY(!formatTtRule(bad).has_value());
    bad.commands = "say \\}";
    QVERIFY(formatTtRule(bad).has_value());
}

void TestTtScript::fuzzTest()
{
    // Random brace soup must read, round-trip, compile and match in bounded time.
    static constexpr const char kAlphabet[] = "{}{}#;;\\%%%$^ \n\tabd*.+?!0129iIwWsS|()[]~eO";
    std::mt19937 rng{457};
    std::uniform_int_distribution<size_t> pick{0, sizeof(kAlphabet) - 2};
    std::uniform_int_distribution<int> len{0, 120};

    QElapsedTimer timer;
    timer.start();
    int patterns = 0;
    for (int iter = 0; iter < 3000; ++iter) {
        std::string s;
        const int n = len(rng);
        for (int i = 0; i < n; ++i) {
            s += kAlphabet[pick(rng)];
        }
        if (iter % 3 == 0) {
            s = "#action {" + s + "} {x}"; // a rule line around the soup
        }
        const TtDocument doc = TtDocument::parse(s);
        QCOMPARE(q(doc.text()), q(s));
        const TtRuleSet set = readTtRules(doc);
        for (const auto &d : set.diagnostics) {
            QVERIFY(d.line >= 1);
        }
        (void) normalizeTtKey(s);

        const TtPattern p = compileTtPattern(s.substr(0, 40));
        QVERIFY(p.maxArg >= 0 && p.maxArg <= 99 + 40);
        if (!checkTtPatternRegexes(p).has_value()) {
            const QRegularExpression re = toQRegularExpression(p);
            (void) matchTtPatternReference(p, re, QString{"abc 123 de{f} ;% x"});
            ++patterns;
        }
    }
    QVERIFY(patterns > 100);

    // Deep nesting and long inputs stay linear.
    const std::string deep = "#action " + std::string(200000, '{') + std::string(199999, '}');
    const TtDocument d = TtDocument::parse(deep);
    QCOMPARE(d.text().size(), deep.size());
    QVERIFY(hasDiag(d.diagnostics(), TtSeverity::Error, 1));
    const TtPattern p = compileTtPattern(std::string(200000, '{'));
    QCOMPARE(p.segments.size(), size_t{1});
    (void) readTtRules(std::string(100000, '}') + std::string(100000, ';'));

    QVERIFY2(timer.elapsed() < 30000, "the fuzz pass exceeded its 30 s budget");
}

QTEST_MAIN(TestTtScript)
