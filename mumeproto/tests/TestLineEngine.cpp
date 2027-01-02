// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 The MMapper Authors

#include "TestLineEngine.h"

#include "mumeproto/LineEngine.h"
#include "mumeproto/LogRules.h"
#include "mumeproto/PowwowPattern.h"

#include <tuple>

#include <QElapsedTimer>
#include <QFile>
#include <QtTest/QtTest>

using namespace mumeproto;

namespace {

const QByteArray SHIPPED = R"({"version":1,"rules":[
 {"id":"d.tag.comm.tell","tags":["comm.tell"],"priority":10},
 {"id":"d.tag.comm.gtell","tags":["comm.gtell"],"priority":10,"route":"screen"},
 {"id":"d.tag.combat.blow","tags":["combat.blow"],"priority":6},
 {"id":"d.t.g1","text":"The sun slowly disappears in the west.","priority":3},
 {"id":"d.t.g2","text":"You feel hungry.","priority":7}
]})";

NODISCARD LineEngine shipped()
{
    LineEngine engine;
    QString error;
    const bool ok = engine.loadShipped(SHIPPED, &error);
    if (!ok) {
        qFatal("%s", qPrintable(error));
    }
    return engine;
}

NODISCARD LineTagSet tags(const QStringList &names)
{
    LineTagSet set;
    for (const QString &name : names) {
        const auto tag = lineTagFromName(name);
        if (tag.has_value()) {
            set.insert(*tag);
        }
    }
    return set;
}

NODISCARD FateRuleSpec level(const QString &id,
                             const QString &pattern,
                             const int value,
                             const FateLayerEnum layer = FateLayerEnum::CORE)
{
    FateRuleSpec spec;
    spec.kind = FateRuleKindEnum::LEVEL;
    spec.layer = layer;
    spec.id = id;
    spec.source = id;
    spec.pattern = pattern;
    spec.level = value;
    return spec;
}

NODISCARD FateRuleSpec reaction(const QString &id,
                                const QString &kindId,
                                const FateLayerEnum layer = FateLayerEnum::SYSTEM)
{
    FateRuleSpec spec;
    spec.kind = FateRuleKindEnum::REACTION;
    spec.layer = layer;
    spec.id = id;
    spec.source = id;
    spec.kindId = kindId;
    return spec;
}

NODISCARD FateRuleSpec mark(const QString &id, const QString &pattern, const QString &colour)
{
    FateRuleSpec spec;
    spec.kind = FateRuleKindEnum::MARK;
    spec.id = id;
    spec.source = id;
    spec.pattern = pattern;
    spec.colour = colour;
    return spec;
}

NODISCARD FateRuleSpec action(const QString &id,
                              const QString &pattern,
                              const FateLayerEnum layer = FateLayerEnum::CORE)
{
    FateRuleSpec spec;
    spec.kind = FateRuleKindEnum::ACTION;
    spec.layer = layer;
    spec.id = id;
    spec.source = id;
    spec.pattern = pattern;
    return spec;
}

NODISCARD LineInput tell(const QString &plain)
{
    LineInput input;
    input.plain = plain;
    input.tags = tags({"comm.tell"});
    return input;
}

NODISCARD LineInput plainLine(const QString &plain)
{
    LineInput input;
    input.plain = plain;
    return input;
}

} // namespace

void TestLineEngine::patternSlotsTest()
{
    const auto word = PowwowPattern::compile(QStringLiteral("^$1 tells you $2"));
    QVERIFY(word.valid());
    const auto got = word.captures(QStringLiteral("Kili tells you hello"));
    QVERIFY(got.has_value());
    QCOMPARE((*got)[1], QStringLiteral("Kili"));
    QCOMPARE((*got)[2], QStringLiteral("hello"));
    QVERIFY(!word.captures(QStringLiteral("Kili asks you hello")).has_value());

    const auto span = PowwowPattern::compile(QStringLiteral("^&3 unlocks the $1."));
    QVERIFY(span.valid());
    const auto door = span.captures(QStringLiteral("The dwarf unlocks the door."));
    QVERIFY(door.has_value());
    QCOMPARE((*door)[3], QStringLiteral("The dwarf"));
    QCOMPARE((*door)[1], QStringLiteral("door"));
    QCOMPARE((*door)[0], QStringLiteral("The dwarf unlocks the door."));
    QCOMPARE((*door)[2], QString());

    const auto rest = PowwowPattern::compile(QStringLiteral("^You say '&1"));
    const auto all = rest.captures(QStringLiteral("You say 'one two three'"));
    QVERIFY(all.has_value());
    QCOMPARE((*all)[1], QStringLiteral("one two three'"));

    std::array<PowwowSpan, 10> spans;
    const auto located = word.captures(QStringLiteral("Kili tells you hello"), &spans);
    QVERIFY(located.has_value());
    QCOMPARE(spans[1].start, 0);
    QCOMPARE(spans[1].end, 4);
    QCOMPARE(spans[2].start, 15);
    QCOMPARE(spans[2].end, 20);
    QVERIFY(!spans[3].valid());
}

void TestLineEngine::patternAnchorAndEscapeTest()
{
    const auto anywhere = PowwowPattern::compile(QStringLiteral("a bell rings"));
    QVERIFY(anywhere.matches(QStringLiteral("Far away a bell rings softly.")));
    QVERIFY(!anywhere.matches(QStringLiteral("A BELL RINGS")));

    const auto anchored = PowwowPattern::compile(QStringLiteral("^a bell rings"));
    QVERIFY(anchored.matches(QStringLiteral("a bell rings softly.")));
    QVERIFY(!anchored.matches(QStringLiteral("Far away a bell rings softly.")));

    const auto escaped = PowwowPattern::compile(QStringLiteral("costs \\$1 (cheap)"));
    QVERIFY(escaped.valid());
    QVERIFY(escaped.slotOrder().empty());
    QVERIFY(escaped.matches(QStringLiteral("it costs $1 (cheap) today")));
    QVERIFY(!escaped.matches(QStringLiteral("it costs 5 cheap today")));

    const auto caret = PowwowPattern::compile(QStringLiteral("\\^start"));
    QVERIFY(caret.matches(QStringLiteral("a ^start b")));
}

void TestLineEngine::patternErrorsTest()
{
    QVERIFY(!PowwowPattern::compile(QString()).valid());
    QVERIFY(!PowwowPattern::compile(QStringLiteral("^   ")).valid());
    const auto twice = PowwowPattern::compile(QStringLiteral("$1 and $1"));
    QVERIFY(!twice.valid());
    QVERIFY(twice.error().contains(QStringLiteral("twice")));
    QVERIFY(!twice.matches(QStringLiteral("x and x")));
    QVERIFY(!twice.captures(QStringLiteral("x and x")).has_value());
}

void TestLineEngine::patternLiteralTextTest()
{
    const QString text = QStringLiteral("^costs $1 & \\ &2");
    const QString written = PowwowPattern::literalText(text);
    const auto pattern = PowwowPattern::compile(written);
    QVERIFY(pattern.valid());
    QVERIFY(pattern.slotOrder().empty());
    QVERIFY(pattern.matches(text));
}

void TestLineEngine::cleanLineTest()
{
    QCOMPARE(cleanLine(QStringLiteral("  hello  \r")), QStringLiteral("hello"));
    QCOMPARE(cleanLine(QString()), QString());
    QCOMPARE(cleanLine(QStringLiteral("![ CW HP:Hurt Mana:Warm *X*:Fine>No way! You flee.")),
             QStringLiteral("No way! You flee."));
    QCOMPARE(cleanLine(QStringLiteral("*Lummo the Dwarf* panics")),
             QStringLiteral("*Lummo the Dwarf* panics"));
    QCOMPARE(cleanLine(QStringLiteral("orc > elf")), QStringLiteral("orc > elf"));
    QCOMPARE(cleanLine(QStringLiteral("*>")), QStringLiteral("*>"));
    QCOMPARE(cleanLine(QStringLiteral("*> o> Hello")), QStringLiteral("Hello"));
}

void TestLineEngine::shippedParityTest()
{
    const LineEngine engine = shipped();
    LogRuleSet reference;
    QVERIFY(reference.loadDefaults(SHIPPED));
    const QStringList texts = {QStringLiteral("Kili tells you 'hi'"),
                               QStringLiteral("The sun slowly disappears in the west."),
                               QStringLiteral("You feel hungry."),
                               QStringLiteral("Nothing special")};
    const QList<QStringList> tagSets = {{"comm.tell"}, {}, {}, {}};
    for (qsizetype i = 0; i < texts.size(); ++i) {
        LineInput input;
        input.plain = texts[i];
        input.tags = tags(tagSets[i]);
        LogLine line;
        line.plain = input.plain;
        line.tags = input.tags;
        const LogResult want = reference.classify(line, LogContext{});
        const LineFate got = engine.evaluate(input);
        QCOMPARE(got.level, want.priority);
        QCOMPARE(got.route, want.route);
    }
}

void TestLineEngine::shippedKindIdTest()
{
    const LineEngine engine = shipped();
    QCOMPARE(engine.evaluate(tell("Kili tells you 'hi'")).kindId, QStringLiteral("comm.tell"));
    QCOMPARE(engine.evaluate(plainLine("You feel hungry.")).kindId, QStringLiteral("t.g2"));
    QCOMPARE(engine.evaluate(plainLine("Nothing special")).kindId, QString());
    QCOMPARE(engine.evaluate(plainLine("Nothing special")).level, LogRuleSet::UNKNOWN_PRIORITY);
}

void TestLineEngine::reactionOverridesShippedTest()
{
    LineEngine engine = shipped();
    auto row = reaction("r1", "comm.tell");
    row.level = 4;
    QVERIFY(engine.setRules({row})[0].error.isEmpty());
    const LineFate fate = engine.evaluate(tell("Kili tells you 'hi'"));
    QCOMPARE(fate.level, 4);
    QVERIFY(fate.decisionOf("level") != nullptr);
    QCOMPARE(fate.decisionOf("level")->ruleId, QStringLiteral("r1"));
    QVERIFY(!fate.decisionOf("level")->shipped);
    QCOMPARE(engine.evaluate(plainLine("You feel hungry.")).level, 7);
}

void TestLineEngine::reactionOffTest()
{
    LineEngine engine = shipped();
    auto system = reaction("sys", "comm.tell");
    system.level = 3;
    system.zone = QStringLiteral("toast");
    system.sound = QStringLiteral("chime");
    system.colour = QStringLiteral("red");
    auto off = reaction("off", "comm.tell", FateLayerEnum::CORE);
    off.off = true;
    auto later = reaction("later", "comm.tell", FateLayerEnum::CHARACTER);
    later.sound = QStringLiteral("bell");
    auto byPattern = level("plvl", "tells you", 5, FateLayerEnum::SYSTEM);
    QVERIFY(engine.setRules({byPattern, system, off, later})[0].error.isEmpty());
    const LineFate fate = engine.evaluate(tell("Kili tells you 'hi'"));
    QCOMPARE(fate.level, 5);
    QCOMPARE(fate.zone, QStringLiteral("log"));
    QCOMPARE(fate.sound, QStringLiteral("bell"));
    QVERIFY(!fate.mark.has_value());
}

void TestLineEngine::reactionOffOnlyWhereItMatchesTest()
{
    LineEngine engine = shipped();
    auto system = reaction("sys", "comm.tell");
    system.sound = QStringLiteral("chime");
    auto off = reaction("off", "comm.tell", FateLayerEnum::CORE);
    off.off = true;
    off.pattern = QStringLiteral("^Kili tells you");
    std::ignore = engine.setRules({system, off});
    QVERIFY(engine.evaluate(tell("Kili tells you 'hi'")).sound.isEmpty());
    QCOMPARE(engine.evaluate(tell("Bombur tells you 'hi'")).sound, QStringLiteral("chime"));

    off.pattern = QStringLiteral("$1 and $1");
    std::ignore = engine.setRules({system, off});
    QCOMPARE(engine.evaluate(tell("Kili tells you 'hi'")).sound, QStringLiteral("chime"));
}

void TestLineEngine::reactionFieldsTest()
{
    LineEngine engine = shipped();
    auto row = reaction("r", "comm.gtell");
    row.zone = QStringLiteral("comms");
    row.sound = QStringLiteral("tell.soft");
    row.colour = QStringLiteral("green");
    row.bold = true;
    QVERIFY(engine.setRules({row})[0].error.isEmpty());
    LineInput input;
    input.plain = QStringLiteral("Kili tells the group 'go'");
    input.tags = tags({"comm.gtell"});
    const LineFate fate = engine.evaluate(input);
    QCOMPARE(fate.level, 10);
    QCOMPARE(fate.route, LogRouteEnum::SCREEN);
    QCOMPARE(fate.zone, QStringLiteral("comms"));
    QCOMPARE(fate.sound, QStringLiteral("tell.soft"));
    QVERIFY(fate.mark.has_value());
    QCOMPARE(fate.mark->colour, QStringLiteral("green"));
    QVERIFY(fate.mark->bold);
    QCOMPARE(fate.mark->start, -1);
}

void TestLineEngine::layerOrderTest()
{
    LineEngine engine = shipped();
    QVERIFY(engine.setRules({level("c2", "hungry", 2, FateLayerEnum::CHARACTER),
                             level("s1", "hungry", 9, FateLayerEnum::SYSTEM),
                             level("k1", "hungry", 4, FateLayerEnum::CORE),
                             level("k2", "hungry", 5, FateLayerEnum::CORE)})
                .size()
            == 4);
    const LineFate fate = engine.evaluate(plainLine("You feel hungry."));
    QCOMPARE(fate.level, 2);
    QCOMPARE(fate.decisionOf("level")->ruleId, QStringLiteral("c2"));
    QCOMPARE(fate.matched.size(), size_t{4});
    QCOMPARE(fate.matched[0].ruleId, QStringLiteral("s1"));
    QCOMPARE(fate.matched[1].ruleId, QStringLiteral("k1"));
    QCOMPARE(fate.matched[2].ruleId, QStringLiteral("k2"));

    QVERIFY(engine.setRules({level("k1", "hungry", 4), level("k2", "hungry", 5)}).size() == 2);
    QCOMPARE(engine.evaluate(plainLine("You feel hungry.")).level, 5);
}

void TestLineEngine::gagIsLevelZeroTest()
{
    LineEngine engine = shipped();
    QVERIFY(engine.setRules({level("g", "^The sun slowly", 0)})[0].error.isEmpty());
    const LineFate gagged = engine.evaluate(plainLine("The sun slowly disappears in the west."));
    QVERIFY(gagged.gagged());
    QCOMPARE(gagged.level, 0);
    QVERIFY(gagged.zone.isEmpty());
    QVERIFY(!engine.evaluate(plainLine("You feel hungry.")).gagged());

    const LineFate prompted = engine.evaluate(
        plainLine("![ CW HP:Hurt Mana:Warm *X*:Fine>The sun slowly disappears in the west."));
    QVERIFY(prompted.gagged());
    QCOMPARE(engine.evaluate(plainLine("It is true: the sun slowly sets.")).gagged(), false);
}

void TestLineEngine::ownLinesAreNeverGaggedTest()
{
    LineEngine engine = shipped();
    auto row = reaction("r", "comm.tell");
    row.level = 0;
    QVERIFY(engine.setRules({level("g", "hungry", 0), row})[0].error.isEmpty());
    LineInput input = plainLine("You feel hungry.");
    input.own = true;
    QVERIFY(!engine.evaluate(input).gagged());
    input = tell("Kili tells you 'hi'");
    input.own = true;
    QCOMPARE(engine.evaluate(input).level, 10);
    input.own = false;
    QVERIFY(engine.evaluate(input).gagged());
}

void TestLineEngine::levelByKindIdTest()
{
    LineEngine engine = shipped();
    FateRuleSpec spec;
    spec.kind = FateRuleKindEnum::LEVEL;
    spec.id = "byid";
    spec.kindId = QStringLiteral("t.g2");
    spec.level = 0;
    QVERIFY(engine.setRules({spec})[0].error.isEmpty());
    QVERIFY(engine.evaluate(plainLine("You feel hungry.")).gagged());
    QVERIFY(!engine.evaluate(plainLine("The sun slowly disappears in the west.")).gagged());
}

void TestLineEngine::markPartTest()
{
    LineEngine engine = shipped();
    auto bySlot = mark("m1", "^$1 tells you $2", "green");
    bySlot.bold = true;
    bySlot.attention = 3;
    bySlot.partSlot = 1;
    QVERIFY(engine.setRules({bySlot})[0].error.isEmpty());
    LineFate fate = engine.evaluate(tell("Kili tells you hello"));
    QVERIFY(fate.mark.has_value());
    QCOMPARE(fate.mark->colour, QStringLiteral("green"));
    QVERIFY(fate.mark->bold);
    QCOMPARE(fate.mark->attention, 3);
    QCOMPARE(fate.mark->start, 0);
    QCOMPARE(fate.mark->end, 4);
    QCOMPARE(fate.level, 10);

    auto byText = mark("m2", "You are hungry", "yellow");
    byText.partText = QStringLiteral("hungry");
    QVERIFY(engine.setRules({byText})[0].error.isEmpty());
    fate = engine.evaluate(plainLine("You are hungry."));
    QCOMPARE(fate.mark->start, 8);
    QCOMPARE(fate.mark->end, 14);

    auto whole = mark("m3", "hungry", "red");
    QVERIFY(engine.setRules({whole})[0].error.isEmpty());
    fate = engine.evaluate(plainLine("You are hungry."));
    QCOMPARE(fate.mark->start, -1);
    QVERIFY(!engine.evaluate(plainLine("You are full.")).mark.has_value());
}

void TestLineEngine::markLaterRuleWinsTest()
{
    LineEngine engine = shipped();
    QVERIFY(engine.setRules({mark("first", "hungry", "red"), mark("second", "hungry", "blue")}).size()
            == 2);
    const LineFate fate = engine.evaluate(plainLine("You are hungry."));
    QCOMPARE(fate.mark->colour, QStringLiteral("blue"));
    QCOMPARE(fate.decisionOf("mark")->ruleId, QStringLiteral("second"));
    QCOMPARE(fate.matched.size(), size_t{2});
}

void TestLineEngine::actionsFanOutTest()
{
    LineEngine engine = shipped();
    QVERIFY(engine
                .setRules({action("late", "^$1 tells you", FateLayerEnum::CHARACTER),
                           action("early", "tells", FateLayerEnum::SYSTEM),
                           action("none", "asks"),
                           action("mid", "^&1 tells you &2")})
                .size()
            == 4);
    const LineFate fate = engine.evaluate(tell("Kili tells you hello"));
    QCOMPARE(fate.actions.size(), size_t{3});
    QCOMPARE(fate.actions[0].id, QStringLiteral("early"));
    QCOMPARE(fate.actions[1].id, QStringLiteral("mid"));
    QCOMPARE(fate.actions[2].id, QStringLiteral("late"));
    QCOMPARE(fate.actions[2].captures[1], QStringLiteral("Kili"));
    QCOMPARE(fate.actions[1].captures[2], QStringLiteral("hello"));
}

void TestLineEngine::actionsSeeTheLineAsItCameTest()
{
    LineEngine engine = shipped();
    auto gag = level("g", "hungry", 0);
    QVERIFY(engine.setRules({gag, action("a", "hungry")}).size() == 2);
    const LineFate fate = engine.evaluate(plainLine("You feel hungry."));
    QVERIFY(fate.gagged());
    QCOMPARE(fate.actions.size(), size_t{1});

    LineInput own = plainLine("You feel hungry.");
    own.own = true;
    QCOMPARE(engine.evaluate(own).actions.size(), size_t{0});
}

void TestLineEngine::disabledAndHitsTest()
{
    LineEngine engine = shipped();
    auto off = level("off", "hungry", 0);
    off.enabled = false;
    QVERIFY(engine.setRules({off, level("on", "tells", 1), action("a", "hungry")}).size() == 3);
    QVERIFY(!engine.evaluate(plainLine("You feel hungry.")).gagged());
    QCOMPARE(engine.hits("off"), 0);
    QCOMPARE(engine.hits("a"), 1);
    (void) engine.evaluate(plainLine("You feel hungry."));
    QCOMPARE(engine.hits("a"), 2);
    (void) engine.evaluate(tell("Kili tells you hi"));
    QCOMPARE(engine.hits("on"), 1);
    engine.clearHits();
    QCOMPARE(engine.hits("a"), 0);
}

void TestLineEngine::explainDoesNotCountTest()
{
    LineEngine engine = shipped();
    QVERIFY(engine.setRules({level("g", "hungry", 0)})[0].error.isEmpty());
    const LineFate fate = engine.explain(plainLine("You feel hungry."));
    QVERIFY(fate.gagged());
    QCOMPARE(engine.hits("g"), 0);
}

void TestLineEngine::explainNamesTheWinnerTest()
{
    LineEngine engine = shipped();
    QVERIFY(engine.setRules({level("a", "hungry", 3), mark("b", "hungry", "red")}).size() == 2);
    const LineFate fate = engine.explain(plainLine("You feel hungry."));
    QCOMPARE(fate.decisionOf("level")->ruleId, QStringLiteral("a"));
    QCOMPARE(fate.decisionOf("mark")->ruleId, QStringLiteral("b"));
    const LineFate shippedOnly = engine.explain(plainLine("The sun slowly disappears in the west."));
    QCOMPARE(shippedOnly.level, 3);
    QVERIFY(shippedOnly.decisionOf("level")->shipped);
    QCOMPARE(shippedOnly.decisionOf("level")->ruleId, QStringLiteral("d.t.g1"));
    QVERIFY(shippedOnly.matched.empty());
}

void TestLineEngine::badRulesAreReportedTest()
{
    LineEngine engine = shipped();
    FateRuleSpec noLevel;
    noLevel.kind = FateRuleKindEnum::LEVEL;
    noLevel.id = "nolevel";
    noLevel.pattern = QStringLiteral("x");
    FateRuleSpec nothing;
    nothing.kind = FateRuleKindEnum::LEVEL;
    nothing.id = "nothing";
    nothing.level = 1;
    auto high = level("high", "x", 11);
    auto twice = level("twice", "$1 $1", 1);
    auto emptyMark = mark("emptymark", QString(), "red");
    const auto status = engine.setRules({noLevel, nothing, high, twice, emptyMark, level("ok", "y", 1)});
    QCOMPARE(status.size(), size_t{6});
    for (size_t i = 0; i < 5; ++i) {
        QVERIFY2(!status[i].error.isEmpty(), qPrintable(status[i].id));
    }
    QVERIFY(status[5].error.isEmpty());
    QCOMPARE(engine.evaluate(plainLine("x $1 $1 y")).level, 1);
}

void TestLineEngine::shippedFileTest()
{
#ifdef MMAPPER_LOG_RULES_JSON
    QFile file(QStringLiteral(MMAPPER_LOG_RULES_JSON));
    QVERIFY(file.open(QIODevice::ReadOnly));
    LineEngine engine;
    QString error;
    QVERIFY2(engine.loadShipped(file.readAll(), &error), qPrintable(error));
    QVERIFY(engine.shippedCount() > 1700);
    LineInput input = tell("Kili tells you 'hi'");
    const LineFate fate = engine.evaluate(input);
    QCOMPARE(fate.level, 10);
    QCOMPARE(fate.kindId, QStringLiteral("comm.tell"));
#endif
}

void TestLineEngine::givenRecognitionTest()
{
    LineEngine engine = shipped();
    auto row = reaction("r", "comm.tell");
    row.zone = QStringLiteral("toast");
    QVERIFY(engine.setRules({row, level("g", "hungry", 0)})[0].error.isEmpty());
    LineInput input = plainLine("Nothing special");
    LineGiven given;
    given.level = 6;
    given.route = LogRouteEnum::SCREEN;
    given.kindId = LineEngine::kindIdOfRuleId(QStringLiteral("d.tag.comm.tell"));
    given.ruleId = QStringLiteral("d.tag.comm.tell");
    input.given = given;
    const LineFate fate = engine.evaluate(input);
    QCOMPARE(fate.level, 6);
    QCOMPARE(fate.route, LogRouteEnum::SCREEN);
    QCOMPARE(fate.kindId, QStringLiteral("comm.tell"));
    QCOMPARE(fate.zone, QStringLiteral("toast"));
    QVERIFY(fate.decisionOf("level")->shipped);
    QCOMPARE(fate.decisionOf("level")->ruleId, QStringLiteral("d.tag.comm.tell"));
    input.plain = QStringLiteral("You feel hungry.");
    QVERIFY(engine.evaluate(input).gagged());
}

void TestLineEngine::ruleAddedLaterMatchesTheNextLineTest()
{
    LineEngine engine = shipped();
    const LineInput line = plainLine("A wolf howls in the distance.");
    QVERIFY(engine.setRules({level("g", "hungry", 0)})[0].error.isEmpty());
    const LineFate before = engine.evaluate(line);
    QVERIFY(!before.gagged());
    QCOMPARE(before.actions.size(), size_t{0});

    QVERIFY(engine
                .setRules({level("g", "hungry", 0),
                           level("w", "^A wolf howls", 0),
                           action("a", "wolf $1 in")})
                .size()
            == 3);
    const LineFate added = engine.evaluate(line);
    QVERIFY(added.gagged());
    QCOMPARE(added.actions.size(), size_t{1});
    QCOMPARE(added.actions[0].id, QStringLiteral("a"));
    QCOMPARE(added.actions[0].captures[1], QStringLiteral("howls"));
    QCOMPARE(engine.hits(QStringLiteral("w")), 1);

    QVERIFY(engine.setRules({level("w", "^A wolf growls", 0), action("a", "wolf $1 in")}).size()
            == 2);
    const LineFate changed = engine.evaluate(line);
    QVERIFY(!changed.gagged());
    QCOMPARE(changed.actions.size(), size_t{1});
    QVERIFY(engine.evaluate(plainLine("A wolf growls at you.")).gagged());

    QVERIFY(engine.setRules({}).empty());
    const LineFate removed = engine.evaluate(line);
    QVERIFY(!removed.gagged());
    QCOMPARE(removed.actions.size(), size_t{0});
}

void TestLineEngine::wantedPartsTest()
{
    LineEngine engine = shipped();
    QVERIFY(engine.setRules({level("g", "hungry", 0), action("a", "hungry"), mark("m", "hungry", "red")})
                .size()
            == 3);
    LineInput input = plainLine("You feel hungry.");
    input.wantFate = false;
    LineFate fate = engine.evaluate(input);
    QCOMPARE(fate.actions.size(), size_t{1});
    QVERIFY(!fate.gagged());
    QVERIFY(!fate.mark.has_value());
    input.wantFate = true;
    input.wantActions = false;
    fate = engine.evaluate(input);
    QCOMPARE(fate.actions.size(), size_t{0});
    QVERIFY(fate.gagged());
    QVERIFY(fate.mark.has_value());
    QCOMPARE(engine.hits("a"), 1);
    QCOMPARE(engine.hits("g"), 1);
}

void TestLineEngine::kindIdSyntaxTest()
{
    QVERIFY(LineEngine::isKindId(QStringLiteral("comm.tell")));
    QVERIFY(LineEngine::isKindId(QStringLiteral("combat.bash.hit")));
    QVERIFY(LineEngine::isKindId(QStringLiteral("t.g2")));
    QVERIFY(!LineEngine::isKindId(QStringLiteral("hungry")));
    QVERIFY(!LineEngine::isKindId(QStringLiteral("Hello.World")));
    QVERIFY(!LineEngine::isKindId(QStringLiteral("the sun.rises")));
    QVERIFY(!LineEngine::isKindId(QStringLiteral("^a.b")));
    QVERIFY(!LineEngine::isKindId(QString()));
}

namespace {

NODISCARD XmlSpan span(const int64_t element,
                       const char *const name,
                       const qsizetype start,
                       const qsizetype end)
{
    XmlSpan made;
    made.element = element;
    made.name = name;
    made.start = start;
    made.end = end;
    return made;
}

NODISCARD QString under(const LineFate &fate, const size_t index)
{
    const XmlSpan &at = fate.xml.at(index);
    return fate.cleaned.mid(at.start, at.end - at.start);
}

} // namespace

void TestLineEngine::xmlRangesTest()
{
    LineEngine engine;
    std::ignore = engine.setRules({action(QStringLiteral("a"), QStringLiteral("^$1 says '$2 $3'"))});
    LineInput input = plainLine(QStringLiteral("gold says 'gold gold'"));
    input.xml = {span(7, "say", 5, 21), span(8, "em", 11, 15)};
    const LineFate fate = engine.evaluate(input);
    QCOMPARE(fate.actions.size(), size_t{1});
    const auto around = [&fate](const size_t slot) -> int64_t {
        const PowwowSpan at = fate.actions.front().spans.at(slot);
        const XmlSpan *const found = innermostXmlSpan(fate.xml, at.start, at.end);
        return found == nullptr ? 0 : found->element;
    };
    QCOMPARE(fate.actions.front().captures[1], QStringLiteral("gold"));
    QCOMPARE(fate.actions.front().captures[2], QStringLiteral("gold"));
    QCOMPARE(fate.actions.front().captures[3], QStringLiteral("gold"));
    QCOMPARE(around(1), int64_t{0});
    QCOMPARE(around(2), int64_t{8});
    QCOMPARE(around(3), int64_t{7});
    QVERIFY(engine.evaluate(plainLine(input.plain)).xml.empty());
}

void TestLineEngine::xmlRangesThroughCleaningTest()
{
    const LineEngine engine;
    LineInput input = plainLine(QStringLiteral("  *> o> gold\r \u201cgold\u201d \r\n"));
    input.xml = {span(1, "prompt", 0, 4),
                 span(2, "say", 8, 20),
                 span(3, "em", 15, 19),
                 span(4, "object", 8, 12)};
    const LineFate fate = engine.evaluate(input);
    QCOMPARE(fate.cleaned, QStringLiteral("gold \"gold\""));
    QVERIFY(fate.xml.at(0).empty());
    QCOMPARE(under(fate, 1), fate.cleaned);
    QCOMPARE(under(fate, 2), QStringLiteral("gold"));
    QCOMPARE(fate.xml.at(2).start, qsizetype{6});
    QCOMPARE(under(fate, 3), QStringLiteral("gold"));
    QCOMPARE(fate.xml.at(3).start, qsizetype{0});

    LineInput blank = plainLine(QStringLiteral(" \r\n"));
    blank.xml = {span(1, "em", 0, 3)};
    QVERIFY(engine.evaluate(blank).xml.front().empty());
}

namespace {

NODISCARD LineInput spoken(const QString &before,
                           const char *const tag,
                           const QString &speech,
                           const QString &after = QString())
{
    LineInput input = plainLine(before + speech + after);
    input.xml = {span(1, tag, before.size(), before.size() + speech.size())};
    return input;
}

NODISCARD QStringList fired(const QString &pattern, const LineInput &input)
{
    LineEngine engine;
    std::ignore = engine.setRules({action(QStringLiteral("a"), pattern)});
    const LineFate fate = engine.evaluate(input);
    if (fate.actions.empty()) {
        return {};
    }
    const PowwowCaptures &found = fate.actions.front().captures;
    return {found[0], found[1], found[2], found[3]};
}

} // namespace

void TestLineEngine::actionsIgnoreSpeechTest()
{
    const QString unlocks = QStringLiteral("^&3 unlocks the $1.");
    QCOMPARE(fired(unlocks, plainLine(QStringLiteral("An Orc unlocks the gate."))).value(1),
             QStringLiteral("gate"));
    for (const char *const tag : {"say", "tell", "narrate", "shout", "yell", "song", "pray"}) {
        const LineInput said = spoken({}, tag, QStringLiteral("Bob tells you 'Orc unlocks the gate.'"));
        QVERIFY2(fired(unlocks, said).isEmpty(), tag);
        QVERIFY2(fired(QStringLiteral("unlocks the $1."), said).isEmpty(), tag);
        QVERIFY2(fired(QStringLiteral("&1"), said).isEmpty(), tag);
    }
    QVERIFY(fired(unlocks, spoken({}, "emote", QStringLiteral("Bob unlocks the gate."))).isEmpty());
    QVERIFY(fired(QStringLiteral("^*&3* unlocks the $1."),
                  spoken({}, "say", QStringLiteral("*Bob* says '*x* unlocks the gate.'")))
                .isEmpty());
    QVERIFY(fired(unlocks,
                  spoken({},
                         "tell",
                         QStringLiteral("Bob tells you \u2018\u00e9\u4e2d\U0001F600 unlocks the gate.\u2019")))
                .isEmpty());
    LineInput nextLine = spoken({}, "tell", QStringLiteral("Orc unlocks the gate.'"));
    nextLine.xml.front().continued = true;
    QVERIFY(fired(unlocks, nextLine).isEmpty());
}

void TestLineEngine::actionsWrittenForSpeechTest()
{
    const LineInput said = spoken({}, "tell", QStringLiteral("Bob tells you 'follow me'"));
    QCOMPARE(fired(QStringLiteral("^$1 tells you '&2'"), said).value(2), QStringLiteral("follow me"));
    QCOMPARE(fired(QStringLiteral("$1 tells you"), said).value(1), QStringLiteral("Bob"));
    QCOMPARE(fired(QStringLiteral("^$1 tells you 'follow $2'"), said).value(2), QStringLiteral("me"));
    QCOMPARE(fired(QStringLiteral("^&1 tells you '&2'"),
                   spoken({}, "tell", QStringLiteral("The guard's captain tells you 'halt'")))
                 .value(1),
             QStringLiteral("The guard's captain"));
    QCOMPARE(fired(QStringLiteral("^$1 smiles at you."),
                   spoken({}, "social", QStringLiteral("Bob smiles at you.")))
                 .value(1),
             QStringLiteral("Bob"));
}

void TestLineEngine::actionsAroundSpeechTest()
{
    const QString said = QStringLiteral("Bob says 'Elf unlocks the gate.'");
    const QStringList after = fired(QStringLiteral("unlocks the $1."),
                                    spoken({}, "say", said, QStringLiteral(" An Orc unlocks the hatch.")));
    QCOMPARE(after.value(1), QStringLiteral("hatch"));
    QCOMPARE(after.value(0), said + QStringLiteral(" An Orc unlocks the hatch."));
    QCOMPARE(fired(QStringLiteral("^&3 unlocks the $1."),
                   spoken(QStringLiteral("An Orc unlocks the hatch. "), "say", said))
                 .value(1),
             QStringLiteral("hatch"));
}

void TestLineEngine::actionsWithoutRangesTest()
{
    QCOMPARE(fired(QStringLiteral("^&3 unlocks the $1."),
                   plainLine(QStringLiteral("Bob tells you 'Orc unlocks the gate.'")))
                 .value(1),
             QStringLiteral("gate"));
}

void TestLineEngine::markPartInsideTheMatchTest()
{
    LineEngine engine;
    FateRuleSpec rule = mark(QStringLiteral("m"), QStringLiteral("the orc dies"), "red");
    rule.partText = QStringLiteral("orc");
    std::ignore = engine.setRules({rule});
    const LineFate fate = engine.evaluate(plainLine(QStringLiteral("An orc sees the orc dies")));
    QVERIFY(fate.mark.has_value());
    QCOMPARE(fate.mark->start, 16);
    QCOMPARE(fate.mark->end, 19);
}

void TestLineEngine::performanceTest()
{
    LineEngine engine = shipped();
    std::vector<FateRuleSpec> rules;
    for (int i = 0; i < 2000; ++i) {
        rules.push_back(level(QStringLiteral("l%1").arg(i),
                              QStringLiteral("^%1 goblin $1 attacks").arg(i),
                              3));
        rules.push_back(mark(QStringLiteral("m%1").arg(i),
                             QStringLiteral("a stray %1 &1 appears").arg(i),
                             "red"));
        rules.push_back(action(QStringLiteral("a%1").arg(i), QStringLiteral("$1 drops %1 coins")));
    }
    QVERIFY(engine.setRules(rules).size() == rules.size());
    const QStringList lines = {QStringLiteral("Kili tells you 'the road east is clear'"),
                               QStringLiteral("The orc hits you hard and you stagger back."),
                               QStringLiteral("A thin rain begins to fall over the river."),
                               QStringLiteral("1999 goblin x attacks")};
    QElapsedTimer timer;
    timer.start();
    constexpr int ROUNDS = 5000;
    int gagged = 0;
    for (int i = 0; i < ROUNDS; ++i) {
        gagged += engine.evaluate(plainLine(lines[i % lines.size()])).level;
    }
    const double perLineMs = static_cast<double>(timer.nsecsElapsed()) / 1e6 / ROUNDS;
    qInfo() << "line engine:" << perLineMs << "ms per line with" << rules.size() << "player rules";
    QVERIFY(gagged > 0);
#ifdef QT_NO_DEBUG
    QVERIFY2(perLineMs < 1.0, qPrintable(QString::number(perLineMs)));
#endif
}

QTEST_MAIN(TestLineEngine)
