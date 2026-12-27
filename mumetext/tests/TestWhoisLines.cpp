// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 The MMapper Authors

#include "TestWhoisLines.h"

#include "mumetext/WhoisLines.h"

#include <initializer_list>
#include <vector>

#include <QtTest/QtTest>

namespace {

NODISCARD QStringList linesOf(const std::initializer_list<const char *> texts)
{
    QStringList lines;
    for (const char *const text : texts) {
        lines.append(QString::fromUtf8(text));
    }
    return lines;
}

NODISCARD WhoisReader readerAsking(const std::vector<QString> &commands)
{
    WhoisReader reader;
    reader.setCommandQuery([commands](const CommandMatchFn &accepts, CommandMatchEnum) {
        for (const QString &line : commands) {
            if (const SentCommand sent{line}; accepts(sent)) {
                return std::optional<SentCommand>{sent};
            }
        }
        return std::optional<SentCommand>{};
    });
    return reader;
}

} // namespace

void TestWhoisLines::commandTest()
{
    QCOMPARE(whoisTarget("whois tolmir"), QString("tolmir"));
    QCOMPARE(whoisTarget(" WHOI  Tolmir "), QString("Tolmir"));
    QCOMPARE(whoisTarget("who tolmir"), QString{});
    QCOMPARE(whoisTarget("whois"), QString{});
    QCOMPARE(whoisTarget("say whois tolmir"), QString{});
}

void TestWhoisLines::levelHeadTest()
{
    const auto plain = parseWhois(linesOf({"Tolmir is a level four Hobbit Turniper."}));
    QVERIFY(plain.has_value());
    QCOMPARE(plain->name, QString("Tolmir"));
    QCOMPARE(plain->title, QString{});
    QCOMPARE(plain->level, std::optional<int64_t>{4});
    QCOMPARE(plain->about, QString("Hobbit Turniper"));
    QVERIFY(!plain->retired);

    const auto wrapped = parseWhois(
        linesOf({"Bram\xc3\xbar, Polisher of Unlit Lanterns is a level sixty-seven Beorning",
                 "    Beekeeper.",
                 "Is playing from *.example."}));
    QVERIFY(wrapped.has_value());
    QCOMPARE(wrapped->name, QString::fromUtf8("Bram\xc3\xbar"));
    QCOMPARE(wrapped->title, QString("Polisher of Unlit Lanterns"));
    QCOMPARE(wrapped->fullName, QString::fromUtf8("Bram\xc3\xbar, Polisher of Unlit Lanterns"));
    QCOMPARE(wrapped->level, std::optional<int64_t>{67});
    QCOMPARE(wrapped->about, QString("Beorning Beekeeper"));
    QCOMPARE(wrapped->seen, QString("Is playing from *.example."));
    QVERIFY(wrapped->text.isEmpty());

    const auto retired = parseWhois(
        linesOf({"Orla is a Teapot is a level one hundred Wood\xc3\xabn Cooper [Retired].",
                 "Last login 6 years, 13 months and 45 days ago from *.example."}));
    QVERIFY(retired.has_value());
    QCOMPARE(retired->title, QString("is a Teapot"));
    QCOMPARE(retired->level, std::optional<int64_t>{100});
    QCOMPARE(retired->about, QString::fromUtf8("Wood\xc3\xabn Cooper"));
    QVERIFY(retired->retired);
    QCOMPARE(retired->seen, QString("Last login 6 years, 13 months and 45 days ago from *.example."));
}

void TestWhoisLines::raceHeadTest()
{
    const auto ent = parseWhois(
        linesOf({"Selwe the Mossy is an Ent.", "Is disconnected from *.example."}));
    QVERIFY(ent.has_value());
    QCOMPARE(ent->title, QString("the Mossy"));
    QCOMPARE(ent->about, QString("Ent"));
    QVERIFY(!ent->level.has_value());
    QCOMPARE(ent->sex, QString{});
    QCOMPARE(ent->seen, QString("Is disconnected from *.example."));

    const auto role = parseWhois(
        linesOf({"Orla the Kettle is a Stone\xc3\xabn (Gardener) [Retired]."}));
    QVERIFY(role.has_value());
    QCOMPARE(role->title, QString("the Kettle"));
    QCOMPARE(role->about, QString::fromUtf8("Stone\xc3\xabn (Gardener)"));
    QVERIFY(role->retired);
    const auto active = parseWhois(linesOf({"Orla is an Ent (Gardener)."}));
    QVERIFY(active.has_value());
    QCOMPARE(active->about, QString("Ent (Gardener)"));
    QVERIFY(!active->retired);

    QVERIFY(!parseWhois(linesOf({"There is no player by that name."})).has_value());
    QVERIFY(!parseWhois(linesOf({"Selwe is a bit tired."})).has_value());
    QVERIFY(!parseWhois({}).has_value());
}

void TestWhoisLines::descriptionTest()
{
    const auto whois = parseWhois(linesOf({"Tolmir is a level nine Ent Whistler.",
                                           "Is playing.",
                                           "",
                                           "      Buttons and string",
                                           "  He is ninety years old.",
                                           "",
                                           "Is playing the bagpipes.  ",
                                           "",
                                           ""}));
    QVERIFY(whois.has_value());
    QCOMPARE(whois->text,
             linesOf({"      Buttons and string",
                      "  He is ninety years old.",
                      "",
                      "Is playing the bagpipes."}));
    QVERIFY(!whois->ageYears.has_value());
}

void TestWhoisLines::sheetTest()
{
    const auto whois = parseWhois(
        linesOf({"Tolmir is a male Beorning.",
                 "He last logged in 14 months and 41 days ago from",
                 "    lantern.example.",
                 "He is eleventy-two years, seventeen months, and forty days old.",
                 "This ranks him as Tolmir IX (level 43).",
                 "He is nineteen feet one and weighs twenty-two stone and three pounds.",
                 "Tolmir once lost a wheelbarrow in a fog so thick that nobody has seen it",
                 "since.",
                 "He is welcome in Dale and",
                 "Tharbad.",
                 "Tolmir walks the road alone; no fellowship eases their burden.",
                 "He will be able to get a full reroll on Mon Jan 1 01:02:03 2035 UTC.",
                 "He can get an age reset now."}));
    QVERIFY(whois.has_value());
    QCOMPARE(whois->sex, QString("male"));
    QCOMPARE(whois->about, QString("Beorning"));
    QCOMPARE(whois->seen,
             QString("He last logged in 14 months and 41 days ago from lantern.example."));
    QCOMPARE(whois->ageYears, std::optional<int64_t>{112});
    QCOMPARE(whois->ageMonths, std::optional<int64_t>{17});
    QCOMPARE(whois->ageDays, std::optional<int64_t>{40});
    QCOMPARE(whois->title, QString("IX"));
    QCOMPARE(whois->fullName, QString("Tolmir IX"));
    QCOMPARE(whois->level, std::optional<int64_t>{43});
    QCOMPARE(whois->height, QString("nineteen feet one"));
    QCOMPARE(whois->weight, QString("twenty-two stone and three pounds"));
    QCOMPARE(whois->fellowship,
             QString("Tolmir walks the road alone; no fellowship eases their burden."));
    QCOMPARE(whois->resets.size(), size_t{2});
    QCOMPARE(whois->resets.at(0).what, QString("full reroll"));
    QCOMPARE(whois->resets.at(0).when, QString("on Mon Jan 1 01:02:03 2035 UTC"));
    QCOMPARE(whois->resets.at(1).what, QString("age reset"));
    QCOMPARE(whois->resets.at(1).when, QString("now"));
    QCOMPARE(whois->text,
             linesOf({"Tolmir once lost a wheelbarrow in a fog so thick that nobody has seen it",
                      "since.",
                      "He is welcome in Dale and",
                      "Tharbad."}));

    const auto digits = parseWhois(linesOf({"Selwe is a female Ent.",
                                            "She is 777 years and 55 days old.",
                                            "She is thirty feet tall, and weighs forty stone."}));
    QVERIFY(digits.has_value());
    QCOMPARE(digits->ageYears, std::optional<int64_t>{777});
    QVERIFY(!digits->ageMonths.has_value());
    QCOMPARE(digits->ageDays, std::optional<int64_t>{55});
    QCOMPARE(digits->height, QString("thirty feet"));
    QCOMPARE(digits->weight, QString("forty stone"));
}

void TestWhoisLines::unknownLinesTest()
{
    const auto whois = parseWhois(linesOf({"Selwe is a female Ent.",
                                           "She is many acorns old.",
                                           "This ranks her as somebody else (level 8).",
                                           "A sentence nobody has seen yet"}));
    QVERIFY(whois.has_value());
    QCOMPARE(whois->text,
             linesOf({"She is many acorns old.",
                      "This ranks her as somebody else (level 8).",
                      "A sentence nobody has seen yet"}));
    QVERIFY(!whois->level.has_value());
}

void TestWhoisLines::pairingTest()
{
    using L = WhoisLineEnum;
    WhoisReader reader = readerAsking({"look", "whois selwe", "whois bramur"});
    QCOMPARE(reader.receiveLine("Tolmir is a level four Hobbit Turniper.", false), L::NONE);
    QCOMPARE(reader.receiveLine("Selwe leaves north.", false), L::NONE);
    QCOMPARE(reader.receiveLine("Selwe is a bit tired.", false), L::NONE);
    QVERIFY(!reader.receivePrompt().has_value());
    QCOMPARE(reader.receiveLine(QString::fromUtf8("/-\\|Bram\xc3\xbar is an Ent."), false),
             L::REPLY);
    QCOMPARE(reader.receiveLine("", false), L::REPLY);
    QCOMPARE(reader.receiveLine("You are hungry.", true), L::NONE);
    QCOMPARE(reader.receiveLine("Selwe is a friend.", false), L::REPLY);
    const auto first = reader.receivePrompt();
    QVERIFY(first.has_value());
    QCOMPARE(first->asked, QString("bramur"));
    QCOMPARE(first->name, QString::fromUtf8("Bram\xc3\xbar"));
    QCOMPARE(first->text, QStringList{"Selwe is a friend."});
    QVERIFY(first->complete);
    QCOMPARE(reader.receiveLine("Selwe is an Ent.", false), L::REPLY);
    reader.reset();
    QVERIFY(!reader.receivePrompt().has_value());

    WhoisReader unasked = readerAsking({});
    QCOMPARE(unasked.receiveLine("Selwe is an Ent.", false), L::NONE);
}

void TestWhoisLines::headTest()
{
    using L = WhoisLineEnum;
    WhoisReader reader = readerAsking({"whois selwe"});
    QCOMPARE(reader.receiveLine("Selwe the Mossy is a level sixty-seven", false), L::HEAD);
    QCOMPARE(reader.receiveLine("    Ent Beekeeper.", false), L::REPLY);
    QVERIFY(reader.receivePrompt().has_value());

    QCOMPARE(reader.receiveLine("Selwe wanders in, humming", false), L::HEAD);
    QCOMPARE(reader.receiveLine("a tune.", false), L::NONE);
    QVERIFY(!reader.receivePrompt().has_value());

    QCOMPARE(reader.receiveLine("Selwe wanders in, humming", false), L::HEAD);
    QCOMPARE(reader.receiveLine("Selwe is an Ent.", false), L::REPLY);
    QVERIFY(reader.receivePrompt().has_value());

    QCOMPARE(reader.receiveLine("Selwe the Mossy is a level sixty-seven", false), L::HEAD);
    QCOMPARE(reader.receiveLine("You are thirsty.", true), L::NONE);
    QVERIFY(!reader.receivePrompt().has_value());

    QCOMPARE(reader.receiveLine("Selwe the Mossy is a level sixty-seven", false), L::HEAD);
    QVERIFY(!reader.receivePrompt().has_value());
}

void TestWhoisLines::pagedTest()
{
    using L = WhoisLineEnum;
    WhoisReader reader = readerAsking({"whois selwe"});
    const auto claims = [&reader](const char *const line) {
        return reader.receiveLine(line, false) == L::REPLY;
    };
    QVERIFY(claims("Selwe is an Ent."));
    QVERIFY(claims("First page."));
    reader.receivePager(50);
    QVERIFY(reader.waiting());
    QCOMPARE(reader.receiveLine("You are hungry.", true), L::NONE);
    QVERIFY(reader.waiting());
    QVERIFY(claims("Second page."));
    const auto whole = reader.receivePrompt();
    QVERIFY(whole.has_value());
    QVERIFY(whole->complete);
    QCOMPARE(whole->text, linesOf({"First page.", "Second page."}));

    QVERIFY(claims("Selwe is an Ent."));
    reader.receivePager(50);
    const auto left = reader.receivePrompt();
    QVERIFY(left.has_value());
    QVERIFY(!left->complete);

    QVERIFY(claims("Selwe is an Ent."));
    QVERIFY(claims("First page."));
    reader.receivePager(50);
    QVERIFY(claims("Selwe is an Ent."));
    QVERIFY(claims("First page."));
    reader.receivePager(50);
    QVERIFY(claims("Second page."));
    const auto again = reader.receivePrompt();
    QVERIFY(again.has_value());
    QCOMPARE(again->text, linesOf({"First page.", "Second page."}));
    QVERIFY(again->complete);
}

QTEST_MAIN(TestWhoisLines)
