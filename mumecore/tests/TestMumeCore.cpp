// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 The MMapper Authors

// The core library with no QCoreApplication and no event loop: a plain main() feeds it a
// recorded MUME session (telnet negotiation with GMCP, Room.Info with an id, an XML room, a
// prompt, a group tell; then a second connection, MCCP-compressed) on its own clock, and checks
// the bytes to MUME and the packages for the frontend.
//
// This file includes the public header only (and zlib, to compress the second session).

#include "../src/core/MumeCore.h"

#include <cstdio>
#include <string>
#include <string_view>
#include <tuple>
#include <vector>

#ifndef MMAPPER_NO_ZLIB
#include <zlib.h>
#endif

namespace {

int g_failures = 0;
int g_checks = 0;

void check(const bool ok, const char *const what)
{
    ++g_checks;
    std::printf("%s  %s\n", ok ? "PASS" : "FAIL", what);
    if (!ok) {
        ++g_failures;
    }
}

constexpr char IAC = '\xff';
constexpr char WILL = '\xfb';
constexpr char DO = '\xfd';
constexpr char SB = '\xfa';
constexpr char SE = '\xf0';
constexpr char GA = '\xf9';
constexpr char GMCP = '\xc9';
constexpr char COMPRESS2 = '\x56';
constexpr char NEW_ENVIRON = '\x27';

std::string bytes(std::initializer_list<char> list)
{
    return std::string(list);
}

std::string gmcp(const std::string_view text)
{
    return bytes({IAC, SB, GMCP}) + std::string(text) + bytes({IAC, SE});
}

/// What fake MUME sends after the negotiation (core-check's check_offline.py session).
std::string session(const int roomId)
{
    const std::string id = std::to_string(roomId);
    std::string s;
    s += "Welcome to the fake MUME (TestMumeCore).\r\n";
    s += gmcp(R"(Char.Name {"name":"Tester","fullname":"Tester the Hobbit"})");
    s += gmcp(R"(Char.Vitals {"hp":100,"maxhp":100,"mana":50,"maxmana":50,"mp":90,"maxmp":90})");
    s += gmcp(R"(Room.Info {"id":)" + id
              + R"(,"name":"The Prancing Pony","area":"Bree","environment":"building",)"
                R"("exits":{"n":{"id":12346},"e":{"id":12347,"flags":["hidden"]}}})");
    s += "<room><name>The Prancing Pony\r\n</name><description>The common room of the inn is "
         "busy and loud.\r\n</description>A wooden barrel stands here.\r\n</room>"
         "<exits>Exits: north, east.\r\n</exits>";
    s += "<prompt>* HP:Fine&gt;</prompt>" + bytes({IAC, GA});
    s += "\r\n<tell>Gandalf tells the group 'all west'</tell>\r\n";
    s += "<prompt>* HP:Fine&gt;</prompt>" + bytes({IAC, GA});
    return s;
}

struct Seen final
{
    std::vector<mmapper::MumeCore::Package> packages;

    void take(mmapper::MumeCore &core)
    {
        for (auto &p : core.takePackages()) {
            packages.push_back(std::move(p));
        }
    }
    void clear() { packages.clear(); }

    [[nodiscard]] bool has(const std::string_view name, const std::string_view needle = {}) const
    {
        for (const auto &p : packages) {
            if (p.name == name && p.json.find(needle) != std::string::npos) {
                return true;
            }
        }
        return false;
    }
};

bool contains(const std::string_view hay, const std::string_view needle)
{
    return hay.find(needle) != std::string_view::npos;
}

#ifndef MMAPPER_NO_ZLIB
std::string deflateAll(const std::string &in)
{
    z_stream stream{};
    deflateInit(&stream, Z_DEFAULT_COMPRESSION);
    std::string out(in.size() + 1024, '\0');
    stream.next_in = reinterpret_cast<const Bytef *>(in.data());
    stream.avail_in = static_cast<uInt>(in.size());
    stream.next_out = reinterpret_cast<Bytef *>(out.data());
    stream.avail_out = static_cast<uInt>(out.size());
    deflate(&stream, Z_SYNC_FLUSH);
    out.resize(out.size() - stream.avail_out);
    deflateEnd(&stream);
    return out;
}
#endif

} // namespace

int main()
{
    int64_t now = 50000;
    mmapper::MumeCore core;
    core.tick(now);
    Seen seen;

    // The game subscribes, as a WebSocket frontend would; that replays the state so far.
    core.sendFromFrontend("Core.Hello", R"({"client":"TestMumeCore","version":"1"})");
    core.sendFromFrontend(
        "Core.Supports.Set",
        R"(["MMapper.Session 1","MMapper.Terminal 1","MMapper.Map 1",)"
        R"("MMapper.Log 1","MMapper.Weather 1","MMapper.Comm 1",)"
        R"("MMapper.Room 1","MMapper.Char 1","MMapper.Time 1","MMapper.Link 1","MMapper.Combat 1",)"
        R"("Room 1","Char 1"])");
    seen.take(core);
    check(seen.has("MMapper.Session.State", R"("role":"driving")"),
          "subscribing replays Session.State: the in-process frontend drives");
    check(seen.has("MMapper.Session.State", R"("hidden":2)"),
          "Session.State says hidden 2: the filter knows the key stat");
    check(seen.has("MMapper.Session.State", R"("upstream":"disconnected")"),
          "Session.State says MUME is not connected yet");
    check(seen.has("MMapper.Log.Rules"), "subscribing replays Log.Rules (the shipped defaults)");
    seen.clear();

    // The connection opens; MUME offers GMCP.
    core.connected();
    core.feedFromMud(bytes({IAC, WILL, GMCP}));
    const std::string toMud = core.takeToMud();
    check(contains(toMud, bytes({IAC, DO, GMCP})), "the core answers IAC DO GMCP");
    check(contains(toMud, "Core.Hello"), "the core sends Core.Hello to MUME");
    check(contains(toMud, "Core.Supports.Set"), "the core sends Core.Supports.Set to MUME");
    check(contains(toMud, "MUME.Client.XML"), "the core asks MUME for XML (MUME.Client.XML)");
    seen.take(core);
    check(seen.has("MMapper.Session.State", R"("upstream":"connected")"),
          "Session.State says MUME is connected");
    seen.clear();

    // The session, cut into pieces as a socket would read it.
    const std::string first = session(12345);
    for (size_t i = 0; i < first.size(); i += 37) {
        core.feedFromMud(std::string_view(first).substr(i, 37));
    }
    now += 400; // past the Log's 250 ms window
    core.tick(now);
    seen.take(core);
    check(seen.has("MMapper.Terminal.Output", "The Prancing Pony"),
          "Terminal.Output carries the room's text");
    check(seen.has("MMapper.Map.Position", R"("serverId":12345)"),
          "Map.Position carries MUME's server id 12345");
    check(seen.has("MMapper.Room.Contents", R"("serverId":12345)"),
          "Room.Contents carries the server id 12345");
    check(seen.has("MMapper.Log.Line", "Gandalf tells the group"), "Log.Line ranks the group tell");
    check(seen.has("Char.Vitals"), "MUME's GMCP Char.Vitals is relayed");
    check(!seen.has("MMapper.Time.State"), "no Time.State before the clock's first second");
    seen.clear();

    // A typed line goes to MUME.
    core.typeLine("north");
    check(contains(core.takeToMud(), "north"), "typeLine(\"north\") reaches the bytes to MUME");

    // A frontend package in, and its reply.
    core.sendFromFrontend("MMapper.Log.SetRule",
                          R"({"requestId":"r1","rule":{"text":"all west","priority":7}})");
    seen.take(core);
    check(seen.has("MMapper.Log.RuleSaved", R"("ok":true)"), "Log.SetRule is answered RuleSaved ok");
    check(seen.has("MMapper.Log.RuleSaved", R"("requestId":"r1")"), "RuleSaved names the request");
    check(seen.has("MMapper.Log.Rules", R"("u1")"), "Log.Rules lists the user's rule u1");
    seen.clear();

    // The game clock runs off tick(): MMapper.Time.State arrives once a second has passed.
    now += 1100;
    core.tick(now);
    seen.take(core);
    check(seen.has("MMapper.Time.State"), "the clock's timer runs off tick(): Time.State");
    seen.clear();

    // The link's round trip (Indemma FEAT.466): MMapper.Input.Ping sends GMCP Core.Ping, MUME's
    // answer becomes MMapper.Link.Ping, timed on the caller's clock.
    core.sendFromFrontend("MMapper.Input.Ping", "{}");
    check(core.takeToMud() == gmcp("Core.Ping"),
          "Input.Ping sends one Core.Ping to MUME, no average before the first answer");
    core.sendFromFrontend("MMapper.Input.Ping", "{}");
    check(core.takeToMud().empty(), "a second Input.Ping while one is out sends nothing");
    now += 42;
    core.tick(now);
    core.feedFromMud(gmcp("Core.Ping"));
    seen.take(core);
    check(seen.has("MMapper.Link.Ping", R"({"rttMs":42})"), "MUME's answer: Link.Ping rttMs 42");
    check(!seen.has("Core.Ping"), "MUME's Core.Ping is not relayed to the frontend");
    seen.clear();
    core.sendFromFrontend("MMapper.Input.Ping", "{}");
    check(core.takeToMud() == gmcp("Core.Ping 42"), "the next Core.Ping carries the average, 42");
    now += 8001;
    core.tick(now);
    seen.take(core);
    check(seen.has("MMapper.Link.Ping", R"({"lost":true})"), "no answer in 8 s: Link.Ping lost");
    seen.clear();
    core.feedFromMud(gmcp("Core.Ping"));
    seen.take(core);
    check(!seen.has("MMapper.Link.Ping"), "the late answer to the lost ping is taken, unmeasured");
    core.sendFromFrontend("MMapper.Input.Ping", "{}");
    check(contains(core.takeToMud(), "Core.Ping"), "after the loss, Input.Ping sends again");
    now += 7;
    core.tick(now);
    core.feedFromMud(gmcp("Core.Ping"));
    seen.take(core);
    check(seen.has("MMapper.Link.Ping", R"({"rttMs":7})"), "and its answer: Link.Ping rttMs 7");
    seen.clear();

    core.sendFromFrontend("MMapper.Input.Command", R"({"text":"cast 'watch room' onsmiuxlha"})");
    std::ignore = core.takeToMud();
    const std::string watched = "[onsmiuxlha] A tower-guard opens the metaldoor.\r\n"
                                "[onsmiuxlha] *a Man* heals *an Elf*.\r\n"
                                "A magic mushroom suddenly appears.\r\n"
                                "<prompt>* HP:Fine&gt;</prompt>"
                                + bytes({IAC, GA});
    core.feedFromMud(watched);
    now += 400;
    core.tick(now);
    seen.take(core);
    check(!seen.has("MMapper.Room.Door"), "a watched room's door line changes no door here");
    check(!seen.has("MMapper.Combat.Event", "heal"), "a watched room's heal is no heal here");
    check(seen.has("MMapper.Terminal.Output", "[onsmiuxlha] A tower-guard opens the metaldoor."),
          "a watched room's line is still in the transcript");
    check(seen.has("MMapper.Log.Line", R"("watch":"onsmiuxlha")"),
          "a watched room's line goes to the Log with its name");
    check(seen.has("MMapper.Room.Event", R"("phase":"mushroom")"),
          "a mushroom made here is MMapper.Room.Event create mushroom");
    check(seen.has("MMapper.Room.Contents", "A magic mushroom lies here."),
          "the mushroom joins Room.Contents without a look");
    seen.clear();

    // A typed `stat` (Indemma FEAT.679): with the filter's key `stat` set, its lines stay out
    // of this frontend's terminal and MMapper.Char.Stat still comes; the prompt is sent.
    core.sendFromFrontend("MMapper.Terminal.Filter", R"({"stat":true})");
    seen.take(core);
    check(seen.has("MMapper.Terminal.Filter", R"("stat":true)"), "the filter takes the key stat");
    seen.clear();
    const std::string statReply
        = "OB: 60%, DB: 62%, PB: 60%, Armour: 66%. Wimpy: 120. Mood: wimpy.\r\n"
          "Needed: 1,136,776 xp, 0 tp. Gold: 103. Alert: normal.\r\n"
          "\r\n<prompt>* HP:Fine&gt;</prompt>"
          + bytes({IAC, GA});
    core.typeLine("stat");
    std::ignore = core.takeToMud();
    core.feedFromMud(statReply);
    now += 400;
    core.tick(now);
    seen.take(core);
    check(seen.has("MMapper.Char.Stat", R"("neededXp":1136776)"),
          "a spared stat is still Char.Stat");
    check(!seen.has("MMapper.Terminal.Output", "OB: 60%"), "its first line is not in the terminal");
    check(!seen.has("MMapper.Terminal.Output", "Needed: 1,136,776"), "nor its second line");
    check(seen.has("MMapper.Terminal.Output", "HP:Fine"), "the prompt after it is");
    seen.clear();
    core.sendFromFrontend("MMapper.Terminal.Filter", R"({"stat":false})");
    seen.clear();
    core.typeLine("stat");
    std::ignore = core.takeToMud();
    core.feedFromMud(statReply);
    now += 400;
    core.tick(now);
    seen.take(core);
    check(seen.has("MMapper.Terminal.Output", "OB: 60%"), "the key off: stat is in the terminal");
    seen.clear();

    // One line ends an effect and starts its after-effect (Indemma FEAT.677).
    core.feedFromMud("As you drink the tea, your muscles begin to quiver and twitch.\r\n"
                     "You feel less hasty.\r\n<prompt>* HP:Fine&gt;</prompt>"
                     + bytes({IAC, GA}));
    now += 400;
    core.tick(now);
    seen.take(core);
    check(seen.has("MMapper.Combat.Event", R"("detail":"haste recovery")"),
          "the haste's end starts haste recovery: a Combat.Event up");
    check(seen.has("MMapper.Char.Affects", R"("name":"haste recovery")"),
          "Char.Affects lists haste recovery after it");
    seen.clear();

    // Who leads the group, by MUME's sentence (Indemma FEAT.681).
    core.feedFromMud("You are now a member of Zalasta's group.\r\n<prompt>* HP:Fine&gt;</prompt>"
                     + bytes({IAC, GA}));
    seen.take(core);
    check(seen.has("MMapper.Char.Followers", R"("groupLeader":{"grouped":true,"name":"Zalasta")"),
          "Char.Followers says Zalasta leads the group");
    seen.clear();

    core.sendFromFrontend("Core.Supports.Add", R"(["Comm.Channel 1","MMapper.Xml 1"])");
    std::ignore = core.takeToMud();
    core.feedFromMud(gmcp(R"(Comm.Channel.List [{"name":"tells"},{"name":"tales"}])"));
    const std::string enables = core.takeToMud();
    check(contains(enables, gmcp(R"(Comm.Channel.Enable "tells")"))
              && contains(enables, gmcp(R"(Comm.Channel.Enable "tales")")),
          "every channel MUME lists is enabled");
    core.feedFromMud(gmcp(R"(Comm.Channel.Text {"channel":"tells","talker":"Bilbo","text":"hi"})"));
    seen.take(core);
    check(seen.has("Comm.Channel.Text", R"("talker":"Bilbo")"),
          "an enabled channel's text reaches the frontend");
    seen.clear();

    core.feedFromMud(bytes({IAC, DO, NEW_ENVIRON}));
    check(contains(core.takeToMud(), bytes({IAC, WILL, NEW_ENVIRON})), "NEW-ENVIRON is agreed to");
    core.feedFromMud(bytes({IAC, SB, NEW_ENVIRON, 1, IAC, SE}));
    check(core.takeToMud() == bytes({IAC, SB, NEW_ENVIRON, 0, IAC, SE}),
          "a NEW-ENVIRON request for everything is answered with nothing defined");
    core.feedFromMud(bytes({IAC, SB, NEW_ENVIRON, 1, 0}) + "MTTS" + bytes({IAC, SE}));
    check(core.takeToMud() == bytes({IAC, SB, NEW_ENVIRON, 0, 0}) + "MTTS" + bytes({IAC, SE}),
          "a NEW-ENVIRON request for one variable is answered with that variable undefined");

    core.feedFromMud("Read <link href=\"https://mume.org/news\">the news</link> now.\r\n");
    core.feedFromMud("<tell>Bilbo tells you \xe2\x80\x98it\xe2\x80\x99s me\xe2\x80\x99</tell>\r\n");
    now += 400;
    core.tick(now);
    seen.take(core);
    check(seen.has("MMapper.Terminal.Output", R"(\u001b]8;;https://mume.org/news\u001b\\the news)"),
          "MUME's link is an OSC 8 hyperlink in the terminal");
    check(seen.has("MMapper.Log.Line", "Read the news now."), "the Log's line has no escape in it");
    check(seen.has("MMapper.Terminal.Output", "\xe2\x80\x98it\xe2\x80\x99s me"),
          "the terminal keeps MUME's typographic quotes");
    check(seen.has("MMapper.Xml.Element", "Bilbo tells you 'it's me'"),
          "the readers see them as ASCII quotes");
    seen.clear();

    core.feedFromMud("<prompt>* HP:Fine&gt;</prompt>" + bytes({IAC, GA}));
    seen.clear();
    std::ignore = core.takePackages();
    core.feedFromMud("\r\x1b[KYou flee head over heels.\r\n");
    seen.take(core);
    check(!seen.packages.empty() && seen.packages.front().name == "MMapper.Terminal.Output"
              && contains(seen.packages.front().json, R"("text":"\n")"),
          "text that overwrites a prompt still starts on a line of its own for a frontend");
    seen.clear();

    // MUME closes; a second connection, compressed with MCCP.
    core.disconnected();
    seen.take(core);
    check(seen.has("MMapper.Session.State", R"("upstream":"disconnected")"),
          "after disconnected(), Session.State says so");
    seen.clear();
#ifndef MMAPPER_NO_ZLIB
    core.connected();
    core.feedFromMud(bytes({IAC, WILL, GMCP, IAC, WILL, COMPRESS2}));
    const std::string toMud2 = core.takeToMud();
    check(contains(toMud2, bytes({IAC, DO, COMPRESS2})), "the core answers IAC DO COMPRESS2");
    check(contains(toMud2, "Core.Hello"), "the second connection negotiates GMCP again");
    const std::string compressed = bytes({IAC, SB, COMPRESS2, IAC, SE})
                                   + deflateAll(session(12350));
    for (size_t i = 0; i < compressed.size(); i += 53) {
        core.feedFromMud(std::string_view(compressed).substr(i, 53));
    }
    now += 400;
    core.tick(now);
    seen.take(core);
    check(seen.has("MMapper.Map.Position", R"("serverId":12350)"),
          "MCCP: Map.Position carries the server id 12350");
    check(seen.has("MMapper.Terminal.Output", "Gandalf tells the group"),
          "MCCP: Terminal.Output carries the inflated text");
#endif

    for (const std::string &line : core.takeLog()) {
        std::printf("log: %s\n", line.c_str());
    }
    for (int i = 0; i < 3000; ++i) {
        std::ignore = core.loadSyncMap("no-such-file-" + std::to_string(i), nullptr);
    }
    const std::vector<std::string> kept = core.takeLog();
    check(kept.size() <= 1000 && !kept.empty() && contains(kept.back(), "no-such-file-2999"),
          "the log nobody takes keeps its last lines only");

    std::printf("%d checks, %d failed\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
