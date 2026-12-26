// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 The MMapper Authors

#include "TestTrackLines.h"

#include "mumetext/TrackLines.h"

#include <QtTest/QtTest>

void TestTrackLines::bulletTest()
{
    {
        const auto entry = parseTrackBullet(
            QStringLiteral("   - a track of a hungry warg leading east done less than 1 hour ago"));
        QVERIFY(entry.has_value());
        QCOMPARE(entry->who, QStringLiteral("a hungry warg"));
        QCOMPARE(entry->enemy, false);
        QCOMPARE(entry->count, 1);
        QCOMPARE(entry->quality, QString{});
        QCOMPARE(entry->bloody, false);
        QCOMPARE(entry->dir, QStringLiteral("east"));
        QCOMPARE(entry->from, false);
        QCOMPARE(entry->age, QStringLiteral("less than 1 hour"));
    }
    {
        const auto entry = parseTrackBullet(QStringLiteral(
            "   - an apparent, bloody track of *an Orc* leading up done less than 2 hours ago"));
        QVERIFY(entry.has_value());
        QCOMPARE(entry->who, QStringLiteral("*an Orc*"));
        QCOMPARE(entry->enemy, true);
        QCOMPARE(entry->count, 1);
        QCOMPARE(entry->quality, QStringLiteral("apparent"));
        QCOMPARE(entry->bloody, true);
        QCOMPARE(entry->dir, QStringLiteral("up"));
        QCOMPARE(entry->from, false);
        QCOMPARE(entry->age, QStringLiteral("less than 2 hours"));
    }
    {
        const auto entry = parseTrackBullet(QStringLiteral(
            "   - two clear tracks of a Dwarf coming from the west done less than 3 hours ago"));
        QVERIFY(entry.has_value());
        QCOMPARE(entry->who, QStringLiteral("a Dwarf"));
        QCOMPARE(entry->enemy, false);
        QCOMPARE(entry->count, 2);
        QCOMPARE(entry->quality, QStringLiteral("clear"));
        QCOMPARE(entry->bloody, false);
        QCOMPARE(entry->dir, QStringLiteral("west"));
        QCOMPARE(entry->from, true);
        QCOMPARE(entry->age, QStringLiteral("less than 3 hours"));
    }
    {
        const auto entry = parseTrackBullet(QStringLiteral(
            "   - five plain, bloody tracks of *a Man* coming from above done less than 4 hours ago"));
        QVERIFY(entry.has_value());
        QCOMPARE(entry->who, QStringLiteral("*a Man*"));
        QCOMPARE(entry->enemy, true);
        QCOMPARE(entry->count, 5);
        QCOMPARE(entry->quality, QStringLiteral("plain"));
        QCOMPARE(entry->bloody, true);
        QCOMPARE(entry->dir, QStringLiteral("up"));
        QCOMPARE(entry->from, true);
        QCOMPARE(entry->age, QStringLiteral("less than 4 hours"));
    }
    {
        const auto entry = parseTrackBullet(QStringLiteral(
            "   - eight faint tracks of a mountain mule coming from below done less than 6 hours ago"));
        QVERIFY(entry.has_value());
        QCOMPARE(entry->who, QStringLiteral("a mountain mule"));
        QCOMPARE(entry->count, 8);
        QCOMPARE(entry->quality, QStringLiteral("faint"));
        QCOMPARE(entry->dir, QStringLiteral("down"));
        QCOMPARE(entry->from, true);
    }
    {
        const auto entry = parseTrackBullet(QStringLiteral(
            "   -  vague tracks of *an Orc* leading south done less than 5 hours ago"));
        QVERIFY(entry.has_value());
        QCOMPARE(entry->who, QStringLiteral("*an Orc*"));
        QCOMPARE(entry->enemy, true);
        QCOMPARE(entry->count, 0);
        QCOMPARE(entry->quality, QStringLiteral("vague"));
        QCOMPARE(entry->bloody, false);
        QCOMPARE(entry->dir, QStringLiteral("south"));
        QCOMPARE(entry->from, false);
        QCOMPARE(entry->age, QStringLiteral("less than 5 hours"));
    }
    {
        const auto entry = parseTrackBullet(QStringLiteral(
            "   - 12 clear tracks of a warhorse leading north done less than 1 hour ago"));
        QVERIFY(entry.has_value());
        QCOMPARE(entry->count, 12);
    }
    QVERIFY(!parseTrackBullet(QStringLiteral("   - a track of a Bear")).has_value());
    QVERIFY(!parseTrackBullet(QStringLiteral("   - track of a Bear leading north done less than 1 hour ago")).has_value());
}

void TestTrackLines::trailTest()
{
    {
        const auto ev = parseTrackTrail(QStringLiteral(
            "You see some tracks of a trained horse leading west, done less than 1 hour ago."));
        QVERIFY(ev.has_value());
        QCOMPARE(ev->kind, TrackKindEnum::TRAIL);
        QCOMPARE(ev->who, QStringLiteral("a trained horse"));
        QCOMPARE(ev->enemy, false);
        QCOMPARE(ev->quality, QString{});
        QCOMPARE(ev->bloody, false);
        QCOMPARE(ev->dir, QStringLiteral("west"));
        QCOMPARE(ev->from, false);
        QCOMPARE(ev->age, QStringLiteral("less than 1 hour"));
    }
    {
        const auto ev = parseTrackTrail(QStringLiteral(
            "You see some apparent, bloody tracks of *an Orc* coming from the east, done less than 2 hours ago."));
        QVERIFY(ev.has_value());
        QCOMPARE(ev->kind, TrackKindEnum::TRAIL);
        QCOMPARE(ev->who, QStringLiteral("*an Orc*"));
        QCOMPARE(ev->enemy, true);
        QCOMPARE(ev->quality, QStringLiteral("apparent"));
        QCOMPARE(ev->bloody, true);
        QCOMPARE(ev->dir, QStringLiteral("east"));
        QCOMPARE(ev->from, true);
        QCOMPARE(ev->age, QStringLiteral("less than 2 hours"));
    }
    {
        const auto ev = parseTrackTrail(QStringLiteral(
            "You see some faint track of a Half-Elf coming from below, done less than 3 hours ago."));
        QVERIFY(ev.has_value());
        QCOMPARE(ev->quality, QStringLiteral("faint"));
        QCOMPARE(ev->dir, QStringLiteral("down"));
        QCOMPARE(ev->from, true);
    }
    QVERIFY(!parseTrackTrail(QStringLiteral(
                                 "You see some tracks of *an Orc* leading west, done less than 1 hour"))
                 .has_value());
}

void TestTrackLines::followTest()
{
    const auto walked = parseTrackFollow(QStringLiteral("You follow the tracks east."));
    QVERIFY(walked.has_value());
    QCOMPARE(walked->kind, TrackKindEnum::FOLLOW);
    QCOMPARE(walked->dir, QStringLiteral("east"));
    QCOMPARE(walked->pursued, false);

    const auto pursued = parseTrackFollow(QStringLiteral("You FOLLOW the tracks north."));
    QVERIFY(pursued.has_value());
    QCOMPARE(pursued->kind, TrackKindEnum::FOLLOW);
    QCOMPARE(pursued->dir, QStringLiteral("north"));
    QCOMPARE(pursued->pursued, true);

    QVERIFY(!parseTrackFollow(QStringLiteral("You follow the tracks nowhere.")).has_value());
}

void TestTrackLines::endTest()
{
    const auto found = parseTrackEnd(QStringLiteral("Aha, you have found your victim!"));
    QVERIFY(found.has_value());
    QCOMPARE(found->kind, TrackKindEnum::END);
    QCOMPARE(found->why, QStringLiteral("found"));
    QCOMPARE(found->who, QString{});

    const auto hiding = parseTrackEnd(
        QStringLiteral("Aha, you have found *a Zaugurz Orc* hiding here!"));
    QVERIFY(hiding.has_value());
    QCOMPARE(hiding->kind, TrackKindEnum::END);
    QCOMPARE(hiding->why, QStringLiteral("found"));
    QCOMPARE(hiding->who, QStringLiteral("*a Zaugurz Orc*"));
    QCOMPARE(hiding->enemy, true);

    const auto lost = parseTrackEnd(QStringLiteral("Hmm... you have lost the track."));
    QVERIFY(lost.has_value());
    QCOMPARE(lost->why, QStringLiteral("lost"));

    const auto cannot = parseTrackEnd(
        QStringLiteral("You cannot track here and stop tracking your prey."));
    QVERIFY(cannot.has_value());
    QCOMPARE(cannot->why, QStringLiteral("cannot"));

    const auto stoppedVictim = parseTrackEnd(QStringLiteral("You stop tracking your victim."));
    QVERIFY(stoppedVictim.has_value());
    QCOMPARE(stoppedVictim->why, QStringLiteral("stopped"));

    const auto stopped = parseTrackEnd(QStringLiteral("You stop tracking."));
    QVERIFY(stopped.has_value());
    QCOMPARE(stopped->why, QStringLiteral("stopped"));

    const auto noTrail = parseTrackEnd(QStringLiteral("Which tracks?"));
    QVERIFY(noTrail.has_value());
    QCOMPARE(noTrail->why, QStringLiteral("no-trail"));

    QVERIFY(!parseTrackEnd(QStringLiteral("Aha, you found a coin.")).has_value());
}

void TestTrackLines::readerRoomScanTest()
{
    TrackReader reader;
    for (const char *stopLine : {"You stop searching.",
                                 "You stop searching, you don't seem to find anything else.",
                                 "You stop searching, you don't recognise any tracks."}) {
        QVERIFY(!reader
                     .receiveLine(QStringLiteral(
                         "You carefully examine the ground around you, looking for tracks..."))
                     .has_value());
        QVERIFY(!reader.receiveLine(QStringLiteral("You see:")).has_value());
        QVERIFY(!reader
                     .receiveLine(QStringLiteral(
                         "   - a track of a hungry warg leading east done less than 1 hour ago"))
                     .has_value());
        QVERIFY(!reader
                     .receiveLine(QStringLiteral(
                         "   -  vague tracks of *an Orc* coming from above done less than 2 hours ago"))
                     .has_value());
        const auto ev = reader.receiveLine(QString::fromLatin1(stopLine));
        QVERIFY(ev.has_value());
        QCOMPARE(ev->kind, TrackKindEnum::ROOM);
        QCOMPARE(ev->tracks.size(), size_t{2});
        QCOMPARE(ev->tracks[0].who, QStringLiteral("a hungry warg"));
        QCOMPARE(ev->tracks[1].who, QStringLiteral("*an Orc*"));
        QCOMPARE(ev->tracks[1].count, 0);
        QCOMPARE(ev->tracks[1].dir, QStringLiteral("up"));
        QCOMPARE(ev->tracks[1].from, true);
    }

    QVERIFY(!reader
                 .receiveLine(QStringLiteral(
                     "You carefully examine the ground around you, looking for tracks..."))
                 .has_value());
    const auto empty = reader.receiveLine(QStringLiteral("You stop searching."));
    QVERIFY(empty.has_value());
    QCOMPARE(empty->kind, TrackKindEnum::NONE);

    const auto fail = reader.receiveLine(
        QStringLiteral("You fail to find tracks on the stone floor."));
    QVERIFY(fail.has_value());
    QCOMPARE(fail->kind, TrackKindEnum::NONE);
}

void TestTrackLines::readerDelayedPromptAndRoomTest()
{
    TrackReader reader;
    QVERIFY(!reader
                 .receiveLine(QStringLiteral(
                     "You carefully examine the ground around you, looking for tracks..."))
                 .has_value());
    QVERIFY(!reader.receivePrompt().has_value());
    QVERIFY(!reader.receiveLine(QStringLiteral("/-\\|/-You see:")).has_value());
    QVERIFY(!reader
                 .receiveLine(QStringLiteral(
                     "   - two plain tracks of a Bear leading west done less than 1 hour ago"))
                 .has_value());
    const auto flushed = reader.receivePrompt();
    QVERIFY(flushed.has_value());
    QCOMPARE(flushed->kind, TrackKindEnum::ROOM);
    QCOMPARE(flushed->tracks.size(), size_t{1});

    QVERIFY(!reader
                 .receiveLine(QStringLiteral(
                     "You carefully examine the ground around you, looking for tracks..."))
                 .has_value());
    QVERIFY(!reader.receiveLine(QStringLiteral("You see:")).has_value());
    QVERIFY(!reader
                 .receiveLine(QStringLiteral(
                     "   - a track of a Bear leading west done less than 1 hour ago"))
                 .has_value());
    reader.receiveRoom();
    QVERIFY(!reader.receiveLine(QStringLiteral("You stop searching.")).has_value());
}

void TestTrackLines::readerWrappedLinesTest()
{
    TrackReader reader;
    QVERIFY(!reader
                 .receiveLine(QStringLiteral(
                     "You carefully examine the ground around you, looking for tracks..."))
                 .has_value());
    QVERIFY(!reader.receiveLine(QStringLiteral("You see:")).has_value());
    QVERIFY(!reader
                 .receiveLine(QStringLiteral(
                     "   - a clear track of a large earth troll leading north done less than 3 hours"))
                 .has_value());
    QVERIFY(!reader.receiveLine(QStringLiteral("     ago")).has_value());
    const auto room = reader.receiveLine(QStringLiteral("You stop searching."));
    QVERIFY(room.has_value());
    QCOMPARE(room->kind, TrackKindEnum::ROOM);
    QCOMPARE(room->tracks.size(), size_t{1});
    QCOMPARE(room->tracks[0].who, QStringLiteral("a large earth troll"));
    QCOMPARE(room->tracks[0].quality, QStringLiteral("clear"));
    QCOMPARE(room->tracks[0].age, QStringLiteral("less than 3 hours"));

    QVERIFY(!reader
                 .receiveLine(QStringLiteral(
                     "You see some tracks of *an Orc* coming from the south, done less than 1 hour"))
                 .has_value());
    const auto trail = reader.receiveLine(QStringLiteral("ago."));
    QVERIFY(trail.has_value());
    QCOMPARE(trail->kind, TrackKindEnum::TRAIL);
    QCOMPARE(trail->who, QStringLiteral("*an Orc*"));
    QCOMPARE(trail->enemy, true);
    QCOMPARE(trail->dir, QStringLiteral("south"));
    QCOMPARE(trail->from, true);
    QCOMPARE(trail->age, QStringLiteral("less than 1 hour"));
}

void TestTrackLines::readerIgnoredLinesTest()
{
    TrackReader reader;
    QVERIFY(!reader
                 .receiveLine(QStringLiteral(
                     "Kelsier carefully examines the ground around him, looking for tracks..."))
                 .has_value());
    QVERIFY(!reader
                 .receiveLine(
                     QStringLiteral("An experienced orkish scout is looking for tracks..."))
                 .has_value());
    QVERIFY(!reader.receiveLine(QStringLiteral("You see:")).has_value());
    QVERIFY(!reader
                 .receiveLine(
                     QStringLiteral("   - a track of *an Orc* leading east done less than 1 hour ago"))
                 .has_value());
    QVERIFY(!reader.receiveLine(QStringLiteral("You stop searching.")).has_value());
}

void TestTrackLines::readerCapAndResetTest()
{
    TrackReader reader;
    QVERIFY(!reader
                 .receiveLine(QStringLiteral(
                     "You carefully examine the ground around you, looking for tracks..."))
                 .has_value());
    QVERIFY(!reader.receiveLine(QStringLiteral("You see:")).has_value());
    for (int i = 0; i < 140; ++i) {
        QVERIFY(!reader
                     .receiveLine(QStringLiteral(
                         "   - a track of a Bear leading north done less than 1 hour ago"))
                     .has_value());
    }
    const auto capped = reader.receiveLine(QStringLiteral("You stop searching."));
    QVERIFY(capped.has_value());
    QCOMPARE(capped->kind, TrackKindEnum::ROOM);
    QCOMPARE(capped->tracks.size(), size_t{128});

    const auto resets = reader.resetsOn();
    QVERIFY(resets.has(ResetReason::DISCONNECTED));
    QVERIFY(resets.has(ResetReason::CONNECTED));
    QVERIFY(resets.has(ResetReason::LEFT_GAME));
    QVERIFY(resets.has(ResetReason::ENTERED_GAME));
    QVERIFY(resets.has(ResetReason::XML_LOST));
    QVERIFY(!reader
                 .receiveLine(QStringLiteral(
                     "You carefully examine the ground around you, looking for tracks..."))
                 .has_value());
    reader.reset();
    QVERIFY(!reader.receiveLine(QStringLiteral("You stop searching.")).has_value());
}

QTEST_MAIN(TestTrackLines)
