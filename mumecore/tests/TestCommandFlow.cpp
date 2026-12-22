// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 The MMapper Authors

#include "../src/core/MumeCore.h"

#include <cstdint>
#include <cstdio>
#include <string>
#include <string_view>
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

class Game final
{
private:
    mmapper::MumeCore m_core;
    std::vector<mmapper::MumeCore::Package> m_packages;
    int64_t m_now = 50000;

public:
    explicit Game(const std::string &command = R"("MMapper.Command 1",)")
    {
        m_core.tick(m_now);
        m_core.sendFromFrontend("Core.Hello", R"({"client":"TestCommandFlow","version":"1"})");
        m_core.sendFromFrontend("Core.Supports.Set",
                                "[" + command
                                    + R"("MMapper.Session 1","MMapper.Terminal 1",)"
                                      R"("MMapper.Char 1","MMapper.Shop 1","MMapper.Guild 1",)"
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
    void feed(const std::string &bytes)
    {
        m_core.feedFromMud(bytes);
        m_now += 100;
        m_core.tick(m_now);
        std::ignore = m_core.takeToMud();
        take();
    }
    std::string request(const std::string &name, const std::string &json)
    {
        m_core.sendFromFrontend(name, json);
        const std::string toMud = m_core.takeToMud();
        take();
        return toMud;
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
          "an unknown refusal ends it at once with MUME's words: " + game.last("b#1"));
    check(game.count("MMapper.Trade.Operation", "no clear answer") == 1, "and its operation");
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

} // namespace

int main()
{
    lookTest();
    hiddenReadTest();
    buyTest();
    okTest();
    itemTest();
    passwordTest();
    subscriptionTest();
    std::printf("%d of %d checks failed\n", g_failures, g_checks);
    return g_failures == 0 ? 0 : 1;
}
