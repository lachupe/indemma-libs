// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 The MMapper Authors

#include "TestRoomEvents.h"

#include "mumetext/LineTags.h"
#include "mumetext/RoomContents.h"
#include "mumetext/RoomEvents.h"
#include "mumetext/WatchRoom.h"
#include "mumetext/XmlElement.h"

#include <tuple>

#include <QtTest/QtTest>

namespace {

NODISCARD RoomEvent parsed(const char *const line)
{
    const std::optional<RoomEvent> event = parseRoomEventLine(QString::fromUtf8(line));
    if (!event.has_value()) {
        QTest::qFail(line, __FILE__, __LINE__);
        return RoomEvent{};
    }
    return *event;
}

using K = RoomEventKindEnum;
using P = RoomEventPhaseEnum;
using Case = std::tuple<const char *, K, P, const char *, const char *, const char *>;

void check(const Case &c)
{
    const auto &[line, kind, phase, actor, target, detail] = c;
    const RoomEvent e = parsed(line);
    QCOMPARE(e.kind, kind);
    QCOMPARE(e.phase, phase);
    QCOMPARE(e.actor, QString::fromUtf8(actor));
    QCOMPARE(e.target, QString::fromUtf8(target));
    QCOMPARE(e.detail, QString::fromUtf8(detail));
}

} // namespace

void TestRoomEvents::travelTest()
{
    for (const Case &c : {
             Case{"A shimmering portal appears, giving hints about the other side of it.",
                  K::TRAVEL,
                  P::PORTAL_OPEN,
                  "",
                  "",
                  ""},
             Case{"A shimmering wall of colours has appeared floating above the ground, giving "
                  "only hints to the other side of it.",
                  K::TRAVEL,
                  P::PORTAL_OPEN,
                  "",
                  "",
                  ""},
             Case{"There is a portal up, leading to 'tzadyeomoo'.",
                  K::TRAVEL,
                  P::PORTAL,
                  "",
                  "tzadyeomoo",
                  "up"},
             Case{"There is a portal here, leading to 'tzadyeomoo'.",
                  K::TRAVEL,
                  P::PORTAL,
                  "",
                  "tzadyeomoo",
                  ""},
             Case{"There is a portal here.", K::TRAVEL, P::PORTAL, "", "", ""},
             Case{"You sense a portal leading here.", K::TRAVEL, P::PORTAL_SENSE, "", "", ""},
             Case{"You sense a portal leading here from 'borqueya'.",
                  K::TRAVEL,
                  P::PORTAL_SENSE,
                  "",
                  "borqueya",
                  ""},
             Case{"Indomie (In) slowly fades out of existence.",
                  K::TRAVEL,
                  P::DEPART,
                  "Indomie",
                  "",
                  "fade"},
             Case{"*a Man* slowly fades into existence.", K::TRAVEL, P::ARRIVE, "*a Man*", "", "fade"},
             Case{"A young rat suddenly appears.", K::TRAVEL, P::ARRIVE, "A young rat", "", "sudden"},
             Case{"Zmej suddenly disappears.", K::TRAVEL, P::DEPART, "Zmej", "", "sudden"},
             Case{"Scrappy has summoned you!", K::TRAVEL, P::SUMMONED, "Scrappy", "you", ""},
             Case{"Scrappy has transferred you!", K::TRAVEL, P::TRANSFERRED, "Scrappy", "you", ""},
             Case{"Scrappy has transferred you.", K::TRAVEL, P::TRANSFERRED, "Scrappy", "you", ""},
             Case{"Your vision is troubled and you feel disoriented.",
                  K::TRAVEL,
                  P::RECALLED,
                  "",
                  "",
                  ""},
         }) {
        check(c);
    }
}

void TestRoomEvents::mushroomBeforeArrivalTest()
{
    check(
        Case{"A magic mushroom suddenly appears.", K::CREATE, P::MUSHROOM, "", "", "magic mushroom"});
    check(Case{"Malantur (mal) magically creates a mushroom.",
               K::CREATE,
               P::MUSHROOM,
               "Malantur",
               "",
               "magic mushroom"});
    check(Case{"A young rat suddenly appears.", K::TRAVEL, P::ARRIVE, "A young rat", "", "sudden"});
}

void TestRoomEvents::stealthTest()
{
    for (const Case &c : {
             Case{"*an Elf* leaves west sneaking.", K::STEALTH, P::SNEAK_MOVE, "*an Elf*", "", "west"},
             Case{"Tsar has arrived from the north sneaking.",
                  K::STEALTH,
                  P::SNEAK_ARRIVE,
                  "Tsar",
                  "",
                  "north"},
             Case{"Tsar has arrived from below sneaking.",
                  K::STEALTH,
                  P::SNEAK_ARRIVE,
                  "Tsar",
                  "",
                  "down"},
             Case{"*a Hobbit* leaves his hiding place.",
                  K::STEALTH,
                  P::HIDE_LEAVE,
                  "*a Hobbit*",
                  "",
                  ""},
             Case{"You leave your hiding place.", K::STEALTH, P::HIDE_LEAVE, "you", "", ""},
         }) {
        check(c);
    }
}

void TestRoomEvents::icyRingTest()
{
    check(
        Case{"Your icy ring feels thinner than before.", K::WARD, P::THINNER, "you", "", "icy ring"});
    check(Case{"*Zubr the Dwarf*'s icy ring shatters.",
               K::WARD,
               P::SHATTER,
               "*Zubr the Dwarf*",
               "",
               "icy ring"});
    check(Case{"Fesser (ff)'s icy ring shatters.", K::WARD, P::SHATTER, "Fesser", "", "icy ring"});
    check(Case{"Your icy ring shatters.", K::WARD, P::SHATTER, "you", "", "icy ring"});
}

void TestRoomEvents::notRoomEventTest()
{
    for (const char *const line :
         {"Zmej suddenly falls twisting to the ground and, while falling, suddenly disappears.",
          "*an Elf* leaves west.",
          "You put an icy ring on your left finger.",
          "A magic mushroom lies here.",
          "Lixz eats a magic mushroom."}) {
        QVERIFY2(!parseRoomEventLine(QString::fromUtf8(line)).has_value(), line);
    }
}

void TestRoomEvents::mushroomJoinsContentsTest()
{
    RoomContentsTracker tracker;
    XmlElement prompt;
    prompt.tag = XmlTagEnum::PROMPT;
    QVERIFY(!tracker.receive(prompt, QString{}, QString{}).has_value());
    tracker.receiveRoomEvent(parsed("A young rat suddenly appears."));
    QVERIFY(!tracker.receive(prompt, QString{}, QString{}).has_value());
    tracker.receiveRoomEvent(parsed("A magic mushroom suddenly appears."));
    const auto contents = tracker.receive(prompt, QString{}, QString{});
    QVERIFY(contents.has_value());
    QVERIFY(!contents->entered);
    QCOMPARE(contents->objects.size(), size_t{1});
    QCOMPARE(contents->objects.front().line, QString("A magic mushroom lies here."));
    QCOMPARE(contents->objects.front().keyword, QString("mushroom"));
}

void TestRoomEvents::watchRoomTest()
{
    WatchRoomLines watch;
    QVERIFY(!watch.receiveLine("[onsmiuxlha] A tower-guard opens the metaldoor.").has_value());

    watch.receiveCommand(SentCommand{"cast 'watch room' onsmiuxlha"});
    QVERIFY(watch.watching());
    const auto remote = watch.receiveLine("[onsmiuxlha] A tower-guard opens the metaldoor.");
    QVERIFY(remote.has_value());
    QCOMPARE(remote->label, QString("onsmiuxlha"));
    QCOMPARE(remote->text, QString("A tower-guard opens the metaldoor."));
    QVERIFY(!watch.receiveLine("A tower-guard opens the metaldoor.").has_value());
    QVERIFY(!watch.receiveLine("[North] You see a road.").has_value());

    watch.receiveCommand(SentCommand{"c 'wat' borqueya hilltop"});
    QVERIFY(watch.receiveLine("[hilltop] *an Elf* leaves west.").has_value());
    QVERIFY(!watch.receiveLine("[borqueya] *an Elf* leaves west.").has_value());

    const LineFacts facts = remoteLineFacts(*remote,
                                            "[onsmiuxlha] A tower-guard opens the metaldoor.");
    QVERIFY(facts.tags.contains(LineTagEnum::WATCH));
    QCOMPARE(facts.watch, QString("onsmiuxlha"));
    QCOMPARE(facts.plain, QString("A tower-guard opens the metaldoor."));
}

void TestRoomEvents::watchRoomEndTest()
{
    WatchRoomLines watch;
    QVERIFY(!watch.receiveLine("You feel aware of this place.").has_value());
    QVERIFY(watch.receiveLine("[xanscasoebb] *an Elf* leaves west.").has_value());
    QVERIFY(!watch.receiveLine("[xanscasoebb] Your awareness decreases.").has_value());
    QVERIFY(!watch.watching());
    QVERIFY(!watch.receiveLine("[xanscasoebb] *an Elf* leaves west.").has_value());
}

void TestRoomEvents::watchRoomEndAnyCaseTest()
{
    WatchRoomLines watch;
    watch.receiveCommand(SentCommand{"cast 'watch room' OnsMiuxlha"});
    QVERIFY(watch.receiveLine("[onsmiuxlha] *an Elf* leaves west.").has_value());
    QVERIFY(!watch.receiveLine("[onsmiuxlha] Your awareness decreases.").has_value());
    QVERIFY(!watch.watching());
}

QTEST_MAIN(TestRoomEvents)
