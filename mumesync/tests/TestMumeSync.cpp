// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 The MMapper Authors

// mumesync's tests (FEAT.414): plain C++, no Qt, a small in-memory map per case, and generated
// walks with MUME's ids stripped. The rule they guard: a room published as confirmed or tracked
// is the true room; a guess may be wrong and says so.

#include "PackMap.h"
#include "mumesync/Sync.h"

#include <cstdio>
#include <random>
#include <string>

using namespace mumesync;

namespace {

int g_failed = 0;
int g_checks = 0;

void check(const bool ok, const char *what)
{
    ++g_checks;
    if (!ok) {
        ++g_failed;
        std::printf("FAIL: %s\n", what);
    }
}

size_t ix(const Dir d)
{
    return static_cast<size_t>(d);
}

RoomIndex addRoom(VectorMap &map,
                  std::string name,
                  std::string terrain,
                  std::optional<ServerId> id,
                  std::string description = {})
{
    MapRoom room;
    room.name = std::move(name);
    room.terrain = std::move(terrain);
    room.serverId = id;
    room.description = std::move(description);
    map.rooms.push_back(std::move(room));
    return static_cast<RoomIndex>(map.rooms.size() - 1);
}

void link(VectorMap &map, const RoomIndex a, const Dir d, const RoomIndex b, const bool both = true)
{
    ExitInfo &e = map.rooms[a].exits[ix(d)];
    e.exists = true;
    e.to.push_back(b);
    if (both) {
        ExitInfo &back = map.rooms[b].exits[ix(opposite(d))];
        back.exists = true;
        back.to.push_back(a);
    }
}

/// What MUME shows of `room` in daylight: everything, with its id.
Observation lit(const VectorMap &map, const RoomIndex room, const Move move)
{
    const MapRoom &r = map.rooms[room];
    Observation o;
    o.serverId = r.serverId;
    o.name = r.name;
    o.description = r.description;
    o.terrain = r.terrain;
    o.exitsKnown = true;
    for (const Dir d : ALL_DIRS) {
        const ExitInfo &e = r.exits[ix(d)];
        o.exits[ix(d)].shown = (e.exists || !e.to.empty()) && !e.hidden;
    }
    o.move = move;
    return o;
}

/// What MUME shows in the dark: the pitch black line and the terrain, no id, no exits.
Observation dark(const VectorMap &map, const RoomIndex room, const Move move)
{
    Observation o;
    o.name = "It is pitch black...";
    o.terrain = map.rooms[room].terrain;
    o.canSee = false;
    o.move = move;
    return o;
}

Observation dim(const VectorMap &map, const RoomIndex room, const Move move)
{
    Observation o = lit(map, room, move);
    o.serverId.reset();
    o.description.reset();
    return o;
}

void testDimWalk()
{
    VectorMap map;
    const RoomIndex a = addRoom(map, "Square", "city", 1, "A wide square.");
    const RoomIndex b = addRoom(map, "Road", "city", 2, "A road.");
    const RoomIndex c = addRoom(map, "Gate", "city", 3, "A gate.");
    link(map, a, Dir::North, b);
    link(map, b, Dir::North, c);
    link(map, c, Dir::East, a, false);
    Sync sync{map};
    check(sync.onRoom(lit(map, a, Move::None)).how == How::Confirmed, "dim walk: start confirmed");
    check(sync.onRoom(dim(map, b, Move::North)).how == How::Tracked, "dim step with a mapped id: tracked");
    check(sync.result().room == b, "dim step: the right room");
    check(sync.onRoom(dim(map, c, Move::North)).room == c, "second dim step");
    check(sync.result().stepsSinceConfirmed == 2, "dim steps counted");
    check(sync.onRoom(lit(map, c, Move::None)).how == How::Confirmed, "a lit room confirms again");
}

void testDimEvidenceFilters()
{
    VectorMap map;
    const RoomIndex a = addRoom(map, "Square", "city", 1, "A wide square.");
    const RoomIndex b = addRoom(map, "Road", "city", 2, "A road.");
    link(map, a, Dir::North, b);
    Sync sync{map};
    sync.onRoom(lit(map, a, Move::None));
    Observation otherName = dim(map, b, Move::North);
    otherName.name = "Orchard";
    check(sync.onRoom(otherName).how == How::Searching, "dim: a different name filters");
    sync.onRoom(lit(map, a, Move::None));
    Observation extraExit = dim(map, b, Move::North);
    extraExit.exits[ix(Dir::West)].shown = true;
    check(sync.onRoom(extraExit).how == How::Guess && sync.result().room == b,
          "dim: an exit the map lacks makes the followed room a guess");
    check(sync.onRoom(dark(map, b, Move::None)).how == How::Guess, "the dark takes no doubt away");
    check(sync.onRoom(dim(map, b, Move::None)).how == How::Tracked, "a room that agrees does");
}

void testFullDisplayWithoutIdDoubtsNumbered()
{
    VectorMap map;
    const RoomIndex a = addRoom(map, "Square", "city", 1, "A wide square.");
    const RoomIndex b = addRoom(map, "Road", "city", 2, "A road.");
    link(map, a, Dir::North, b);
    Sync sync{map};
    sync.onRoom(lit(map, a, Move::None));
    Observation full = lit(map, b, Move::North);
    full.serverId.reset();
    check(sync.onRoom(full).how == How::Guess && sync.result().room == b,
          "followed, a full display without an id: a guess");
    sync.reset();
    check(sync.onRoom(full).how == How::Searching, "searched, it is not a numbered room");
}

void testTerrainNeverTakesAFewOut()
{
    VectorMap map;
    const RoomIndex a = addRoom(map, "Road", "road", 1);
    const RoomIndex b = addRoom(map, "Narrow Path", "road", 2);
    link(map, a, Dir::East, b);
    Sync sync{map};
    sync.onRoom(lit(map, a, Move::None));
    Observation field = dim(map, b, Move::East);
    field.terrain = "field";
    check(sync.onRoom(field).how == How::Tracked && sync.result().room == b,
          "a followed room of another terrain: tracked");
    sync.reset();
    check(sync.onRoom(field).room == b, "a searched room of another terrain: found");
}

void testTerrainNarrowsTooMany()
{
    VectorMap map;
    for (int i = 0; i < 60; ++i) {
        addRoom(map, "Forest", "forest", std::nullopt);
    }
    const RoomIndex wet = addRoom(map, "Forest", "shallow", std::nullopt);
    Sync sync{map};
    Observation seen;
    seen.name = "Forest";
    seen.terrain = "shallow";
    seen.move = Move::Unknown;
    check(sync.onRoom(seen).how == How::Tracked && sync.result().room == wet,
          "61 alike: the terrain leaves one");
    seen.terrain = "hills";
    check(sync.onRoom(seen).how == How::Searching, "a terrain none has leaves too many");
}

void testIdTheMapLacks()
{
    VectorMap map;
    const RoomIndex a = addRoom(map, "Gate", "city", 1, "A gate.");
    const RoomIndex hall = addRoom(map, "Hall", "inside", std::nullopt, "A long hall.");
    const RoomIndex shop = addRoom(map, "Shop", "inside", 3, "A small shop.");
    link(map, a, Dir::North, hall);
    link(map, hall, Dir::North, shop);
    Sync sync{map};
    sync.onRoom(lit(map, a, Move::None));
    Observation seen = lit(map, hall, Move::North);
    seen.serverId = 900;
    check(sync.onRoom(seen).how == How::Tracked && sync.result().room == hall,
          "a new id in a room without a number: tracked");
    Observation other = lit(map, shop, Move::North);
    other.serverId = 901;
    check(sync.onRoom(other).how == How::Searching, "never a room with another number");
    seen.move = Move::Unknown;
    check(sync.onRoom(seen).room == hall, "found by its description too");
    sync.onRoom(lit(map, a, Move::None));
    seen.move = Move::North;
    seen.name = "Cellar";
    check(sync.onRoom(seen).how == How::Searching, "another name: not that room");
}

void testExitIdsFindTheRoom()
{
    VectorMap map;
    const RoomIndex a = addRoom(map, "Road", "road", 1);
    const RoomIndex b = addRoom(map, "Road", "road", 2);
    const RoomIndex c = addRoom(map, "Road", "road", 3);
    link(map, a, Dir::East, b);
    link(map, b, Dir::East, c);
    addRoom(map, "Road", "road", 4);
    Sync sync{map};
    Observation seen = dim(map, b, Move::Unknown);
    seen.name = "A Name MUME Changed";
    seen.exits[ix(Dir::West)].to = 1;
    check(sync.onRoom(seen).how == How::Searching, "a contradicted name is not searched past");
    seen.name.reset();
    check(sync.onRoom(seen).how == How::Tracked && sync.result().room == b,
          "the id behind an exit finds the room without a name");
}

void testDoubtInAMaze()
{
    VectorMap map;
    const RoomIndex a = addRoom(map, "Square", "city", 1);
    const RoomIndex m1 = addRoom(map, "Maze", "forest", 2);
    const RoomIndex m2 = addRoom(map, "Maze", "forest", 3);
    const RoomIndex end = addRoom(map, "Glade", "forest", 4);
    link(map, a, Dir::North, m1, false);
    link(map, m1, Dir::East, m2, false);
    link(map, m2, Dir::East, end, false);
    const RoomIndex t1 = addRoom(map, "Maze", "forest", 5);
    const RoomIndex t2 = addRoom(map, "Maze", "forest", 6);
    const RoomIndex other = addRoom(map, "Maze", "forest", 7);
    for (const RoomIndex t : {t1, other}) {
        link(map, t, Dir::East, t2, false);
        map.rooms[t].exits[ix(Dir::Up)].exists = true;
    }
    Sync sync{map};
    sync.onRoom(lit(map, a, Move::None));
    const Result &r = sync.onRoom(dim(map, t1, Move::North));
    check(r.how == How::Guess && r.room == m1 && r.candidates.size() == 3,
          "led elsewhere than mapped: a guess that keeps the rooms that fit");
    check(sync.onRoom(dim(map, m2, Move::East)).how == How::Guess, "the same name again settles nothing");
    check(sync.onRoom(dim(map, end, Move::East)).how == How::Tracked && sync.result().room == end,
          "another name does");
}

void testNewIdFarOff()
{
    VectorMap map;
    const RoomIndex a = addRoom(map, "Gate", "city", 1, "A gate.");
    const RoomIndex bare = addRoom(map, "Tunnel", "cavern", std::nullopt);
    const RoomIndex told = addRoom(map, "Shaft", "cavern", std::nullopt, "A deep shaft.");
    Sync sync{map};
    sync.onRoom(lit(map, a, Move::None));
    Observation seen = lit(map, bare, Move::North);
    seen.serverId = 900;
    seen.description = "A new tunnel.";
    check(sync.onRoom(seen).how == How::Searching, "a new id far off: the name alone is not enough");
    seen = lit(map, told, Move::North);
    seen.serverId = 901;
    check(sync.onRoom(seen).how == How::Guess && sync.result().room == told,
          "with its description: a guess");
}

void testChangedDescription()
{
    VectorMap map;
    const RoomIndex a = addRoom(map, "Gate", "city", 1, "A gate.");
    const RoomIndex hall = addRoom(map, "Hall", "inside", std::nullopt, "A long hall with pillars.");
    link(map, a, Dir::North, hall);
    Sync sync{map};
    sync.onRoom(lit(map, a, Move::None));
    Observation seen = lit(map, hall, Move::North);
    seen.description = "Rubble fills what was once a feasting place.";
    check(sync.onRoom(seen).how == How::Guess && sync.result().room == hall,
          "followed into a room MUME described anew: a guess");
}

void testServerId()
{
    VectorMap map;
    const RoomIndex a = addRoom(map, "A Road", "road", 100);
    Sync sync{map};
    check(sync.onRoom(lit(map, a, Move::None)).how == How::Confirmed, "an id confirms");
    check(sync.result().room == a, "the id's room");
    Observation unknown = lit(map, a, Move::Unknown);
    unknown.serverId = 999;
    check(sync.onRoom(unknown).how == How::Searching, "an id the map lacks: searching, no guess");
    check(sync.result().room == NO_ROOM, "and no room");
}

void testNumberTheMapLacks()
{
    const char *words = "A dimly lit cave of hard grey stone, a coat of arms above the hearth.";
    const auto numbered = [](Observation o, const ServerId id) {
        o.serverId = id;
        return o;
    };
    VectorMap map;
    const RoomIndex tunnel = addRoom(map, "An Excavation", "city", 1, "Coarse walls.");
    const RoomIndex home = addRoom(map, "Home of the Grey", "indoors", std::nullopt, words);
    link(map, tunnel, Dir::North, home);
    Sync sync{map};
    sync.onRoom(lit(map, tunnel, Move::None));
    const Observation entered = numbered(lit(map, home, Move::North), 999);
    check(sync.onRoom(entered).how == How::Tracked && sync.result().room == home,
          "a number the map lacks: the room without a number that fits is tracked");
    check(sync.onRoom(numbered(lit(map, home, Move::None), 999)).room == home, "a look keeps it");
    check(sync.onRoom(lit(map, tunnel, Move::South)).how == How::Confirmed, "the way back confirms");
    check(sync.onRoom(entered).room == home, "and in again");
    sync.reset();
    check(sync.onRoom(numbered(lit(map, home, Move::Unknown), 999)).room == home,
          "a login or teleport there finds it by its words");

    sync.onRoom(lit(map, tunnel, Move::None));
    Observation otherWords = entered;
    otherWords.description = "A wide green meadow under an open sky, far from any mountain.";
    check(sync.onRoom(otherWords).how == How::Searching && sync.result().room == NO_ROOM,
          "other words: searching, never the room near by");
    sync.onRoom(lit(map, tunnel, Move::None));
    Observation noWords = entered;
    noWords.description.reset();
    check(sync.onRoom(noWords).how == How::Searching, "a name alone does not place a number the map lacks");

    VectorMap bare = map;
    bare.rooms[home].description.clear();
    Sync bareSync{bare};
    bareSync.onRoom(lit(bare, tunnel, Move::None));
    check(bareSync.onRoom(entered).how == How::Searching, "nor does a mapped room without words");

    VectorMap taken = map;
    taken.rooms[home].serverId = 5;
    Sync takenSync{taken};
    takenSync.onRoom(lit(taken, tunnel, Move::None));
    check(takenSync.onRoom(entered).how == How::Searching, "a room with another number is not it");

    VectorMap twins = map;
    const RoomIndex twin = addRoom(twins, "Home of the Grey", "indoors", std::nullopt, words);
    const RoomIndex landing = addRoom(twins, "A Landing", "city", 2, "Smooth walls.");
    link(twins, landing, Dir::North, twin);
    Sync twinSync{twins};
    twinSync.onRoom(lit(twins, landing, Move::None));
    check(twinSync.onRoom(entered).how == How::Tracked && twinSync.result().room == twin,
          "of two alike, the one the step leads to");
    twinSync.reset();
    check(twinSync.onRoom(numbered(lit(twins, home, Move::Unknown), 999)).how == How::Guess,
          "of two alike with no step to tell them: a guess, said so");
}

void testNewNumberAndOtherTerrain()
{
    const char *words = "A dimly lit cave of hard grey stone.";
    VectorMap map;
    const RoomIndex fork = addRoom(map, "Fork", "road", 1, "The road forks.");
    const RoomIndex bare = addRoom(map, "Cave", "cavern", std::nullopt);
    const RoomIndex told = addRoom(map, "Cave", "cavern", std::nullopt, words);
    link(map, fork, Dir::North, bare, false);
    link(map, fork, Dir::North, told, false);
    Observation seen = lit(map, told, Move::North);
    seen.serverId = 900;
    seen.terrain = "indoors";
    Sync sync{map};
    sync.onRoom(lit(map, fork, Move::None));
    check(sync.onRoom(seen).how == How::Tracked && sync.result().room == told,
          "a new id and another terrain: the room the step leads to whose words agree");
    sync.reset();
    seen.move = Move::Unknown;
    check(sync.onRoom(seen).how == How::Tracked && sync.result().room == told,
          "the same with no step: its words place it");
    sync.reset();
    seen.move = Move::None;
    check(sync.onRoom(seen).how == How::Tracked && sync.result().room == told, "and at a login");
}

void testALookDoesNotSettleAFarRoom()
{
    VectorMap map;
    const RoomIndex a = addRoom(map, "Gate", "city", 1, "A gate.");
    const RoomIndex far = addRoom(map, "Shaft", "cavern", std::nullopt, "A deep shaft.");
    const RoomIndex below = addRoom(map, "Pit", "cavern", std::nullopt, "A pit.");
    link(map, far, Dir::Down, below);
    Sync sync{map};
    sync.onRoom(lit(map, a, Move::None));
    Observation seen = lit(map, far, Move::North);
    seen.serverId = 900;
    check(sync.onRoom(seen).how == How::Guess && sync.result().room == far, "found against the step: a guess");
    seen.move = Move::None;
    check(sync.onRoom(seen).how == How::Guess, "the same words again settle nothing");
    check(sync.onRoom(dim(map, far, Move::None)).how == How::Guess, "nor does its name alone");
    sync.onRoom(lit(map, a, Move::None));
    Observation brief = seen;
    brief.move = Move::North;
    brief.description.reset();
    check(sync.onRoom(brief).how == How::Searching, "a step without words finds nothing");
    check(sync.onRoom(seen).how == How::Guess, "and the look that shows them is still against the step");
    Observation next = lit(map, below, Move::Down);
    next.serverId = 901;
    check(sync.onRoom(next).how == How::Tracked && sync.result().room == below,
          "a step that leads where the map says does");
}

void testDoubtEndsForEveryRoomOrNone()
{
    for (const bool swapped : {false, true}) {
        VectorMap map;
        const RoomIndex a = addRoom(map, "Square", "city", 1);
        const RoomIndex p = addRoom(map, "Hall", "cavern", 2);
        const RoomIndex q = addRoom(map, "Hall", "cavern", 3);
        link(map, a, Dir::North, swapped ? q : p, false);
        link(map, a, Dir::North, swapped ? p : q, false);
        const RoomIndex x = addRoom(map, "Hall", "cavern", 4);
        const RoomIndex y = addRoom(map, "Hall", "cavern", 5);
        link(map, p, Dir::East, x, false);
        link(map, q, Dir::East, y, false);
        link(map, x, Dir::South, addRoom(map, "Yard", "city", 50), false);
        link(map, y, Dir::South, addRoom(map, "Yard", "city", std::nullopt), false);
        const RoomIndex end = addRoom(map, "Pit", "cavern", 6);
        link(map, y, Dir::North, end, false);
        map.rooms[y].exits[ix(Dir::North)].hidden = true;
        Sync sync{map};
        sync.onRoom(lit(map, a, Move::None));
        Observation contradicted = dim(map, p, Move::North);
        contradicted.exits[ix(Dir::Up)].shown = true;
        check(sync.onRoom(contradicted).how == How::Guess && sync.result().candidates.size() == 2,
              "two followed over a contradiction: a guess");
        Observation seen = dim(map, x, Move::East);
        seen.exits[ix(Dir::South)].to = 50;
        check(sync.onRoom(seen).candidates.size() == 2, "the id behind an exit tells one of the two");
        check(sync.onRoom(dark(map, end, Move::North)).how == How::Guess && sync.result().room == end,
              swapped ? "the other, left alone in the dark, stays in doubt (second target first)"
                      : "the other, left alone in the dark, stays in doubt (first target first)");
    }
}

void testDoubtComparesWithEveryRoomBefore()
{
    VectorMap map;
    const RoomIndex a = addRoom(map, "Square", "city", 1);
    const RoomIndex p = addRoom(map, "Hall", "cavern", 2);
    const RoomIndex q = addRoom(map, "Hall", "cavern", 3);
    link(map, a, Dir::North, p, false);
    link(map, a, Dir::North, q, false);
    const RoomIndex cave = addRoom(map, "Cave", "cavern", 4);
    const RoomIndex glade = addRoom(map, "Glade", "cavern", 5);
    const RoomIndex next = addRoom(map, "Glade", "cavern", 6);
    link(map, p, Dir::East, cave, false);
    link(map, q, Dir::East, glade, false);
    link(map, glade, Dir::East, next, false);
    Sync sync{map};
    sync.onRoom(lit(map, a, Move::None));
    Observation contradicted = dim(map, p, Move::North);
    contradicted.exits[ix(Dir::Up)].shown = true;
    sync.onRoom(contradicted);
    check(sync.onRoom(dark(map, glade, Move::East)).candidates.size() == 2, "the dark keeps both in doubt");
    check(sync.onRoom(dim(map, next, Move::East)).how == How::Guess && sync.result().room == next,
          "the name of a room it may have come from settles nothing");
}

void testDarkWalk()
{
    VectorMap map;
    const RoomIndex a = addRoom(map, "Square", "city", 1);
    const RoomIndex b = addRoom(map, "Alley", "city", 2);
    const RoomIndex c = addRoom(map, "Cellar", "inside", 3);
    link(map, a, Dir::East, b);
    link(map, b, Dir::Down, c);
    Sync sync{map};
    sync.onRoom(lit(map, a, Move::None));
    check(sync.onRoom(dark(map, b, Move::East)).how == How::Tracked, "dark step: tracked");
    check(sync.result().room == b, "dark step: the right room");
    check(sync.onRoom(dark(map, c, Move::Down)).room == c, "second dark step");
    check(sync.result().stepsSinceConfirmed == 2, "two steps since the id");
    Observation wrong = dark(map, b, Move::Up);
    wrong.terrain = "forest";
    check(sync.onRoom(wrong).how == How::Tracked && sync.result().room == b,
          "dark, another terrain: the only room is kept");
}

void testBranchingExit()
{
    VectorMap map;
    const RoomIndex a = addRoom(map, "Ford", "shallow", 1);
    const RoomIndex b = addRoom(map, "Bank", "field", 2);
    const RoomIndex c = addRoom(map, "Bank", "field", 3);
    const RoomIndex bn = addRoom(map, "Meadow", "field", 4);
    const RoomIndex cn = addRoom(map, "Rocks", "hills", 5);
    link(map, a, Dir::North, b, false);
    map.rooms[a].exits[ix(Dir::North)].to.push_back(c);
    link(map, b, Dir::North, bn);
    link(map, c, Dir::North, cn);
    Sync sync{map};
    sync.onRoom(lit(map, a, Move::None));
    const Result &r = sync.onRoom(dark(map, b, Move::North));
    check(r.how == How::Guess && r.candidates.size() == 2, "two targets: a guess with both");
    check(r.room == b || r.room == c, "the guess is one of them");
    check(sync.onRoom(dark(map, cn, Move::North)).room == cn, "the next terrain puts the right one first");
    check(sync.result().candidates.size() == 2, "and keeps the other");
}

void testTwinsAndIdConsistency()
{
    VectorMap map;
    const RoomIndex a = addRoom(map, "Hall", "inside", 1);
    const RoomIndex twin1 = addRoom(map, "Corridor", "inside", std::nullopt);
    const RoomIndex twin2 = addRoom(map, "Corridor", "inside", std::nullopt);
    const RoomIndex numbered = addRoom(map, "Corridor", "inside", 7);
    link(map, a, Dir::West, twin1);
    link(map, a, Dir::East, twin2);
    link(map, twin2, Dir::East, numbered);
    Sync sync{map};
    sync.onRoom(lit(map, a, Move::None));
    check(sync.onRoom(lit(map, twin2, Move::East)).room == twin2, "twins: the way taken decides");
    check(sync.result().how == How::Tracked, "twins: tracked");
    // Lost, then a lit room without an id: only rooms without a number may be it.
    sync.reset();
    const Result &r = sync.onRoom(lit(map, twin1, Move::Unknown));
    bool anyNumbered = false;
    for (const Candidate &c : r.candidates) {
        anyNumbered = anyNumbered || c.room == numbered;
    }
    check(!anyNumbered && r.room == twin1, "seeing, no id: numbered rooms are out, the exits pick the twin");
}

void testFlee()
{
    VectorMap map;
    const RoomIndex a = addRoom(map, "A", "road", 1);
    const RoomIndex b = addRoom(map, "B", "road", std::nullopt);
    const RoomIndex c = addRoom(map, "C", "road", std::nullopt);
    link(map, a, Dir::East, b);
    link(map, b, Dir::East, c);
    Sync sync{map};
    sync.onRoom(lit(map, a, Move::None));
    sync.onRoom(dark(map, b, Move::East));
    sync.onRoom(dark(map, c, Move::East));
    check(sync.result().room == c, "two moves");
    sync.onRoom(dark(map, b, Move::West));
    check(sync.result().room == b, "the flee is followed by MUME's direction");
}

void testRecovery()
{
    VectorMap map;
    const RoomIndex a = addRoom(map, "Gate", "city", 1);
    const RoomIndex far = addRoom(map, "The Temple of Lost Souls", "inside", std::nullopt);
    addRoom(map, "Market", "city", 3);
    Sync sync{map};
    sync.onRoom(lit(map, a, Move::None));
    // A teleport into an unnumbered room: nothing follows from Gate, a new round finds it.
    check(sync.onRoom(lit(map, far, Move::Unknown)).room == far, "teleport: found again");
    check(sync.result().how == How::Tracked, "teleport: tracked");
    // A typo-level difference in the name still finds it (approximate index).
    sync.reset();
    Observation typo = lit(map, far, Move::Unknown);
    typo.name = "The Temple of Lost Soul";
    check(sync.onRoom(typo).room == far, "a near name: found by the approximate index");
    // In the dark there is nothing to search with.
    sync.reset();
    check(sync.onRoom(dark(map, far, Move::Unknown)).how == How::Searching, "dark and lost: searching");
}

void testExitsAndCap()
{
    VectorMap map;
    const RoomIndex a = addRoom(map, "Den", "cavern", std::nullopt);
    const RoomIndex b = addRoom(map, "Den", "cavern", std::nullopt);
    const RoomIndex x = addRoom(map, "Tunnel", "cavern", std::nullopt);
    link(map, a, Dir::North, x);
    link(map, b, Dir::South, x);
    map.rooms[b].exits[ix(Dir::South)].hidden = true;
    Sync sync{map};
    Observation seenA = lit(map, a, Move::Unknown);
    check(sync.onRoom(seenA).room == a, "exits tell twins apart");
    sync.reset();
    Observation seenB = lit(map, b, Move::Unknown);
    check(sync.onRoom(seenB).room == b && sync.result().how == How::Tracked,
          "a hidden exit not on the list is explained");
    seenB.exits[ix(Dir::East)].shown = true;
    sync.reset();
    check(sync.onRoom(seenB).how == How::Searching, "an exit the map lacks: not that room");

    VectorMap many;
    for (int i = 0; i < 60; ++i) {
        addRoom(many, "Forest", "forest", std::nullopt);
    }
    Sync capped{many};
    Observation forest;
    forest.name = "Forest";
    forest.terrain = "forest";
    forest.move = Move::Unknown;
    check(capped.onRoom(forest).how == How::Searching, "60 alike: more than 50 is searching");
    Sync wide{many, Params{100, 10, 10}};
    check(wide.onRoom(forest).how == How::Guess, "with a cap of 100: a guess");

    VectorMap maze;
    const RoomIndex m0 = addRoom(maze, "Maze", "forest", 1);
    const RoomIndex m1 = addRoom(maze, "Maze", "forest", std::nullopt);
    link(maze, m0, Dir::North, m1);
    maze.rooms[m0].exits[ix(Dir::North)].random = true;
    Sync inMaze{maze};
    inMaze.onRoom(lit(maze, m0, Move::None));
    check(inMaze.onRoom(dark(maze, m1, Move::North)).how == How::Searching,
          "a random exit is never followed");
}

void testManyThenFew()
{
    VectorMap map;
    for (int i = 0; i < 60; ++i) {
        addRoom(map, "Forest", "forest", std::nullopt);
    }
    const RoomIndex glade = addRoom(map, "Glade", "forest", std::nullopt);
    addRoom(map, "Glade", "forest", std::nullopt);
    link(map, 17, Dir::East, glade, false);
    Sync sync{map};
    Observation forest;
    forest.name = "Forest";
    forest.terrain = "forest";
    forest.move = Move::Unknown;
    check(sync.onRoom(forest).how == How::Searching && sync.result().candidates.empty(),
          "60 alike: searching, none shown");
    Observation next;
    next.name = "Glade";
    next.terrain = "forest";
    next.move = Move::East;
    check(sync.onRoom(next).how == How::Tracked && sync.result().room == glade,
          "the step that only one of the 60 allows finds the room");
}

std::vector<std::string> keysOf(const VectorMap &map)
{
    std::vector<std::string> keys;
    for (size_t i = 0; i < map.rooms.size(); ++i) {
        keys.push_back("key " + std::to_string(i));
    }
    return keys;
}

bool sameAnswer(const Result &a, const Result &b)
{
    if (a.room != b.room || a.how != b.how || a.stepsSinceConfirmed != b.stepsSinceConfirmed
        || a.candidates.size() != b.candidates.size()) {
        return false;
    }
    for (size_t i = 0; i < a.candidates.size(); ++i) {
        if (a.candidates[i].room != b.candidates[i].room
            || a.candidates[i].score != b.candidates[i].score) {
            return false;
        }
    }
    return true;
}

bool sameExit(const ExitInfo &a, const ExitInfo &b)
{
    return a.exists == b.exists && a.to == b.to && a.hidden == b.hidden && a.door == b.door
           && a.random == b.random;
}

void testPackedMapHoldsTheMap()
{
    VectorMap map;
    const RoomIndex a = addRoom(map, "Caf\xc3\xa9", "city", 16775837, "A wide square.\nWith a well.");
    const RoomIndex b = addRoom(map, "Road", "", std::nullopt, "A road.");
    const RoomIndex c = addRoom(map, "Road", "road", ServerId{1} << 40, "A road.");
    link(map, a, Dir::North, b);
    link(map, a, Dir::North, c, false);
    link(map, c, Dir::Down, c, false);
    map.rooms[a].exits[ix(Dir::North)].door = true;
    map.rooms[a].exits[ix(Dir::Up)].exists = true;
    map.rooms[a].exits[ix(Dir::Up)].hidden = true;
    map.rooms[c].exits[ix(Dir::Down)].random = true;
    std::string error;
    const auto packed = PackedMap::read(packMap(map, keysOf(map)), error);
    check(packed != nullptr && error.empty(), "a packed map is read");
    if (!packed) {
        return;
    }
    check(packed->roomCount() == map.roomCount(), "packed: every room");
    for (RoomIndex r = 0; r < map.roomCount(); ++r) {
        check(packed->key(r) == keysOf(map)[r] && packed->name(r) == map.name(r)
                  && packed->description(r) == map.description(r)
                  && packed->terrain(r) == map.terrain(r) && packed->serverId(r) == map.serverId(r),
              "packed: a room's texts and number");
        for (const Dir d : ALL_DIRS) {
            check(sameExit(packed->exit(r, d), map.exit(r, d)), "packed: an exit");
        }
    }
    const auto none = PackedMap::read(packMap(VectorMap{}, {}), error);
    check(none != nullptr && none->roomCount() == 0, "packed: a map of no rooms");
}

void testDamagedPackedMapIsRefused()
{
    VectorMap map;
    const RoomIndex a = addRoom(map, "Square", "city", 1, "A wide square.");
    const RoomIndex b = addRoom(map, "Road", "city", std::nullopt, "A road.");
    link(map, a, Dir::North, b);
    const std::string whole = packMap(map, keysOf(map));
    const auto refused = [](std::string bytes, const std::string_view why) {
        std::string error;
        const bool none = PackedMap::read(std::move(bytes), error) == nullptr;
        return none && error.find(why) != std::string::npos;
    };
    check(refused("", "not a sync map"), "an empty file is refused");
    check(refused(R"({"rooms":[]})", "not a sync map"), "JSON is refused");
    bool everyCut = true;
    for (size_t length = 0; length < whole.size(); ++length) {
        everyCut = everyCut && refused(whole.substr(0, length), "sync map");
    }
    check(everyCut, "a file cut anywhere is refused");
    check(refused(whole + "x", "damaged"), "a file too long is refused");
    std::string version = whole;
    version[8] = 2;
    check(refused(version, "version 2"), "another version is refused, and named");
    VectorMap outside = map;
    outside.rooms[a].exits[ix(Dir::North)].to = {2};
    check(refused(packMap(outside, keysOf(outside)), "exit out of range"), "an exit to no room");
    for (size_t i = 0; i < whole.size(); ++i) {
        std::string bytes = whole;
        bytes[i] = static_cast<char>(bytes[i] ^ 0xff);
        std::string error;
        const auto read = PackedMap::read(std::move(bytes), error);
        if (!read) {
            continue;
        }
        size_t seen = 0;
        for (RoomIndex r = 0; r < read->roomCount(); ++r) {
            seen += read->key(r).size() + read->name(r).size() + read->description(r).size()
                    + read->terrain(r).size();
            for (const Dir d : ALL_DIRS) {
                for (const RoomIndex to : read->exit(r, d).to) {
                    check(to < read->roomCount(), "a changed byte: no exit out of range");
                }
            }
        }
        check(seen <= whole.size() * 4 * read->roomCount(), "a changed byte: no text out of range");
    }
}

/// Generated walks: a grid with few names and terrains (many look-alikes), some rooms without an
/// id, ids stripped in dark stretches. Confirmed and tracked must always be the true room.
void testStripIdWalks()
{
    for (const int stretch : {1, 3, 10, 40}) {
        std::mt19937 rng(1234u + static_cast<unsigned>(stretch));
        VectorMap map;
        constexpr int W = 24;
        const char *names[] = {"Road", "Forest", "Field", "Hill", "Path", "Clearing"};
        const char *terrains[] = {"road", "forest", "field"};
        for (int i = 0; i < W * W; ++i) {
            const bool numbered = (rng() % 10) != 0;
            addRoom(map,
                    names[rng() % 6],
                    terrains[rng() % 3],
                    numbered ? std::optional<ServerId>(1000 + i) : std::nullopt);
        }
        for (int y = 0; y < W; ++y) {
            for (int x = 0; x < W; ++x) {
                const auto r = static_cast<RoomIndex>(y * W + x);
                if (x + 1 < W && rng() % 5 != 0) {
                    link(map, r, Dir::East, r + 1);
                }
                if (y + 1 < W && rng() % 5 != 0) {
                    link(map, r, Dir::South, r + W);
                }
            }
        }
        // Some exits lead to one of two rooms (MMapper's "multiple connections").
        for (auto &room : map.rooms) {
            for (const Dir d : ALL_DIRS) {
                ExitInfo &e = room.exits[ix(d)];
                if (!e.to.empty() && rng() % 12 == 0) {
                    e.to.push_back(static_cast<RoomIndex>(rng() % (W * W)));
                }
            }
        }
        Sync sync{map};
        std::string error;
        const auto packedMap = PackedMap::read(packMap(map, keysOf(map)), error);
        check(packedMap != nullptr, "the walks' map is packed");
        if (!packedMap) {
            return;
        }
        Sync packed{*packedMap};
        int different = 0;
        RoomIndex truth = 0;
        while (truth + 1 < map.rooms.size() && map.rooms[truth].exits[ix(Dir::East)].to.empty()
               && map.rooms[truth].exits[ix(Dir::South)].to.empty()) {
            ++truth;
        }
        int placed = 0;
        int wrongTracked = 0;
        int steps = 0;
        int guesses = 0;
        int darkLeft = 0;
        sync.onRoom(lit(map, truth, Move::None));
        packed.onRoom(lit(map, truth, Move::None));
        for (int i = 0; i < 3000; ++i) {
            std::vector<Dir> ways;
            for (const Dir d : ALL_DIRS) {
                if (!map.rooms[truth].exits[ix(d)].to.empty()) {
                    ways.push_back(d);
                }
            }
            if (ways.empty()) {
                break;
            }
            Move move;
            if (rng() % 60 == 0) {
                // A teleport, summon or portal: anywhere, no direction.
                truth = static_cast<RoomIndex>(rng() % (W * W));
                move = Move::Unknown;
            } else {
                const Dir d = ways[rng() % ways.size()];
                const std::vector<RoomIndex> &to = map.rooms[truth].exits[ix(d)].to;
                truth = to[rng() % to.size()];
                move = moveOf(d);
            }
            if (darkLeft == 0 && rng() % 4 == 0) {
                darkLeft = stretch;
            }
            const Observation o = darkLeft > 0 ? dark(map, truth, move) : lit(map, truth, move);
            darkLeft = darkLeft > 0 ? darkLeft - 1 : 0;
            const Result &r = sync.onRoom(o);
            different += sameAnswer(r, packed.onRoom(o)) ? 0 : 1;
            ++steps;
            guesses += r.how == How::Guess ? 1 : 0;
            if (r.how == How::Confirmed || r.how == How::Tracked) {
                ++placed;
                wrongTracked += r.room != truth ? 1 : 0;
            }
        }
        char what[128];
        std::snprintf(what, sizeof what, "dark stretches of %d: confirmed/tracked never wrong (%d wrong)",
                      stretch, wrongTracked);
        check(wrongTracked == 0, what);
        check(different == 0, "the packed map answers every step as the map does");
        std::printf("strip-id k=%d: %d of %d steps placed (confirmed or tracked), %d guesses\n",
                    stretch,
                    placed,
                    steps,
                    guesses);
    }
}

} // namespace

int main()
{
    testServerId();
    testNumberTheMapLacks();
    testNewNumberAndOtherTerrain();
    testALookDoesNotSettleAFarRoom();
    testDoubtEndsForEveryRoomOrNone();
    testDoubtComparesWithEveryRoomBefore();
    testDimWalk();
    testDimEvidenceFilters();
    testFullDisplayWithoutIdDoubtsNumbered();
    testTerrainNeverTakesAFewOut();
    testTerrainNarrowsTooMany();
    testIdTheMapLacks();
    testExitIdsFindTheRoom();
    testChangedDescription();
    testDoubtInAMaze();
    testNewIdFarOff();
    testDarkWalk();
    testBranchingExit();
    testTwinsAndIdConsistency();
    testFlee();
    testManyThenFew();
    testRecovery();
    testExitsAndCap();
    testStripIdWalks();
    testPackedMapHoldsTheMap();
    testDamagedPackedMapIsRefused();
    std::printf("TestMumeSync: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed == 0 ? 0 : 1;
}
