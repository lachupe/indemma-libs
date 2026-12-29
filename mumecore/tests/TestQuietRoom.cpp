// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 The MMapper Authors

// MMapper.Input.Quiet with "room": the frontend's own look or examine of the room is hidden
// whole, and every room display that may be somebody else's is shown.

#include "../../mumeproto/src/mumeproto/CommandClock.h"
#include "../../mumesync/tests/PackMap.h"
#include "../src/core/MumeCore.h"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <string>
#include <string_view>
#include <tuple>
#include <vector>

namespace {

int g_failures = 0;
int g_checks = 0;
/// The command list's clock: only wait() moves it.
int64_t g_commandMs = 1000000;

void check(const bool ok, const std::string &what)
{
    ++g_checks;
    std::printf("%s  %s\n", ok ? "PASS" : "FAIL", what.c_str());
    if (!ok) {
        ++g_failures;
    }
}

std::string gmcp(const std::string &text)
{
    return "\xff\xfa\xc9" + text + "\xff\xf0";
}

const std::string PROMPT = "<prompt>* HP:Fine&gt;</prompt>\xff\xf9";
const std::string OUTPUT = "MMapper.Terminal.Output";
const std::string REPLY = "MMapper.Input.Reply";
const std::string CONTENTS = "MMapper.Room.Contents";
const std::string POSITION = "MMapper.Map.Position";
const std::string MAP_PATH = "TestQuietRoom.sync";

/// A made-up room display; `thing` tells one from another.
std::string display(const std::string &thing,
                    const std::string &inside = {},
                    const std::string &between = {},
                    const std::string &name = "Common Room")
{
    return "<room><name>" + name + "</name>\r\n"
           + "<description>Nothing here is real.\r\n</description>A " + thing + " stands here.\r\n"
           + inside + "</room>" + between + "<exits>Exits: north.\r\n</exits>" + PROMPT;
}

void writeMap()
{
    mumesync::VectorMap map;
    map.rooms.resize(2);
    map.rooms[0].name = "Common Room";
    map.rooms[0].serverId = 20;
    map.rooms[1].name = "Upstairs";
    map.rooms[1].serverId = 21;
    for (mumesync::MapRoom &room : map.rooms) {
        room.terrain = "building";
    }
    mumesync::ExitInfo &up = map.rooms[0].exits[static_cast<size_t>(mumesync::Dir::North)];
    up.exists = true;
    up.to = {1};
    mumesync::ExitInfo &down = map.rooms[1].exits[static_cast<size_t>(mumesync::Dir::South)];
    down.exists = true;
    down.to = {0};
    std::ofstream{MAP_PATH, std::ios::binary} << packMap(map, {"20", "21"});
}

class Game final
{
private:
    mmapper::MumeCore m_core;
    std::vector<mmapper::MumeCore::Package> m_packages;
    int64_t m_now = 50000;
    int m_reads = 0;

    void take()
    {
        for (auto &package : m_core.takePackages()) {
            m_packages.push_back(std::move(package));
        }
    }

public:
    Game()
    {
        m_core.tick(m_now);
        m_core.sendFromFrontend("Core.Hello", R"({"client":"TestQuietRoom","version":"1"})");
        m_core.sendFromFrontend(
            "Core.Supports.Set",
            R"(["MMapper.Command 1","MMapper.Session 1","MMapper.Terminal 1","MMapper.Map 1",)"
            R"("MMapper.Char 1","MMapper.Room 1","MMapper.Input 1","Room 1","Char 1"])");
        check(m_core.loadSyncMap(MAP_PATH), "a small map loads");
        m_core.connected();
        feed("\xff\xfb\xc9");
        feed(gmcp(R"(Char.Name {"name":"Tester","fullname":"Tester the Hobbit"})")
             + gmcp(R"(Room.Info {"id":20,"name":"Common Room","environment":"building",)"
                    R"("exits":{"n":{"id":21}}})")
             + display("barrel"));
        clear();
    }

    std::string feed(const std::string &bytes)
    {
        m_core.feedFromMud(bytes);
        m_now += 400;
        m_core.tick(m_now);
        const std::string sent = m_core.takeToMud();
        take();
        return sent;
    }
    std::string wait()
    {
        g_commandMs += 5100;
        m_now = std::max(m_now, m_core.nextTimerDueMs().value_or(m_now)) + 5100;
        m_core.tick(m_now);
        take();
        return m_core.takeToMud();
    }
    std::string request(const std::string &name, const std::string &json)
    {
        m_core.sendFromFrontend(name, json);
        const std::string sent = m_core.takeToMud();
        take();
        return sent;
    }
    void type(const std::string &text)
    {
        std::ignore = request("MMapper.Input.Command",
                              R"({"id":"t)" + std::to_string(++m_reads) + R"(","text":")" + text
                                  + R"("})");
    }
    std::string ask(const std::string &extra = R"("auto":true,"room":true)",
                    const std::string &text = "examine")
    {
        return request("MMapper.Input.Quiet",
                       R"({"id":"q)" + std::to_string(++m_reads) + R"(","text":")" + text
                           + R"(","source":"inventory",)" + extra + "}");
    }
    /// Asks, and lets the quiet period pass until the read has left.
    void send(const std::string &what)
    {
        std::string sent = ask();
        if (sent.empty()) {
            sent = wait();
        }
        check(sent == "examine\r\n", what + ": the read leaves");
    }
    void clear() { m_packages.clear(); }
    [[nodiscard]] int count(const std::string &name, const std::string &needle = {}) const
    {
        return static_cast<int>(
            std::count_if(m_packages.begin(), m_packages.end(), [&](const auto &package) {
                return package.name == name && package.json.find(needle) != std::string::npos;
            }));
    }
    [[nodiscard]] int shown(const std::string &needle) const { return count(OUTPUT, needle); }
};

void aloneTest()
{
    Game game;
    game.feed(display("barrel"));
    const int contents = game.count(CONTENTS);
    const int positions = game.count(POSITION);
    check(game.shown("barrel") == 1 && game.shown("Exits:") == 1, "a typed look shows whole");
    game.clear();
    game.send("alone");
    game.feed(display("barrel"));
    check(game.shown("barrel") == 0 && game.shown("Common Room") == 0
              && game.shown("Nothing here is real") == 0 && game.shown("Exits:") == 0,
          "alone: no line of the read's own display shows");
    check(game.count(REPLY, R"("status":"done")") == 1 && game.count(REPLY, "barrel") == 1
              && game.count(REPLY, "Exits:") == 1,
          "alone: the reply holds the display");
    check(game.count(CONTENTS) == contents && game.count(POSITION) == positions && contents > 0,
          "alone: the map is told as for a shown display");
    game.clear();
    game.feed(display("bench"));
    check(game.shown("bench") == 1 && game.shown("Exits:") == 1, "alone: the next display shows");
}

void typedBeforeTest()
{
    for (const std::string line : {"look", "l", "examine", "look\\nlook"}) {
        Game game;
        game.type(line);
        check(game.ask().empty(), line + " before: the read waits for it");
        game.feed(display("bench"));
        if (line.find('\\') != std::string::npos) {
            game.feed(display("stool"));
            check(game.shown("stool") == 1, line + " before: the second shows");
        }
        check(game.shown("bench") == 1 && game.shown("Exits:") > 0, line + " before: it shows");
        game.clear();
        check(game.wait() == "examine\r\n", line + " before: then the read leaves");
        game.feed(display("barrel"));
        check(game.shown("barrel") == 0 && game.shown("Exits:") == 0,
              line + " before: and is hidden");
    }
}

void typedAfterTest()
{
    for (const std::string line : {"look", "l", "examine", "look\\nlook"}) {
        Game game;
        game.send(line + " after");
        game.type(line);
        game.feed(display("barrel"));
        check(game.shown("barrel") == 0 && game.shown("Exits:") == 0,
              line + " after: the first display is the read's");
        game.feed(display("bench"));
        check(game.shown("bench") == 1 && game.shown("Exits:") == 1,
              line + " after: the typed one shows whole");
        if (line.find('\\') != std::string::npos) {
            game.feed(display("stool"));
            check(game.shown("stool") == 1, line + " after: and the second");
        }
    }
    Game game;
    game.send("one prompt");
    game.type("look");
    std::string first = display("barrel");
    first.resize(first.size() - PROMPT.size());
    game.feed(first + display("bench"));
    check(game.shown("barrel") == 1 && game.shown("bench") == 1,
          "two displays before one prompt: both show");
}

void movementTest()
{
    const std::string upstairs
        = gmcp(R"(Room.Info {"id":21,"name":"Upstairs","environment":"building",)"
               R"("exits":{"s":{"id":20}}})")
          + "<movement dir=north/>" + display("ladder", {}, {}, "Upstairs");
    {
        Game game;
        game.send("moved");
        game.clear();
        game.feed(upstairs);
        check(game.shown("ladder") == 1 && game.shown("Exits:") == 1,
              "a room the player is moved into shows");
        check(game.count(POSITION, R"("room":"21")") > 0, "and the map follows");
        game.clear();
        game.feed(display("ladder", {}, {}, "Upstairs"));
        check(game.shown("ladder") == 0 && game.shown("Exits:") == 0,
              "moved: the read's display after it is hidden");
    }
    {
        Game game;
        game.send("step after");
        game.type("north");
        game.feed(display("barrel"));
        game.clear();
        game.feed(upstairs);
        check(game.shown("ladder") == 1 && game.shown("Exits:") == 1,
              "a step typed after the read shows its room");
    }
}

void insideTest()
{
    Game game;
    game.send("inside");
    game.feed("\r\n<tell>Gandalf tells you 'wait here'</tell>\r\n" + PROMPT);
    check(game.shown("wait here") == 1, "a tell before the answer shows");
    game.feed(display("barrel",
                      "<tell>Gandalf tells you 'stand still'</tell>\r\n",
                      "An orc slashes your left arm and tickles it.\r\n"
                      "<tell>Gandalf tells you 'run'</tell>\r\n"));
    check(game.shown("stand still") == 1 && game.shown("'run'") == 1
              && game.shown("slashes your left arm") == 1,
          "a fight and tells inside the answer show");
    check(game.shown("barrel") == 0 && game.shown("Exits:") == 0, "and the display does not");
    check(game.count(REPLY, "Gandalf") == 0 && game.count(REPLY, "orc") == 0,
          "nor do they go to the reply");
}

void unseeingTest()
{
    {
        Game game;
        game.send("dark");
        game.feed("It is pitch black...\r\n" + PROMPT);
        check(game.shown("pitch black") == 0 && game.count(REPLY, "pitch black") == 1,
              "the dark answer is hidden and returned");
        game.feed(display("bench"));
        check(game.shown("bench") == 1, "dark: the next display shows");
    }
    Game game;
    game.send("blind");
    game.feed("You can't see a damned thing, you're blind!\r\n" + PROMPT);
    check(game.shown("you're blind") == 1, "an unknown refusal shows");
    game.type("look");
    game.feed(display("bench"));
    check(game.shown("bench") == 1 && game.shown("Exits:") == 1, "blind: the next display shows");
}

void arrivalBeforeRefusalTest()
{
    for (const std::string refusal : {"You can't see a damned thing, you're blind!",
                                      "You are blind, you see nothing.",
                                      "In your dreams, or what?"}) {
        Game game;
        game.send("refused behind an arrival");
        game.feed("\r\nA made-up newcomer has arrived from the north.\r\n" + refusal + "\r\n"
                  + PROMPT);
        check(game.shown(refusal) == 1 && game.shown("made-up newcomer") == 1,
              refusal + " behind an arrival: both show");
        game.type("look");
        game.feed(display("bench"));
        check(game.shown("bench") == 1 && game.shown("Exits:") == 1,
              refusal + " behind an arrival: the next display shows");
    }
    Game game;
    game.send("arrival alone");
    game.feed("\r\nA made-up newcomer has arrived from the north.\r\n" + PROMPT);
    game.feed(display("barrel"));
    check(game.shown("barrel") == 0 && game.shown("Exits:") == 0,
          "an arrival alone leaves the read waiting");
}

void unansweredTest()
{
    {
        Game game;
        game.send("never answered");
        std::ignore = game.wait();
        check(game.count(REPLY, R"("status":"failed")") == 1, "a read without answer fails");
        game.type("look");
        game.feed(display("bench"));
        check(game.shown("bench") == 1 && game.shown("Exits:") == 1,
              "and the next real display shows");
    }
    Game game;
    game.type("look");
    std::string sent = game.ask();
    for (int tries = 0; tries < 2 && sent.empty(); ++tries) {
        sent = game.wait();
    }
    check(sent == "examine\r\n", "a typed look without answer lets the read leave");
    game.feed(display("bench"));
    check(game.shown("bench") == 1 && game.shown("Exits:") == 1,
          "a display that may be the typed look's shows");
    game.feed(display("barrel"));
    check(game.shown("barrel") == 1, "and so does the one after it");
}

void refusedTest()
{
    Game game;
    std::ignore = game.ask(R"("room":true)");
    std::ignore = game.ask(R"("auto":true,"room":true)", "examine barrel");
    std::ignore = game.ask(R"("auto":true,"room":true)", "score");
    std::ignore = game.ask(R"("auto":true,"room":1)");
    check(game.count(REPLY, "invalid arguments") == 4,
          "room is for the client's own look or examine of the room");
}

} // namespace

int main()
{
    command_clock::g_forTests = []() { return g_commandMs; };
    writeMap();
    aloneTest();
    typedBeforeTest();
    typedAfterTest();
    movementTest();
    insideTest();
    unseeingTest();
    arrivalBeforeRefusalTest();
    unansweredTest();
    refusedTest();
    std::remove(MAP_PATH.c_str());
    std::printf("%d of %d checks failed\n", g_failures, g_checks);
    return g_failures == 0 ? 0 : 1;
}
