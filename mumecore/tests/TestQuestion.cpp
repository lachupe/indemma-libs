// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 The MMapper Authors

#include "CoreGame.h"

#include <chrono>
#include <cstdio>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace {

const std::string QUESTION = "MMapper.Question.State";
const std::string RETIRE = "Are you sure you want to leave retirement? [yes/no]";
const std::string GA = "\xff\xf9";
const std::string ECHO_OFF = "\xff\xfb\x01";
const std::string AUTO_STAT
    = R"({"id":"auto","text":"stat","auto":true,"hold":true,"source":"vitals"})";

std::string last(const Game &game)
{
    const auto all = game.all(QUESTION);
    return all.empty() ? std::string{} : all.back();
}

bool isOpen(const Game &game)
{
    return last(game).find(R"("open":true)") != std::string::npos;
}

bool isClosed(const Game &game)
{
    return last(game).find(R"("open":false)") != std::string::npos;
}

std::string idOf(const std::string &json)
{
    const size_t at = json.find(R"("id":)");
    return at == std::string::npos ? std::string{}
                                   : json.substr(at, json.find_first_of(",}", at) - at);
}

void shapesTest()
{
    for (const auto &[name, bytes] : std::vector<std::pair<std::string, std::string>>{
             {"a line, then the prompt", RETIRE + "\r\n" + PROMPT},
             {"a line, a blank line, then the prompt", RETIRE + "\r\n\r\n" + PROMPT},
             {"on the prompt itself", RETIRE + " " + GA},
             {"on the prompt itself, marked", "<prompt>" + RETIRE + "</prompt>" + GA},
             {"at the account menu", RETIRE + "\r\nAccount> " + GA}}) {
        Game game;
        game.feed(bytes);
        check(game.count(QUESTION) == 1 && isOpen(game), "the question is raised once: " + name);
        const std::string json = last(game);
        check(json.find(R"("text":"Are you sure you want to leave retirement?")")
                      != std::string::npos
                  && json.find(R"("choices":["yes","no"])") != std::string::npos,
              "with its text and choices: " + json);
        check(game.has("MMapper.Terminal.Output", "leave retirement? [yes/no]"),
              "and its line stays in the terminal: " + name);
        const std::string id = idOf(json);
        game.clear();
        game.type("yes");
        game.feed("Ok.\r\n" + PROMPT);
        check(game.count(QUESTION) == 1 && isClosed(game) && idOf(last(game)) == id,
              "the answer closes it: " + name);
    }
}

void notAskedTest()
{
    for (const auto &[name, bytes] : std::vector<std::pair<std::string, std::string>>{
             {"no prompt yet", RETIRE + "\r\n"},
             {"no prompt yet, no newline", RETIRE},
             {"a later line", RETIRE + "\r\nThe rain stops.\r\n" + PROMPT},
             {"a say", "<say>Bob says 'Ready? [yes/no]</say>\r\n" + PROMPT},
             {"a say in quotes", "Bob says 'Ready? [yes/no]'\r\n" + PROMPT},
             {"a tell over two lines",
              "<tell>Bob tells you 'So\r\nReady? [yes/no]</tell>\r\n" + PROMPT},
             {"a say on the prompt", "<say>Bob says 'Ready? [yes/no]" + GA},
             {"an emote", "<emote>Bob asks: Ready? [yes/no]</emote>\r\n" + PROMPT},
             {"a room's text",
              "<room><name>A Shop</name>\r\n<description>Ready? [yes/no]\r\n</description></room>"
                  + PROMPT},
             {"a room's text that closes on its line",
              "<room><name>A Shop</name>\r\n<description>Ready? [yes/no]</description></room>\r\n"
                  + PROMPT},
             {"the pager", RETIRE + "\r\n" + PAGER}}) {
        Game game;
        game.feed(bytes);
        check(!game.has(QUESTION), "no question is raised: " + name);
    }

    Game quiet;
    check(!quiet.request("MMapper.Input.Quiet", R"({"id":"q","text":"look sign"})").empty(),
          "a quiet command goes out");
    quiet.feed("The sign reads:\r\nReady? [yes/no]\r\n" + PROMPT);
    check(quiet.has("MMapper.Input.Reply", "Ready?"), "the hidden reply reaches who asked");
    check(!quiet.has(QUESTION), "and raises no question");

    Game beside;
    check(!beside.request("MMapper.Input.Quiet", R"({"id":"q","text":"stat"})").empty(),
          "a quiet read is out");
    beside.type("leave");
    beside.feed(RETIRE + "\r\n" + PROMPT);
    check(isOpen(beside), "a shown question beside it is raised all the same");

    Game password;
    password.feed(ECHO_OFF);
    password.feed(RETIRE + " " + GA);
    check(!password.has(QUESTION), "nothing is raised while MUME hides what is typed");
}

void closesTest()
{
    Game game;
    game.feed(RETIRE + "\r\n" + PROMPT);
    const std::string first = idOf(last(game));
    game.feed("<tell>Bob tells you 'hi'</tell>\r\n" + PROMPT);
    check(game.count(QUESTION) == 1 && isOpen(game), "a tell and its prompt leave it open");
    game.type("");
    game.takePackages();
    check(isClosed(game), "an empty line closes it");
    game.feed(RETIRE + "\r\n" + PROMPT);
    check(isOpen(game) && idOf(last(game)) != first, "asked again it has a new id");

    game.clear();
    game.lose();
    check(game.count(QUESTION) == 1 && isClosed(game), "a lost connection closes it");
    const std::string second = idOf(last(game));
    game.clear();
    game.connect();
    game.feed("\xff\xfb\xc9");
    game.enter();
    game.feed(RETIRE + " " + GA);
    check(isOpen(game) && idOf(last(game)) != first && idOf(last(game)) != second,
          "the id counts on over connections: " + last(game));

    game.feed("<tell>Bob tells you 'hi'</tell>\r\n" + RETIRE + " " + GA);
    check(isOpen(game) && game.count(QUESTION, R"("open":true)") == 1,
          "the same question drawn again is the same question");
    game.feed("Too late.\r\n" + PROMPT);
    check(isClosed(game), "asked on the prompt, it is closed by another prompt");

    game.feed(RETIRE + "\r\n" + PROMPT);
    game.feed(ECHO_OFF);
    check(isClosed(game), "a password prompt closes it");
}

void lateFrontendTest()
{
    Game game;
    game.feed(RETIRE + "\r\n" + PROMPT);
    const std::string open = last(game);
    game.attach();
    check(!open.empty() && last(game) == open, "a frontend that connects late is told of it");
    game.type("no");
    game.attach();
    check(isClosed(game), "and of its end");
}

/// The command list reads the real clock.
void beQuiet()
{
    std::this_thread::sleep_for(std::chrono::milliseconds(5100));
}

void readsWaitTest()
{
    Game free;
    Game game;
    Game own;
    game.feed(RETIRE + "\r\n" + PROMPT);
    own.feed(RETIRE + "\r\n" + PROMPT);
    beQuiet();
    std::string sent = free.request("MMapper.Input.Quiet", AUTO_STAT);
    check(sent == "stat\r\n", "an automatic read goes out in quiet: " + sent);
    sent = game.request("MMapper.Input.Quiet", AUTO_STAT) + game.wait(1000);
    check(sent.empty() && isOpen(game), "it waits while a question is open: " + sent);
    sent = own.request("MMapper.Input.Quiet", R"({"id":"own","text":"stat"})");
    check(sent == "stat\r\n", "a read the player asked for is not held: " + sent);

    sent = game.request("MMapper.Input.Command", R"({"id":"answer","text":"no"})");
    check(sent == "no\r\n", "nor is the player's own line: " + sent);
    game.feed("Ok.\r\n" + PROMPT);
    check(isClosed(game), "which closes the question");
    beQuiet();
    sent = game.wait(1000);
    check(sent == "stat\r\n", "and the read goes out after it: " + sent);
}

void seriesStopsTest()
{
    const auto sell = [](Game &game, const std::string &after) {
        const std::string first = game.request("MMapper.Trade.Request",
                                               R"({"id":"s","action":"shop.sell",)"
                                               R"("items":["sword","helm"]})");
        check(first == "sell sword\r\n", "a series sends its first line: " + first);
        game.feed("An armourer tells you 'Here you have 38 gold for that.'\r\n"
                  "You sell a sword.\r\n"
                  + after);
    };
    Game on;
    sell(on, PROMPT);
    check(on.has("MMapper.Trade.Operation", R"("step":2)"), "and goes on at the prompt");
    Game asked;
    sell(asked, RETIRE + "\r\n" + PROMPT);
    check(isOpen(asked), "a question that comes with it stays open");
    check(asked.has("MMapper.Trade.Operation", R"("reason":"question open")")
              && !asked.has("MMapper.Trade.Operation", R"("step":2)"),
          "and stops the series before its next line");
}

} // namespace

int main()
{
    shapesTest();
    notAskedTest();
    closesTest();
    lateFrontendTest();
    readsWaitTest();
    seriesStopsTest();
    std::printf("%d of %d checks failed\n", g_failures, g_checks);
    return g_failures == 0 ? 0 : 1;
}
