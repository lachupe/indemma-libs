// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 The MMapper Authors

#include "FakeCommandList.h"
#include "TestTradeLines.h"

#include "TradeReaders.h"
#include "mumetext/ChunkFrame.h"
#include "mumetext/QuietCapture.h"
#include "mumetext/TradeLines.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QtTest/QtTest>

// Every reply here is copied from a log (prompts and the player's typing taken off), unless a
// comment says it was changed; the file each comes from is named above it. "elvenrunes" is
// mume-logs/elvenrunes, "powwow" is powwow/logs.

namespace {

/// Marks where MUME's prompt came in a transcript fed to feed().
const char *const PROMPT = "\x01prompt";
/// A pager line at 50%, and the same line again, as MUME repeats it after other output.
const char *const PAGER = "*** Return: continue, b: back, r: redisplay, q: quit (50%) *** ";
const char *const PAGER_ONE_PAGE
    = "*** Return: continue, b: back one page, r: redisplay, q: quit (73%) *** ";

/// Feeds `lines` through `tracker`, the way TradeReaders does: a prompt at each PROMPT, a pager
/// for a line that is one, and gathers what came out.
NODISCARD TradeReplies feedInto(TradeLinesTracker &tracker,
                                const std::initializer_list<const char *> lines)
{
    TradeReplies all;
    for (const char *const line : lines) {
        const QString text = QString::fromUtf8(line);
        if (QByteArray{line} == QByteArray{PROMPT}) {
            all.append(tracker.receivePrompt());
        } else if (const std::optional<PagerLine> pager = parsePagerLine(text)) {
            tracker.receivePager(*pager);
        } else {
            all.append(tracker.receiveLine(text));
        }
    }
    return all;
}

NODISCARD TradeReplies feed(const std::initializer_list<const char *> lines)
{
    TradeLinesTracker tracker;
    return feedInto(tracker, lines);
}

NODISCARD QStringList list(const std::initializer_list<const char *> names)
{
    QStringList result;
    for (const char *const name : names) {
        result.append(QString::fromUtf8(name));
    }
    return result;
}

NODISCARD std::optional<int64_t> copper(const char *const words)
{
    const std::optional<Money> money = parseMoney(QString::fromUtf8(words));
    return money.has_value() ? std::optional<int64_t>{money->copper} : std::nullopt;
}

// powwow logs/archives/log-2005.10.26-01.18.32.txt:1044-1051
const std::initializer_list<const char *>
    g_helms{"You can buy:",
            "",
            " 470. forty-one blood-encrusted helms (flawless, new) up to 4 gold 17 silver.",
            " 513. fourteen great helms (flawless, new) up to 8 gold 15 silver.",
            "-----",
            " 636. thirty-two reinforced leather helms (flawless, new) up to 4 silver 41 copper.",
            "-----",
            " 728. fourteen pot helms (flawless, new) up to one gold 2 silver.",
            ""};

/// A prompt as MUME sends it, on its GA.
const char *const MUME_PROMPT = "o W C Mana:Hot>";

NODISCARD XmlElement element(const XmlTagEnum tag, const char *const text)
{
    XmlElement e;
    e.tag = tag;
    e.text = QString::fromUtf8(text);
    return e;
}

struct NODISCARD Terminal final
{
    TradeObserver observer;
    TestLifetime lifetime;
    TradeReaders readers{observer};
    QStringList shown;
    QStringList captured;
    QStringList events;

    Terminal()
    {
        observer.sig2_charSkills.connect(lifetime, [this](const CharSkills &skills) {
            events.append(
                QStringLiteral("skills:%1:%2").arg(skills.rows.size()).arg(skills.complete));
        });
        observer.sig2_guildTeacher.connect(lifetime, [this](const GuildTeacher &teacher) {
            events.append(QStringLiteral("teacher:%1").arg(teacher.rows.size()));
        });
        observer.sig2_pager.connect(lifetime, [this](const PagerLine &pager) {
            events.append(QStringLiteral("pager:%1:%2").arg(pager.percent).arg(pager.hidden));
        });
        observer.sig2_quietEnded.connect(lifetime,
                                         [this]() { events.append(QStringLiteral("ended")); });
        observer.sig2_realPrompt.connect(lifetime,
                                         [this]() { events.append(QStringLiteral("prompt")); });
        observer.sig2_quietCommand.connect(lifetime,
                                           [this](const QuietCommandEnum what, const QString &line) {
                                               readers.receiveQuietCommand(what, line);
                                           });
    }

    bool chunk(const bool goAhead,
               const QString &text,
               const QuietTrafficEnum traffic = QuietTrafficEnum::REPLY)
    {
        const MudChunk c = readers.beginChunk(goAhead, false, text);
        if (!c.hidden && !c.held) {
            shown.append(text);
        }
        if (c.kind == MudChunkKindEnum::LINE) {
            readers.receiveLine(c.plain);
        }
        if (c.kind == MudChunkKindEnum::PROMPT) {
            readers.receivePrompt();
        }
        if (c.held) {
            readers.hold(c, traffic, [this, text, plain = c.plain](const bool answer) {
                (answer ? captured : shown).append(answer ? plain : text);
            });
        }
        readers.endChunk();
        return c.hidden;
    }
    void line(const char *const text, const QuietTrafficEnum traffic = QuietTrafficEnum::REPLY)
    {
        std::ignore = chunk(false, QString::fromUtf8(text) + QStringLiteral("\n"), traffic);
    }
    bool prompt() { return chunk(true, QString::fromUtf8(MUME_PROMPT)); }
    bool pager(const char *const text) { return chunk(true, QString::fromUtf8(text)); }
    void lines(const std::initializer_list<const char *> all)
    {
        for (const char *const one : all) {
            line(one);
        }
    }
    void begin(const char *const command)
    {
        observer.observeQuietCommand(QuietCommandEnum::BEGIN, QString::fromUtf8(command));
    }
};

// elvenrunes 2021-04-01_Battle-Coach-I_Ryaln.txt:3441-3453, as in charSkillsTest.
const std::initializer_list<const char *>
    g_ryaln{"You have 0 practice sessions left.",
            "Skill / Spell        Knowledge  Difficulty  Class       Mana  Casting time",
            "Bandage              Average    Easy        None       ",
            "Wilderness           Very good  Normal      None       ",
            "Cure light           Average    Easy        Cleric        13  Very short",
            "Dodge                Poor       Hard        Thief      ",
            "Two handed weapons   Fair       Normal      Warrior    ",
            ""};

// powwow/logs/stolb.balrog.txt, as in TestCharLines' statEmptyAffectsTest.
const std::initializer_list<const char *>
    g_stat{"OB: 131%, DB: 24%, PB: 0%, Armour: 0%. Wimpy: 111. Mood: wimpy.",
           "Needed: 1,108,995 xp, 0 tp. Gold: 0. Alert: normal.",
           ""};

} // namespace

void TestTradeLines::pagerLineTest()
{
    // elvenrunes, 133 and 37 times: both wordings, the space after the stars included.
    const std::optional<PagerLine> a = parsePagerLine(QString::fromUtf8(PAGER));
    QVERIFY(a.has_value());
    QCOMPARE(a->percent, 50);
    QCOMPARE(a->text,
             QStringLiteral("*** Return: continue, b: back, r: redisplay, q: quit (50%) ***"));
    const std::optional<PagerLine> b = parsePagerLine(QString::fromUtf8(PAGER_ONE_PAGE));
    QVERIFY(b.has_value());
    QCOMPARE(b->percent, 73);
    // elvenrunes: "q:quit" without the space, and ">: bottom" before the percentage.
    QCOMPARE(parsePagerLine(
                 QStringLiteral(
                     "*** Return: continue, b: back one page, r: redisplay, q:quit (4%) ***"))
                 ->percent,
             4);
    QCOMPARE(parsePagerLine(QStringLiteral("*** Return: continue, b: back, r: redisplay, q: "
                                           "quit, >: bottom (100%) *** "))
                 ->percent,
             100);
    // Coloured, as a client could get it.
    QVERIFY(parsePagerLine(QStringLiteral("\x1b[1m*** Return: continue, b: back, r: redisplay, q: "
                                          "quit (9%) ***\x1b[0m"))
                .has_value());
    // Not pagers: the trophy heading, a prompt, a pager with a line after it.
    QVERIFY(!parsePagerLine(QStringLiteral("*** TROPHY *** (Number Killed, Knowledge, Mobile)"))
                 .has_value());
    QVERIFY(!parsePagerLine(QStringLiteral("!# C Mana:Hot>")).has_value());
    QVERIFY(
        !parsePagerLine(QString::fromUtf8(PAGER) + QStringLiteral("You are using:")).has_value());

    // elvenrunes: the pager glued to the next line when no GA came.
    QString glued = QStringLiteral("*** Return: continue, b: back one page, r: redisplay, q:quit "
                                   "(88%) *** You are subjected to the following temporary "
                                   "effects:");
    QVERIFY(stripPagerPrefix(glued));
    QCOMPARE(glued, QStringLiteral("You are subjected to the following temporary effects:"));
    // A row's leading space survives; a carriage return wiping the pager is taken off too.
    // (Changed: the wipe is a guess at what MUME may send.)
    QString row = QString::fromUtf8(PAGER) + QStringLiteral(" 513. fourteen great helms");
    QVERIFY(stripPagerPrefix(row));
    QCOMPARE(row, QStringLiteral(" 513. fourteen great helms"));
    QString wiped = QString::fromUtf8(PAGER) + QStringLiteral("\r      \rArmour          Superb");
    QVERIFY(stripPagerPrefix(wiped));
    QCOMPARE(wiped, QStringLiteral("Armour          Superb"));
    QString none = QStringLiteral("You are using:");
    QVERIFY(!stripPagerPrefix(none));
    QCOMPARE(none, QStringLiteral("You are using:"));
}

void TestTradeLines::classifyChunkTest()
{
    const MudChunk pager = classifyMudChunk(true, false, QString::fromUtf8(PAGER));
    QCOMPARE(pager.kind, MudChunkKindEnum::PAGER);
    QVERIFY(pager.pager.has_value());
    const MudChunk prompt = classifyMudChunk(true, false, QStringLiteral("!# C Mana:Hot>"));
    QCOMPARE(prompt.kind, MudChunkKindEnum::PROMPT);
    QVERIFY(!prompt.pager.has_value());
    const MudChunk twiddler = classifyMudChunk(false, true, QStringLiteral("|\b"));
    QCOMPARE(twiddler.kind, MudChunkKindEnum::TWIDDLER);
    const MudChunk glued = classifyMudChunk(false,
                                            false,
                                            QString::fromUtf8(PAGER_ONE_PAGE)
                                                + QStringLiteral("Dispel evil            Superb"));
    QCOMPARE(glued.kind, MudChunkKindEnum::LINE);
    QCOMPARE(glued.pager->percent, 73);
    QCOMPARE(glued.plain, QStringLiteral("Dispel evil            Superb"));
    const MudChunk line = classifyMudChunk(false, false, QStringLiteral("You can buy:"));
    QCOMPARE(line.kind, MudChunkKindEnum::LINE);
    QVERIFY(!line.pager.has_value());
}

void TestTradeLines::moneyTest()
{
    // The list's prices (powwow 2005, stolb.balrog.txt).
    QCOMPARE(copper("4 gold 17 silver"), std::optional<int64_t>{9700});
    QCOMPARE(copper("one gold 2 silver"), std::optional<int64_t>{2200});
    QCOMPARE(copper("4 silver 41 copper"), std::optional<int64_t>{441});
    QCOMPARE(copper("four gold."), std::optional<int64_t>{8000});
    QCOMPARE(copper("seven gold six silver"), std::optional<int64_t>{14600});
    // The keepers' tells (elvenrunes 2014 Akra, 2025 Olugaar) and the inn's (help coins.txt:
    // 1 gold = 20 silver = 2000 copper).
    QCOMPARE(copper("two gold and 11 silver"), std::optional<int64_t>{5100});
    QCOMPARE(copper("38 gold and 18 silver coins"), std::optional<int64_t>{77800});
    QCOMPARE(copper("fifteen gold, eleven silver, and forty-seven copper"),
             std::optional<int64_t>{31147});
    QCOMPARE(copper("12 gold coins, 5 silver pennies, and 94 copper pennies"),
             std::optional<int64_t>{24594});
    QCOMPARE(copper("fifty-seven gold!"), std::optional<int64_t>{114000});
    QCOMPARE(copper("22 copper"), std::optional<int64_t>{22});
    QCOMPARE(copper("1,000 gold"), std::optional<int64_t>{2000000});
    QCOMPARE(copper("one hundred and five copper"), std::optional<int64_t>{105});
    // The short forms (help coins.txt: `put 1g 2s moneybag`) and the elven names (elvenrunes
    // 2015 Wildmagic's `info`).
    QCOMPARE(copper("1g 2s"), std::optional<int64_t>{2200});
    QCOMPARE(copper("3g 4s 5c"), std::optional<int64_t>{6405});
    QCOMPARE(copper("11 lauren coins, 12 celeb pennies, and 95 busc pennies"),
             std::optional<int64_t>{23295});
    QCOMPARE(copper("a gold coin"), std::optional<int64_t>{2000});
    // Not amounts.
    QVERIFY(!copper("a blood-encrusted helm").has_value());
    QVERIFY(!copper("4 gold and a helm").has_value());
    QVERIFY(!copper("gold").has_value());
    QVERIFY(!copper("").has_value());
    QVERIFY(!copper("9000000000000000000 gold").has_value());
    QCOMPARE(copper("4000000 gold 5 copper"), std::optional<int64_t>{8000000005});

    const std::optional<Money> said = findMoney(
        QStringLiteral("That'll be two gold and 11 silver, please."));
    QVERIFY(said.has_value());
    QCOMPARE(said->copper, int64_t{5100});
    QCOMPARE(said->text, QStringLiteral("two gold and 11 silver"));
    QCOMPARE(findMoney(QStringLiteral("Here you go... That's 22 copper."))->copper, int64_t{22});
    QCOMPARE(findMoney(QStringLiteral("Hand over eleven silver and forty copper! Now!"))->copper,
             int64_t{1140});
    QCOMPARE(findMoney(QStringLiteral("May it serve you well! I'll take 4 gold 17 silver"))->text,
             QStringLiteral("4 gold 17 silver"));
    QVERIFY(
        !findMoney(QStringLiteral("lol i cant retire because i dont have enough gold")).has_value());
    QCOMPARE(findMoney(QStringLiteral("one two three four, five gold"))->text,
             QStringLiteral("five gold"));
    QVERIFY(!findMoney(QStringLiteral("I will not store a silver rod, marked with glyphs."))
                 .has_value());
}

void TestTradeLines::longTellTest()
{
    const QString tell = QStringLiteral("one ").repeated(8000) + QStringLiteral("orcs");
    QElapsedTimer timer;
    timer.start();
    QVERIFY(!findMoney(tell).has_value());
    const qint64 ms = timer.elapsed();
    qInfo() << "8000 number words:" << ms << "ms";
    QVERIFY2(ms < 1000, qPrintable(QStringLiteral("%1 ms").arg(ms)));
}

void TestTradeLines::shopListTest()
{
    TradeLinesTracker tracker;
    FakeCommandList commands;
    commands.attach(tracker);
    std::ignore = commands.add(QStringLiteral("li helm"));
    TradeReplies r = feedInto(tracker, g_helms);
    QVERIFY(r.lists.empty());
    r.append(feedInto(tracker, {PROMPT}));
    commands.pop();
    QCOMPARE(r.lists.size(), size_t{1});
    const ShopList &l = r.lists.front();
    QCOMPARE(l.query, QStringLiteral("helm"));
    QVERIFY(!l.empty);
    QVERIFY(!l.paged);
    QVERIFY(l.complete);
    QCOMPARE(l.rows.size(), size_t{4});
    const ShopRow &first = l.rows[0];
    QCOMPARE(first.number, int64_t{470});
    QCOMPARE(first.count, int64_t{41});
    QCOMPARE(first.name, QStringLiteral("blood-encrusted helms"));
    QCOMPARE(first.singular, QStringLiteral("blood-encrusted helm"));
    QCOMPARE(first.condition, QStringLiteral("flawless"));
    QCOMPARE(first.age, QStringLiteral("new"));
    QCOMPARE(first.priceCopper, std::optional<int64_t>{9700});
    QCOMPARE(first.priceText, QStringLiteral("4 gold 17 silver"));
    QCOMPARE(first.group, 0);
    QCOMPARE(l.rows[1].group, 0);
    QCOMPARE(l.rows[2].count, int64_t{32});
    QCOMPARE(l.rows[2].priceCopper, std::optional<int64_t>{441});
    QCOMPARE(l.rows[2].group, 1);
    QCOMPARE(l.rows[3].priceCopper, std::optional<int64_t>{2200});
    QCOMPARE(l.rows[3].group, 2);
    QVERIFY(l.text.startsWith(QStringLiteral("You can buy:\n\n 470. forty-one")));
    QVERIFY(l.text.endsWith(QStringLiteral("up to one gold 2 silver.")));

    // powwow logs/stolb.balrog.txt:2271-2283, one row: "fresh", words throughout.
    const TradeReplies s = feed(
        {"You can buy:",
         "",
         " 343. eleven blood-encrusted helms (flawless, new) up to five gold one silver.",
         " 355. three great helms (flawless, fresh) up to seven gold six silver.",
         " 385. two fine leather helmets (flawless, seasoned) up to one silver 29 copper.",
         " 388. thirteen full metal helmets (flawless, new) up to four gold.",
         " 426. ten reinforced leather helmets (well-maintained, new) up to three silver 23 "
         "copper.",
         "",
         PROMPT});
    QCOMPARE(s.lists.size(), size_t{1});
    QCOMPARE(s.lists[0].rows.size(), size_t{5});
    QCOMPARE(s.lists[0].rows[0].priceCopper, std::optional<int64_t>{10100});
    QCOMPARE(s.lists[0].rows[1].age, QStringLiteral("fresh"));
    QCOMPARE(s.lists[0].rows[2].singular, QStringLiteral("fine leather helmet"));
    QCOMPARE(s.lists[0].rows[2].priceCopper, std::optional<int64_t>{129});
    QCOMPARE(s.lists[0].rows[3].count, int64_t{13});
    QCOMPARE(s.lists[0].rows[3].priceCopper, std::optional<int64_t>{8000});
    QCOMPARE(s.lists[0].rows[4].condition, QStringLiteral("well-maintained"));

    // powwow logs/cheaters.mov:23325-23329: stock numbers in the thousands, a hyphenated name
    // after the count, and an irregular plural.
    const TradeReplies c = feed(
        {"You can buy:",
         "",
         "2568. thirteen two-handed swords (flawless, new) up to two gold 15 silver.",
         "-----",
         "2606. ten two-handed axes (flawless, new) up to three gold seven silver.",
         "",
         PROMPT});
    QCOMPARE(c.lists[0].rows[0].number, int64_t{2568});
    QCOMPARE(c.lists[0].rows[0].count, int64_t{13});
    QCOMPARE(c.lists[0].rows[0].name, QStringLiteral("two-handed swords"));
    QCOMPARE(c.lists[0].rows[0].singular, QStringLiteral("two-handed sword"));
    QCOMPARE(c.lists[0].rows[1].singular, QStringLiteral("two-handed axe"));
    QCOMPARE(c.lists[0].rows[1].group, 1);
}

void TestTradeLines::shopListEmptyAndForeignTest()
{
    // powwow logs/archives/log-2005.10.26-01.18.32.txt:1041
    TradeLinesTracker tracker;
    FakeCommandList commands;
    commands.attach(tracker);
    std::ignore = commands.add(QStringLiteral("li blood"));
    const TradeReplies none = feedInto(tracker, {"There are no such things for sale.", "", PROMPT});
    commands.pop();
    QCOMPARE(none.lists.size(), size_t{1});
    QVERIFY(none.lists[0].empty);
    QVERIFY(none.lists[0].rows.empty());
    QCOMPARE(none.lists[0].query, QStringLiteral("blood"));

    // Someone leaving in the middle of the list (changed: "Kilthan leaves south." is from after
    // the buy in the same log) is let through.
    const TradeReplies foreign = feed(
        {"You can buy:",
         "",
         " 470. forty-one blood-encrusted helms (flawless, new) up to 4 gold 17 silver.",
         "Kilthan leaves south.",
         " 513. fourteen great helms (flawless, new) up to 8 gold 15 silver.",
         "",
         PROMPT});
    QCOMPARE(foreign.lists.size(), size_t{1});
    QCOMPARE(foreign.lists[0].rows.size(), size_t{2});
    QVERIFY(!foreign.lists[0].text.contains(QStringLiteral("Kilthan")));
}

void TestTradeLines::shopListWrappedTest()
{
    // Long rows wrap at MUME's line width and go on indented (the King's Armoury, `list gloves`, live 2026-11-02): the price is
    // on the second line, or its second half is, and neither is a line for the Log.
    const TradeReplies wrapped = feed(
        {"You can buy:",
         "",
         " 525. eleven pairs of metal gauntlets (well-maintained, new) up to five gold",
         "      and two silver.",
         " 547. two fine pairs of rigid leather gloves (flawless, seasoned) up to",
         "      two silver and twenty-eight copper.",
         " 550. fourteen pairs of chain mail gloves (well-maintained, new) up to one gold",
         "      and two silver.",
         " 604. six sturdy pairs of soft leather gloves (marred, fresh) up to",
         "      ninety-six copper.",
         "",
         PROMPT});
    QCOMPARE(wrapped.lists.size(), size_t{1});
    const std::vector<ShopRow> &rows = wrapped.lists[0].rows;
    QCOMPARE(rows.size(), size_t{4});
    QCOMPARE(rows[0].number, int64_t{525});
    QCOMPARE(rows[0].count, int64_t{11});
    QCOMPARE(rows[0].priceCopper.value_or(-1), int64_t{5 * 2000 + 2 * 100});
    QCOMPARE(rows[1].number, int64_t{547});
    QCOMPARE(rows[1].count, int64_t{2});
    QCOMPARE(rows[1].condition, QStringLiteral("flawless"));
    QCOMPARE(rows[1].age, QStringLiteral("seasoned"));
    QVERIFY(!rows[1].name.contains(QStringLiteral("up to")));
    QCOMPARE(rows[1].priceCopper.value_or(-1), int64_t{2 * 100 + 28});
    QCOMPARE(rows[3].priceCopper.value_or(-1), int64_t{96});
    // The wrapped lines are the table's own: none of them is left for the Log.
    QVERIFY(wrapped.lists[0].text.contains(QStringLiteral("and two silver.")));

    // A single item is listed with "for": its own price, its condition and age in the columns (live at the King's Armoury, 2026-11-02).
    const TradeReplies single = feed(
        {"You can buy:",
         "",
         "   1. a spiked collar (satisfactory, new) for one silver and twenty-five copper.",
         "   3. a studded leather collar (flawless, new) for ninety-nine copper.",
         "  87. a fine chain mail hauberk (flawless, new) for two gold and",
         "      fifteen silver.",
         "  90. ten pairs of boots (worn, new) up to one silver.",
         "",
         PROMPT});
    QCOMPARE(single.lists.size(), size_t{1});
    const std::vector<ShopRow> &one = single.lists[0].rows;
    QCOMPARE(one.size(), size_t{4});
    QCOMPARE(one[0].number, int64_t{1});
    QCOMPARE(one[0].count, int64_t{1});
    QCOMPARE(one[0].name, QStringLiteral("spiked collar"));
    QCOMPARE(one[0].condition, QStringLiteral("satisfactory"));
    QCOMPARE(one[0].age, QStringLiteral("new"));
    QVERIFY(one[0].priceExact);
    QCOMPARE(one[0].priceCopper.value_or(-1), int64_t{125});
    QCOMPARE(one[1].priceCopper.value_or(-1), int64_t{99});
    QCOMPARE(one[2].name, QStringLiteral("fine chain mail hauberk"));
    QCOMPARE(one[2].priceCopper.value_or(-1), int64_t{2 * 2000 + 15 * 100});
    QVERIFY(one[2].priceExact);
    QVERIFY(!one[3].priceExact);
    QCOMPARE(one[3].count, int64_t{10});
}

void TestTradeLines::shopPiecesTest()
{
    // `list 547` and `list 593` at the King's Armoury (live 2026-11-02): one line per piece, each with its own number; the
    // second piece's price wraps.
    TradeLinesTracker tracker;
    FakeCommandList commands;
    commands.attach(tracker);
    std::ignore = commands.add(QStringLiteral("list 547"));
    const TradeReplies two
        = feedInto(tracker,
                   {"You can buy:",
                    "",
                    " 547. two fine pairs of rigid leather gloves:",
                    "       548.  (flawless, seasoned) for two silver and twenty-eight copper.",
                    "       549.  (well-maintained, well-seasoned) for one silver",
                    "            and eighty-nine copper.",
                    "",
                    PROMPT});
    QCOMPARE(two.lists.size(), size_t{1});
    const ShopList &l = two.lists[0];
    QCOMPARE(l.piecesOf, int64_t{547});
    QVERIFY(l.rows.empty());
    QCOMPARE(l.pieces.size(), size_t{2});
    QCOMPARE(l.pieces[0].number, int64_t{548});
    QCOMPARE(l.pieces[0].condition, QStringLiteral("flawless"));
    QCOMPARE(l.pieces[0].age, QStringLiteral("seasoned"));
    QCOMPARE(l.pieces[0].priceCopper.value_or(-1), int64_t{2 * 100 + 28});
    QCOMPARE(l.pieces[1].number, int64_t{549});
    QCOMPARE(l.pieces[1].condition, QStringLiteral("well-maintained"));
    QCOMPARE(l.pieces[1].age, QStringLiteral("well-seasoned"));
    QCOMPARE(l.pieces[1].priceCopper.value_or(-1), int64_t{1 * 100 + 89});

    // A word as the query stays an ordinary list.
    TradeLinesTracker words;
    FakeCommandList wordCommands;
    wordCommands.attach(words);
    std::ignore = wordCommands.add(QStringLiteral("list gloves"));
    const TradeReplies plain
        = feedInto(words,
                   {"You can buy:",
                    "",
                    " 550. fourteen pairs of chain mail gloves (well-maintained, new) up to one gold",
                    "      and two silver.",
                    "",
                    PROMPT});
    QCOMPARE(plain.lists[0].piecesOf, int64_t{0});
    QCOMPARE(plain.lists[0].rows.size(), size_t{1});
}

void TestTradeLines::shopListPagedTest()
{
    // The helms list cut by the pager after its second row, then continued: paged, complete.
    const TradeReplies continued = feed(
        {"You can buy:",
         "",
         " 470. forty-one blood-encrusted helms (flawless, new) up to 4 gold 17 silver.",
         " 513. fourteen great helms (flawless, new) up to 8 gold 15 silver.",
         PAGER,
         "-----",
         " 636. thirty-two reinforced leather helms (flawless, new) up to 4 silver 41 copper.",
         "",
         PROMPT});
    QCOMPARE(continued.lists.size(), size_t{1});
    QVERIFY(continued.lists[0].paged);
    QVERIFY(continued.lists[0].complete);
    QCOMPARE(continued.lists[0].rows.size(), size_t{3});
    QCOMPARE(continued.lists[0].rows[2].group, 1);

    // The same, quit at the pager: the prompt comes with no line after it.
    const TradeReplies quit = feed(
        {"You can buy:",
         "",
         " 470. forty-one blood-encrusted helms (flawless, new) up to 4 gold 17 silver.",
         PAGER_ONE_PAGE,
         PROMPT});
    QCOMPARE(quit.lists.size(), size_t{1});
    QVERIFY(quit.lists[0].paged);
    QVERIFY(!quit.lists[0].complete);
    QCOMPARE(quit.lists[0].rows.size(), size_t{1});

    // MUME shows the pager again with the same percentage after someone else's output; that is
    // still one pager, and the reply goes on.
    const TradeReplies repeated = feed(
        {"You can buy:",
         "",
         " 470. forty-one blood-encrusted helms (flawless, new) up to 4 gold 17 silver.",
         PAGER,
         "Kilthan leaves south.",
         PAGER,
         " 513. fourteen great helms (flawless, new) up to 8 gold 15 silver.",
         "",
         PROMPT});
    QCOMPARE(repeated.lists.size(), size_t{1});
    QVERIFY(repeated.lists[0].paged);
    QVERIFY(repeated.lists[0].complete);
    QCOMPARE(repeated.lists[0].rows.size(), size_t{2});

    const TradeReplies again = feed(
        {"You can buy:",
         "",
         " 470. forty-one blood-encrusted helms (flawless, new) up to 4 gold 17 silver.",
         PAGER,
         " 513. fourteen great helms (flawless, new) up to 8 gold 15 silver.",
         PAGER_ONE_PAGE,
         " 513. fourteen great helms (flawless, new) up to 8 gold 15 silver.",
         PAGER_ONE_PAGE,
         " 636. thirty-two reinforced leather helms (flawless, new) up to 4 silver 41 copper.",
         "",
         PROMPT});
    QCOMPARE(again.lists.size(), size_t{1});
    QVERIFY(!again.lists[0].complete);

    const TradeReplies after = feed(
        {"You can buy:",
         "",
         " 470. forty-one blood-encrusted helms (flawless, new) up to 4 gold 17 silver.",
         "",
         PAGER,
         PROMPT});
    QCOMPARE(after.lists.size(), size_t{1});
    QVERIFY(after.lists[0].paged);
    QVERIFY(!after.lists[0].complete);

    const TradeReplies blank = feed(
        {"You can buy:",
         "",
         " 470. forty-one blood-encrusted helms (flawless, new) up to 4 gold 17 silver.",
         "",
         PAGER,
         " 513. fourteen great helms (flawless, new) up to 8 gold 15 silver.",
         "",
         PROMPT});
    QCOMPARE(blank.lists.size(), size_t{1});
    QVERIFY(blank.lists[0].paged);
    QVERIFY(blank.lists[0].complete);
    QCOMPARE(blank.lists[0].rows.size(), size_t{2});

    const TradeReplies ended = feed(
        {"You can buy:",
         "",
         " 470. forty-one blood-encrusted helms (flawless, new) up to 4 gold 17 silver.",
         "",
         "Kilthan leaves south.",
         " 513. fourteen great helms (flawless, new) up to 8 gold 15 silver.",
         PAGER,
         PROMPT});
    QCOMPARE(ended.lists.size(), size_t{1});
    QVERIFY(!ended.lists[0].paged);
    QVERIFY(ended.lists[0].complete);
    QCOMPARE(ended.lists[0].rows.size(), size_t{1});
}

void TestTradeLines::shopDealTest()
{
    // powwow logs/archives/log-2005.10.26-01.18.32.txt:1054-1055, the tell in MUME's colour.
    const TradeReplies bought = feed(
        {"\x1b[32;1mAngdil tells you 'May it serve you well! I'll take 4 gold 17 silver'\x1b[0m",
         "You now have a blood-encrusted helm.",
         "",
         PROMPT});
    QCOMPARE(bought.deals.size(), size_t{1});
    const ShopDeal &b = bought.deals.front();
    QCOMPARE(b.kind, ShopDealKindEnum::BUY);
    QCOMPARE(b.keeper, QStringLiteral("Angdil"));
    QCOMPARE(b.amountCopper, std::optional<int64_t>{9700});
    QCOMPARE(b.amountText, QStringLiteral("4 gold 17 silver"));
    QCOMPARE(b.items, list({"a blood-encrusted helm"}));
    QCOMPARE(b.said, QStringLiteral("May it serve you well! I'll take 4 gold 17 silver"));
    QVERIFY(b.text.contains(QStringLiteral("You now have a blood-encrusted helm.")));

    // elvenrunes 2014-09-30_A-lot-to-learn..._Akra.txt:143-150: a sale wrapped over two lines,
    // two purchases and a miss between them, all before one prompt.
    const TradeReplies akra = feed(
        {"An armourer tells you 'Here you have 38 gold and 18 silver coins for that.'",
         "You sell a fine metal breastplate, a great helm, a fine pair of metal greaves,",
         "a fine pair of metal gauntlets, and a fine pair of metal vambraces.",
         "An armourer tells you 'That'll be two gold and 11 silver, please.'",
         "You now have a fine chain mail hauberk.",
         "There is no such thing for sale.",
         "An armourer tells you 'That'll be one gold and 13 silver, please.'",
         "You now have a fine pair of chain mail leggings.",
         PROMPT});
    QCOMPARE(akra.deals.size(), size_t{4});
    QCOMPARE(akra.deals[0].kind, ShopDealKindEnum::SELL);
    QCOMPARE(akra.deals[0].keeper, QStringLiteral("An armourer"));
    QCOMPARE(akra.deals[0].amountCopper, std::optional<int64_t>{77800});
    QCOMPARE(akra.deals[0].items,
             list({"a fine metal breastplate",
                   "a great helm",
                   "a fine pair of metal greaves",
                   "a fine pair of metal gauntlets",
                   "a fine pair of metal vambraces"}));
    QCOMPARE(akra.deals[1].kind, ShopDealKindEnum::BUY);
    QCOMPARE(akra.deals[1].amountCopper, std::optional<int64_t>{5100});
    QCOMPARE(akra.deals[1].items, list({"a fine chain mail hauberk"}));
    QCOMPARE(akra.deals[2].kind, ShopDealKindEnum::MISS);
    QVERIFY(akra.deals[2].keeper.isEmpty());
    QCOMPARE(akra.deals[3].kind, ShopDealKindEnum::BUY);
    QCOMPARE(akra.deals[3].amountCopper, std::optional<int64_t>{3300});

    // elvenrunes 2025-04-27_Warrens-Tower-Defense_Olugaar.txt:4046-4049: the amount all in
    // words, and both the tell and the list wrapped.
    const TradeReplies kormock = feed(
        {"Kormock the orkish armourer tells you 'Here is fifteen gold, eleven silver, and",
         "forty-seven copper for you.'",
         "You sell a metal breastplate, a sturdy pair of greaves, a sturdy pair of metal",
         "vambraces, a white pair of metal vambraces, and two metal bucklers.",
         PROMPT});
    QCOMPARE(kormock.deals.size(), size_t{1});
    const ShopDeal &k = kormock.deals.front();
    QCOMPARE(k.kind, ShopDealKindEnum::SELL);
    QCOMPARE(k.keeper, QStringLiteral("Kormock the orkish armourer"));
    QCOMPARE(k.amountCopper, std::optional<int64_t>{31147});
    QCOMPARE(k.said,
             QStringLiteral("Here is fifteen gold, eleven silver, and forty-seven copper for you."));
    QCOMPARE(k.items,
             list({"a metal breastplate",
                   "a sturdy pair of greaves",
                   "a sturdy pair of metal vambraces",
                   "a white pair of metal vambraces",
                   "two metal bucklers"}));

    // elvenrunes (five logs): the butcher's tell wraps before its closing quote.
    const TradeReplies meat = feed({"Gruksh the Butcher tells you 'That stuff is seventeen copper, "
                                    "and now piss",
                                    "off.'",
                                    "You now have a strip of dried meat.",
                                    PROMPT});
    QCOMPARE(meat.deals.size(), size_t{1});
    QCOMPARE(meat.deals[0].amountCopper, std::optional<int64_t>{17});
    QCOMPARE(meat.deals[0].items, list({"a strip of dried meat"}));

    // A pager between the tell and the item keeps the deal open.
    const TradeReplies paged = feed(
        {"An armourer tells you 'That'll be two gold and 11 silver, please.'",
         PAGER,
         "You now have a fine chain mail hauberk.",
         PROMPT});
    QCOMPARE(paged.deals.size(), size_t{1});
    QCOMPARE(paged.deals[0].kind, ShopDealKindEnum::BUY);
}

void TestTradeLines::shopClosedAndNotDealsTest()
{
    // elvenrunes 2017-02-23_Sometimes-I-don-t-die_Adams.txt:411, said on entering.
    const TradeReplies closed = feed(
        {"A grocer tells you 'Sorry, we are closed. We will open in a couple of hours.'", PROMPT});
    QCOMPARE(closed.deals.size(), size_t{1});
    QCOMPARE(closed.deals[0].kind, ShopDealKindEnum::CLOSED);
    QCOMPARE(closed.deals[0].keeper, QStringLiteral("A grocer"));
    QCOMPARE(closed.deals[0].said,
             QStringLiteral("Sorry, we are closed. We will open in a couple of hours."));

    // elvenrunes: none of these is a deal. A level lost, a player's tell about gold, a tell with
    // an amount that nothing followed, a steward's refusal, and a tell narrated by someone.
    const TradeReplies none = feed(
        {"You now have 10,300,000 experience points and 5,530 travel points. You regress to "
         "level 30.",
         "Roostur tells you 'lol i cant retire because i dont have enough gold'",
         "You now have a strip of dried meat.",
         "Morthan Blacksoul tells you 'Let's see...  your taxes come to two gold'",
         "A steward tells you 'I will not store a silver rod, marked with glyphs.'",
         "Osten narrates 'Erienal tells you 'You can recover your confiscated equipment for 587 "
         "gold.''",
         PROMPT});
    QVERIFY(none.deals.empty());
    QVERIFY(none.inns.empty());
}

void TestTradeLines::guildTeacherTest()
{
    // elvenrunes 2020-11-03_Iminye-Umnik-Vidgri---is-a-jackass_Hoobert.txt:61-75
    const TradeReplies r = feed(
        {"You have eleven practice sessions left.",
         "Erestor can teach you the spells below.",
         "",
         "Spell         Sessions  Knowledge  Difficulty  Advice",
         "Block door        8/11        91%  Normal      Hard to improve",
         "Detect magic      1/ 8        51%  Easy        Easy to improve",
         "Dispel magic      0/22         0%  Very hard   Takes some time to learn",
         "Earthquake       16/16       106%  Hard        You know as much as I do",
         "Enchant          10/22        86%  Very hard   Learning more could help you",
         "Identify          0/16         0%  Hard        Takes some time to learn",
         "Locate            0/ 3         0%  Hard        You could learn easily",
         "Locate magic      0/12         0%  Normal      You could learn easily",
         "Portal            0/22         0%  Very hard   Takes a long time to learn",
         "Silence           0/11         0%  Normal      Takes some time to learn",
         "Store            10/16        94%  Hard        Learning more could help you",
         "",
         PROMPT});
    QCOMPARE(r.teachers.size(), size_t{1});
    QVERIFY(r.skills.empty());
    const GuildTeacher &t = r.teachers.front();
    QCOMPARE(t.teacher, QStringLiteral("Erestor"));
    QCOMPARE(t.kind, QStringLiteral("spells"));
    QCOMPARE(t.sessionsLeft, std::optional<int64_t>{11});
    QCOMPARE(t.rows.size(), size_t{11});
    QCOMPARE(t.rows[0].name, QStringLiteral("Block door"));
    QCOMPARE(t.rows[0].used, int64_t{8});
    QCOMPARE(t.rows[0].most, int64_t{11});
    QCOMPARE(t.rows[0].knowledgePct, std::optional<int64_t>{91});
    QCOMPARE(t.rows[0].difficulty, QStringLiteral("Normal"));
    QCOMPARE(t.rows[0].advice, QStringLiteral("Hard to improve"));
    QCOMPARE(t.rows[1].most, int64_t{8});
    QCOMPARE(t.rows[2].difficulty, QStringLiteral("Very hard"));
    QCOMPARE(t.rows[2].advice, QStringLiteral("Takes some time to learn"));
    QCOMPARE(t.rows[3].knowledgePct, std::optional<int64_t>{106});
    QCOMPARE(t.rows[3].advice, QStringLiteral("You know as much as I do"));
    QVERIFY(!t.paged);
    QVERIFY(t.complete);
    QVERIFY(t.text.startsWith(QStringLiteral("You have eleven practice sessions left.\nErestor")));
}

void TestTradeLines::guildTeacherOldFormTest()
{
    // elvenrunes 2015-03-31_Per-and-spell-damage._Wildmagic.txt:42-78: the general table, a
    // teacher's table in the short 2015 heading with no "can teach" line, and a second teacher.
    const TradeReplies r = feed(
        {"You have 27 practice sessions left.",
         "Skill / Spell   Knowledge  Difficulty  Class       Mana  Casting time",
         "Bandage         Superb     Easy        None       ",
         "Leadership      Poor       Normal      None       ",
         "Armour          Superb     Hard        Magic User    31  Very short",
         "Earthquake      Excellent  Hard        Magic User    20  Short",
         "",
         "                    Sessions  Knowl.  Diffic.  Advice",
         "armour                  12/12    105%  Hard     You know as much as I do",
         "control weather          0/ 3      0%  Hard     I can't teach you enough",
         "lightning bolt           9/16     89%  Hard     You reached your current limit",
         "",
         "You have twenty-seven practice sessions left.",
         "Erestor can teach you the spells below.",
         "",
         "              Sessions  Knowledge  Difficulty  Advice",
         "block door        0/11         0%  Normal      Takes a long time to learn",
         "detect magic      3/ 8        79%  Easy        Learning more could help you",
         "",
         PROMPT});
    QCOMPARE(r.skills.size(), size_t{1});
    QCOMPARE(r.skills[0].sessionsLeft, std::optional<int64_t>{27});
    QCOMPARE(r.skills[0].rows.size(), size_t{4});
    QCOMPARE(r.teachers.size(), size_t{2});
    QVERIFY(r.teachers[0].teacher.isEmpty());
    QVERIFY(r.teachers[0].kind.isEmpty());
    QCOMPARE(r.teachers[0].rows.size(), size_t{3});
    QCOMPARE(r.teachers[0].rows[1].name, QStringLiteral("control weather"));
    QCOMPARE(r.teachers[0].rows[1].advice, QStringLiteral("I can't teach you enough"));
    QCOMPARE(r.teachers[0].rows[2].knowledgePct, std::optional<int64_t>{89});
    QCOMPARE(r.teachers[1].teacher, QStringLiteral("Erestor"));
    QCOMPARE(r.teachers[1].sessionsLeft, std::optional<int64_t>{27});
    QCOMPARE(r.teachers[1].rows.size(), size_t{2});
    QCOMPARE(r.teachers[1].rows[1].used, int64_t{3});

    // elvenrunes (two logs): the count below zero, and a skills teacher (changed: no skills
    // teacher's table is in the logs; the words follow the spells one).
    const TradeReplies owed = feed({"You have -2 practice sessions left.",
                                    "Glorfindel can teach you the skills below.",
                                    "",
                                    "Skill         Sessions  Knowledge  Difficulty  Advice",
                                    "Bash              3/11        40%  Hard        Hard to improve",
                                    "",
                                    PROMPT});
    QCOMPARE(owed.teachers.size(), size_t{1});
    QCOMPARE(owed.teachers[0].sessionsLeft, std::optional<int64_t>{-2});
    QCOMPARE(owed.teachers[0].kind, QStringLiteral("skills"));
    QCOMPARE(owed.teachers[0].rows[0].name, QStringLiteral("Bash"));
}

void TestTradeLines::guildTeacherPagedTest()
{
    // The Hoobert table cut by the pager in both wordings; once continued, once quit.
    const TradeReplies continued = feed(
        {"You have eleven practice sessions left.",
         "Erestor can teach you the spells below.",
         "",
         "Spell         Sessions  Knowledge  Difficulty  Advice",
         "Block door        8/11        91%  Normal      Hard to improve",
         PAGER_ONE_PAGE,
         "Detect magic      1/ 8        51%  Easy        Easy to improve",
         "",
         PROMPT});
    QCOMPARE(continued.teachers.size(), size_t{1});
    QVERIFY(continued.teachers[0].paged);
    QVERIFY(continued.teachers[0].complete);
    QCOMPARE(continued.teachers[0].rows.size(), size_t{2});

    const TradeReplies quit = feed({"You have eleven practice sessions left.",
                                    "Erestor can teach you the spells below.",
                                    "",
                                    PAGER,
                                    PROMPT});
    QCOMPARE(quit.teachers.size(), size_t{1});
    QVERIFY(quit.teachers[0].paged);
    QVERIFY(!quit.teachers[0].complete);
    QVERIFY(quit.teachers[0].rows.empty());

    const TradeReplies blank = feed(
        {"You have eleven practice sessions left.",
         "Erestor can teach you the spells below.",
         "",
         "Spell         Sessions  Knowledge  Difficulty  Advice",
         "Block door        8/11        91%  Normal      Hard to improve",
         "",
         PAGER,
         "Detect magic      1/ 8        51%  Easy        Easy to improve",
         "",
         PROMPT});
    QCOMPARE(blank.teachers.size(), size_t{1});
    QCOMPARE(blank.teachers[0].teacher, QStringLiteral("Erestor"));
    QCOMPARE(blank.teachers[0].rows.size(), size_t{2});
    QVERIFY(blank.teachers[0].complete);
}

void TestTradeLines::practisedTest()
{
    // elvenrunes 2015-12-28_Orc-vs-Pointyears_Shadowdancer.txt:1030-1066: ten queued commands,
    // each answered before its own prompt.
    TradeLinesTracker tracker;
    FakeCommandList commands;
    commands.attach(tracker);
    std::ignore = commands.add(QStringLiteral("prac shocking grasp"));
    std::ignore = commands.add(QStringLiteral("prac shocking grasp"));
    const TradeReplies r
        = feedInto(tracker,
                   {"You took 1 out of 11 sessions in this skill. Your knowledge is now 25%.",
                    PROMPT,
                    "You took 2 out of 11 sessions in this skill. Your knowledge is now 35%.",
                    PROMPT});
    commands.clear();
    QCOMPARE(r.practised.size(), size_t{2});
    QCOMPARE(r.practised[0].name, QStringLiteral("shocking grasp"));
    QCOMPARE(r.practised[0].used, std::optional<int64_t>{1});
    QCOMPARE(r.practised[0].most, std::optional<int64_t>{11});
    QCOMPARE(r.practised[0].knowledgePct, std::optional<int64_t>{25});
    QVERIFY(r.practised[0].refused.isEmpty());
    QCOMPARE(r.practised[1].used, std::optional<int64_t>{2});
    QCOMPARE(r.practised[1].knowledgePct, std::optional<int64_t>{35});

    TradeLinesTracker once;
    FakeCommandList onceCommands;
    onceCommands.attach(once);
    std::ignore = onceCommands.add(QStringLiteral("practise earthquake"));
    const TradeReplies at = once.receiveLine(
        QStringLiteral("You took 10 out of 11 sessions in this skill. Your knowledge is now 64%."));
    QCOMPARE(at.practised.size(), size_t{1});
    QCOMPARE(at.practised[0].name, QStringLiteral("earthquake"));

    TradeLinesTracker sitting;
    FakeCommandList sittingCommands;
    sittingCommands.attach(sitting);
    std::ignore = sittingCommands.add(QStringLiteral("prac block door"));
    const TradeReplies refused = sitting.receiveLine(
        QStringLiteral("You have to stand in order to practice anything."));
    QCOMPARE(refused.practised.size(), size_t{1});
    QCOMPARE(refused.practised[0].refused,
             QStringLiteral("You have to stand in order to practice anything."));
    QCOMPARE(refused.practised[0].name, QStringLiteral("block door"));
    QVERIFY(!refused.practised[0].used.has_value());

    TradeLinesTracker limited;
    FakeCommandList limitedCommands;
    limitedCommands.attach(limited);
    std::ignore = limitedCommands.add(QStringLiteral("prac slashing weapons"));
    const TradeReplies limit = limited.receiveLine(
        QStringLiteral("You need to be more experienced before practicing this skill further."));
    QCOMPARE(limit.practised.size(), size_t{1});
    QCOMPARE(limit.practised[0].refused,
             QStringLiteral(
                 "You need to be more experienced before practicing this skill further."));
    QCOMPARE(limit.practised[0].name, QStringLiteral("slashing weapons"));

    for (const char *const command : {"prac slashing weapons", "prac"}) {
        TradeLinesTracker unavailable;
        FakeCommandList unavailableCommands;
        unavailableCommands.attach(unavailable);
        std::ignore = unavailableCommands.add(QString::fromUtf8(command));
        const TradeReplies no = unavailable.receiveLine(
            QStringLiteral("You do not seem to be able to practice now."));
        QCOMPARE(no.practised.size(), size_t{1});
        QCOMPARE(no.practised[0].refused,
                 QStringLiteral("You do not seem to be able to practice now."));
        QVERIFY(!no.practised[0].used.has_value());
        QCOMPARE(unavailable.lastLineKind(), TradeLineKindEnum::GUILD);
    }

    TradeLinesTracker bare;
    FakeCommandList bareCommands;
    bareCommands.attach(bare);
    std::ignore = bareCommands.add(QStringLiteral("prac"));
    std::ignore = bareCommands.add(QStringLiteral("pray"));
    const TradeReplies unnamed = bare.receiveLine(
        QStringLiteral("You took 3 out of 11 sessions in this skill. Your knowledge is now 41%."));
    QVERIFY(unnamed.practised[0].name.isEmpty());
}

void TestTradeLines::charSkillsTest()
{
    // elvenrunes 2021-04-01_Battle-Coach-I_Ryaln.txt:3441-3453
    const TradeReplies r = feed(
        {"You have 0 practice sessions left.",
         "Skill / Spell        Knowledge  Difficulty  Class       Mana  Casting time",
         "Bandage              Average    Easy        None       ",
         "Wilderness           Very good  Normal      None       ",
         "Cure light           Average    Easy        Cleric        13  Very short",
         "Dodge                Poor       Hard        Thief      ",
         "Two handed weapons   Fair       Normal      Warrior    ",
         "",
         PROMPT});
    QCOMPARE(r.skills.size(), size_t{1});
    QVERIFY(r.teachers.empty());
    const CharSkills &s = r.skills.front();
    QCOMPARE(s.sessionsLeft, std::optional<int64_t>{0});
    QCOMPARE(s.rows.size(), size_t{5});
    QCOMPARE(s.rows[1].name, QStringLiteral("Wilderness"));
    QCOMPARE(s.rows[1].knowledge, QStringLiteral("Very good"));
    QVERIFY(s.rows[1].trained);
    QCOMPARE(s.rows[1].skillClass, QStringLiteral("None"));
    QVERIFY(!s.rows[1].mana.has_value());
    QCOMPARE(s.rows[2].skillClass, QStringLiteral("Cleric"));
    QCOMPARE(s.rows[2].mana, std::optional<int64_t>{13});
    QCOMPARE(s.rows[2].casting, QStringLiteral("Very short"));
    QCOMPARE(s.rows[4].name, QStringLiteral("Two handed weapons"));
    QCOMPARE(s.rows[4].skillClass, QStringLiteral("Warrior"));

    // elvenrunes 2026-07-18_Moria-Panic_Narada.txt:2253-2264: a blank line and a dashed rule
    // under the heading, and no trailing spaces.
    const TradeReplies narada = feed(
        {"You have 0 practice sessions left.",
         "",
         "Skill / Spell        Knowledge  Difficulty  Class       Mana  Casting time",
         "--------------------------------------------------------------------------",
         "Climb                Very good  Very easy   None",
         "Armour               Excellent  Hard        Magic User    25  Very short",
         "Block door           Poor       Normal      Magic User    34  Short",
         "",
         PROMPT});
    QCOMPARE(narada.skills.size(), size_t{1});
    QCOMPARE(narada.skills[0].sessionsLeft, std::optional<int64_t>{0});
    QCOMPARE(narada.skills[0].rows.size(), size_t{3});
    QCOMPARE(narada.skills[0].rows[0].difficulty, QStringLiteral("Very easy"));
    QCOMPARE(narada.skills[0].rows[1].skillClass, QStringLiteral("Magic User"));
    QCOMPARE(narada.skills[0].rows[2].casting, QStringLiteral("Short"));

    // help train.txt: a `*` before the knowledge word marks a skill not being trained
    // (changed: no log shows the marker, so where it stands is a guess).
    const TradeReplies starred = feed(
        {"You have 1 practice session left.",
         "Skill / Spell        Knowledge  Difficulty  Class       Mana  Casting time",
         "Swim                 *Good      Very easy   None       ",
         "Track               *Fair       Normal      None       ",
         "",
         PROMPT});
    QCOMPARE(starred.skills[0].sessionsLeft, std::optional<int64_t>{1});
    QCOMPARE(starred.skills[0].rows[0].knowledge, QStringLiteral("Good"));
    QVERIFY(!starred.skills[0].rows[0].trained);
    QCOMPARE(starred.skills[0].rows[1].name, QStringLiteral("Track"));
    QVERIFY(!starred.skills[0].rows[1].trained);
}

void TestTradeLines::charSkillsOwnLogTest()
{
    // <powwow>/logs/archives/log-2006.04.19-13.48.14.txt:110-133, the user's own
    // `prac` of 2006: one space between "Difficulty" and "Class" in the heading, the mana and the
    // casting time in one column with a comma ("30, Very short"), and the `*` of a skill that is
    // not being trained before the knowledge word, a space after it.
    const char *const lines[] = {
        "You have 41 practice sessions left.",
        "Skill / Spell          Knowledge  Difficulty Class      Mana Casting time",
        "Climb                  Fair       Very easy  None      ",
        "Track                  Superb     Normal     None      ",
        "Armour                 Good       Hard       Magic User   30, Very short",
        "Block door             Fair       Normal     Magic User   31, Very short",
        "Bless                  Average    Normal     Cleric        5, Very short",
        "Breath of briskness    Good       Hard       Cleric       25, Short",
        "Dodge                  Bad        Hard       Thief     ",
        "Bash                   Fair       Hard       Warrior   ",
        "Concussion weapons   * Fair       Normal     Warrior   ",
        "Endurance              Fair       Very hard  Warrior   ",
        "Rescue               * Average    Easy       Warrior   ",
        "",
    };
    // Whoever sent the `prac`: the reader goes by the heading, not by a command. First with no
    // command seen at all, then with the bare `prac` a frontend sends on its own account
    // (MMapper.Input.Command, or MMapper.Trade.Request guild.list), which names no skill and
    // must not be taken for a `prac <name>` whose "practised" line is still to come.
    for (const bool commandSeen : {false, true}) {
        TradeLinesTracker tracker;
        if (commandSeen) {
            tracker.receiveCommand(QStringLiteral("prac"));
        }
        TradeReplies r;
        for (const char *const line : lines) {
            r.append(tracker.receiveLine(QString::fromUtf8(line)));
        }
        r.append(tracker.receivePrompt());
        QCOMPARE(r.skills.size(), size_t{1});
        QVERIFY(r.teachers.empty());
        QVERIFY(r.practised.empty());
        const CharSkills &s = r.skills.front();
        QCOMPARE(s.sessionsLeft, std::optional<int64_t>{41});
        QVERIFY(!s.paged);
        QVERIFY(s.complete);
        QCOMPARE(s.rows.size(), size_t{11});
        QCOMPARE(s.rows[0].name, QStringLiteral("Climb"));
        QCOMPARE(s.rows[0].knowledge, QStringLiteral("Fair"));
        QCOMPARE(s.rows[0].difficulty, QStringLiteral("Very easy"));
        QCOMPARE(s.rows[0].skillClass, QStringLiteral("None"));
        QVERIFY(!s.rows[0].mana.has_value());
        QVERIFY(s.rows[0].casting.isEmpty());
        QCOMPARE(s.rows[2].name, QStringLiteral("Armour"));
        QCOMPARE(s.rows[2].skillClass, QStringLiteral("Magic User"));
        QCOMPARE(s.rows[2].mana, std::optional<int64_t>{30});
        QCOMPARE(s.rows[2].casting, QStringLiteral("Very short"));
        QCOMPARE(s.rows[4].mana, std::optional<int64_t>{5});
        QCOMPARE(s.rows[5].name, QStringLiteral("Breath of briskness"));
        QCOMPARE(s.rows[5].mana, std::optional<int64_t>{25});
        QCOMPARE(s.rows[5].casting, QStringLiteral("Short"));
        QCOMPARE(s.rows[7].name, QStringLiteral("Bash"));
        QVERIFY(s.rows[7].trained);
        QCOMPARE(s.rows[8].name, QStringLiteral("Concussion weapons"));
        QCOMPARE(s.rows[8].knowledge, QStringLiteral("Fair"));
        QVERIFY(!s.rows[8].trained);
        QCOMPARE(s.rows[9].difficulty, QStringLiteral("Very hard"));
        QCOMPARE(s.rows[10].knowledge, QStringLiteral("Average"));
        QVERIFY(!s.rows[10].trained);
    }
}

void TestTradeLines::charSkillsNoSpellsTest()
{
    // Indemma's live test of 2026-10-03 (docs/tasks/live-test-2026-10-03/all-2026-10-03-110500.log:
    // 209-218), a level 2 warrior with no spells: the heading is "Skill" alone, a rule of dashes
    // follows it, and the table ends at the prompt.
    const char *const lines[] = {
        "You have 11 practice sessions left.",
        "Skill             Knowledge  Difficulty  Class",
        "------------------------------------------------",
        "Bandage           Bad        Easy        None",
        "Climb             Bad        Very easy   None",
        "Swim              Average    Very easy   None",
        "Wilderness        Bad        Normal      None",
        "Endurance         Bad        Very hard   Warrior",
        "Parry             Average    Normal      Warrior",
        "Slashing weapons  Average    Normal      Warrior",
    };
    TradeLinesTracker tracker;
    tracker.receiveCommand(QStringLiteral("prac"));
    TradeReplies r;
    for (const char *const line : lines) {
        r.append(tracker.receiveLine(QString::fromUtf8(line)));
    }
    r.append(tracker.receivePrompt());
    QCOMPARE(r.skills.size(), size_t{1});
    const CharSkills &s = r.skills.front();
    QCOMPARE(s.sessionsLeft, std::optional<int64_t>{11});
    QVERIFY(s.complete);
    QCOMPARE(s.rows.size(), size_t{7});
    QCOMPARE(s.rows[0].name, QStringLiteral("Bandage"));
    QCOMPARE(s.rows[6].name, QStringLiteral("Slashing weapons"));
    QCOMPARE(s.rows[6].knowledge, QStringLiteral("Average"));
    QCOMPARE(s.rows[6].skillClass, QStringLiteral("Warrior"));
    QVERIFY(!s.rows[6].mana.has_value());
}

void TestTradeLines::charSkillsBoxRuleTest()
{
    // Indemma's live session of 2026-12-18 at the ranger in Bree (FIX.1269,
    // captures/live/all-2026-12-18-223451.log:4074-4090): MUME drew the rule under the heading in
    // box-drawing characters (U+2500). The reader knew only "-----", so the rule was not the
    // table's line and went to the Log alone, between two of the ranger's says.
    const char *const lines[] = {
        "You have -1 practice sessions left.",
        "",
        "Skill             Knowledge  Difficulty  Class",
        "\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500"
        "\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500"
        "\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500",
        "Bandage           Bad        Easy        None",
        "Climb             Bad        Very easy   None",
        "Swim              Average    Very easy   None",
        "Wilderness        Poor       Normal      None",
        "Bash              Average    Hard        Warrior",
        "Endurance         Poor       Very hard   Warrior",
        "Parry             Fair       Normal      Warrior",
        "Slashing weapons  Fair       Normal      Warrior",
        "",
    };
    TradeLinesTracker tracker;
    tracker.receiveCommand(QStringLiteral("prac"));
    TradeReplies r;
    for (const char *const line : lines) {
        const QString text = QString::fromUtf8(line);
        r.append(tracker.receiveLine(text));
        if (!text.trimmed().isEmpty()) {
            QCOMPARE(tracker.lastLineKind(), TradeLineKindEnum::GUILD);
        }
    }
    r.append(tracker.receivePrompt());
    QCOMPARE(r.skills.size(), size_t{1});
    const CharSkills &s = r.skills.front();
    QCOMPARE(s.sessionsLeft, std::optional<int64_t>{-1});
    QVERIFY(s.complete);
    QCOMPARE(s.rows.size(), size_t{8});
    QCOMPARE(s.rows[0].name, QStringLiteral("Bandage"));
    QCOMPARE(s.rows[7].name, QStringLiteral("Slashing weapons"));

    // The same rule between a shop list's groups (changed: the separator of shopListTest drawn in
    // box-drawing characters).
    TradeLinesTracker shop;
    shop.receiveCommand(QStringLiteral("list"));
    for (const char *const line :
         {"You can buy:",
          "",
          " 470. forty-one blood-encrusted helms (flawless, new) up to 4 gold 17 silver."}) {
        std::ignore = shop.receiveLine(QString::fromUtf8(line));
    }
    std::ignore = shop.receiveLine(QString(5, QChar(0x2500)));
    QCOMPARE(shop.lastLineKind(), TradeLineKindEnum::SHOP);
}

void TestTradeLines::charSkillsPagedTest()
{
    // elvenrunes 2020-12-30_..._Aquator.txt:1716-1747, cut at 73% and continued.
    const TradeReplies r = feed(
        {"You have 1 practice session left.",
         "Skill / Spell          Knowledge  Difficulty  Class       Mana  Casting time",
         "Climb                  Good       Very easy   None       ",
         "Cure blindness         Fair       Normal      Cleric         4  Very short",
         "*** Return: continue, b: back, r: redisplay, q: quit (73%) *** ",
         "Dispel evil            Superb     Hard        Cleric        17  Very short",
         "Pick                   Poor       Normal      Thief      ",
         "",
         PROMPT});
    QCOMPARE(r.skills.size(), size_t{1});
    QVERIFY(r.skills[0].paged);
    QVERIFY(r.skills[0].complete);
    QCOMPARE(r.skills[0].rows.size(), size_t{4});
    QCOMPARE(r.skills[0].rows[2].mana, std::optional<int64_t>{17});

    // Quit at the pager.
    const TradeReplies quit = feed(
        {"You have 1 practice session left.",
         "Skill / Spell          Knowledge  Difficulty  Class       Mana  Casting time",
         "Climb                  Good       Very easy   None       ",
         PAGER,
         PROMPT});
    QVERIFY(quit.skills[0].paged);
    QVERIFY(!quit.skills[0].complete);

    // Something else is said while the pager waits (changed: the Aquator table with a tell put
    // in; the blank line is what MUME sends before a line that follows a prompt). The blank
    // line right after the pager does not end the table, and the next page goes on with it.
    const TradeReplies told = feed(
        {"You have 1 practice session left.",
         "Skill / Spell          Knowledge  Difficulty  Class       Mana  Casting time",
         "Climb                  Good       Very easy   None       ",
         PAGER,
         "",
         "Gandalf tells you 'are you there?'",
         PAGER,
         "Pick                   Poor       Normal      Thief      ",
         "",
         PROMPT});
    QCOMPARE(told.skills.size(), size_t{1});
    QCOMPARE(told.skills[0].rows.size(), size_t{2});
    QVERIFY(told.skills[0].complete);

    const TradeReplies blank = feed(
        {"You have 1 practice session left.",
         "Skill / Spell       Knowledge  Difficulty  Class    Mana  Casting time",
         "----------------------------------------------------------------------",
         "Climb               Good       Very easy   None",
         "Rescue              Fair       Easy        Warrior",
         "",
         PAGER,
         "Two-handed weapons *Average    Normal      Warrior",
         "",
         PROMPT});
    QCOMPARE(blank.skills.size(), size_t{1});
    QCOMPARE(blank.skills[0].rows.size(), size_t{3});
    QCOMPARE(blank.skills[0].sessionsLeft, std::optional<int64_t>{1});
    QVERIFY(blank.skills[0].paged);
    QVERIFY(blank.skills[0].complete);
}

void TestTradeLines::innOfferTest()
{
    // elvenrunes: the shady innkeeper's quote, wrapped.
    TradeLinesTracker tracker;
    TradeReplies r = feedInto(tracker,
                              {"The shady innkeeper tells you 'It will cost you 12 gold coins, 5 "
                               "silver",
                               "pennies, and 94 copper pennies per day.'"});
    QVERIFY(r.inns.empty());
    // The quote is out as soon as "You have enough money" completes it: `rent` may end the
    // session before the next prompt.
    r = feedInto(tracker, {"You have enough money for at least five years!"});
    QCOMPARE(r.inns.size(), size_t{1});
    const InnOffer &o = r.inns.front();
    QCOMPARE(o.keeper, QStringLiteral("The shady innkeeper"));
    QCOMPARE(o.perDayCopper, std::optional<int64_t>{24594});
    QCOMPARE(o.perDayText, QStringLiteral("12 gold coins, 5 silver pennies, and 94 copper pennies"));
    QCOMPARE(o.lastsText, QStringLiteral("You have enough money for at least five years!"));
    QVERIFY(!o.retireAsksRepeat);
    QCOMPARE(o.said,
             QStringLiteral("It will cost you 12 gold coins, 5 silver pennies, and 94 copper "
                            "pennies per day."));
    QVERIFY(feedInto(tracker, {PROMPT}).inns.empty());

    // elvenrunes: an orkish warden, on one line; without the "enough money" line it comes at
    // the prompt (changed: the second line is left out).
    const TradeReplies warden = feed(
        {"Takhr the orkish warden tells you 'It will cost you 5 gold coins, 15 silver pennies, "
         "and 76 copper pennies per day.'",
         PROMPT});
    QCOMPARE(warden.inns.size(), size_t{1});
    QCOMPARE(warden.inns[0].perDayCopper, std::optional<int64_t>{11576});
    QVERIFY(warden.inns[0].lastsText.isEmpty());

    // elvenrunes: `rent retire`, the request wrapped.
    const TradeReplies retire = feed(
        {"If you retire now, you will not be able to unretire for 7 days. If you really want to "
         "retire, please",
         " repeat that request."});
    QCOMPARE(retire.inns.size(), size_t{1});
    QVERIFY(retire.inns[0].retireAsksRepeat);
    QVERIFY(retire.inns[0].text.contains(QStringLiteral("repeat that request.")));
}

void TestTradeLines::trophiesTest()
{
    // elvenrunes 2013-09-23_Quick-fights_Zinobie.txt:1063-1069 (the first rows).
    const TradeReplies r = feed(
        {"*** TROPHY *** (Number Killed, Knowledge, Mobile)",
         "",
         "   1,  1%,  #Tuunbaq                  |   1,  0%,  #Thelxinoë                |",
         "   1,  1%,  #Oclash                   |   1,  0%,  #Scab                     |",
         "   1,  0%,  #Imminent                 |   2,  2%,  #Morrow                   |",
         PROMPT});
    QCOMPARE(r.trophies.size(), size_t{1});
    const CharTrophies &t = r.trophies.front();
    QCOMPARE(t.rows.size(), size_t{6});
    QCOMPARE(t.rows[0].name, QStringLiteral("Tuunbaq"));
    QVERIFY(t.rows[0].player);
    QCOMPARE(t.rows[0].kills, int64_t{1});
    QCOMPARE(t.rows[0].knowledgePct, int64_t{1});
    QCOMPARE(t.rows[1].name, QString::fromUtf8("Thelxinoë"));
    QCOMPARE(t.rows[5].kills, int64_t{2});
    QCOMPARE(t.rows[5].knowledgePct, int64_t{2});
    QVERIFY(!t.totalKills.has_value());
    QVERIFY(!t.paged);
    QVERIFY(t.complete);

    // elvenrunes 2016-03-17_Daily-log-1-Fighting-for-the-throne_Herumor.txt:2064-2067: mobs,
    // and a centred heading.
    const TradeReplies mobs = feed(
        {"        *** TROPHY *** (Number Killed, Knowledge, Mobile)",
         "",
         "   1,  1%,  #Minde                    |   1,  0%,  a male magpie             |",
         "   1,  0%,  #Paju                     |   2,  3%,  a dales-pony              |",
         PROMPT});
    QCOMPARE(mobs.trophies[0].rows.size(), size_t{4});
    QCOMPARE(mobs.trophies[0].rows[1].name, QStringLiteral("a male magpie"));
    QVERIFY(!mobs.trophies[0].rows[1].player);
    QCOMPARE(mobs.trophies[0].rows[3].knowledgePct, int64_t{3});

    // elvenrunes: the newer heading, three columns, an empty cell, and the totals.
    const TradeReplies newer = feed(
        {"                    *** TROPHY *** (Kills, Knowledge, Name)",
         "",
         "   1,  1%,  #Yussif                       |   1,  0%,  #Sugar                        |   "
         "1,  0%,  #Tintutdar                    |",
         "   2,  1%,  #Sert                     |   1,  1%,  #Rickety                  |",
         "   1,  1%,  #Hiper                    |                                      |",
         "",
         "Total kills: 63 (53 distinct).",
         PROMPT});
    QCOMPARE(newer.trophies.size(), size_t{1});
    QCOMPARE(newer.trophies[0].rows.size(), size_t{6});
    QCOMPARE(newer.trophies[0].rows[2].name, QStringLiteral("Tintutdar"));
    QCOMPARE(newer.trophies[0].rows[5].name, QStringLiteral("Hiper"));
    QCOMPARE(newer.trophies[0].totalKills, std::optional<int64_t>{63});
    QCOMPARE(newer.trophies[0].distinct, std::optional<int64_t>{53});
    QVERIFY(newer.trophies[0].text.endsWith(QStringLiteral("Total kills: 63 (53 distinct).")));

    // "trop #" with a filter.
    const TradeReplies matching = feed({"*** TROPHY *** (Kills, Knowledge, Name)",
                                        "",
                                        "   1,  0%,  #Bofut                    |",
                                        "",
                                        "Total matching kills: 27 (25 distinct)",
                                        PROMPT});
    QCOMPARE(matching.trophies[0].totalKills, std::optional<int64_t>{27});
}

void TestTradeLines::trophiesFramedTest()
{
    // User's live output, 2026-10-11: a leading pipe and an unfinished closing border.
    for (const bool heading : {false, true}) {
        TradeLinesTracker tracker;
        if (heading) {
            std::ignore = tracker.receiveLine(
                QStringLiteral("*** TROPHY *** (Kills, Knowledge, Name)"));
        }
        const TradeReplies r = feedInto(
            tracker,
            {"Alas, you cannot go that way...",
             "|   1,  1%,  a tiny spider             |   1,  1%,  a brown fox               |",
             "|   2,  3%,  a fallow deer             |   5,  5%,  a rooster",
             PROMPT});
        QCOMPARE(r.trophies.size(), size_t{1});
        const CharTrophies &t = r.trophies.front();
        QCOMPARE(t.rows.size(), size_t{4});
        QCOMPARE(t.rows[0].name, QStringLiteral("a tiny spider"));
        QCOMPARE(t.rows[1].name, QStringLiteral("a brown fox"));
        QCOMPARE(t.rows[2].name, QStringLiteral("a fallow deer"));
        QCOMPARE(t.rows[2].kills, int64_t{2});
        QCOMPARE(t.rows[2].knowledgePct, int64_t{3});
        QCOMPARE(t.rows[3].name, QStringLiteral("a rooster"));
        QCOMPARE(t.rows[3].kills, int64_t{5});
        QVERIFY(t.complete);
        QVERIFY(!t.text.contains(QStringLiteral("Alas")));
        QCOMPARE(t.text.count(QStringLiteral("a tiny spider")), 1);
    }
    QVERIFY(feed({"Alas, you cannot go that way...", "| not a trophy |", PROMPT}).trophies.empty());
}

void TestTradeLines::trophiesPagedTest()
{
    // The long list is the pager's main case: continued twice, then quit.
    const TradeReplies quit = feed(
        {"*** TROPHY *** (Number Killed, Knowledge, Mobile)",
         "",
         "   1,  1%,  #Tuunbaq                  |   1,  0%,  #Thelxinoë                |",
         "*** Return: continue, b: back one page, r: redisplay, q: quit (4%) *** ",
         "   1,  1%,  #Oclash                   |   1,  0%,  #Scab                     |",
         PAGER,
         PROMPT});
    QCOMPARE(quit.trophies.size(), size_t{1});
    QVERIFY(quit.trophies[0].paged);
    QVERIFY(!quit.trophies[0].complete);
    QCOMPARE(quit.trophies[0].rows.size(), size_t{4});

    const TradeReplies done = feed(
        {"*** TROPHY *** (Number Killed, Knowledge, Mobile)",
         "",
         "   1,  1%,  #Tuunbaq                  |   1,  0%,  #Thelxinoë                |",
         PAGER,
         "   1,  1%,  #Oclash                   |   1,  0%,  #Scab                     |",
         "",
         "Total kills: 4 (4 distinct).",
         PROMPT});
    QVERIFY(done.trophies[0].paged);
    QVERIFY(done.trophies[0].complete);

    const TradeReplies blank = feed(
        {"*** TROPHY *** (Number Killed, Knowledge, Mobile)",
         "",
         "   1,  1%,  #Tuunbaq                  |   1,  0%,  #Thelxinoë                |",
         "",
         PAGER,
         "   1,  1%,  #Oclash                   |   1,  0%,  #Scab                     |",
         "",
         "Total kills: 4 (4 distinct).",
         PROMPT});
    QCOMPARE(blank.trophies.size(), size_t{1});
    QCOMPARE(blank.trophies[0].rows.size(), size_t{4});
    QVERIFY(blank.trophies[0].complete);
}

void TestTradeLines::readersOrderTest()
{
    // MumeXmlParser's order for each chunk: beginChunk, the line readers, the prompt readers,
    // endChunk. What it publishes is recorded in order.
    TradeObserver observer;
    TestLifetime lifetime;
    QStringList events;
    observer.sig2_shopList.connect(lifetime, [&events](const ShopList &list) {
        events.append(QStringLiteral("list:%1:%2").arg(list.rows.size()).arg(list.complete));
    });
    observer.sig2_guildPractised.connect(lifetime, [&events](const GuildPractised &) {
        events.append(QStringLiteral("practised"));
    });
    observer.sig2_pager.connect(lifetime, [&events](const PagerLine &pager) {
        events.append(QStringLiteral("pager:%1").arg(pager.percent));
    });
    observer.sig2_realPrompt.connect(lifetime,
                                     [&events]() { events.append(QStringLiteral("prompt")); });
    TradeReaders readers{observer};
    const auto chunk = [&readers](const bool goAhead, const QString &text) {
        const MudChunk c = readers.beginChunk(goAhead, false, text);
        if (c.kind == MudChunkKindEnum::LINE) {
            readers.receiveLine(c.plain);
        }
        if (c.kind == MudChunkKindEnum::PROMPT) {
            readers.receivePrompt();
        }
        readers.endChunk();
        return c.kind;
    };

    QVERIFY(readers.receiveCommand(QStringLiteral("list")));
    QCOMPARE(chunk(false, QStringLiteral("You can buy:")), MudChunkKindEnum::LINE);
    std::ignore = chunk(false, QStringLiteral(""));
    std::ignore = chunk(false,
                        QStringLiteral(" 470. forty-one blood-encrusted helms (flawless, new) up "
                                       "to 4 gold 17 silver."));
    // The pager on its GA: no prompt for anyone, and the reply stays open.
    QCOMPARE(chunk(true, QString::fromUtf8(PAGER)), MudChunkKindEnum::PAGER);
    QCOMPARE(events, list({"pager:50"}));
    QVERIFY(readers.pagerOpen());
    // Should the parser call the prompt readers anyway, a pager still closes nothing.
    readers.receivePrompt();
    readers.endChunk();
    QCOMPARE(events, list({"pager:50"}));
    // Its answer, whoever sent it, is no command: a `list` sent now names no query.
    QVERIFY(!readers.receiveCommand(QStringLiteral("")));
    QVERIFY(!readers.pagerOpen());
    QVERIFY(readers.receiveCommand(QStringLiteral("prac earthquake")));
    std::ignore = chunk(false,
                        QStringLiteral(" 513. fourteen great helms (flawless, new) up to 8 gold "
                                       "15 silver."));
    std::ignore = chunk(false, QStringLiteral(""));
    // A line comes out at once.
    std::ignore = chunk(false,
                        QStringLiteral("You took 1 out of 11 sessions in this skill. Your "
                                       "knowledge is now 25%."));
    QCOMPARE(events, list({"pager:50", "practised"}));
    // The real prompt: the list first, then sig2_realPrompt.
    QCOMPARE(chunk(true, QStringLiteral("!# C Mana:Hot>")), MudChunkKindEnum::PROMPT);
    QCOMPARE(events, list({"pager:50", "practised", "list:2:1", "prompt"}));

    // Without a GA the pager is glued to the next line: published, and taken off the line.
    events.clear();
    std::ignore = chunk(false, QStringLiteral("You can buy:"));
    std::ignore = chunk(false, QStringLiteral(""));
    std::ignore = chunk(false,
                        QStringLiteral(" 470. forty-one blood-encrusted helms (flawless, new) up "
                                       "to 4 gold 17 silver."));
    QCOMPARE(chunk(false,
                   QString::fromUtf8(PAGER_ONE_PAGE)
                       + QStringLiteral(" 513. fourteen great helms (flawless, new) up to 8 gold "
                                        "15 silver.")),
             MudChunkKindEnum::LINE);
    QVERIFY(!readers.pagerOpen());
    std::ignore = chunk(true, QStringLiteral("!# C Mana:Hot>"));
    QCOMPARE(events, list({"pager:73", "list:2:1", "prompt"}));

    // A prompt with nothing open still comes, and a real prompt closes a pager left open.
    events.clear();
    std::ignore = chunk(true, QString::fromUtf8(PAGER));
    QVERIFY(readers.pagerOpen());
    std::ignore = chunk(true, QStringLiteral("!# C Mana:Hot>"));
    QVERIFY(!readers.pagerOpen());
    QCOMPARE(events, list({"pager:50", "prompt"}));
}

void TestTradeLines::quietCommandAllowedTest()
{
    const auto allowed = [](const char *const line) {
        return quietCommandAllowed(QString::fromUtf8(line));
    };

    // Every command that only reads, in full and in each shorter form MUME's help gives it
    // (pr(actice), sc(ore), inf(o), stat, eq(uipment), i(nventory), ti(me), wh(o), tro(phy),
    // ex(its), exa(mine), l(ook), li(st)).
    for (const char *const word :
         {"practice", "practic", "practi", "pract", "prac",    "pra",    "pr",        "score",
          "scor",     "sco",     "sc",     "info",  "inf",     "stat",   "equipment", "equipmen",
          "equipme",  "equipm",  "equip",  "equi",  "equ",     "eq",     "inventory", "inventor",
          "invento",  "invent",  "inven",  "inve",  "inv",     "in",     "i",         "time",
          "tim",      "ti",      "who",    "wh",    "trophy",  "troph",  "trop",      "tro",
          "exits",    "exit",    "exi",    "ex",    "examine", "examin", "exami",     "exam",
          "exa",      "look",    "loo",    "lo",    "l",       "list",   "lis",       "li"}) {
        QVERIFY2(allowed(word), word);
    }

    // With arguments, which belong to the command.
    for (const char *const line : {"info MMXP %l %x %X %t %T",
                                   "look in pack",
                                   "look north",
                                   "l 2.map",
                                   "examine sword",
                                   "exa corpse",
                                   "list helm",
                                   "trophy -line orc",
                                   "who number",
                                   "eq all",
                                   "show 549",
                                   "show 2.helm",
                                   "i  "}) {
        QVERIFY2(allowed(line), line);
    }

    // `value` is MMapper's shop.value operation since 2026-11-11 (Indemma FIX.351), never a quiet read.
    for (const char *const line : {"value sword", "VALUE 2.helm"}) {
        QVERIFY2(!allowed(line), line);
    }

    // In any case, and with space around it.
    for (const char *const line :
         {"PRAC", "Prac", "sCoRe", "INFO mmxp", "  stat", "\tlook  ", "Li"}) {
        QVERIFY2(allowed(line), line);
    }

    // Anything that acts, or is not known to only read.
    for (const char *const line : {"drop all",
                                   "say x",
                                   "kill orc",
                                   "north",
                                   "n",
                                   "cast 'armour'",
                                   "rent",
                                   "buy bread",
                                   "give sword orc",
                                   "flee",
                                   "get all",
                                   "sell sword",
                                   "tell gandalf hi",
                                   "change mood wimpy",
                                   "offer",
                                   "quit",
                                   "sleep",
                                   "open door",
                                   "_help",
                                   "weather",
                                   "where",
                                   "consider orc"}) {
        QVERIFY2(!allowed(line), line);
    }

    // `practice` with a skill spends a session: only the bare word lists.
    QVERIFY(!allowed("prac bash"));
    QVERIFY(!allowed("practice ride"));
    QVERIFY(!allowed("pr block door"));
    // `score report` tells the room; and the commands MUME's help gives no arguments take none.
    for (const char *const line : {"score report",
                                   "sc report",
                                   "stat all",
                                   "time now",
                                   "exits north",
                                   "inventory all",
                                   "i sword",
                                   "in pack"}) {
        QVERIFY2(!allowed(line), line);
    }

    // Shorter than MUME takes it for that command, or a spelling MUME's help does not have: it
    // would be another command, or none.
    for (const char *const word : {"p",
                                   "s",
                                   "st",
                                   "sta",
                                   "e",
                                   "eq.",
                                   "t",
                                   "tr",
                                   "w",
                                   "practise",
                                   "prax",
                                   "looks",
                                   "infos",
                                   "statx",
                                   "exb",
                                   "affects",
                                   "aff",
                                   "val",
                                   "valu"}) {
        QVERIFY2(!allowed(word), word);
    }

    // A second command on the line, however it is joined: refused whole, never cut.
    QVERIFY(!allowed("prac; drop all"));
    QVERIFY(!allowed("prac;drop all"));
    QVERIFY(!allowed("look;;kill orc"));
    QVERIFY(!allowed("prac\ndrop all"));
    QVERIFY(!allowed("prac\r\ndrop all"));
    QVERIFY(!allowed("look\x1b[2J"));
    QVERIFY(!allowed("info a\tb"));
    // And no line at all.
    QVERIFY(!allowed(""));
    QVERIFY(!allowed("   "));
    // `change language` alone lists the languages; with one named it changes the one spoken.
    QVERIFY(allowed("change language"));
    QVERIFY(allowed("cha lang"));
    QVERIFY(!allowed("change language westron"));
    QVERIFY(!allowed("change wimpy 10"));
    QVERIFY(!allowed("\n"));
}

void TestTradeLines::quietTrafficTest()
{
    // What MUME's markup says of a line, for the quiet command's window.
    const std::vector<XmlElement> none;
    const auto of = [&](const char *const line,
                        const std::vector<XmlElement> &closed,
                        const std::vector<XmlTagEnum> &open = {},
                        const bool inRoom = false) {
        return quietTrafficOf(inRoom, QString::fromUtf8(line), closed, open);
    };

    // Plain text outside every element is the reply; so is text with only emphasis in it.
    QCOMPARE(of("You have 0 practice sessions left.", none), QuietTrafficEnum::REPLY);
    QCOMPARE(of("", none), QuietTrafficEnum::REPLY);
    QCOMPARE(of("Needed: 999 xp, 0 tp.", {element(XmlTagEnum::HIGHLIGHT, "999")}),
             QuietTrafficEnum::REPLY);
    QCOMPARE(of("Bandage  Average", none, {XmlTagEnum::EM}), QuietTrafficEnum::REPLY);
    // `prac`'s heading, which MUME marks <header> outside any room (Indemma's live test of
    // 2026-10-03), is the reply's; a header inside a room display is not.
    const char *const heading = "Skill             Knowledge  Difficulty  Class";
    QCOMPARE(of(heading, {element(XmlTagEnum::HEADER, heading)}), QuietTrafficEnum::REPLY);
    QCOMPARE(of("Obvious exits:",
                {element(XmlTagEnum::HEADER, "Obvious exits:")},
                {XmlTagEnum::ROOM}),
             QuietTrafficEnum::ROOM);

    // A line an element of other traffic covers is that traffic: speech, a movement, a blow,
    // magic, the weather, an achievement.
    const char *const tell = "Gandalf tells you 'are you there?'";
    QCOMPARE(of(tell, {element(XmlTagEnum::TELL, tell)}), QuietTrafficEnum::OTHER);
    QCOMPARE(of("A young ranger tells you 'hi'",
                {element(XmlTagEnum::TELL,
                         "\x1b[32mA \x1b[1myoung ranger\x1b[0;32m tells you 'hi'\x1b[0m")}),
             QuietTrafficEnum::OTHER);
    QCOMPARE(of("A black wolf arrives from the north.",
                {element(XmlTagEnum::MOVE_IN, "A black wolf arrives from the north.")}),
             QuietTrafficEnum::OTHER);
    const char *const blow = "A black wolf hits your arm.";
    QCOMPARE(of(blow, {element(XmlTagEnum::HIT, blow)}), QuietTrafficEnum::OTHER);
    QCOMPARE(of("It starts to rain.", {element(XmlTagEnum::WEATHER, "It starts to rain.")}),
             QuietTrafficEnum::OTHER);
    QCOMPARE(of("You feel protected.", {element(XmlTagEnum::MAGIC, "You feel protected.")}),
             QuietTrafficEnum::OTHER);

    // A tell that wraps: its first line lies in the element still open, and its last line is
    // the end of the element that closed on it.
    QCOMPARE(of("Gandalf tells you 'a long tell that goes on and on and wraps at the",
                none,
                {XmlTagEnum::TELL}),
             QuietTrafficEnum::OTHER);
    QCOMPARE(of("line's end'",
                {element(XmlTagEnum::TELL,
                         "Gandalf tells you 'a long tell that goes on and on and wraps at the\n"
                         "line's end'")}),
             QuietTrafficEnum::OTHER);

    // A room display is nobody's reply but that of a read asked for it, whatever the line.
    QCOMPARE(of("A dark cave", none, {}, true), QuietTrafficEnum::ROOM);
    QCOMPARE(of("", none, {XmlTagEnum::ROOM}), QuietTrafficEnum::ROOM);
    QCOMPARE(of("Exits: north.", {element(XmlTagEnum::EXITS, "Exits: north.")}),
             QuietTrafficEnum::ROOM);
    // Inside a display only a fight's line is not the room's: what the other readers know of
    // the world, a display may hold itself.
    QCOMPARE(of("Bob smiles happily.", none, {XmlTagEnum::ROOM}), QuietTrafficEnum::ROOM);
    QCOMPARE(of("A black wolf hits your arm.", none, {XmlTagEnum::ROOM}),
             QuietTrafficEnum::OTHER);
    // The display's closing tag shares its line with what follows it.
    QCOMPARE(of("An orc scratches its head.",
                {element(XmlTagEnum::ROOM, "A dark cave\nA barrel stands here.\n")}),
             QuietTrafficEnum::OTHER);
    QCOMPARE(of("A barrel stands here.",
                {element(XmlTagEnum::ROOM, "A dark cave\nA barrel stands here.\n")}),
             QuietTrafficEnum::ROOM);

    for (const char *const world :
         {"A black wolf hits your arm.",
          "A brown-skinned orc opens the irondoor.",
          "The irondoor closes quietly.",
          "The door is opened from the other side.",
          "The gate gave away under the pressure.",
          "A tall man suddenly disappears.",
          "A magic mushroom suddenly appears.",
          "Bob smiles happily.",
          "Tipp raises his hand."}) {
        QVERIFY2(of(world, none) == QuietTrafficEnum::UNSURE, world);
    }
    for (const char *const answer :
         {"The hangingbranch is closed.",
          "The deadbark is open.",
          "There is a portal here.",
          "You do not see that here.",
          "Woden is in an excellent condition.",
          "Woden is using:",
          "It is a sturdy door of oak, bound with iron."}) {
        QVERIFY2(of(answer, none) == QuietTrafficEnum::REPLY, answer);
    }
    QCOMPARE(of("Somebody said: Gandalf tells you 'x' and more",
                {element(XmlTagEnum::TELL, "Gandalf tells you 'x'")}),
             QuietTrafficEnum::UNSURE);
    QCOMPARE(of("You are thirsty.", {element(XmlTagEnum::STATUS, "You are thirsty.")}),
             QuietTrafficEnum::UNSURE);
    QCOMPARE(of("Something new.", {element(XmlTagEnum::UNKNOWN, "Something new.")}),
             QuietTrafficEnum::REPLY);
    QCOMPARE(of("In a status block", none, {XmlTagEnum::STATUS}), QuietTrafficEnum::REPLY);
    QCOMPARE(of("text", {element(XmlTagEnum::PROMPT, "o W>")}), QuietTrafficEnum::REPLY);

    XmlElement playerChar = element(XmlTagEnum::CHARACTER, "Woden the Wandering Wizard");
    playerChar.children.push_back(element(XmlTagEnum::PLAYER, "Woden the Wandering Wizard"));
    QCOMPARE(of("Woden the Wandering Wizard is in an excellent condition.", {playerChar}),
             QuietTrafficEnum::REPLY);
    QCOMPARE(of("<wielded>            an engraved broadsword (flawless)",
                {element(XmlTagEnum::OBJECT, "engraved broadsword")}),
             QuietTrafficEnum::REPLY);
    QCOMPARE(of("A lantern", {element(XmlTagEnum::OBJECT, "A lantern")}), QuietTrafficEnum::REPLY);
    QCOMPARE(of("Woden", none, {XmlTagEnum::CHARACTER, XmlTagEnum::PLAYER}),
             QuietTrafficEnum::REPLY);
    QCOMPARE(of("Woden the Wandering Wizard is standing here.", {playerChar}, {}, true),
             QuietTrafficEnum::ROOM);
    QCOMPARE(of("Woden arrives from the south.",
                {element(XmlTagEnum::MOVE_IN, "Woden arrives from the south."), playerChar}),
             QuietTrafficEnum::OTHER);
}

void TestTradeLines::quietCaptureTest()
{
    QuietCapture q;
    QStringList shown;
    QStringList captured;
    const auto line = [&](const char *const text,
                          const QuietTrafficEnum traffic = QuietTrafficEnum::REPLY) {
        const QString plain = QString::fromUtf8(text);
        q.hold(plain + QStringLiteral("\n"), traffic, [&, plain](const bool answer) {
            (answer ? captured : shown).append(plain);
        });
    };
    const auto begin = [&](const char *const command) {
        shown.clear();
        captured.clear();
        q.receiveCommand(QuietCommandEnum::BEGIN, QString::fromUtf8(command));
    };
    PagerLine half;
    half.percent = 50;

    line("You have 0 practice sessions left.");
    QCOMPARE(shown.size(), qsizetype{1});
    QVERIFY(!q.receivePager(half).hidden);
    QVERIFY(!q.receivePrompt().ended);

    begin("stat");
    QVERIFY(q.isOpen());
    QuietCapture::Verdict v = q.receivePrompt();
    QVERIFY(!v.hidden && !v.ended);
    line("");
    line("You are hungry.");
    line("");
    QVERIFY(shown.isEmpty());
    v = q.receivePrompt();
    QVERIFY(!v.hidden && !v.ended);
    QCOMPARE(shown, list({"", "You are hungry.", ""}));
    line("OB: 131%, DB: 24%, PB: 26%, Armour: 57%. Wimpy: 0. Mood: brave.");
    v = q.receivePrompt();
    QVERIFY(v.hidden && v.ended);
    QVERIFY(!q.isOpen());
    QCOMPARE(captured.size(), qsizetype{1});

    begin("examine woden");
    line("Gandalf tells you 'hi'", QuietTrafficEnum::OTHER);
    QCOMPARE(shown, list({"Gandalf tells you 'hi'"}));
    v = q.receivePrompt();
    QVERIFY(!v.hidden && !v.ended);
    line("Woden is in an excellent condition.");
    line("A wolf arrives from the north.", QuietTrafficEnum::OTHER);
    QCOMPARE(shown.size(), qsizetype{1});
    v = q.receivePrompt();
    QVERIFY(!v.hidden && v.ended);
    QCOMPARE(shown.back(), QStringLiteral("A wolf arrives from the north."));
    QCOMPARE(captured, list({"Woden is in an excellent condition."}));

    begin("examine woden");
    line("");
    line("The lamp-lighter snuffs a lit street-lamp.");
    line("");
    v = q.receivePrompt();
    QVERIFY(!v.hidden && !v.ended);
    QVERIFY(captured.isEmpty());
    line("Woden is using:");
    line("<wielded>            an engraved broadsword (flawless)");
    v = q.receivePrompt();
    QVERIFY(v.hidden && v.ended);
    QCOMPARE(captured.size(), qsizetype{2});

    const auto judged = [&](const char *const text) {
        line(text, quietTrafficOf(false, QString::fromUtf8(text), {}, {}));
    };
    begin("examine woden");
    judged("Woden is in an excellent condition.");
    judged("A brown-skinned orc opens the irondoor.");
    judged("Woden is using:");
    v = q.receivePrompt();
    QVERIFY(!v.hidden && v.ended);
    QCOMPARE(shown, list({"A brown-skinned orc opens the irondoor."}));
    QCOMPARE(captured, list({"Woden is in an excellent condition.", "Woden is using:"}));

    begin("examine woden");
    judged("The irondoor closes quietly.");
    v = q.receivePrompt();
    QVERIFY(!v.hidden && !v.ended);
    judged("Woden is in an excellent condition.");
    QVERIFY(q.receivePrompt().ended);
    QCOMPARE(shown, list({"The irondoor closes quietly."}));

    begin("prac");
    QVERIFY(!q.receivePager(half).hidden);
    QVERIFY(!q.receivePrompt().ended);

    begin("prac");
    q.receiveCommand(QuietCommandEnum::FOREIGN, {});
    v = q.receivePrompt();
    QVERIFY(!v.hidden && !v.ended);
    line("Nobody here by that name.");
    v = q.receivePrompt();
    QVERIFY(!v.hidden && v.ended);
    QCOMPARE(shown, list({"Nobody here by that name."}));
    q.receiveCommand(QuietCommandEnum::FOREIGN, {});
    QVERIFY(!q.isOpen());

    begin("examine woden");
    line("Woden is in an excellent condition.");
    QVERIFY(shown.isEmpty());
    q.receiveCommand(QuietCommandEnum::END, {});
    QVERIFY(!q.isOpen());
    QCOMPARE(shown, list({"Woden is in an excellent condition."}));
    QVERIFY(captured.isEmpty());
}

void TestTradeLines::quietAnswerTest()
{
    QCOMPARE(quietAnswerOf("prac"), QuietAnswerEnum::GUILD);
    QCOMPARE(quietAnswerOf("stat"), QuietAnswerEnum::STAT);
    QCOMPARE(quietAnswerOf("score"), QuietAnswerEnum::SCORE);
    QCOMPARE(quietAnswerOf("info"), QuietAnswerEnum::INFO);
    QCOMPARE(quietAnswerOf("info MMXP %l"), QuietAnswerEnum::FORMAT);
    QCOMPARE(quietAnswerOf("info MMAB %l"), QuietAnswerEnum::FORMAT);
    QCOMPARE(quietAnswerOf("info %n"), QuietAnswerEnum::TEXT);
    QCOMPARE(quietAnswerOf("change language"), QuietAnswerEnum::INFO);
    QCOMPARE(quietAnswerOf("inventory"), QuietAnswerEnum::ITEMS);
    QCOMPARE(quietAnswerOf("equipment"), QuietAnswerEnum::ITEMS);
    QCOMPARE(quietAnswerOf("list"), QuietAnswerEnum::SHOP);
    QCOMPARE(quietAnswerOf("trophy"), QuietAnswerEnum::TROPHIES);
    for (const char *const text :
         {"examine woden", "look woden", "exits", "show armour", "time", "who"}) {
        QCOMPARE(quietAnswerOf(QString::fromUtf8(text)), QuietAnswerEnum::TEXT);
    }

    const auto wholeAnswer = [](const char *const command,
                                const std::initializer_list<const char *> answer) {
        Terminal t;
        t.begin(command);
        t.lines({"", "The lamp-lighter snuffs a lit street-lamp.", ""});
        const bool spamPromptShown = !t.prompt();
        t.lines(answer);
        const bool answerPromptHidden = t.prompt();
        return spamPromptShown && answerPromptHidden && t.shown.size() == 4
               && t.captured.size() == static_cast<qsizetype>(answer.size());
    };
    QVERIFY(wholeAnswer("prac", g_ryaln));
    QVERIFY(wholeAnswer("stat", g_stat));
    QVERIFY(wholeAnswer("inventory", {"You are carrying:", "a lantern", "a water skin", ""}));
    QVERIFY(wholeAnswer("equipment",
                        {"You are using:", "<wielded>            an engraved broadsword", ""}));
    QVERIFY(wholeAnswer("examine woden", {"Woden is in an excellent condition.", ""}));
    QVERIFY(wholeAnswer("time", {"It is 5 pm, on the 3rd of Halimath.", ""}));
}

void TestTradeLines::quietReadersTest()
{
    // A `prac` the player typed: everything is shown, as ever.
    {
        Terminal typed;
        QVERIFY(typed.readers.receiveCommand(QStringLiteral("prac")));
        typed.lines(g_ryaln);
        QVERIFY(!typed.prompt());
        QCOMPARE(typed.shown.size(), qsizetype{9});
        QVERIFY(typed.captured.isEmpty());
        QCOMPARE(typed.events, list({"skills:5:1", "prompt"}));
    }

    // The quiet command: every line of the reply and the prompt that ends it stay out of the
    // terminal, the lines are handed over, and the readers publish as for a typed one. The
    // end is told after their packages and before the prompt's own signal.
    {
        Terminal quiet;
        quiet.begin("prac");
        QVERIFY(quiet.readers.quietOpen());
        quiet.lines(g_ryaln);
        QVERIFY(quiet.prompt());
        QVERIFY(quiet.shown.isEmpty());
        QCOMPARE(quiet.captured.size(), qsizetype{8});
        QCOMPARE(quiet.captured.front(), QStringLiteral("You have 0 practice sessions left.\n"));
        QCOMPARE(quiet.events, list({"skills:5:1", "ended", "prompt"}));
        QVERIFY(!quiet.readers.quietOpen());

        // The player's own `prac` right after it is the player's.
        QVERIFY(quiet.readers.receiveCommand(QStringLiteral("prac")));
        quiet.lines(g_ryaln);
        QVERIFY(!quiet.prompt());
        QCOMPARE(quiet.shown.size(), qsizetype{9});
        QCOMPARE(quiet.captured.size(), qsizetype{8});
    }

    // Any command: `stat`, which the trade readers make nothing of.
    {
        Terminal stat;
        stat.begin("stat");
        stat.lines(g_stat);
        QVERIFY(stat.prompt());
        QVERIFY(stat.shown.isEmpty());
        QCOMPARE(stat.captured.size(), qsizetype{3});
        QCOMPARE(stat.events, list({"ended", "prompt"}));
    }

    // Cut by the pager (elvenrunes 2020-12-30_..._Aquator.txt:1716-1747): the pager is hidden
    // and published as hidden, which is what tells the runner it is its own to answer.
    {
        Terminal paged;
        paged.begin("prac");
        paged.lines({"You have 1 practice session left.",
                     "Skill / Spell          Knowledge  Difficulty  Class       Mana  Casting time",
                     "Climb                  Good       Very easy   None       ",
                     "Cure blindness         Fair       Normal      Cleric         4  Very short"});
        QVERIFY(paged.pager(PAGER_ONE_PAGE));
        QVERIFY(paged.readers.pagerOpen());
        QVERIFY(!paged.readers.receiveCommand(QStringLiteral("")));
        paged.lines({"Dispel evil            Superb     Hard        Cleric        17  Very short",
                     "Pick                   Poor       Normal      Thief      ",
                     ""});
        QVERIFY(paged.prompt());
        QVERIFY(paged.shown.isEmpty());
        QCOMPARE(paged.captured.size(), qsizetype{7});
        QCOMPARE(paged.events, list({"pager:73:1", "skills:4:1", "ended", "prompt"}));
    }

    // Without a GA the pager comes glued to the next line: hidden with it.
    {
        Terminal glued;
        glued.begin("prac");
        glued.lines({"You have 1 practice session left.",
                     "Skill / Spell          Knowledge  Difficulty  Class       Mana  Casting time",
                     "Climb                  Good       Very easy   None       "});
        std::ignore = glued.chunk(false,
                                  QString::fromUtf8(PAGER_ONE_PAGE)
                                      + QStringLiteral(
                                          "Pick                   Poor       Normal      "
                                          "Thief      \n"));
        glued.lines({""});
        QVERIFY(glued.prompt());
        QVERIFY(glued.shown.isEmpty());
        QCOMPARE(glued.events, list({"pager:73:1", "skills:2:1", "ended", "prompt"}));
    }

    // The request is over before the reply is (a timeout): from then on everything is shown,
    // the pager too, since nobody would answer one that is hidden.
    {
        Terminal over;
        over.begin("prac");
        over.lines({"You have 1 practice session left."});
        over.observer.observeQuietCommand(QuietCommandEnum::END);
        QVERIFY(!over.readers.quietOpen());
        over.line("Skill / Spell          Knowledge  Difficulty  Class");
        QVERIFY(!over.pager(PAGER));
        QVERIFY(!over.prompt());
        QCOMPARE(over.shown.size(), qsizetype{4});
        QCOMPARE(over.events, list({"pager:50:0", "prompt"}));
    }

    {
        Terminal level;
        level.begin("info MMXP %l");
        level.lines({"", "You are hungry.", ""});
        QVERIFY(!level.prompt());
        QCOMPARE(level.shown.size(), qsizetype{4});
        const QString line = QStringLiteral("MMXP 56 45370716 1029284 271013 0\n");
        bool answered = false;
        level.readers.hold(line, QuietTrafficEnum::REPLY, [&](const bool answer) {
            answered = answer;
        });
        QVERIFY(!answered);
        level.line("");
        QVERIFY(level.prompt());
        QVERIFY(answered);
        QCOMPARE(level.shown.size(), qsizetype{4});
        QCOMPARE(level.events, list({"prompt", "ended", "prompt"}));
    }

    // A reset (a new connection, echo off, XML mode gone) ends it.
    {
        Terminal gone;
        gone.begin("prac");
        gone.readers.reset();
        QVERIFY(!gone.readers.quietOpen());
        gone.line("You have 1 practice session left.");
        QCOMPARE(gone.shown.size(), qsizetype{1});
    }
}

void TestTradeLines::quietReadersForeignTest()
{
    const char *const tell = "Gandalf tells you 'are you there?'";

    // Other traffic before the reply, with its own prompt: shown, and the window waits on.
    {
        Terminal before;
        before.begin("prac");
        before.line("");
        before.line(tell, QuietTrafficEnum::OTHER);
        QVERIFY(!before.prompt());
        QVERIFY(before.readers.quietOpen());
        before.lines(g_ryaln);
        QVERIFY(before.prompt());
        QCOMPARE(before.shown, list({"\n", "Gandalf tells you 'are you there?'\n", MUME_PROMPT}));
        QCOMPARE(before.captured.size(), qsizetype{8});
        QCOMPARE(before.events, list({"prompt", "skills:5:1", "ended", "prompt"}));
    }

    {
        Terminal mid;
        mid.begin("prac");
        mid.lines({"You have 1 practice session left.",
                   "Skill / Spell          Knowledge  Difficulty  Class       Mana  Casting time",
                   "Climb                  Good       Very easy   None       "});
        QVERIFY(mid.pager(PAGER_ONE_PAGE));
        mid.line("");
        mid.line(tell, QuietTrafficEnum::OTHER);
        mid.line("A black wolf arrives from the north.", QuietTrafficEnum::OTHER);
        QVERIFY(mid.pager(PAGER_ONE_PAGE));
        mid.line("Pick                   Poor       Normal      Thief      ");
        mid.line("");
        QVERIFY(!mid.prompt());
        QCOMPARE(mid.shown,
                 list({"\n",
                       "Gandalf tells you 'are you there?'\n",
                       "A black wolf arrives from the north.\n",
                       MUME_PROMPT}));
        QCOMPARE(mid.captured.size(), qsizetype{5});
        QCOMPARE(mid.events, list({"pager:73:1", "pager:73:1", "skills:2:1", "ended", "prompt"}));
        QVERIFY(!mid.readers.quietOpen());
    }

    {
        Terminal unsure;
        unsure.begin("stat");
        unsure.lines(g_stat);
        unsure.line("You are thirsty.", QuietTrafficEnum::UNSURE);
        QVERIFY(!unsure.prompt());
        QCOMPARE(unsure.shown, list({"\n", "You are thirsty.\n", MUME_PROMPT}));
        QCOMPARE(unsure.captured.size(), qsizetype{2});
    }

    // A pager while the window still waits for its reply cuts somebody else's reply: shown,
    // not marked, and the prompt after it shown.
    {
        Terminal other;
        other.begin("prac");
        other.line("*** TROPHY *** (Kills, Knowledge, Name)", QuietTrafficEnum::OTHER);
        QVERIFY(!other.pager(PAGER));
        QCOMPARE(other.events, list({"pager:50:0"}));
    }

    {
        Terminal foreign;
        foreign.begin("prac");
        foreign.observer.observeQuietCommand(QuietCommandEnum::FOREIGN);
        QVERIFY(!foreign.prompt());
        QVERIFY(foreign.readers.quietOpen());
        foreign.line("You are carrying:");
        QVERIFY(!foreign.prompt());
        QVERIFY(!foreign.readers.quietOpen());
        QCOMPARE(foreign.shown, list({MUME_PROMPT, "You are carrying:\n", MUME_PROMPT}));
        QCOMPARE(foreign.events, list({"prompt", "ended", "prompt"}));
    }
}

void TestTradeLines::resetTest()
{
    TradeLinesTracker tracker;
    tracker.receiveCommand(QStringLiteral("list sword"));
    std::ignore = feedInto(tracker,
                           {"You can buy:",
                            "",
                            " 470. forty-one blood-encrusted helms (flawless, new) up to 4 gold "
                            "17 silver."});
    tracker.reset();
    const TradeReplies r = feedInto(tracker, {PROMPT});
    QVERIFY(r.empty());
    // The list's query went with it.
    const TradeReplies after = feedInto(tracker, {"There are no such things for sale.", PROMPT});
    QVERIFY(after.lists[0].query.isEmpty());
}

void TestTradeLines::keeperReplyTest()
{
    // A value at an artisan: the price (wrapped over two lines) and the mending quote, in either
    // order (Indemma FIX.351, live at the King's Armoury 2026-11-03).
    const QStringList
        price{QStringLiteral(
                  "An armourer tells you 'Well ... I wouldn't give more than one silver and"),
              QStringLiteral("thirty-six copper for that.'")};
    const QString mend = QStringLiteral("An armourer tells you 'Mending will cost you two copper'");
    for (const bool mendFirst : {false, true}) {
        const QStringList lines = mendFirst ? (QStringList{mend} + price)
                                            : (price + QStringList{mend});
        const ShopDeal deal = readKeeperReply(ShopDealKindEnum::VALUE, lines);
        QCOMPARE(deal.kind, ShopDealKindEnum::VALUE);
        QCOMPARE(deal.keeper, QStringLiteral("An armourer"));
        QCOMPARE(deal.said,
                 QStringLiteral(
                     "Well ... I wouldn't give more than one silver and thirty-six copper for that."));
        QCOMPARE(deal.amountCopper, std::optional<int64_t>{136});
        QCOMPARE(deal.mendCopper, std::optional<int64_t>{2});
        QCOMPARE(deal.mendSaid, QStringLiteral("Mending will cost you two copper"));
        QCOMPARE(deal.text, lines.join(QLatin1Char('\n')));
    }

    // Another's tell in the same window is not the keeper's answer.
    const ShopDeal crowded = readKeeperReply(
        ShopDealKindEnum::MEND,
        QStringList{QStringLiteral("Angdil tells you 'That will be 11 copper, please.'"),
                    QStringLiteral("Gandalf tells you 'lend me five gold?'"),
                    QStringLiteral("Angdil tells you 'It should be done shortly.'")});
    QCOMPARE(crowded.keeper, QStringLiteral("Angdil"));
    QCOMPARE(crowded.amountCopper, std::optional<int64_t>{11});
    QVERIFY(!crowded.said.contains(QStringLiteral("Gandalf"))
            && !crowded.said.contains(QStringLiteral("lend")));

    // A keeper who names no price: the words as said, no amount.
    const ShopDeal none
        = readKeeperReply(ShopDealKindEnum::VALUE,
                          QStringList{QStringLiteral(
                              "A grocer tells you 'I don't buy that kind of thing.'")});
    QCOMPARE(none.said, QStringLiteral("I don't buy that kind of thing."));
    QVERIFY(!none.amountCopper.has_value());
    QVERIFY(!none.mendCopper.has_value());

    // Mend and resize, as the user's logs show them (keep/info/logs). `mend all` bills each item.
    const ShopDeal mended = readKeeperReply(
        ShopDealKindEnum::MEND,
        QStringList{QStringLiteral(
                        "Angdil tells you 'That will be three silver and 80 copper, please.'"),
                    QStringLiteral(
                        "Angdil tells you 'They should be done shortly. If you don't come back "
                        "after ten hours, I'll be forced to sell them!'"),
                    QStringLiteral("Angdil tells you 'That will be 11 copper, please.'"),
                    QStringLiteral(
                        "Angdil tells you 'It should be done shortly. If you don't come back "
                        "after ten hours, I'll be forced to sell it!'")});
    QCOMPARE(mended.kind, ShopDealKindEnum::MEND);
    QCOMPARE(mended.keeper, QStringLiteral("Angdil"));
    QCOMPARE(mended.amountCopper, std::optional<int64_t>{391});
    QVERIFY(mended.said.startsWith(
        QStringLiteral("That will be three silver and 80 copper, please.\n")));
    const ShopDeal refused
        = readKeeperReply(ShopDealKindEnum::MEND,
                          QStringList{
                              QStringLiteral("Dori the armourer tells you 'I can't mend that.'")});
    QCOMPARE(refused.said, QStringLiteral("I can't mend that."));
    QVERIFY(!refused.amountCopper.has_value());
    const ShopDeal what = readKeeperReply(ShopDealKindEnum::MEND,
                                          QStringList{QStringLiteral("Mend what?")});
    QVERIFY(what.said.isEmpty() && what.keeper.isEmpty());
    QCOMPARE(what.text, QStringLiteral("Mend what?"));

    const ShopDeal resized = readKeeperReply(
        ShopDealKindEnum::RESIZE,
        QStringList{
            QStringLiteral(
                "Kormock the orkish armourer resizes a thin pair of leather gloves to fit you."),
            QStringLiteral("Kormock the orkish armourer tells you 'The total comes to 8 copper.'")});
    QCOMPARE(resized.keeper, QStringLiteral("Kormock the orkish armourer"));
    QCOMPARE(resized.items, QStringList{QStringLiteral("a thin pair of leather gloves")});
    QCOMPARE(resized.amountCopper, std::optional<int64_t>{8});
    QCOMPARE(resized.said,
             QStringLiteral("Kormock the orkish armourer resizes a thin pair of leather gloves to "
                            "fit you.\nThe total comes to 8 copper."));
}

QTEST_MAIN(TestTradeLines)
