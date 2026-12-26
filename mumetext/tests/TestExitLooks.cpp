// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 The MMapper Authors

#include "FakeCommandList.h"
#include "TestExitLooks.h"

#include "mumetext/ExitLooks.h"

#include <QtTest/QtTest>

namespace {

using L = LineKindEnum;
using K = ExitLookKindEnum;

std::vector<ExitLook> exchange(ExitLookTracker &tracker,
                               FakeCommandList &commands,
                               const char *const command,
                               std::initializer_list<std::pair<const char *, L>> lines)
{
    if (command != nullptr) {
        tracker.receiveCommand(commands.add(QString::fromUtf8(command)));
    }
    for (const auto &[text, kind] : lines) {
        tracker.receiveLine(QString::fromUtf8(text), kind);
    }
    auto done = tracker.receivePrompt();
    if (!done.empty()) {
        commands.pop();
    }
    return done;
}

QStringList list(std::initializer_list<const char *> lines)
{
    QStringList result;
    for (const char *line : lines) {
        result.append(QString::fromUtf8(line));
    }
    return result;
}

} // namespace

QTEST_MAIN(TestExitLooks)

void TestExitLooks::directionTest()
{
    QCOMPARE(lookedDirection("l n"), QStringLiteral("north"));
    QCOMPARE(lookedDirection("L N"), QStringLiteral("north"));
    QCOMPARE(lookedDirection("look north"), QStringLiteral("north"));
    QCOMPARE(lookedDirection("look North"), QStringLiteral("north"));
    QCOMPARE(lookedDirection("lo e"), QStringLiteral("east"));
    QCOMPARE(lookedDirection("LOOK Down"), QStringLiteral("down"));
    QCOMPARE(lookedDirection("l u\n"), QStringLiteral("up"));
    QVERIFY(lookedDirection("look").isEmpty());
    QVERIFY(lookedDirection("look door").isEmpty());
    QVERIFY(lookedDirection("look in chest").isEmpty());
    QVERIFY(lookedDirection("examine north").isEmpty());
    QVERIFY(lookedDirection("north").isEmpty());
}

void TestExitLooks::answerKindsTest()
{
    ExitLookTracker tracker;
    FakeCommandList commands;
    commands.attach(tracker);
    tracker.receiveRoom(1101);

    auto done = exchange(tracker, commands, "l n", {{"The giant, thick wooden is open.", L::TEXT}});
    QCOMPARE(done.size(), size_t{1});
    QCOMPARE(done[0].room, std::optional<int64_t>{1101});
    QCOMPARE(done[0].dir, QStringLiteral("north"));
    QCOMPARE(done[0].command, QStringLiteral("l n"));
    QCOMPARE(done[0].kind, K::DOOR);
    QCOMPARE(done[0].door, QStringLiteral("giant, thick wooden"));
    QCOMPARE(done[0].doorState, QStringLiteral("open"));
    QVERIFY(!done[0].uncertain);

    done = exchange(tracker, commands, "l n", {{"The giant, strong pizdecdoor is closed.", L::TEXT}});
    QCOMPARE(done[0].kind, K::DOOR);
    QCOMPARE(done[0].doorState, QStringLiteral("closed"));

    done = exchange(tracker, commands, "l s", {{"A broken rockdoor.", L::TEXT}});
    QCOMPARE(done[0].kind, K::DOOR);
    QCOMPARE(done[0].door, QStringLiteral("rockdoor"));
    QCOMPARE(done[0].doorState, QStringLiteral("broken"));

    done = exchange(tracker,
                    commands,
                    "l w",
                    {{"A really ugly wall of thorns. It seems to be very harmful to touch.",
                      L::TEXT},
                     {"The thorns is open.", L::TEXT}});
    QCOMPARE(done[0].kind, K::DESCRIPTION);
    QCOMPARE(done[0].text,
             QStringLiteral("A really ugly wall of thorns. It seems to be very harmful to "
                            "touch.\nThe thorns is open."));
    QCOMPARE(done[0].door, QStringLiteral("thorns"));
    QCOMPARE(done[0].doorState, QStringLiteral("open"));

    done = exchange(tracker, commands, "look east", {{"You see nothing special there...", L::TEXT}});
    QCOMPARE(done[0].kind, K::NOTHING);
    QCOMPARE(done[0].dir, QStringLiteral("east"));

    done = exchange(tracker, commands, "l d", {{"It is pitch black...", L::TEXT}});
    QCOMPARE(done[0].kind, K::DARK);

    done = exchange(tracker, commands, "l u", {{"Arglebargle, glop-glyf!?!", L::TEXT}});
    QCOMPARE(done[0].kind, K::OTHER);
    QVERIFY(done[0].uncertain);
    QCOMPARE(done[0].reasons, list({"other"}));

    done = exchange(tracker, commands, "l n", {{"", L::TEXT}, {"A narrow path.", L::TEXT}, {"  ", L::TEXT}});
    QCOMPARE(done[0].lines, list({"A narrow path."}));
    QVERIFY(!tracker.waiting());
}

void TestExitLooks::asyncInsideTest()
{
    ExitLookTracker tracker;
    FakeCommandList commands;
    commands.attach(tracker);
    const auto done = exchange(tracker,
                               commands,
                               "l n",
                               {{"The giant, thick wooden is open.", L::TEXT},
                                {"*Stolb the Orc* [stolb] says 'yawn'", L::ASYNC}});
    QCOMPARE(done.size(), size_t{1});
    QCOMPARE(done[0].text, QStringLiteral("The giant, thick wooden is open."));
    QCOMPARE(done[0].dropped, list({"*Stolb the Orc* [stolb] says 'yawn'"}));
    QCOMPARE(done[0].raw,
             list({"The giant, thick wooden is open.", "*Stolb the Orc* [stolb] says 'yawn'"}));
    QVERIFY(!done[0].uncertain);
}

void TestExitLooks::asyncPromptTest()
{
    ExitLookTracker tracker;
    FakeCommandList commands;
    commands.attach(tracker);
    tracker.receiveCommand(commands.add("l n"));
    tracker.receiveCommand(commands.add("l e"));
    auto done = exchange(tracker, commands, nullptr, {{"Apollo narrates 'insane' in Orkish.", L::ASYNC}});
    QVERIFY(done.empty());
    done = exchange(tracker, commands, nullptr, {{"You see nothing special there...", L::TEXT}});
    QCOMPARE(done.size(), size_t{1});
    QCOMPARE(done[0].dir, QStringLiteral("north"));
    QCOMPARE(done[0].kind, K::NOTHING);
    QVERIFY(done[0].uncertain);
    QCOMPARE(done[0].reasons, list({"extra-prompt"}));
    QCOMPARE(done[0].raw,
             list({"Apollo narrates 'insane' in Orkish.", "You see nothing special there..."}));
    done = exchange(tracker, commands, nullptr, {{"A wide road leads east.", L::TEXT}});
    QCOMPARE(done.size(), size_t{1});
    QCOMPARE(done[0].dir, QStringLiteral("east"));
    QVERIFY(!done[0].uncertain);
}

void TestExitLooks::fightTest()
{
    ExitLookTracker tracker;
    FakeCommandList commands;
    commands.attach(tracker);
    auto done = exchange(tracker,
                         commands,
                         "l n",
                         {{"You evade *a Dreadful Orc*'s bash, causing him to fall flat on his face.",
                           L::COMBAT}});
    QVERIFY(done.empty());
    done = exchange(tracker, commands, nullptr, {{"The giant, strong wooden is closed.", L::TEXT}});
    QCOMPARE(done.size(), size_t{1});
    QCOMPARE(done[0].kind, K::DOOR);
    QVERIFY(done[0].uncertain);
    QVERIFY(done[0].reasons.contains(QStringLiteral("fight")));
    QVERIFY(done[0].reasons.contains(QStringLiteral("extra-prompt")));
    QCOMPARE(done[0].text, QStringLiteral("The giant, strong wooden is closed."));
}

void TestExitLooks::otherCommandsTest()
{
    ExitLookTracker tracker;
    FakeCommandList commands;
    commands.attach(tracker);
    tracker.receiveCommand(commands.add("say hi"));
    tracker.receiveCommand(commands.add("l w"));
    auto done = exchange(tracker, commands, nullptr, {{"You say 'hi'", L::ASYNC}});
    QVERIFY(done.empty());
    commands.pop();
    QVERIFY(tracker.waiting());
    done = exchange(tracker,
                    commands,
                    nullptr,
                    {{"A large patch of thorny brush grows west of here.", L::TEXT}});
    QCOMPARE(done.size(), size_t{1});
    QCOMPARE(done[0].dir, QStringLiteral("west"));
    QVERIFY(!done[0].uncertain);

    done = exchange(tracker, commands, "score", {{"You have 120/120 hit points.", L::TEXT}});
    QVERIFY(done.empty());
    commands.pop();
}

void TestExitLooks::severalLooksTest()
{
    ExitLookTracker tracker;
    FakeCommandList commands;
    commands.attach(tracker);
    tracker.receiveRoom(42);
    tracker.receiveCommand(commands.add("look north"));
    tracker.receiveCommand(commands.add("look east"));
    tracker.receiveCommand(commands.add("look down"));
    QVERIFY(tracker.waiting());
    auto a = exchange(tracker, commands, nullptr, {{"A narrow path winds up the hill.", L::TEXT}});
    auto b = exchange(tracker, commands, nullptr, {{"The gate is closed.", L::TEXT}});
    auto c = exchange(tracker, commands, nullptr, {{"You see nothing special there...", L::TEXT}});
    QCOMPARE(a.size() + b.size() + c.size(), size_t{3});
    QCOMPARE(a[0].dir, QStringLiteral("north"));
    QCOMPARE(b[0].dir, QStringLiteral("east"));
    QCOMPARE(b[0].door, QStringLiteral("gate"));
    QCOMPARE(c[0].dir, QStringLiteral("down"));
    QVERIFY(!tracker.waiting());
}

void TestExitLooks::movedTest()
{
    ExitLookTracker tracker;
    FakeCommandList commands;
    commands.attach(tracker);
    tracker.receiveRoom(1);
    tracker.receiveCommand(commands.add("l n"));
    tracker.receiveRoom(1);
    tracker.receiveRoom(2);
    const auto done = exchange(tracker, commands, nullptr, {{"A narrow path.", L::TEXT}});
    QCOMPARE(done[0].room, std::optional<int64_t>{1});
    QCOMPARE(done[0].reasons, list({"moved"}));
}

void TestExitLooks::roomDisplayTest()
{
    ExitLookTracker tracker;
    FakeCommandList commands;
    commands.attach(tracker);
    auto done = exchange(tracker,
                         commands,
                         "l n",
                         {{"The Prancing Pony", L::ROOM},
                          {"You are in the common room.", L::ROOM},
                          {"Exits: north, east.", L::ROOM}});
    QVERIFY(done.empty());
    done = exchange(tracker, commands, nullptr, {{"A narrow corridor.", L::TEXT}});
    QCOMPARE(done.size(), size_t{1});
    QCOMPARE(done[0].kind, K::DESCRIPTION);
    QVERIFY(done[0].reasons.contains(QStringLiteral("room-display")));
    QVERIFY(done[0].reasons.contains(QStringLiteral("extra-prompt")));
    QCOMPARE(done[0].dropped.size(), qsizetype{3});

    done = exchange(tracker, commands, "l e", {{"A wide road.", L::TEXT}, {"The Prancing Pony", L::ROOM}});
    QCOMPARE(done[0].text, QStringLiteral("A wide road."));
    QCOMPARE(done[0].reasons, list({"room-display"}));
}

void TestExitLooks::emptyAndLostTest()
{
    ExitLookTracker tracker;
    FakeCommandList commands;
    commands.attach(tracker);
    auto done = exchange(tracker, commands, "l n", {});
    QCOMPARE(done.size(), size_t{1});
    QCOMPARE(done[0].kind, K::EMPTY);
    QCOMPARE(done[0].reasons, list({"empty"}));

    tracker.receiveCommand(commands.add("l e"));
    for (int i = 0; i < 8; ++i) {
        QVERIFY(exchange(tracker, commands, nullptr, {{"Gandalf narrates 'hi'", L::ASYNC}}).empty());
    }
    QVERIFY(tracker.waiting());
    commands.pop();
    QVERIFY(exchange(tracker, commands, nullptr, {{"Gandalf narrates 'hi'", L::ASYNC}}).empty());
    QVERIFY(!tracker.waiting());

    QVERIFY(exchange(tracker, commands, nullptr, {{"The sun rises in the east.", L::ASYNC}}).empty());
    tracker.receiveCommand(commands.add("l w"));
    tracker.reset();
    QVERIFY(!tracker.waiting());
}
