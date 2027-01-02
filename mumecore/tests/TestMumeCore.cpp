// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 The MMapper Authors

#include "../../mumesync/tests/PackMap.h"
#include "../src/core/MumeCore.h"
#include "mumetext/XmlElement.h"
#include "mumetext/support/Pattern.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <fstream>
#include <string>
#include <string_view>
#include <thread>
#include <tuple>
#include <vector>

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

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

const std::string PROMPT = "<prompt>* HP:Fine&gt;</prompt>" + bytes({IAC, GA});
const std::string RENT
    = "Erienal stores your stuff in the safe, and helps you into your chamber.\r\n";
const std::string MENU = "Account> " + bytes({IAC, GA});

class Session final
{
private:
    mmapper::MumeCore m_core;
    int64_t m_now = 50000;

public:
    Seen seen;

    Session()
    {
        m_core.tick(m_now);
        m_core.sendFromFrontend("Core.Hello", R"({"client":"TestMumeCore","version":"1"})");
        subscribe();
        connect();
    }

    void subscribe()
    {
        m_core.sendFromFrontend(
            "Core.Supports.Set",
            R"(["MMapper.Session 1","MMapper.Terminal 1","MMapper.Map 1","MMapper.Log 1",)"
            R"("MMapper.Command 1","MMapper.Trade 1","MMapper.Inn 1","MMapper.Room 1",)"
            R"("MMapper.Char 1"])");
        seen.take(m_core);
    }
    void connect()
    {
        m_core.connected();
        feed(bytes({IAC, WILL, GMCP}));
    }
    void lose()
    {
        m_core.disconnected();
        seen.take(m_core);
    }
    void fail()
    {
        m_core.connectionFailed("reset by peer");
        seen.take(m_core);
    }
    void feed(const std::string &text)
    {
        m_core.feedFromMud(text);
        m_now += 400;
        m_core.tick(m_now);
        std::ignore = m_core.takeToMud();
        seen.take(m_core);
    }
    std::string passQuietPeriod()
    {
        std::this_thread::sleep_for(std::chrono::milliseconds(5100));
        m_now = std::max(m_now, m_core.nextTimerDueMs().value_or(m_now)) + 5100;
        m_core.tick(m_now);
        seen.take(m_core);
        return m_core.takeToMud();
    }
    std::string request(const std::string &name, const std::string &json)
    {
        m_core.sendFromFrontend(name, json);
        const std::string toMud = m_core.takeToMud();
        seen.take(m_core);
        return toMud;
    }
    void enter(const std::string &name, const std::string &room)
    {
        feed(gmcp(R"(Char.Name {"name":")" + name + R"("})") + gmcp("Room.Info " + room) + PROMPT);
    }
    [[nodiscard]] bool loadMap(const std::string &path) { return m_core.loadSyncMap(path); }
};

const std::string LIT = R"({"id":20,"name":"Common Room","environment":"building",)"
                        R"("exits":{"n":{"id":21}}})";
const std::string DARK = R"({"environment":"building","exits":{}})";

void echoTest()
{
    for (const bool failed : {false, true}) {
        const std::string how = failed ? " (a socket error)" : " (closed)";
        Session link;
        link.feed("Account pass phrase: " + bytes({IAC, WILL, '\x01', IAC, GA}));
        check(link.seen.has("MMapper.Session.State", R"("echo":false)"),
              ("echo is off at the pass phrase" + how).c_str());
        if (failed) {
            link.fail();
        } else {
            link.lose();
        }
        link.seen.clear();
        link.connect();
        check(link.seen.has("MMapper.Session.State", R"("echo":true)")
                  && !link.seen.has("MMapper.Session.State", R"("echo":false)"),
              ("a new connection starts with echo on" + how).c_str());
        link.enter("Tester", LIT);
        std::ignore = link.request("MMapper.Input.Command", R"({"id":"l","text":"look"})");
        check(link.seen.has("MMapper.Command.State", R"("state":"sent")"),
              ("and its typed lines are seen leaving" + how).c_str());
        link.feed("A common room.\r\n" + PROMPT);
        check(contains(link.request("MMapper.Trade.Request", R"({"id":"s","action":"shop.list"})"),
                       "list"),
              ("and its trade goes out" + how).c_str());
    }
}

void positionTest()
{
    const std::string path = "TestMumeCore.sync";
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
    std::ofstream{path, std::ios::binary} << packMap(map, {"20", "21"});
    Session game;
    check(game.loadMap(path), "a small map loads");
    std::remove(path.c_str());
    game.enter("Tester", LIT);
    check(game.seen.has("MMapper.Map.Position", R"("room":"20")"), "the first character is placed");
    game.seen.clear();
    game.subscribe();
    check(game.seen.has("MMapper.Map.Position", R"("room":"20")"), "and a late client is told");

    game.feed("You have been idle, and are pulled into a void.\r\n" + PROMPT);
    std::ignore = game.request("MMapper.Input.Command", R"({"id":"b","text":"stand"})");
    game.seen.clear();
    game.subscribe();
    check(game.seen.has("MMapper.Map.Position", R"("room":"20")"), "the void forgets no room");

    game.feed(gmcp("Room.Info " + LIT) + RENT + MENU);
    game.seen.clear();
    game.subscribe();
    check(!game.seen.has("MMapper.Map.Position"), "after a rent no room is named");
    game.feed(gmcp(R"(Char.Name {"name":"Other"})") + gmcp(R"(Event.Moved {"dir":"north"})"));
    check(!game.seen.has("MMapper.Map.Position"), "nor by what the first one left unread");
    game.feed(gmcp("Room.Info " + DARK) + PROMPT);
    check(game.seen.has("MMapper.Map.Position", R"("how":"searching")")
              && !game.seen.has("MMapper.Map.Position", R"("room":"20")"),
          "another character in the dark is not where the first one stood");
    game.seen.clear();
    game.feed(gmcp(R"(Room.Info {"name":"Upstairs","environment":"building","exits":{"s":{"id":20}}})")
              + "<room><name>Upstairs\r\n</name></room><exits>Exits: south.\r\n</exits>" + PROMPT);
    check(game.seen.has("MMapper.Map.Position", R"("exits":{"s":{"serverId":20)"),
          "a dim room without an id keeps the ids behind its exits");
    check(game.seen.has("MMapper.Map.Position", R"("room":"21")"), "and they place it");
}

void logTest()
{
    const std::string bell = "A bell rings far away.\r\n";
    const auto rule = [](const std::string &when) {
        return R"({"requestId":"r","rule":{"text":"A bell rings far away.","priority":9,"when":)"
               + when + "}}";
    };
    const std::string first = gmcp(R"(Char.StatusVars {"race":"Troll"})")
                              + gmcp(R"(Char.Vitals {"hp":400,"maxhp":400})")
                              + gmcp(R"(Group.Set [{"id":1,"name":"Tester","type":"you"},)"
                                     R"({"id":2,"name":"Bob","type":"ally"}])")
                              + PROMPT;
    const std::string ranked = R"("priority":9)";
    for (const std::string when : {R"({"race":["troll"]})", R"({"grouped":true})"}) {
        Session game;
        std::ignore = game.request("MMapper.Log.SetRule", rule(when));
        game.enter("Tester", LIT);
        game.feed(first + bell);
        check(game.seen.has("MMapper.Log.Line", ranked), ("the rule holds: " + when).c_str());
        game.feed("You have been idle, and are pulled into a void.\r\n" + PROMPT);
        game.seen.clear();
        game.feed(bell);
        check(game.seen.has("MMapper.Log.Line", ranked), ("and in the void: " + when).c_str());
        game.feed(RENT + MENU);
        game.enter("Other", LIT);
        game.seen.clear();
        game.feed(bell);
        check(!game.seen.has("MMapper.Log.Line", ranked),
              ("the next character starts without it: " + when).c_str());
        game.feed(first + bell);
        check(game.seen.has("MMapper.Log.Line", ranked), ("the rule itself stays: " + when).c_str());
        game.lose();
        game.connect();
        game.enter("Other", LIT);
        game.seen.clear();
        game.feed(bell);
        check(!game.seen.has("MMapper.Log.Line", ranked),
              ("nor does a new connection start with it: " + when).c_str());
    }
    Session game;
    std::ignore = game.request("MMapper.Log.SetRule", rule(R"({"hpDrop":0.5})"));
    game.enter("Tester", LIT);
    game.feed(first + RENT + MENU);
    game.seen.clear();
    game.feed(gmcp(R"(Char.Name {"name":"Other"})") + gmcp(R"(Char.Vitals {"hp":40,"maxhp":40})")
              + bell + PROMPT);
    check(game.seen.has("MMapper.Terminal.Output", "A bell rings")
              && !game.seen.has("MMapper.Log.Line", ranked),
          "40 hit points after another's 400 are no loss");
}

void markedInfoTest()
{
    Session game;
    const auto request = [&game]() {
        std::ignore = game.request("Core.Supports.Add", R"(["MMapper.Input 1"])");
        game.enter("Tester", LIT);
        game.feed(gmcp(R"(Char.Vitals {"hp":100,"maxhp":105})")
                  + gmcp(R"(Room.Chars.Set [])") + PROMPT);
        game.seen.clear();
        const auto sent = game.request("MMapper.Input.Quiet",
                                       R"({"id":"marked","text":"info","sheet":true})");
        check(sent.empty() && game.seen.has("MMapper.Command.State", R"("reason":"not quiet")"),
              "a marked read waits for quiet after entering a room");
        const auto cmd = game.passQuietPeriod();
        const auto start = cmd.find("info I");
        const auto end = cmd.find('[');
        if (start == std::string::npos || end == std::string::npos || end <= start + 5) {
            check(false, "marked sheet was sent");
            return std::string{};
        }
        const auto token = cmd.substr(start + 5, end - start - 5);
        return token
               + "[ Bree| known (5)| 301 | \x1b[32m51\x1b[0m | 29 | 15 | 22 |\r\n"
                 "8 | 99 | 105 | 24 | 50 | 91 | 120 ]"
               + token + "\r\n";
    };
    const auto old = request();
    if (old.empty()) {
        return;
    }
    game.feed(old.substr(0, 5));
    game.lose();
    game.connect();
    const auto reply = request();
    if (reply.empty()) {
        return;
    }
    game.feed(old);
    game.feed("<say>A stranger says 'wait'.</say>\r\n");
    game.feed(reply.substr(0, 3));
    game.feed(reply.substr(3, reply.size() - 9));
    game.feed(reply.substr(reply.size() - 6) + "A bell rings.\r\n" + PROMPT);
    check(game.seen.has("MMapper.Input.Reply", R"("sheet":{)")
              && game.seen.has("MMapper.Input.Reply", R"("ob":51)"),
          "split marked reply reaches the frontend as typed fields");
    check(game.seen.has("MMapper.Terminal.Output", old.substr(0, 11))
              && !game.seen.has("MMapper.Terminal.Output", reply.substr(0, 11))
              && game.seen.has("MMapper.Terminal.Output", "A bell rings.")
              && game.seen.has("MMapper.Terminal.Output", "A stranger"),
          "late and unrelated lines remain visible around a hidden sheet");

    const auto late = request();
    if (late.empty()) {
        return;
    }
    std::ignore = game.passQuietPeriod();
    check(game.seen.has("MMapper.Input.Reply", R"("reason":"timeout")"), "a marked read times out");
    game.seen.clear();
    game.feed(late + "A bell rings.\r\n" + PROMPT);
    const auto token = late.substr(0, 11);
    check(!game.seen.has("MMapper.Terminal.Output", token)
              && !game.seen.has("MMapper.Log.Line", token)
              && !game.seen.has("MMapper.Input.Reply", "sheet")
              && game.seen.has("MMapper.Terminal.Output", "A bell rings."),
          "an answer after the timeout is hidden and nothing more");
}

void markupTest()
{
    Session link;
    link.enter("Tester", LIT);
    link.feed("<room><name>Common Room</name>\r\n<description>A fire burns.\r\nIt is");
    link.feed("<exi");
    link.lose();
    link.connect();
    link.seen.clear();
    link.feed("Welcome back to the land.\r\n");
    check(link.seen.has("MMapper.Terminal.Output", "Welcome back"),
          "a tag cut by a lost link swallows nothing of the next connection");
    link.enter("Tester", LIT);
    link.seen.clear();
    link.feed("A bell rings far away.\r\n");
    check(link.seen.has("MMapper.Log.Line", "A bell rings")
              && !link.seen.has("MMapper.Log.Line", R"("room")"),
          "nor is its text read as the last room's");
}

void rentOfferTest()
{
    Session game;
    game.enter("Tester", LIT);
    game.feed(gmcp(R"(Room.Chars.Set [{"id":1,"name":"Erienal","type":"npc"}])"));
    game.seen.clear();
    game.feed("<tell>Erienal tells you 'It will cost you 27 copper pennies per day.'</tell>\r\n"
              + RENT + MENU);
    check(game.seen.has("MMapper.Inn.Offer", "27 copper"), "the price said at the rent is told");
}

void check(const bool ok, const std::string &what)
{
    check(ok, what.c_str());
}

struct Placed final
{
    mmapper::MumeCore core;
    int64_t now = 60000;
    std::string sent;
    int gaveNothing = 0;
    std::vector<mmapper::MumeCore::Package> made;

    Placed()
    {
        core.tick(now);
        core.sendFromFrontend("Core.Hello", R"({"client":"places"})");
        core.sendFromFrontend("Core.Supports.Set",
                              R"(["Char 1","Comm 1","Room 1","MMapper.Terminal 1","MMapper.Log 1",)"
                              R"("MMapper.Xml 1","MMapper.Command 1","MMapper.Char 1",)"
                              R"("MMapper.Session 1","MMapper.Input 1","MMapper.Combat 1"])");
        core.keepFromMud(true);
        core.connected();
        take();
        made.clear();
    }
    void take()
    {
        for (auto &package : core.takePackages()) {
            made.push_back(std::move(package));
        }
    }
    void feed(const std::string_view read)
    {
        core.feedFromMud(read);
        const int64_t at = core.fromMudAt();
        const std::string kept = core.takeFromMud();
        if (at != static_cast<int64_t>(sent.size())) {
            check(false, "every read says where it begins, also one that gave nothing");
        }
        gaveNothing += kept.empty() ? 1 : 0;
        sent += kept;
        take();
    }
    std::string bytesOf(const std::string_view name, const std::string_view words) const
    {
        for (const auto &package : made) {
            if (package.name == name && contains(package.json, words)) {
                if (package.cause != "line" && package.cause != "telnet") {
                    return "cause " + package.cause;
                }
                if (package.from < 0 || package.to < package.from
                    || package.to > static_cast<int64_t>(sent.size())) {
                    return "no place";
                }
                return sent.substr(static_cast<size_t>(package.from),
                                   static_cast<size_t>(package.to - package.from));
            }
        }
        return "no package";
    }
};

void xmlCoverageTest()
{
#define XML_NAME(upper, name, category) name,
    const char *names[] = {XFOREACH_XML_TAG(XML_NAME) "future_tag"};
#undef XML_NAME
    Placed placed;
    placed.feed(bytes({IAC, WILL, GMCP}) + PROMPT);
    for (const std::string name : names) {
        placed.made.clear();
        const std::string line = "<" + name
                                 + " test=\"probe\">same <probe_child>same</probe_child></" + name
                                 + ">\r\n";
        const size_t split = line.size() / 2;
        placed.feed(std::string_view(line).substr(0, split));
        placed.feed(line.substr(split) + PROMPT);
        int trees = 0;
        for (const auto &pkg : placed.made) {
            if (pkg.name != "MMapper.Xml.Element" || !contains(pkg.json, "probe_child")) {
                continue;
            }
            ++trees;
            const auto obj = QJsonDocument::fromJson(QByteArray::fromStdString(pkg.json)).object();
            const auto children = obj["children"].toArray();
            check(obj["tag"].toString().toStdString() == name
                      && obj["attributes"].toObject()["test"] == QStringLiteral("probe")
                      && obj["text"] == QStringLiteral("same same") && children.size() == 1
                      && children.at(0)["tag"] == QStringLiteral("probe_child")
                      && children.at(0)["text"] == QStringLiteral("same"),
                  "nested XML survives as one tree for " + name);
        }
        check(trees == 1 && placed.bytesOf("MMapper.Xml.Element", "probe_child") == line,
              "one XML origin across split input for " + name);
    }

    placed.made.clear();
    placed.feed("<object>closed</object><em>orphan</xml>\r\n<object>next</object>\r\n" + PROMPT);
    check(placed.bytesOf("MMapper.Xml.Element", "closed") != "no package"
              && placed.bytesOf("MMapper.Xml.Element", "orphan") == "no package"
              && placed.bytesOf("MMapper.Xml.Element", "next") == "<object>next</object>\r\n",
          "XML loss drops unfinished elements and keeps completed and subsequent ones");

    placed.made.clear();
    const std::string remote = "[remote] <object>special probe</object>\r\n";
    const std::string first = "[remote] <tell>wrapped\r\n";
    const std::string last = "words</tell>\r\n";
    placed.feed("You feel aware of this room.\r\n" + remote + first + last
                + "<object>local probe</object>\r\n" + PROMPT);
    int watched = 0;
    for (const auto &pkg : placed.made) {
        if (pkg.name != "MMapper.Xml.Element") {
            continue;
        }
        const auto obj = QJsonDocument::fromJson(QByteArray::fromStdString(pkg.json)).object();
        if (contains(pkg.json, "local probe")) {
            check(obj["tag"] == QStringLiteral("object"), "a local object remains local");
        } else if (contains(pkg.json, "special probe") || contains(pkg.json, "wrapped")) {
            ++watched;
            const auto tag = contains(pkg.json, "wrapped") ? QStringLiteral("tell")
                                                           : QStringLiteral("object");
            check(obj["tag"] == QStringLiteral("watch")
                      && obj["category"] == QStringLiteral("unknown")
                      && obj["attributes"].toObject()["label"] == QStringLiteral("remote")
                      && obj["children"].toArray().at(0)["tag"] == tag,
                  "remote XML appears only under its watch label");
        }
    }
    check(watched == 2 && placed.bytesOf("MMapper.Xml.Element", "special probe") == remote
              && placed.bytesOf("MMapper.Xml.Element", "wrapped") == first + last
              && placed.bytesOf("MMapper.Xml.Element", "local probe")
                     == "<object>local probe</object>\r\n",
          "watched trees keep their own sources over wrapped speech and release the next line");

    placed.made.clear();
    const std::string watchedHeal = "[remote] <em>start\r\n*a Man* heals *an Elf*.\r\nend</em>\r\n";
    const std::string watchedMove = "[remote] <em>start\r\nA pony has arrived from the east.\r\n"
                                    "end</em><object>next local</object>\r\n";
    placed.feed(watchedHeal + watchedMove + "<object>still local</object>\r\n" + PROMPT);
    check(placed.bytesOf("MMapper.Xml.Element", "heals") == watchedHeal
              && placed.bytesOf("MMapper.Xml.Element", "A pony") == watchedMove
              && placed.bytesOf("MMapper.Combat.Event", "heal") == "no package"
              && placed.bytesOf("MMapper.Xml.Element", R"("tag":"move_in")") == "no package",
          "middle lines of watched markup produce no local combat or movement");
    int locals = 0;
    for (const auto &pkg : placed.made) {
        if (pkg.name == "MMapper.Xml.Element" && contains(pkg.json, "local")
            && !contains(pkg.json, R"("tag":"watch")")) {
            ++locals;
        }
    }
    check(locals == 2, "local markup resumes immediately after the watched closing tag");
    placed.feed("*a Man* heals *an Elf*.\r\n" + PROMPT);
    check(placed.bytesOf("MMapper.Combat.Event", "heal") != "no package",
          "the same healing words outside a watch remain a local event");
}

QString xmlPlaces(const std::string &json, const QString &key)
{
    const QJsonObject obj = QJsonDocument::fromJson(QByteArray::fromStdString(json)).object();
    QString text = obj[key].toString();
    text.remove(QStringLiteral("\x1b[31m")).remove(QStringLiteral("\x1b[0m"));
    QStringList out;
    for (const QJsonValue &value : obj["xml"].toArray()) {
        const QJsonObject at = value.toObject();
        const int start = at["start"].toInt();
        const int end = at["end"].toInt();
        out.append(QStringLiteral("%1@%2:%3%4%5")
                       .arg(at["tag"].toString())
                       .arg(start)
                       .arg(text.mid(start, end - start).trimmed(),
                            at["continued"].toBool() ? QStringLiteral("<") : QString{},
                            at["open"].toBool() ? QStringLiteral(">") : QString{}));
    }
    return out.join(QStringLiteral("|"));
}

void xmlRangesTest()
{
    const std::string say = "\xc3\xa9 gold &lt;\x1b[31m <say>Kili says 'gold <future_tag>gold\x1b[0m"
                            "</future_tag>'</say> gold\r\n";
    const std::string tellFirst = "<tell>Gandalf tells you 'one\r\n";
    const std::string tellLast = "one'</tell> one\r\n";
    const std::string whole = bytes({IAC, WILL, GMCP}) + PROMPT + say + tellFirst + tellLast
                              + "gold\r\n" + PROMPT;
    const auto placesOf = [](const Placed &placed, const char *const name, const char *const words) {
        for (const auto &package : placed.made) {
            if (package.name == name && contains(package.json, words)) {
                return xmlPlaces(package.json,
                                 std::string_view(name) == "MMapper.Log.Line"
                                     ? QStringLiteral("plain")
                                     : QStringLiteral("text"));
            }
        }
        return QStringLiteral("no package");
    };
    const QString sayPlaces = QStringLiteral("say@9:Kili says 'gold gold'|future_tag@25:gold");
    for (size_t cut = 0; cut <= whole.size(); ++cut) {
        Placed placed;
        placed.feed(std::string_view(whole).substr(0, cut));
        placed.feed(std::string_view(whole).substr(cut));
        const bool ok = placesOf(placed, "MMapper.Terminal.Output", "Kili says") == sayPlaces
                        && placesOf(placed, "MMapper.Terminal.Output", "Gandalf")
                               == QStringLiteral("tell@0:Gandalf tells you 'one>")
                        && placesOf(placed, "MMapper.Terminal.Output", "one' one")
                               == QStringLiteral("tell@0:one'<")
                        && placesOf(placed, "MMapper.Terminal.Output", R"("text":"gold)").isEmpty()
                        && placesOf(placed, "MMapper.Log.Line", "Gandalf")
                               == QStringLiteral("tell@0:Gandalf tells you 'one one'");
        if (!ok) {
            check(false, "exact tag ranges (cut at " + std::to_string(cut) + ")");
        }
    }
    Placed placed;
    placed.feed(whole);
    check(placesOf(placed, "MMapper.Log.Line", "Kili says") == sayPlaces,
          "the Log's line has the ranges of its plain text");
    QJsonObject tree;
    QJsonObject line;
    for (const auto &package : placed.made) {
        const auto obj = QJsonDocument::fromJson(QByteArray::fromStdString(package.json)).object();
        if (package.name == "MMapper.Xml.Element" && obj["tag"] == QStringLiteral("say")) {
            tree = obj;
        } else if (package.name == "MMapper.Terminal.Output"
                   && contains(package.json, "Kili says")) {
            line = obj;
        }
    }
    const QJsonArray places = line["xml"].toArray();
    check(places.size() == 2 && tree["id"].toInteger() > 0 && places.at(0)["id"] == tree["id"]
              && places.at(1)["id"] == tree["children"].toArray().at(0)["id"]
              && places.at(1)["parent"] == tree["id"],
          "a range names the element of the tree it belongs to");

    placed.made.clear();
    placed.feed("<em>lost</xml> gold\r\n<object>gold</object> gold\r\n" + PROMPT);
    check(placesOf(placed, "MMapper.Terminal.Output", "lost gold") == QStringLiteral("em@0:lost")
              && placesOf(placed, "MMapper.Terminal.Output", "gold gold")
                     == QStringLiteral("object@0:gold"),
          "an XML loss ends the range where it was and the next line starts clean");

    placed.made.clear();
    placed.feed("You feel aware of this room.\r\n[remote] <say>gold</say> gold\r\n" + PROMPT);
    check(placesOf(placed, "MMapper.Terminal.Output", "[remote]") == QStringLiteral("say@9:gold")
              && placesOf(placed, "MMapper.Log.Line", "gold gold") == QStringLiteral("say@0:gold"),
          "a watched line's ranges count from its own words");
}

void originTest()
{
    const std::string blow = "<hit>A cave troll bashes you!</hit>\r\n";
    const std::string vitals = gmcp(R"(Char.Vitals {"hp":77})");
    const std::string tellFirst = "<tell>Gandalf tells you 'one\r\n";
    const std::string tellLast = "two'</tell>\r\n";
    const std::string plain = "Nothing is here.\n";
    const std::string whole = bytes({IAC, WILL, GMCP}) + "Before.\r\n" + PROMPT + blow + vitals
                              + tellFirst + tellLast + plain + PROMPT;
    for (size_t cut = 0; cut <= whole.size(); ++cut) {
        Placed placed;
        placed.feed(std::string_view(whole).substr(0, cut));
        placed.feed(std::string_view(whole).substr(cut));
        const std::string at = " (cut at " + std::to_string(cut) + ")";
        const auto same =
            [&](const char *const name, const char *const words, const std::string &wanted) {
                const std::string got = placed.bytesOf(name, words);
                if (got != wanted) {
                    check(false, std::string(name) + " " + words + at + ": " + got);
                }
            };
        if (placed.sent != whole) {
            check(false, "every byte is kept" + at);
        }
        same("MMapper.Terminal.Output", "cave troll", blow);
        same("MMapper.Xml.Element", "cave troll", blow);
        same("Char.Vitals", "77", vitals);
        same("MMapper.Terminal.Output", "two", tellLast);
        same("MMapper.Xml.Element", "one", tellFirst + tellLast);
        same("MMapper.Log.Line", "one", tellFirst + tellLast);
        same("MMapper.Terminal.Output", "Nothing is here", plain);
        same("MMapper.Terminal.Output", "HP:Fine", PROMPT);
        for (const auto &package : placed.made) {
            if (package.from > static_cast<int64_t>(whole.find(blow)) && package.cause == "line"
                && package.since != static_cast<int64_t>(whole.find(blow))) {
                check(false, "the lines since the last prompt begin at the blow" + at);
            }
        }
    }

    check(true, "every cut of a session was traced");

#ifndef MMAPPER_NO_ZLIB
    const std::string offered = bytes({IAC, WILL, GMCP, IAC, WILL, COMPRESS2});
    const std::string startsMccp = bytes({IAC, SB, COMPRESS2, IAC, SE});
    const std::string packed = startsMccp + deflateAll(whole);
    for (const size_t size : {size_t{1}, size_t{2}, size_t{7}, size_t{50}}) {
        Placed placed;
        placed.feed(offered);
        for (size_t at = 0; at < packed.size(); at += size) {
            placed.feed(std::string_view(packed).substr(at, size));
        }
        const std::string reads = " (compressed, reads of " + std::to_string(size) + ")";
        check(placed.sent == offered + startsMccp + whole, "every byte is kept" + reads);
        check(placed.bytesOf("MMapper.Terminal.Output", "cave troll") == blow
                  && placed.bytesOf("Char.Vitals", "77") == vitals
                  && placed.bytesOf("MMapper.Log.Line", "one") == tellFirst + tellLast,
              "every line names its bytes" + reads);
        check(size > 1 || placed.gaveNothing > 0, "some reads gave nothing yet" + reads);
    }
#endif

    Placed quiet;
    quiet.feed(bytes({IAC, WILL, GMCP}) + gmcp(R"(Char.Name {"name":"Tester"})")
               + gmcp(R"(Room.Info {"id":12345,"name":"A Shop","exits":{}})") + PROMPT);
    quiet.made.clear();
    quiet.core.sendFromFrontend("MMapper.Input.Quiet", R"({"id":"q-1","text":"prac"})");
    std::ignore = quiet.core.takeToMud();
    quiet.take();
    check(!quiet.made.empty() && quiet.made.front().cause == "frontend",
          "what a command caused says so");
    const std::string other = "<weather>It starts to rain.</weather>\r\n";
    quiet.feed("You have 1 practice session left.\r\n" + other + PROMPT);
    check(quiet.bytesOf("MMapper.Terminal.Output", "starts to rain") == other,
          "a line held back for a quiet command keeps its place: "
              + quiet.bytesOf("MMapper.Terminal.Output", "starts to rain"));

    Placed off;
    off.core.keepFromMud(false);
    off.feed(whole);
    check(std::all_of(off.made.begin(),
                      off.made.end(),
                      [](const auto &package) {
                          return package.cause.empty() && package.from < 0 && package.to < 0;
                      }),
          "no place and no cause while nobody asks");
}

} // namespace

int main()
{
    int64_t now = 50000;
    mmapper::MumeCore core;
    std::printf("patterns: %lld listed, %lld prepared\n",
                static_cast<long long>(mumetext::Pattern::listedCount()),
                static_cast<long long>(mumetext::Pattern::preparedCount()));
    check(mumetext::Pattern::listedCount() > 1000, "the core's patterns list themselves");
    check(mumetext::Pattern::preparedCount() == mumetext::Pattern::listedCount(),
          "once a core exists every listed pattern is prepared");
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

    core.feedFromMud("Tesin finishes gathering the wood into a pile and sets it on fire.\r\n"
                     "A warm fire lights the place.\r\n"
                     "<prompt>* HP:Fine&gt;</prompt>"
                     + bytes({IAC, GA}));
    now += 400;
    core.tick(now);
    seen.take(core);
    check(seen.has("MMapper.Room.Contents", "A small campfire burns here, its low flames"),
          "a campfire made here joins Room.Contents at the prompt");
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
    core.feedFromMud("a line before anyone listens\r\n");
    check(core.takeFromMud().empty(), "MUME's bytes are not kept unless asked for");
    core.keepFromMud(true);
    const std::string offered = bytes({IAC, WILL, GMCP, IAC, WILL, COMPRESS2});
    core.feedFromMud(offered);
    const std::string toMud2 = core.takeToMud();
    check(contains(toMud2, bytes({IAC, DO, COMPRESS2})), "the core answers IAC DO COMPRESS2");
    check(contains(toMud2, "Core.Hello"), "the second connection negotiates GMCP again");
    const std::string startsMccp = bytes({IAC, SB, COMPRESS2, IAC, SE});
    const std::string odd = "caf\xe9 \xff\xff \x01\x1b[0m\r\n" + std::string(1, '\0');
    const std::string plain = session(12350) + odd;
    const std::string compressed = startsMccp + deflateAll(plain);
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
    check(core.takeFromMud() == offered + startsMccp + plain,
          "MUME's bytes come out exact: decompressed, telnet, GMCP and odd bytes as they were");
    check(core.takeFromMud().empty(), "and are taken once");
    core.keepFromMud(false);
    core.feedFromMud(PROMPT);
    check(core.takeFromMud().empty(), "stopped, nothing is kept");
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

    echoTest();
    positionTest();
    logTest();
    markedInfoTest();
    markupTest();
    rentOfferTest();
    xmlCoverageTest();
    originTest();
    xmlRangesTest();

    check(mumetext::Pattern::lateCount() == 0,
          "no pattern was built after the start except from data (Pattern::fromData)");

    std::printf("%d checks, %d failed\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
