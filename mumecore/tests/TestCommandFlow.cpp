// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 The MMapper Authors

#include "../src/core/MumeCore.h"

#include <chrono>
#include <cstdint>
#include <cstdio>
#include <string>
#include <string_view>
#include <thread>
#include <tuple>
#include <vector>

namespace {

int g_failures = 0;
int g_checks = 0;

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
const std::string ECHO_OFF = "\xff\xfb\x01";
const std::string ECHO_ON = "\xff\xfc\x01";
const std::string STATE = "MMapper.Command.State";

int64_t g_nextNow = 50000;

class Game final
{
private:
    mmapper::MumeCore m_core;
    std::vector<mmapper::MumeCore::Package> m_packages;
    int64_t m_now = 0;

    void tickNow()
    {
        if (m_now > g_nextNow) {
            g_nextNow = m_now;
        } else {
            m_now = g_nextNow;
        }
        m_core.tick(m_now);
    }

public:
    explicit Game(const std::string &command = R"("MMapper.Command 1",)")
        : m_now{g_nextNow}
    {
        tickNow();
        m_core.sendFromFrontend("Core.Hello", R"({"client":"TestCommandFlow","version":"1"})");
        m_core.sendFromFrontend("Core.Supports.Set",
                                "[" + command
                                    + R"("MMapper.Session 1","MMapper.Terminal 1",)"
                                      R"("MMapper.Char 1","MMapper.Shop 1","MMapper.Guild 1",)"
                                      R"("MMapper.Combat 1","MMapper.Room 1",)"
                                      R"("MMapper.Trade 1","MMapper.Input 1","MMapper.Log 1",)"
                                      R"("Room 1","Char 1"])");
        m_core.connected();
        std::ignore = m_core.takeToMud();
        feed("\xff\xfb\xc9");
    }

    void enter()
    {
        feed(gmcp(R"(Char.Name {"name":"Tester","fullname":"Tester the Hobbit"})")
             + gmcp(R"(Room.Info {"id":12345,"name":"A Shop","area":"Bree",)"
                    R"("environment":"building","exits":{"n":{"id":12346,"name":"gate"}}})")
             + gmcp(R"(Room.Chars.Set [{"id":1,"name":"armourer","type":"npc"},)"
                    R"({"id":2,"name":"Bob","type":"ally"}])")
             + PROMPT);
        m_packages.clear();
    }
    std::string feed(const std::string &bytes)
    {
        m_core.feedFromMud(bytes);
        m_now += 100;
        tickNow();
        const auto sent = m_core.takeToMud();
        take();
        return sent;
    }
    void advance(const int64_t ms)
    {
        for (int64_t passed = 0; passed < ms; passed += 250) {
            m_now += 250;
            tickNow();
        }
        take();
    }
    std::string request(const std::string &name, const std::string &json)
    {
        m_core.sendFromFrontend(name, json);
        const std::string toMud = m_core.takeToMud();
        take();
        return toMud;
    }
    void stall(const std::string &id, const std::string &text, const int64_t ms)
    {
        m_core.sendFromFrontend("MMapper.Input.Command",
                                R"({"id":")" + id + R"(","text":")" + text + R"("})");
        for (int64_t passed = 0; passed < ms; passed += 250) {
            m_now += 250;
            tickNow();
        }
        take();
    }
    std::string bytes() { return m_core.takeToMud(); }
    void lose()
    {
        m_core.disconnected();
        take();
    }
    std::string input(const std::string &id, const std::string &text)
    {
        return request("MMapper.Input.Command",
                       R"({"id":")" + id + R"(","sender":"button","text":")" + text + R"("})");
    }
    void subscribeAgain(const std::string &list)
    {
        m_packages.clear();
        std::ignore = request("Core.Supports.Add", list);
    }
    [[nodiscard]] std::string last(const std::string &id) const
    {
        for (auto it = m_packages.rbegin(); it != m_packages.rend(); ++it) {
            if (it->name == STATE && it->json.find(R"("id":")" + id + R"(")") != std::string::npos) {
                return it->json;
            }
        }
        return {};
    }
    [[nodiscard]] bool is(const std::string &id, const std::string &state) const
    {
        return last(id).find(R"("state":")" + state + R"(")") != std::string::npos;
    }
    [[nodiscard]] bool says(const std::string &id, const std::string &words) const
    {
        return last(id).find(words) != std::string::npos;
    }
    [[nodiscard]] std::string lastPackage(const std::string_view name) const
    {
        for (auto it = m_packages.rbegin(); it != m_packages.rend(); ++it) {
            if (it->name == name) {
                return it->json;
            }
        }
        return {};
    }
    [[nodiscard]] std::string lastPackageContaining(const std::string_view name,
                                                    const std::string_view needle) const
    {
        for (auto it = m_packages.rbegin(); it != m_packages.rend(); ++it) {
            if (it->name == name && it->json.find(needle) != std::string::npos) {
                return it->json;
            }
        }
        return {};
    }
    [[nodiscard]] std::string logged() const
    {
        const std::string key = R"("plain":")";
        std::string lines;
        for (const auto &package : m_packages) {
            const size_t at = package.name == "MMapper.Log.Line" ? package.json.find(key)
                                                                 : std::string::npos;
            if (at != std::string::npos) {
                const size_t from = at + key.size();
                lines += package.json.substr(from, package.json.find('"', from) - from) + "|";
            }
        }
        return lines;
    }
    void clearPackages() { m_packages.clear(); }
    [[nodiscard]] int count(const std::string_view name, const std::string_view needle = {}) const
    {
        int found = 0;
        for (const auto &package : m_packages) {
            found += package.name == name && package.json.find(needle) != std::string::npos ? 1 : 0;
        }
        return found;
    }
    [[nodiscard]] int anywhere(const std::string_view needle) const
    {
        int found = 0;
        for (const auto &package : m_packages) {
            found += package.json.find(needle) != std::string::npos ? 1 : 0;
        }
        return found;
    }

private:
    void take()
    {
        for (auto &package : m_core.takePackages()) {
            m_packages.push_back(std::move(package));
        }
    }
};

void lookTest()
{
    Game game;
    game.enter();
    check(game.input("t-1", "look") == "look\r\n" || game.is("t-1", "sent"), "look leaves at once");
    check(game.count(STATE, R"("state":"waiting")") == 1, "it was waiting first");
    check(game.is("t-1", "sent"), "it is sent");
    game.feed("<room><name>The Common Room</name>\r\n"
              "<description>A round table stands here.\r\n</description></room>"
              + PROMPT);
    check(game.is("t-1", "done") && game.says("t-1", R"("ground":"order")"),
          "the room answers it by order: " + game.last("t-1"));
    check(game.says("t-1", "The Common Room"), "with the room's text");
    std::ignore = game.input("n-1", "north");
    game.feed("<movement dir=north/><room><name>The Gate</name>\r\n</room>" + PROMPT);
    check(game.is("n-1", "done"), "a step is answered by its room");
    std::ignore = game.input("s-1", "say hello");
    game.feed("<say>You say 'hello'</say>\r\n" + PROMPT);
    check(game.is("s-1", "done"), "a say is answered by its echo");
}

void hiddenReadTest()
{
    Game game;
    game.enter();
    std::ignore = game.request("MMapper.Input.Quiet", R"({"id":"q-1","text":"prac"})");
    check(game.is("q-1", "sent") && game.says("q-1", R"("sender":"read")"), "a hidden prac is sent");
    game.feed("\r\nThe lamp-lighter lights the lamp.\r\n" + PROMPT);
    check(game.is("q-1", "sent"), "the lamp-lighter does not answer it");
    check(game.count("MMapper.Terminal.Output", "lamp-lighter") == 1, "and is shown");
    game.feed("You have 1 practice session left.\r\n"
              "Skill / Spell          Knowledge  Difficulty  Class       Mana  Casting time\r\n"
              "Climb                  Good       Very easy   None       \r\n"
              + PROMPT);
    check(game.is("q-1", "done") && game.says("q-1", R"("ground":"words")"),
          "the table answers it by its words: " + game.last("q-1"));
    check(game.count("MMapper.Input.Reply", R"("status":"done")") == 1, "and the reply comes");
    check(game.count("MMapper.Terminal.Output", "Climb") == 0, "and the table stays hidden");
}

void boundedContainerTest()
{
    Game game;
    game.enter();
    const auto answer = [&game](std::string wire) -> std::string {
        const auto offset = wire.find("%l");
        if (!wire.starts_with("info B") || offset == std::string::npos) {
            check(false, "expected boundary, received " + wire);
            return {};
        }
        wire.replace(offset, 2, "12");
        const auto next = game.feed(wire.substr(5) + PROMPT);
        const auto token = wire.substr(5, 17);
        check(game.count("MMapper.Terminal.Output", token) == 0 && game.count(STATE, token) == 0,
              "boundary remains hidden");
        return next;
    };
    const auto open = game.request(
        "MMapper.Input.Quiet",
        R"({"id":"bag","text":"examine inventory.2.backpack","container":true,"bracket":true})");
    check(answer(open) == "examine inventory.2.backpack\r\n", "examine the second backpack once");
    const auto close = game.feed("backpack (carried) :\r\na lantern\r\n" + PROMPT);
    const auto listing = game.lastPackage("MMapper.Char.Container");
    check(listing.find("inventory.2.backpack") != std::string::npos,
          "exact target in typed listing " + listing);
    check(answer(close).empty(), "no extra read");
    const auto reply = game.lastPackage("MMapper.Input.Reply");
    check(reply.find(R"("processed":true)") != std::string::npos
              && reply.find(R"("complete":true)") != std::string::npos,
          "processed complete container " + reply);
}

void buyTest()
{
    Game game;
    game.enter();
    std::ignore = game.request("MMapper.Trade.Request",
                               R"({"id":"b","action":"shop.buy","number":3})");
    check(game.is("b#1", "sent") && game.says("b#1", R"("costs":true)"), "a purchase is sent");
    game.feed("<movement>A dwarf has arrived from the west.</movement>\r\n" + PROMPT);
    check(game.is("b#1", "sent"), "an arrival does not answer it: " + game.last("b#1"));
    game.feed("<tell>Bob tells you 'That will be 2 gold.'</tell>\r\n" + PROMPT);
    check(game.is("b#1", "sent"), "a player's tell does not answer it");
    game.feed("You can't carry that many items.\r\n" + PROMPT);
    check(game.is("b#1", "unclear") && game.says("b#1", "You can't carry that many items."),
          "an unknown refusal makes it unclear at once with MUME's words: " + game.last("b#1"));
    check(game.count("MMapper.Trade.Operation", "no clear answer") == 0, "its operation listens");
    check(game.count("MMapper.Trade.Operation", R"("status":"failed")") == 0, "never as failed");
}

void okTest()
{
    Game game;
    game.enter();
    std::ignore = game.input("l", "label 1 sword");
    std::ignore = game.input("p", "prac");
    std::ignore = game.input("g", "give coin bob");
    game.feed("Ok.\r\n" + PROMPT);
    check(game.is("l", "done") && game.is("p", "sent") && game.is("g", "sent"),
          "one Ok answers the oldest line only");
    game.feed("Ok.\r\n" + PROMPT);
    check(game.is("p", "sent"), "an Ok is no answer to prac");
    check(game.is("g", "unclear") && game.says("g", R"("answer":["Ok."])"),
          "an Ok does not prove a gift: " + game.last("g"));
}

void itemTest()
{
    Game game;
    game.enter();
    std::ignore = game.input("i-1", "get helm");
    game.feed("You get a helm.\r\n" + PROMPT);
    check(game.is("i-1", "done") && game.says("i-1", R"("ground":"words")"),
          "taking an item is known by its words: " + game.last("i-1"));
    check(game.count("MMapper.Char.Command", R"("id":"i-1")") >= 2,
          "Char.Command carries the same id");
}

void passwordTest()
{
    Game game;
    std::ignore = game.input("name", "Tester");
    game.feed("Account pass phrase: " + ECHO_OFF + "\xff\xf9");
    std::ignore = game.input("pass", "opensesame");
    game.feed(ECHO_ON + "\r\nWelcome.\r\n" + PROMPT);
    check(game.count(STATE) == 0, "no Command.State before the character is in the game");
    check(game.anywhere("opensesame") == 0, "the password is in no package");
    game.enter();
    std::ignore = game.input("change", "change password");
    game.feed("New password: " + ECHO_OFF + "\xff\xf9");
    std::ignore = game.input("secret", "opensesame");
    check(game.last("secret").empty(), "hidden typing in the game is not listed");
    game.subscribeAgain(R"(["MMapper.Command 1"])");
    check(game.anywhere("opensesame") == 0, "nor told to a client that subscribes later");
    game.feed(ECHO_ON + "\r\nChanged.\r\n" + PROMPT);
    check(game.anywhere("opensesame") == 0, "nor after the typing shows again");
    std::ignore = game.input("later", "look");
    check(game.is("later", "sent"), "the list goes on afterwards");
}

void subscriptionTest()
{
    Game game{""};
    game.enter();
    std::ignore = game.input("a", "look");
    check(game.count(STATE) == 0, "no Command.State without the subscription");
    game.subscribeAgain(R"(["MMapper.Command 1"])");
    check(game.is("a", "sent") && game.count(STATE) == 1, "a late subscriber is told what is open");
    std::ignore = game.request("MMapper.Command.Drop", R"({"id":"a"})");
    check(game.count(STATE) == 2 && game.is("a", "sent"), "a line that left cannot be taken back");
    std::ignore = game.request("MMapper.Command.Drop", R"({"id":"nobody"})");
    check(game.count("MMapper.Session.Error", "unknown-command") == 1, "an unknown id is an error");
    std::ignore = game.request("MMapper.Trade.Request",
                               R"({"id":"s","action":"shop.sell","items":["helm","coif"]})");
    std::ignore = game.request("MMapper.Command.Drop", R"({"id":"s#2"})");
    check(game.says("s#2", "taken back"), "a waiting step can be taken back");
}

void stalledConnectionTest()
{
    Game game;
    game.enter();
    game.stall("b", "buy 3", 7000);
    check(game.count(STATE, R"("state":"dropped")") == 0, "a stalled line is never dropped");
    check(game.is("b", "sent") && game.says("b", R"("mayHaveHappened":true)"),
          "it counts as sent before the host takes it: " + game.last("b"));
    check(game.bytes() == "buy 3\r\n", "then its bytes go out, once");
    check(game.bytes().empty(), "and not again");
    game.stall("c", "buy 4", 250);
    std::ignore = game.request("MMapper.Trade.Request",
                               R"({"id":"s","action":"shop.sell","items":["helm","coif"]})");
    game.lose();
    check(game.is("c", "unclear") && game.is("s#1", "unclear"), "a lost link: sent is unclear");
    check(game.is("s#2", "dropped"), "and what the core still held is dropped");
    check(game.bytes().empty(), "nothing is sent after that");
}

void oddLettersTest()
{
    Game game;
    game.enter();
    for (const std::string line : {"say \xc5\x82", "say \xe2\x80\x94", "say \xf0\x9f\x90\x89"}) {
        std::ignore = game.input("o" + line, line);
        check(game.is("o" + line, "sent"), "a line with odd letters is found again");
    }
    check(game.count(STATE, R"("sender":"other")") == 0, "and is not taken for another one");
}

void retireTest()
{
    Game game;
    game.enter();
    std::ignore = game.request("MMapper.Trade.Request", R"({"id":"r","action":"inn.retire"})");
    game.feed("If you retire now, you will not be able to unretire for 7 days. If you really "
              "want to retire, please repeat that request.\r\n"
              + PROMPT);
    check(game.says("r#1", "asks to repeat"), "the keeper asks: " + game.last("r#1"));
    game.feed("Barliman stores your stuff in the safe, and helps you to your retirement home.\r\n"
              "Account> \xff\xf9");
    check(game.is("r#2", "done") && game.says("r#2", R"("ground":"state")"),
          "the second one is done by the state: " + game.last("r#2"));
    check(game.count("MMapper.Trade.Operation", R"("status":"done")") == 1, "and its dialog");

    Game death;
    death.enter();
    std::ignore = death.input("r", "rent");
    death.feed("You are dead! Sorry...\r\nAccount> \xff\xf9");
    check(death.is("r", "unclear") && death.says("r", "left the game"),
          "a death is no rent: " + death.last("r"));
}

void refusedCommandsTest()
{
    Game storeGame;
    storeGame.enter();
    std::ignore = storeGame.input("s-1", "store armour");
    storeGame.feed("Your mind is too full to store it.\r\n" + PROMPT);
    check(storeGame.count("MMapper.Combat.Event", R"("kind":"stored")") == 0,
          "a failed store adds no spell");
    std::ignore = storeGame.input("s-2", "cast n 'store' fireb");
    storeGame.feed("You start to concentrate...\r\nYou stored it.\r\n");
    check(storeGame.count("MMapper.Combat.Event", R"("kind":"stored")") == 1
              && storeGame.lastPackage("MMapper.Combat.Event").find(R"("detail":"fireball")")
                     != std::string::npos,
          "confirmed store uses its own command: " + storeGame.lastPackage("MMapper.Combat.Event"));
    storeGame.feed(PROMPT);
    std::ignore = storeGame.input("s-3", "cast 'fireb' orc");
    storeGame.feed("You quickly recall your stored spell...\r\n");
    check(storeGame.count("MMapper.Combat.Event", R"("effect":"stored")") == 1
              && storeGame.lastPackage("MMapper.Combat.Event").find(R"("detail":"fireball")")
                     != std::string::npos,
          "a stored recall names the spell: " + storeGame.lastPackage("MMapper.Combat.Event"));

    Game charmGame;
    charmGame.enter();
    charmGame.feed("A huge wolf starts following you.\r\n" + PROMPT);
    check(charmGame.count("MMapper.Combat.Event", R"("detail":"charm")") == 0,
          "an ordinary follower has no charm start");
    std::ignore = charmGame.input("ch-1", "cast 'charm' eagle");
    charmGame.feed("You start to concentrate...\r\n");
    check(charmGame.count("MMapper.Combat.Event", R"("detail":"charm")") == 1,
          "charm start " + charmGame.lastPackage("MMapper.Combat.Event"));
    charmGame.clearPackages();
    charmGame.feed("Stolb starts following you.\r\nA trained horse starts following you.\r\n");
    check(charmGame.count("MMapper.Combat.Event", R"("detail":"charm")") == 0,
          "players and mounts have no charm start");
    charmGame.feed("A mother eagle starts following you.\r\n");
    check(charmGame.count("MMapper.Combat.Event", R"("phase":"up")") == 1
              && charmGame.count("MMapper.Combat.Event", R"("actor":"a mother eagle")") == 1,
          "the charmie joining during a charm cast starts its timer");
    charmGame.feed("A strange beast starts following you.\r\n" + PROMPT);
    check(charmGame.count("MMapper.Combat.Event", R"("phase":"up")") == 1,
          "one charm cast accounts for at most one start");
    Game castGame;
    castGame.enter();
    std::ignore = castGame.input("c-1", "cast 'fireball' orc");
    castGame.feed("In your dreams, or what?\r\n" + PROMPT);
    check(castGame.is("c-1", "done"), "refused cast closes on its prompt");
    castGame.clearPackages();
    std::ignore = castGame.input("c-2", "cast 'magic missile' orc");
    castGame.feed("You start to concentrate...\r\n");
    check(castGame.lastPackage("MMapper.Combat.Event").find(R"("detail":"magic missile")")
              != std::string::npos,
          "cast after refused cast names its own spell: "
              + castGame.lastPackage("MMapper.Combat.Event"));
    castGame.feed(PROMPT);
    castGame.clearPackages();
    std::ignore = castGame.input("c-3", "cast 'fireball' orc");
    castGame.feed("Arglebargle, glop-glyf!?!\r\n" + PROMPT);
    std::ignore = castGame.input("c-4", "cast fireball orc");
    castGame.feed("You start to concentrate...\r\n");
    check(castGame.lastPackage("MMapper.Combat.Event").find("fireball") == std::string::npos,
          "unquoted cast after refused cast is not stolen: "
              + castGame.lastPackage("MMapper.Combat.Event"));

    Game pracGame;
    pracGame.enter();
    std::ignore = pracGame.input("p-1", "prac fireball");
    pracGame.feed("You do not seem to know that skill here.\r\n" + PROMPT);
    check(pracGame.is("p-1", "unclear"), "unknown prac refusal ends its turn");
    pracGame.clearPackages();
    std::ignore = pracGame.input("p-2", "prac slashing weapons");
    pracGame.feed("You took 1 out of 11 sessions in this skill. Your knowledge is now 25%.\r\n"
                  + PROMPT);
    check(pracGame.lastPackage("MMapper.Guild.Practised").find(R"("name":"slashing weapons")")
              != std::string::npos,
          "prac after refused prac names its own skill: "
              + pracGame.lastPackage("MMapper.Guild.Practised"));

    Game listGame;
    listGame.enter();
    std::ignore = listGame.input("l-1", "list helm");
    listGame.feed("An armourer tells you 'Sorry, we are closed. We will open in a couple of hours.'\r\n"
                  + PROMPT);
    check(listGame.is("l-1", "refused"), "closed shop refuses list");
    listGame.clearPackages();
    std::ignore = listGame.input("l-2", "list sword");
    listGame.feed("You can buy:\r\n\r\n"
                  " 10. one longsword (flawless, new) up to 2 gold.\r\n\r\n"
                  + PROMPT);
    check(listGame.lastPackage("MMapper.Shop.List").find(R"("query":"sword")")
              != std::string::npos,
          "list after closed list names its own query: "
              + listGame.lastPackage("MMapper.Shop.List"));
    std::ignore = listGame.input("l-3", "list cloak");
    listGame.feed("In your dreams, or what?\r\n" + PROMPT);
    listGame.clearPackages();
    std::ignore = listGame.input("l-4", "list");
    listGame.feed("You can buy:\r\n\r\n"
                  " 10. one longsword (flawless, new) up to 2 gold.\r\n\r\n"
                  + PROMPT);
    check(listGame.lastPackage("MMapper.Shop.List").find(R"("query":"")") != std::string::npos,
          "bare list after unknown refusal has empty query: "
              + listGame.lastPackage("MMapper.Shop.List"));

    Game followerGame;
    followerGame.enter();
    followerGame.feed("A raging bear starts following you.\r\n" + PROMPT);
    std::ignore = followerGame.input("f-1", "label bear one");
    followerGame.feed("Label who?\r\n" + PROMPT);
    followerGame.clearPackages();
    std::ignore = followerGame.input("f-2", "order followers assist");
    followerGame.feed("Ok.\r\n" + PROMPT);
    check(followerGame.lastPackage("MMapper.Char.Followers").find(R"("order":"assist")")
              != std::string::npos,
          "order after refused label gets its Ok: "
              + followerGame.lastPackage("MMapper.Char.Followers"));
    followerGame.clearPackages();
    std::ignore = followerGame.input("f-3", "tell bob hi");
    std::ignore = followerGame.input("f-4", "order followers stand");
    followerGame.feed("Ok.\r\n" + PROMPT);
    check(followerGame.lastPackage("MMapper.Char.Followers").empty(),
          "tell Ok is not stolen by waiting order");
    followerGame.feed("Ok.\r\n" + PROMPT);
    check(followerGame.lastPackage("MMapper.Char.Followers").find(R"("order":"stand")")
              != std::string::npos,
          "order gets its own Ok after tell: "
              + followerGame.lastPackage("MMapper.Char.Followers"));
    followerGame.clearPackages();
    std::ignore = followerGame.input("f-5", "order followers flee");
    followerGame.feed("Arglebargle, glop-glyf!?!\r\n" + PROMPT);
    followerGame.clearPackages();
    std::ignore = followerGame.input("f-6", "label bear two");
    followerGame.feed("Ok.\r\n" + PROMPT);
    check(followerGame.lastPackage("MMapper.Char.Followers").find(R"("label":"two")")
              != std::string::npos
              && followerGame.lastPackage("MMapper.Char.Followers").find(R"("reply")")
                     == std::string::npos,
          "label after refused order relabels without order reply: "
              + followerGame.lastPackage("MMapper.Char.Followers"));
}

void considerKeepsTargetTest()
{
    Game game;
    game.enter();
    std::ignore = game.input("con-1", "consider orc");
    game.feed("\r\nA hungry wolf arrives from the north.\r\n" + PROMPT);
    check(game.is("con-1", "sent"), "blank-prefixed stranger line leaves consider open");
    game.feed("*an Orc* is at a slightly lower level than you.\r\n"
              "A perfect match!\r\n"
              + PROMPT);
    check(game.lastPackage("MMapper.Char.Consider").find(R"("target":"orc")") != std::string::npos,
          "consider keeps target after blank stranger line and prompt: "
              + game.lastPackage("MMapper.Char.Consider"));

    game.clearPackages();
    std::ignore = game.input("con-2", "con soldier");
    game.feed("<movement>A hungry wolf arrives from the east.</movement>\r\n" + PROMPT);
    check(game.is("con-2", "sent"), "movement stranger line leaves consider open");
    game.feed("A D\xc3\xbanadan soldier is at a significantly higher level than you.\r\n"
              "You would need a lot of luck!\r\n"
              + PROMPT);
    check(game.lastPackage("MMapper.Char.Consider").find(R"("target":"soldier")")
              != std::string::npos,
          "consider keeps target after movement line and prompt: "
              + game.lastPackage("MMapper.Char.Consider"));
}

void lookAcrossCombatPromptTest()
{
    Game game;
    game.enter();
    std::ignore = game.input("lk-1", "l n");
    game.feed("<hit>You evade *a Dreadful Orc*'s bash, causing him to fall flat on his face.</hit>\r\n"
              + PROMPT);
    check(game.is("lk-1", "sent"), "combat line starting with You does not close look north");
    game.feed("The giant, strong wooden is closed.\r\n" + PROMPT);
    check(game.is("lk-1", "done"), "look north closes on its own reply");
    check(game.lastPackage("MMapper.Room.Look").find(R"("dir":"north")") != std::string::npos
              && game.lastPackage("MMapper.Room.Look").find("fight") != std::string::npos,
          "look north preserves fight reason across combat prompt: "
              + game.lastPackage("MMapper.Room.Look"));

    game.clearPackages();
    std::ignore = game.input("lk-2", "l n");
    game.feed("You evade *a Dreadful Orc*'s bash, causing him to fall flat on his face.\r\n"
              + PROMPT);
    check(game.is("lk-2", "sent"), "untagged combat line does not close look north");
    game.feed("The giant, strong wooden is closed.\r\n" + PROMPT);
    check(game.is("lk-2", "done"), "look north closes after untagged combat prompt");
    const std::string untagged = game.lastPackage("MMapper.Room.Look");
    check(untagged.find(R"("dir":"north")") != std::string::npos
              && untagged.find("fight") != std::string::npos
              && untagged.find("extra-prompt") != std::string::npos,
          "untagged combat prompt keeps look north with fight and extra-prompt: " + untagged);

    game.clearPackages();
    std::ignore = game.input("lk-3", "L N");
    game.feed("<hit>You evade *a Dreadful Orc*'s bash, causing him to fall flat on his face.</hit>\r\n"
              + PROMPT);
    check(game.is("lk-3", "sent"), "uppercase L N stays open across tagged combat prompt");
    game.feed("The giant, strong wooden is closed.\r\n" + PROMPT);
    check(game.is("lk-3", "done")
              && game.lastPackage("MMapper.Room.Look").find(R"("dir":"north")") != std::string::npos,
          "uppercase L N publishes Room.Look after tagged combat prompt: "
              + game.lastPackage("MMapper.Room.Look"));

    game.clearPackages();
    std::ignore = game.input("lk-4", "L N");
    game.feed("You evade *a Dreadful Orc*'s bash, causing him to fall flat on his face.\r\n"
              + PROMPT);
    check(game.is("lk-4", "sent"), "uppercase L N stays open across untagged combat prompt");
    game.feed("The giant, strong wooden is closed.\r\n" + PROMPT);
    check(game.is("lk-4", "done")
              && game.lastPackage("MMapper.Room.Look").find(R"("dir":"north")") != std::string::npos,
          "uppercase L N publishes Room.Look after untagged combat prompt: "
              + game.lastPackage("MMapper.Room.Look"));
}

void itemOrderingAndExpiryTest()
{
    Game game;
    game.enter();
    std::ignore = game.input("it-1", "get sword");
    std::ignore = game.input("it-2", "wear ring");
    game.feed("<movement>A hungry wolf arrives from the east.</movement>\r\n" + PROMPT);
    check(game.is("it-1", "sent") && game.is("it-2", "sent"),
          "movement line leaves both item commands open");
    game.feed("You put a ruby ring on your right finger.\r\n" + PROMPT);
    check(game.is("it-2", "done") && game.is("it-1", "unclear"),
          "wear settles while get sword is passed over");
    const std::string wearObs = game.lastPackageContaining("MMapper.Char.Command",
                                                           R"("id":"it-2")");
    check(wearObs.find(R"("status":"observed")") != std::string::npos
              && wearObs.find("You put a ruby ring on your right finger.") != std::string::npos,
          "wear ring observed with its own line text: " + wearObs);
    check(game.lastPackageContaining("MMapper.Char.Command", R"("id":"it-1")")
                  .find(R"("status":"unknown")")
              == std::string::npos,
          "passed-over get sword stays pending after wear prompt");
    game.feed("You get a sword.\r\n" + PROMPT);
    const std::string getObs = game.lastPackageContaining("MMapper.Char.Command", R"("id":"it-1")");
    check(game.is("it-1", "done") && getObs.find(R"("status":"observed")") != std::string::npos
              && getObs.find("You get a sword.") != std::string::npos
              && getObs.find("You put a ruby ring on your right finger.") == std::string::npos
              && getObs.find("hungry wolf") == std::string::npos,
          "get sword observed with only its own text: " + getObs);

    Game expiring;
    expiring.enter();
    std::ignore = expiring.input("ex-1", "get sword");
    std::ignore = expiring.input("ex-2", "wear ring");
    expiring.feed("You put a ruby ring on your right finger.\r\n" + PROMPT);
    check(expiring.is("ex-1", "unclear") && expiring.says("ex-1", "passed over"),
          "ex-1 is passed over before expiry");
    expiring.advance(2000);
    check(expiring.lastPackageContaining("MMapper.Char.Command", R"("id":"ex-1")")
                  .find(R"("status":"unknown")")
              == std::string::npos,
          "passed-over ex-1 stays pending before 5 s timeout");

    Game closed;
    closed.enter();
    std::ignore = closed.input("cl-1", "get sword");
    closed.lose();
    const std::string lost = closed.lastPackageContaining("MMapper.Char.Command", R"("id":"cl-1")");
    check(lost.find(R"("status":"unknown")") != std::string::npos
              && lost.find("timed out") == std::string::npos,
          "non-timeout disconnect closes cl-1 without timed out text: " + lost);
}

void step4RulesTest()
{
    Game game;
    game.enter();
    std::ignore = game.request(
        "MMapper.Trade.Request",
        R"({"id":"s","action":"shop.sell","items":["a","b","c","d","e"]})");
    game.feed("You sell a.\r\n" + PROMPT);
    game.feed("You sell b.\r\n" + PROMPT);
    game.clearPackages();
    game.feed(gmcp(R"(Char.Vitals {"opponent":"an orc"})"));
    const std::string stopped = game.lastPackageContaining("MMapper.Trade.Operation",
                                                           R"("status":"stopped")");
    check(stopped.find(R"("reason":"fight")") != std::string::npos
              && stopped.find(R"("done":2)") != std::string::npos
              && stopped.find(R"("unclear":1)") != std::string::npos
              && stopped.find(R"("notSent":2)") != std::string::npos,
          "fight stops shop.sell with 2 done, 1 unclear, 2 not sent: " + stopped);
    check(game.is("s#4", "dropped") && game.says("s#4", "fight") && game.is("s#5", "dropped"),
          "unsent steps are dropped with fight");
    game.feed("You sell c.\r\n" + PROMPT);
    check(game.is("s#3", "done"), "sent step still takes its late answer");

    Game dialog;
    dialog.enter();
    std::ignore = dialog.request(
        "MMapper.Trade.Request",
        R"({"id":"d","action":"shop.sell","items":["helm","sword"]})");
    std::ignore = dialog.input("say1", "say wait");
    dialog.feed("You sell a helm.\r\n" + PROMPT);
    check(dialog.is("d#2", "waiting") && dialog.says("d#2", "earlier command"),
          "harmless say lets dialog continue and waits before step 2");
    dialog.feed("You say 'wait'\r\n" + PROMPT);
    check(dialog.is("d#2", "sent"), "step 2 releases once say clears");

    Game reads;
    reads.enter();
    std::ignore = reads.input("l", "look");
    reads.feed("A shop.\r\n" + PROMPT);
    std::ignore = reads.request("MMapper.Input.Quiet", R"({"id":"q-wait","text":"prac"})");
    check(reads.is("q-wait", "waiting"), "hidden read asked within 500 ms waits");
    std::this_thread::sleep_for(std::chrono::milliseconds(550));
    reads.advance(250);
    check(reads.is("q-wait", "sent"), "hidden read launches automatically after 500 ms");
    reads.feed("You have 0 practice sessions left.\r\n" + PROMPT);

    reads.clearPackages();
    std::ignore = reads.request(
        "MMapper.Input.Quiet",
        R"({"id":"q-drop","text":"stat","auto":true,"hold":true,"source":"hud"})");
    check(reads.is("q-drop", "waiting"), "auto read waits for 5 s quiet");
    std::ignore = reads.request("MMapper.Command.Drop", R"({"id":"q-drop"})");
    check(reads.is("q-drop", "dropped") && reads.says("q-drop", "taken back")
              && reads.count("MMapper.Input.Reply", R"("status":"stopped")") == 1,
          "Command.Drop takes back a waiting queued read");
}

void step5ChecksTest()
{
    Game game;
    game.enter();
    game.feed("Offensive Bonus: 60%, Dodging Bonus: 62%, Parrying Bonus: 60%.\r\n"
              "You have 5 gold, 0 silver, and 0 copper coins.\r\n"
              + PROMPT);
    game.feed("You are carrying:\r\na brass lantern\r\n\r\n" + PROMPT);
    game.clearPackages();
    std::ignore = game.request("MMapper.Trade.Request",
                               R"({"id":"b","action":"shop.buy","number":3})");
    game.feed("You can't carry that many items.\r\n" + PROMPT);
    check(game.is("b#1", "unclear") && game.says("b#1", R"("check":"due")"),
          "unclear shop.buy schedules a check: " + game.last("b#1"));
    std::this_thread::sleep_for(std::chrono::milliseconds(5100));
    game.advance(250);
    check(game.bytes() == "inventory\r\n", "check sends quiet inventory first");
    check(game.says("b#1", R"("check":"running")"), "check marks running");
    game.feed("You are carrying:\r\na brass lantern\r\na helmet\r\n\r\n" + PROMPT);
    check(game.is("b#1", "done") && game.says("b#1", R"("ground":"state")")
              && game.says("b#1", R"("check":"confirmed")")
              && game.says("b#1", R"("done":1)") && game.says("b#1", R"("unclear":0)"),
          "confirmed purchase settles by state: " + game.last("b#1"));
    check(game.count("MMapper.Char.Inventory", "helmet") == 1,
          "check inventory publishes MMapper.Char.Inventory");
    std::this_thread::sleep_for(std::chrono::milliseconds(550));
    game.advance(250);
    check(game.bytes() == "info\r\n", "check also sends quiet info after inventory");
    game.feed("Offensive Bonus: 60%, Dodging Bonus: 62%, Parrying Bonus: 60%.\r\n"
              "You have 3 gold, 0 silver, and 0 copper coins.\r\n"
              + PROMPT);
    check(game.count("MMapper.Char.Score") == 1, "check info publishes MMapper.Char.Score");
    check(game.count("MMapper.Input.Reply") == 0, "no spurious Input.Reply for check reads");
    check(game.is("b#1", "done") && game.says("b#1", R"("check":"confirmed")"),
          "confirmed state stays intact after info completes");

    game.clearPackages();
    std::ignore = game.request("MMapper.Input.Command",
                               R"({"id":"tb","sender":"typed","text":"buy 3"})");
    game.feed("You can't carry that many items.\r\n" + PROMPT);
    check(game.is("tb", "unclear") && !game.says("tb", R"("check")"),
          "typed buy triggers no automatic check: " + game.last("tb"));
}

void scriptLimitFlowTest()
{
    const auto sendInput = [](Game &g,
                              const std::string &sender,
                              const std::string &id,
                              const std::string &text) {
        return g.request("MMapper.Input.Command",
                         R"({"id":")" + id + R"(","sender":")" + sender + R"(","text":")" + text
                             + R"("})");
    };

    Game game;
    game.enter();
    const std::string s1Out = sendInput(game, "script", "sc1", "say 1");
    const std::string a2Out = sendInput(game, "action", "ac2", "say 2");
    check(s1Out == "say 1\r\n" && a2Out == "say 2\r\n" && game.is("sc1", "sent")
              && game.is("ac2", "sent"),
          "first two pooled script/action commands leave at once");

    std::string heldOut;
    bool allHeld = true;
    for (int i = 1; i <= 10; ++i) {
        const std::string id = "w" + std::to_string(i);
        const std::string sender = (i % 2 == 0) ? "action" : "script";
        heldOut += sendInput(game, sender, id, "say w" + std::to_string(i));
        allHeld = allHeld && game.is(id, "waiting") && game.says(id, "script limit");
    }
    check(heldOut.empty() && allHeld, "next 10 script/action lines wait with script limit");

    const std::string dropOut = sendInput(game, "script", "w11", "say overflow");
    check(dropOut.empty() && game.is("w11", "dropped") && game.says("w11", "script limit"),
          "13th script line drops with script limit without sending");

    const std::string fleeOut = sendInput(game, "button", "fl", "flee");
    check(fleeOut == "flee\r\n" && game.is("fl", "sent") && game.is("w1", "waiting"),
          "player flee leaves immediately ahead of waiting scripts");

    game.feed("You say '1'\r\n" + PROMPT);
    check(game.is("sc1", "done") && game.is("w1", "sent") && game.is("w2", "waiting"),
          "prompt releases the next waiting script line in FIFO order");

    std::ignore = game.request("MMapper.Command.Drop", R"({"id":"w2"})");
    check(game.is("w2", "dropped") && game.says("w2", "taken back"),
          "Command.Drop takes back a waiting script line");

    Game shop;
    shop.enter();
    std::ignore = shop.request("MMapper.Trade.Request",
                               R"({"id":"s","action":"shop.sell","items":["helm","sword"]})");
    std::ignore = sendInput(shop, "script", "hs1", "say one");
    std::ignore = sendInput(shop, "action", "hs2", "say two");
    const std::string badOut = sendInput(shop, "script", "hsBad", "get helm");
    check(badOut.empty() && shop.is("hsBad", "waiting")
              && shop.count("MMapper.Trade.Operation", R"("status":"stopped")") == 0,
          "held harmful script line does not prematurely abort shop.sell");
    std::ignore = shop.request("MMapper.Command.Drop", R"({"id":"hsBad"})");
    check(shop.is("hsBad", "dropped") && shop.says("hsBad", "taken back"),
          "dropped harmful script line is taken back");
    shop.feed("You sell a helm.\r\n" + PROMPT);
    shop.feed("You say 'one'\r\n" + PROMPT);
    shop.feed("You say 'two'\r\n" + PROMPT);
    shop.feed("You sell a sword.\r\n" + PROMPT);
    check(shop.count("MMapper.Trade.Operation", R"("status":"done")") == 1
              && shop.count("MMapper.Trade.Operation", R"("status":"stopped")") == 0,
          "shop.sell completes after held harmful script line is dropped");
}

void trackFlowTest()
{
    Game game;
    game.enter();
    std::ignore = game.input("trk-1", "track");
    game.feed("You carefully examine the ground around you, looking for tracks...\r\n" + PROMPT);
    check(game.lastPackage("MMapper.Char.Track").empty(),
          "delayed prompt before You see does not emit or abort track scan");
    game.feed("You see:\r\n"
              "   - a clear track of a large earth troll leading north done less than 3 hours\r\n"
              "     ago\r\n"
              "You stop searching.\r\n"
              + PROMPT);
    check(game.lastPackage("MMapper.Char.Track").find(R"("kind":"room")") != std::string::npos
              && game.lastPackage("MMapper.Char.Track").find("a large earth troll")
                     != std::string::npos,
          "bare track emits room tracks after delayed prompt and wrap: "
              + game.lastPackage("MMapper.Char.Track"));

    game.clearPackages();
    game.feed("You see some tracks of *an Orc* leading east, done less than 1 hour ago.\r\n"
              + PROMPT);
    check(game.lastPackage("MMapper.Char.Track").find(R"("kind":"trail")") != std::string::npos
              && game.lastPackage("MMapper.Char.Track").find(R"("enemy":true)")
                     != std::string::npos,
          "target track trail emits trail event: " + game.lastPackage("MMapper.Char.Track"));

    game.clearPackages();
    game.feed("You follow the tracks east.\r\n" + PROMPT);
    check(game.lastPackage("MMapper.Char.Track").find(R"("dir":"east")") != std::string::npos
              && game.lastPackage("MMapper.Char.Track").find(R"("pursued":false)")
                     != std::string::npos,
          "follow tracks emits non-pursued follow: " + game.lastPackage("MMapper.Char.Track"));

    game.clearPackages();
    game.feed("You FOLLOW the tracks west.\r\n" + PROMPT);
    check(game.lastPackage("MMapper.Char.Track").find(R"("dir":"west")") != std::string::npos
              && game.lastPackage("MMapper.Char.Track").find(R"("pursued":true)")
                     != std::string::npos,
          "FOLLOW tracks emits pursued follow: " + game.lastPackage("MMapper.Char.Track"));

    game.clearPackages();
    game.feed("Aha, you have found your victim!\r\n" + PROMPT);
    check(game.lastPackage("MMapper.Char.Track").find(R"("kind":"end")") != std::string::npos
              && game.lastPackage("MMapper.Char.Track").find(R"("why":"found")")
                     != std::string::npos,
          "found victim emits end event: " + game.lastPackage("MMapper.Char.Track"));
}

void whoisFlowTest()
{
    const std::string LOG = "MMapper.Log.Line";
    const std::string WHOIS = "MMapper.Char.Whois";
    const std::string PAGER_LINE
        = "*** Return: continue, b: back one page, r: redisplay, q: quit (50%) *** \xff\xf9";
    const auto has = [](const std::string &json, const std::string_view words) {
        return json.find(words) != std::string::npos;
    };
    Game game;
    game.enter();
    std::ignore = game.input("who-1", "whois selwe");
    game.feed("<tell>Orla tells you 'mind the kettle'</tell>\r\n" + PROMPT);
    check(game.lastPackage(WHOIS).empty(), "a tell before the reply is no whois");
    game.feed("Selwe the Mossy is a level sixty-seven Ent Beekeeper.\r\n"
              "Is playing from *.example.\r\n"
              "\r\n"
              "   You are hungry for buttons\r\n"
              "<tell>Orla tells you 'it boils'</tell>\r\n"
              "<hit>You pound a grey rat's body hard and shatter it.</hit>\r\n"
              "Last words of moss.\r\n"
              + PROMPT);
    const std::string whois = game.lastPackage(WHOIS);
    check(has(whois, R"("name":"Selwe")") && has(whois, R"("level":67)")
              && has(whois, R"("about":"Ent Beekeeper")")
              && has(whois, R"("text":["   You are hungry for buttons","Last words of moss."])")
              && has(whois, R"("complete":true)"),
          "a tell and a blow amid the reply stay out of the whois: " + whois);
    check(game.count(LOG, "it boils") == 1, "the tell amid the reply reaches the Log");
    Game apart;
    apart.enter();
    apart.feed("<hit>You pound a grey rat's body hard and shatter it.</hit>\r\n" + PROMPT);
    check(game.count("MMapper.Combat.Event", "a grey rat") == 1
              && apart.count("MMapper.Combat.Event", "a grey rat") == 1
              && game.count(LOG, "a grey rat") == apart.count(LOG, "a grey rat"),
          "the blow amid the reply is told as it is without a whois");
    check(game.count(LOG, "Selwe the Mossy") == 0 && game.count(LOG, "Is playing") == 0
              && game.count(LOG, "buttons") == 0 && game.count(LOG, "of moss") == 0,
          "no line of a whois reply reaches the Log");
    game.clearPackages();
    game.feed("Selwe the Mossy is an Ent.\r\n" + PROMPT);
    check(game.lastPackage(WHOIS).empty() && game.count(LOG, "Selwe the Mossy") == 1,
          "an answered whois claims no later line");

    game.clearPackages();
    std::ignore = game.input("who-2", "whois orla");
    game.feed("Orla the Kettle is a Stone\xc3\xabn (Gardener) [Retired].\r\n" + PROMPT);
    check(has(game.lastPackage(WHOIS), "(Gardener)")
              && has(game.lastPackage(WHOIS), R"("retired":true)")
              && game.count(LOG, "the Kettle") == 0,
          "a role in brackets is read: " + game.lastPackage(WHOIS));

    game.clearPackages();
    std::ignore = game.input("who-3", "whois selwe");
    game.feed("Selwe is a bit tired.\r\nAcorns fall.\r\n" + PROMPT);
    check(game.lastPackage(WHOIS).empty() && game.count(LOG, "a bit tired") == 1
              && game.count(LOG, "Acorns fall") == 1,
          "a sentence that is no whois reaches the Log with the lines after it");

    game.clearPackages();
    std::ignore = game.input("who-4", "whois selwe");
    game.feed("Selwe wanders in, humming\r\na tune.\r\nAcorns fall.\r\n" + PROMPT);
    std::vector<std::string> logged;
    for (const char *const words : {"humming", "a tune", "Acorns fall"}) {
        logged.push_back(game.lastPackageContaining(LOG, words));
    }
    const auto seqOf = [](const std::string &json) {
        const size_t at = json.find(R"("seq":)");
        return at == std::string::npos ? -1 : std::stoi(json.substr(at + 6));
    };
    check(game.lastPackage(WHOIS).empty() && seqOf(logged[0]) > 0
              && seqOf(logged[0]) < seqOf(logged[1]) && seqOf(logged[1]) < seqOf(logged[2]),
          "a head that proves none is released to the Log in order");

    game.clearPackages();
    std::ignore = game.input("who-6", "whois selwe");
    game.feed("Selwe wanders in, humming\r\nSelwe the Mossy is a level sixty-seven\r\n"
              "    Ent Beekeeper.\r\n"
              + PROMPT);
    check(has(game.lastPackage(WHOIS), "Ent Beekeeper") && game.count(LOG, "humming") == 1
              && game.count(LOG, "Mossy") == 0 && game.count(LOG, "Beekeeper") == 0,
          "a wrapped head is held, and the line before it released");

    game.clearPackages();
    std::ignore = game.input("who-5", "whois selwe");
    game.feed("Selwe is an Ent.\r\nFirst page.\r\n" + PAGER_LINE);
    game.feed("You are hungry.\r\n");
    check(game.lastPackage(WHOIS).empty(), "a whois waits for its next page");
    game.feed("Second page.\r\n" + PROMPT);
    const std::string paged = game.lastPackage(WHOIS);
    check(has(paged, R"("text":["First page.","Second page."])") && has(paged, R"("complete":true)"),
          "a paged whois is sent once, whole: " + paged);
    check(game.count(WHOIS) == 1 && game.count(LOG, "You are hungry.") == 1
              && game.count(LOG, "page.") == 0,
          "a line between the pages reaches the Log and not the whois");
}

void whoisBesideSpeechTest()
{
    const std::string WHOIS = "MMapper.Char.Whois";
    const std::string TELL = "<tell>Orla tells you 'mind the kettle'\r\n";
    const std::string TOLD = "Orla tells you 'mind the kettle'|";
    const std::string HEAD = "Selwe the Mossy is a level sixty-seven Ent Beekeeper.\r\n";
    const auto expect =
        [&](const std::string &sent, const std::string &log, const std::string &text) {
            Game game;
            game.enter();
            std::ignore = game.input("who-1", "whois selwe");
            game.feed(sent + PROMPT);
            const std::string whois = game.lastPackage(WHOIS);
            check(game.logged() == log, "the Log of " + sent + " is " + game.logged());
            check(text.empty() ? whois.empty()
                               : whois.find(R"("text":[)" + text + "]") != std::string::npos,
                  "the whois of " + sent + " is " + whois);
        };
    for (const std::string close : {"</tell>", "</tell>\r\n"}) {
        expect(TELL + close + HEAD + "First moss.\r\nLast moss.\r\n",
               TOLD,
               R"("First moss.","Last moss.")");
        expect(HEAD + "First moss.\r\n" + TELL + close + "Last moss.\r\n",
               TOLD,
               R"("First moss.","Last moss.")");
        expect(TELL + close
                   + "Selwe the Mossy is a level sixty-seven\r\nEnt Beekeeper.\r\nMoss.\r\n",
               TOLD,
               R"("Moss.")");
        expect(TELL + close + "Selwe is a bit tired.\r\nAcorns fall.\r\n",
               TOLD + "Selwe is a bit tired.|Acorns fall.|",
               {});
        expect(TELL + close + "Selwe is a bit\r\ntired.\r\nAcorns fall.\r\n",
               TOLD + "Selwe is a bit|tired.|Acorns fall.|",
               {});
        expect("Selwe is a bit\r\n" + TELL + close + "Acorns fall.\r\n",
               "Selwe is a bit|" + TOLD + "Acorns fall.|",
               {});
    }

    const auto quiet = [&](const std::string &sent, const std::string &log, const bool isWhois) {
        Game game;
        game.enter();
        check(!game.request("MMapper.Input.Quiet", R"({"id":"q","text":"score"})").empty(),
              "a hidden read goes out before the whois");
        std::ignore = game.input("who-1", "whois selwe");
        game.feed(sent + PROMPT);
        check(game.logged() == log, "in a hidden read the Log is " + game.logged());
        check(game.lastPackage(WHOIS).empty() != isWhois,
              "and the whois is " + game.lastPackage(WHOIS));
    };
    quiet(TELL + "</tell>Selwe the Mossy is a level sixty-seven\r\nEnt Beekeeper.\r\nMoss.\r\n",
          TOLD,
          true);
    quiet(TELL + "</tell>Selwe is a bit\r\ntired.\r\nAcorns fall.\r\n",
          TOLD + "Selwe is a bit|tired.|Acorns fall.|",
          false);

    Game lost;
    lost.enter();
    std::ignore = lost.input("who-1", "whois selwe");
    lost.feed("Selwe is a bit\r\n");
    check(lost.logged().empty(), "a first line that may be a whois is held");
    lost.lose();
    check(lost.logged() == "Selwe is a bit|",
          "a held line goes out when the connection ends: " + lost.logged());

    Game watched;
    watched.enter();
    watched.feed("You feel aware of this room.\r\n" + PROMPT);
    std::ignore = watched.input("who-1", "whois selwe");
    watched.clearPackages();
    watched.feed("Selwe is a bit\r\n[remote] Acorns fall.\r\ntired.\r\n" + PROMPT);
    const std::string log = watched.logged();
    const size_t acorns = log.find("Acorns fall.");
    check(log.starts_with("Selwe is a bit|") && acorns != std::string::npos
              && log.find("tired.") > acorns,
          "a held line goes out before a watched one: " + log);
}

} // namespace

int main()
{
    lookTest();
    hiddenReadTest();
    boundedContainerTest();
    buyTest();
    okTest();
    itemTest();
    passwordTest();
    subscriptionTest();
    stalledConnectionTest();
    oddLettersTest();
    retireTest();
    refusedCommandsTest();
    considerKeepsTargetTest();
    trackFlowTest();
    whoisFlowTest();
    whoisBesideSpeechTest();
    lookAcrossCombatPromptTest();
    itemOrderingAndExpiryTest();
    step4RulesTest();
    step5ChecksTest();
    scriptLimitFlowTest();
    std::printf("%d of %d checks failed\n", g_failures, g_checks);
    return g_failures == 0 ? 0 : 1;
}
