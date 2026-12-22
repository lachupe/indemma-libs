// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 The MMapper Authors

#include "CoreGame.h"

#include <cstdio>
#include <string>

namespace {

const std::string GLUED_PAGER
    = "*** Return: continue, b: back one page, r: redisplay, q: quit (96%) *** ";

const std::string WORN = "You are using:\r\n"
                         "&lt;worn on back&gt;       a leather backpack\r\n"
                         "&lt;worn as belt&gt;       a broad silver belt\r\n";
const std::string WORN_REST = "&lt;worn on belt&gt;       a small pouch\r\n";

const std::string STAT = "OB: 60%, DB: 62%, PB: 60%, Armour: 66%. Wimpy: 120. Mood: wimpy.\r\n"
                         "Needed: 1,136,776 xp, 0 tp. Gold: 103. Alert: normal.\r\n"
                         "Affected by:\r\n"
                         "- armour\r\n";
const std::string STAT_REST = "- shield\r\n- strength\r\n";

void equipmentTest()
{
    Game game;
    game.type("equipment");
    game.feed(WORN + "\r\n" + PAGER);
    check(game.count("MMapper.Char.Equipment") == 0, "equipment waits for the rest of its pages");
    game.feed("\r\nA hungry warg leaves up.\r\n\r\n" + PAGER);
    check(game.count("MMapper.Char.Equipment") == 0, "someone's line at the pager ends nothing");
    game.type("");
    game.feed(WORN_REST + "\r\n" + PROMPT);
    check(game.count("MMapper.Char.Equipment") == 1, "paged equipment is published once");
    check(game.has("MMapper.Char.Equipment", "leather backpack")
              && game.has("MMapper.Char.Equipment", "broad silver belt")
              && game.has("MMapper.Char.Equipment", "small pouch"),
          "with the rows of both pages");
    check(!game.has("MMapper.Char.Equipment", R"("complete")"), "as a whole listing");

    Game glued;
    glued.type("equipment");
    glued.feed(WORN + "\r\n" + GLUED_PAGER + WORN_REST + "\r\n" + PROMPT);
    check(glued.count("MMapper.Char.Equipment") == 1
              && glued.has("MMapper.Char.Equipment", "small pouch"),
          "a pager glued to the next row cuts nothing");

    Game shown;
    shown.type("equipment");
    shown.feed(WORN + "\r\n" + PAGER);
    shown.type("r");
    shown.feed(WORN + "\r\n" + PAGER);
    shown.type("");
    shown.feed(WORN_REST + "\r\n" + PROMPT);
    check(shown.count("MMapper.Char.Equipment") == 1
              && shown.has("MMapper.Char.Equipment",
                           R"(You are using:\n<worn on back> a leather backpack\n)"
                           R"(<worn as belt> a broad silver belt\n<worn on belt> a small pouch")"),
          "a first page shown again is read once");
}

void plainTest()
{
    Game game;
    game.type("equipment");
    game.feed(WORN + "\r\n" + PROMPT);
    check(game.count("MMapper.Char.Equipment") == 1, "without a pager the prompt has it out");
    game.clear();
    game.feed(WORN + "\r\nA hungry warg leaves up.\r\n");
    check(game.count("MMapper.Char.Equipment") == 1, "and so has the next line");
    game.feed(PROMPT);
    check(game.count("MMapper.Char.Equipment") == 1, "once");

    Game two;
    two.type("look ranger");
    two.feed("The ranger is using:\r\n&lt;wielded&gt;            a long sword\r\n\r\n"
             "You attempt to peek at the inventory:\r\na loaf of bread\r\n\r\n"
             + PROMPT);
    check(two.count("MMapper.Char.Equipment", "long sword") == 1
              && two.count("MMapper.Char.Inventory", "loaf of bread") == 1,
          "two listings of one reply stay two");
}

void quitTest()
{
    Game game;
    game.type("equipment");
    game.feed(WORN + "\r\n" + PAGER);
    game.type("q");
    game.feed("\r\n" + PROMPT);
    check(game.count("MMapper.Char.Equipment") == 1, "q ends the listing");
    check(game.has("MMapper.Char.Equipment", R"("complete":false)"), "and it says it was cut");
    game.clear();
    game.type("inventory");
    game.feed("You are carrying:\r\na brass lantern\r\n\r\n" + PROMPT);
    check(game.count("MMapper.Char.Inventory") == 1 && game.count("MMapper.Char.Equipment") == 0
              && !game.has("MMapper.Char.Inventory", R"("complete")"),
          "the next listing knows nothing of it");
}

void statTest()
{
    Game game;
    game.type("stat");
    game.feed(STAT + STAT_REST + "\r\n" + PROMPT);
    check(game.has("MMapper.Char.Affects", "strength"), "stat tells the affects");
    game.clear();

    game.type("stat");
    game.feed(STAT + "\r\n" + PAGER);
    check(game.count("MMapper.Char.Stat") == 0, "stat waits for the rest of its pages");
    game.type("");
    game.feed(STAT_REST + "\r\n" + PROMPT);
    check(game.count("MMapper.Char.Stat") == 1
              && game.has("MMapper.Char.Stat", R"("affects":["armour","shield","strength"])"),
          "paged stat is published once with every affect");
    check(game.count("MMapper.Char.Affects") == 0, "and ends no affect");
    game.clear();

    game.type("stat");
    game.feed(STAT + "\r\n" + PAGER);
    game.type("q");
    game.feed("\r\n" + PROMPT);
    check(game.count("MMapper.Char.Stat", R"("complete":false)") == 1, "a stat cut with q says so");
    check(game.count("MMapper.Char.Affects") == 0, "and ends no affect either");
    game.clear();

    game.type("stat");
    game.feed(STAT + "\r\n" + PROMPT);
    check(game.count("MMapper.Char.Affects") == 1 && !game.has("MMapper.Char.Affects", "strength"),
          "a whole stat still ends what it does not list");
}

void infoTest()
{
    const std::string head = "Offensive Bonus: 60%, Dodging Bonus: 62%, Parrying Bonus: 60%.\r\n"
                             "You are speaking Westron.\r\n";
    const std::string effects = "You are subjected to the following temporary effects:\r\n";
    Game game;
    game.type("info");
    game.feed(head + "\r\n" + effects + "\r\n" + PAGER);
    check(game.count("MMapper.Char.Score") == 0, "info waits for the rest of its pages");
    game.type("");
    game.feed("- depression\r\n\r\n" + PROMPT);
    check(game.count("MMapper.Char.Score") == 1
              && game.has("MMapper.Char.Score", R"("effects":["depression"])"),
          "effects after the pager are the sheet's");
    game.clear();
    game.type("info");
    game.feed(head + "\r\n" + PAGER);
    game.type("q");
    game.feed("\r\n" + PROMPT);
    check(game.count("MMapper.Char.Score") == 1 && !game.has("MMapper.Char.Score", R"("effects")"),
          "a sheet cut before its effects does not say there are none");
}

void containerTest()
{
    Game game;
    game.type("look in chest");
    game.feed("chest (here) :\r\na gold ring\r\n\r\n" + PAGER);
    game.type("");
    game.feed("a silver rod\r\n\r\n" + PROMPT);
    check(game.count("MMapper.Room.Container") == 1
              && game.has("MMapper.Room.Container", "gold ring")
              && game.has("MMapper.Room.Container", "silver rod"),
          "a container's paged listing is published once, whole");
    check(game.count("MMapper.Char.Container") == 1
              && game.has("MMapper.Char.Container", "silver rod"),
          "for both of its readers");
    game.clear();
    game.type("look in chest");
    game.feed("chest (here) :\r\n\r\n" + PAGER);
    game.type("q");
    game.feed("\r\n" + PROMPT);
    check(!game.has("MMapper.Room.Container", R"("result":"empty")"),
          "a listing left before its first row does not say empty");
}

} // namespace

int main()
{
    equipmentTest();
    plainTest();
    quitTest();
    statTest();
    infoTest();
    containerTest();
    std::printf("%d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
