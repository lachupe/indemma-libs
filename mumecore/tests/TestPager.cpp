// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 The MMapper Authors

#include "CoreGame.h"

#include <cstdio>
#include <string>

namespace {

const std::string GLUED_PAGER
    = "*** Return: continue, b: back one page, r: redisplay, q: quit (96%) *** ";

std::string pagerAt(const int percent)
{
    return "*** Return: continue, b: back one page, r: redisplay, q: quit ("
           + std::to_string(percent) + "%) *** \xff\xf9";
}

const std::string WORN = "You are using:\r\n"
                         "&lt;worn on back&gt;       a leather backpack\r\n"
                         "&lt;worn as belt&gt;       a broad silver belt\r\n";
const std::string WORN_REST = "&lt;worn on belt&gt;       a small pouch\r\n";

const std::string STAT = "OB: 60%, DB: 62%, PB: 60%, Armour: 66%. Wimpy: 120. Mood: wimpy.\r\n"
                         "Needed: 1,136,776 xp, 0 tp. Gold: 103. Alert: normal.\r\n"
                         "Affected by:\r\n"
                         "- armour\r\n";
const std::string STAT_REST = "- shield\r\n- strength\r\n";

const std::string SHEET = "Offensive Bonus: 60%, Dodging Bonus: 62%, Parrying Bonus: 60%.\r\n"
                          "You are speaking Westron.\r\n";
const std::string EFFECTS = "\r\nYou are subjected to the following temporary effects:\r\n";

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

void replayTest()
{
    Game game;
    game.type("equipment");
    game.feed(WORN + WORN_REST + "\r\n" + PROMPT);
    game.type("look in 2.pouch");
    game.feed("pouch (used) :\r\na gold ring\r\na loaf of bread\r\n\r\n" + PROMPT);
    game.type("info");
    game.feed(SHEET + EFFECTS + "- depression\r\n\r\n" + PROMPT);
    game.type("equipment");
    game.feed(WORN + "\r\n" + PAGER);
    game.type("q");
    game.feed("\r\n" + PROMPT);
    game.type("look in 2.pouch");
    game.feed("pouch (used) :\r\na gold ring\r\n\r\n" + PAGER);
    game.type("q");
    game.feed("\r\n" + PROMPT);
    game.type("info");
    game.feed(SHEET + "\r\n" + PAGER);
    game.type("q");
    game.feed("\r\n" + PROMPT);
    game.attach();
    check(game.count("MMapper.Char.Equipment") == 1
              && game.has("MMapper.Char.Equipment", "small pouch")
              && !game.has("MMapper.Char.Equipment", R"("complete")"),
          "a late client is told the whole equipment, not the cut one");
    check(game.count("MMapper.Char.Container") == 1
              && game.has("MMapper.Char.Container", "a loaf of bread"),
          "and the whole container");
    check(game.has("MMapper.Char.Score", "depression")
              && !game.has("MMapper.Char.Score", R"("complete")"),
          "and a sheet that lost nothing to the cut one");

    Game cut;
    cut.type("info");
    cut.feed(SHEET + "\r\n" + PAGER);
    cut.type("q");
    cut.feed("\r\n" + PROMPT);
    cut.attach();
    check(cut.has("MMapper.Char.Score", R"("complete":false)"),
          "with nothing better, the cut sheet");
    cut.type("info");
    cut.feed(SHEET + EFFECTS + "- depression\r\n\r\n" + PROMPT);
    cut.attach();
    check(cut.has("MMapper.Char.Score", "depression")
              && !cut.has("MMapper.Char.Score", R"("complete")"),
          "until a whole one comes");

    Game shop;
    shop.type("inventory");
    shop.feed("You are carrying:\r\na brass lantern\r\n\r\n" + PROMPT);
    shop.attach();
    check(shop.count("MMapper.Char.Inventory", "brass lantern") == 1,
          "a late client gets inventory before any deal");
    std::ignore = shop.request("MMapper.Trade.Request",
                               R"({"id":"v","action":"shop.value","item":"lantern"})");
    shop.feed("<tell>An armourer tells you 'I'd give you two silver for that.'</tell>\r\n" + PROMPT);
    check(shop.count("MMapper.Shop.Deal", R"("kind":"value")") == 1,
          "shop.value publishes one Shop.Deal");
    shop.attach();
    check(shop.count("MMapper.Char.Inventory", "brass lantern") == 1,
          "a value quote does not clear inventory replay");
    shop.type("buy 999");
    shop.feed("There is no such thing for sale.\r\n" + PROMPT);
    shop.attach();
    check(shop.count("MMapper.Char.Inventory", "brass lantern") == 1,
          "a refused miss does not clear inventory replay");
    shop.type("buy 1");
    shop.feed("<tell>An armourer tells you 'Sorry, we are closed.'</tell>\r\n" + PROMPT);
    shop.attach();
    check(shop.count("MMapper.Char.Inventory", "brass lantern") == 1,
          "a refused closed deal does not clear inventory replay");
    shop.type("buy 1");
    shop.feed("<tell>An armourer tells you 'That will be 2 gold.'</tell>\r\n"
              "You now have a helmet.\r\n"
              + PROMPT);
    shop.attach();
    check(shop.count("MMapper.Char.Inventory") == 0,
          "a buy deal clears inventory replay for a late client");
    shop.type("inventory");
    shop.feed("You are carrying:\r\na brass lantern\r\na helmet\r\n\r\n" + PROMPT);
    shop.attach();
    check(shop.count("MMapper.Char.Inventory", "helmet") == 1,
          "a fresh inventory after buy is replayed again");
    shop.type("sell helmet");
    shop.feed("<tell>An armourer tells you 'Here you have 1 gold for that.'</tell>\r\n"
              "You sell a helmet.\r\n"
              + PROMPT);
    shop.attach();
    check(shop.count("MMapper.Char.Inventory") == 0,
          "a sell deal clears inventory replay for a late client");
    shop.type("inventory");
    shop.feed("You are carrying:\r\na brass lantern\r\na helmet\r\n\r\n" + PROMPT);
    shop.attach();
    check(shop.count("MMapper.Char.Inventory", "helmet") == 1,
          "a fresh inventory before mend is replayed again");
    shop.clear();
    std::ignore = shop.request("MMapper.Trade.Request",
                               R"({"id":"m","action":"shop.mend","item":"helmet"})");
    shop.feed("<tell>An armourer tells you 'That will be two silver, please.'</tell>\r\n" + PROMPT);
    check(shop.count("MMapper.Shop.Deal", R"("kind":"mend")") == 1,
          "shop.mend publishes one Shop.Deal");
    shop.attach();
    check(shop.count("MMapper.Char.Inventory") == 0,
          "shop.mend clears inventory replay for a late client");
    shop.type("inventory");
    shop.feed("You are carrying:\r\na brass lantern\r\na helmet\r\n\r\n" + PROMPT);
    shop.attach();
    check(shop.count("MMapper.Char.Inventory", "helmet") == 1,
          "a fresh inventory before resize is replayed again");
    shop.clear();
    std::ignore = shop.request("MMapper.Trade.Request",
                               R"({"id":"r","action":"shop.resize","item":"helmet"})");
    shop.feed("An armourer resizes a helmet to fit you.\r\n"
              "<tell>An armourer tells you 'The total comes to two silver.'</tell>\r\n"
              + PROMPT);
    check(shop.count("MMapper.Shop.Deal", R"("kind":"resize")") == 1,
          "shop.resize publishes one Shop.Deal");
    shop.attach();
    check(shop.count("MMapper.Char.Inventory") == 0,
          "shop.resize clears inventory replay for a late client");
}

void statTest()
{
    Game game;
    game.type("stat");
    game.feed(STAT + STAT_REST + "\r\n" + PROMPT);
    check(game.has("MMapper.Char.Affects", "strength"), "stat tells the affects");
    game.clear();

    game.type("stat");
    game.feed(STAT + "37/37 hits, 66/66 mana, and 13/121 moves.\r\n" + STAT_REST + PROMPT);
    check(game.count("MMapper.Char.Stat", R"("complete":false)") == 1,
          "a score interrupting the effects list cuts stat short");
    check(game.count("MMapper.Char.Score", R"("mp":13)") == 1, "the score still reaches the HUD");
    check(game.count("MMapper.Char.Affects") == 0, "the interruption preserves known effects");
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

void cutShortTest()
{
    const std::string wound = "- a light wound at the head (clean)\r\n";
    const std::string other = "- a light wound at the left hand (clean)\r\n";
    const std::string fight = "You barely slash an orc's right hand.\r\n";
    const std::string score = "37/37 hits, 66/66 mana, and 13/121 moves.\r\n";
    const std::string info = "Offensive Bonus: 60%, Dodging Bonus: 62%, Parrying Bonus: 60%.\r\n"
                             "You are subjected to the following temporary effects:\r\n";
    Game game;
    const auto afflict = [&]() {
        game.type("stat");
        game.feed(STAT + "\r\n" + PROMPT);
        game.clear();
        game.type("stat");
        game.feed(STAT + STAT_REST + wound + "\r\n" + PROMPT);
        check(game.has("MMapper.Char.Affects", R"("location":"head")"), "stat tells the wounds");
        game.clear();
    };
    const auto ended = [&]() {
        return game.count("MMapper.Char.Affects") == 1
               && !game.has("MMapper.Char.Affects", "strength")
               && !game.has("MMapper.Char.Affects", R"("location":"head")");
    };

    afflict();
    game.type("stat");
    game.feed(STAT + fight + PROMPT);
    check(ended(), "a line after a whole stat keeps no ended effect or wound");
    check(!game.has("MMapper.Char.Stat", R"("complete")"), "and the stat is whole");

    afflict();
    game.type("stat");
    game.feed(STAT + fight + other + "\r\n" + PROMPT);
    check(game.count("MMapper.Char.Stat", R"("complete":false)") == 1,
          "a row after a fight line shows stat was interrupted");
    check(game.count("MMapper.Char.Affects") == 0, "and drops no effect or wound");

    afflict();
    game.type("info");
    game.feed(info + "- armour\r\n" + fight + "\r\n" + PROMPT);
    check(game.count("MMapper.Char.Affects") == 1
              && !game.has("MMapper.Char.Affects", R"("location":"head")"),
          "a line after a whole info keeps no ended wound");

    afflict();
    game.type("info");
    game.feed("You have 30/37 hit, 66/66 mana, and 100/121 movement points.\r\n" + info
              + "- armour\r\n" + score + PROMPT);
    check(!game.has("MMapper.Char.Affects", R"("location":"head")"), "a score after info too");
    check(!game.all("MMapper.Char.Score").empty()
              && game.all("MMapper.Char.Score").back().find(R"("mp":13)") != std::string::npos,
          "the sheet published behind a score keeps its newer pools");

    afflict();
    game.type("info");
    game.feed(info + "- shield\r\n" + fight + other + "\r\n" + PROMPT);
    check(game.count("MMapper.Char.Affects") == 0, "a fight line inside info drops no wound");
    check(!game.has("MMapper.Char.Score", R"("effects")"), "and info tells no partial effects");
    game.clear();

    const auto last = [&]() {
        const auto sent = game.all("MMapper.Char.Affects");
        return sent.empty() ? std::string{} : sent.back();
    };
    const std::string flee = "You flee head over heels.\r\n";
    const std::string unprotected = "You feel less protected.\r\n";
    const std::string bleed = "You bleed from open wounds.\r\n";

    afflict();
    game.type("stat");
    game.feed(STAT + flee + PROMPT);
    check(last().find("panic") != std::string::npos, "stat keeps the panic of a flee behind it");

    afflict();
    game.type("stat");
    game.feed(STAT + unprotected + PROMPT);
    check(!last().empty() && last().find("armour") == std::string::npos,
          "stat brings back no armour that ended behind it");

    afflict();
    game.type("stat");
    game.feed(STAT + bleed + PROMPT);
    check(last().find("bleeding") != std::string::npos, "stat keeps bleeding seen behind it");

    afflict();
    game.type("info");
    game.feed(info + "- shield\r\n" + bleed + PROMPT);
    check(last().find("bleeding") != std::string::npos, "info keeps bleeding seen behind it");
    game.clear();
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

void shownAgainTest()
{
    const std::string chest = "chest (here) :\r\na gold ring\r\n\r\n";
    Game first;
    first.type("look in chest");
    first.feed(chest + pagerAt(40));
    first.type("r");
    first.feed(chest + pagerAt(40));
    first.type("");
    first.feed("a silver rod\r\n\r\n" + pagerAt(80));
    first.type("");
    first.feed("a brass key\r\n\r\n" + PROMPT);
    check(first.count("MMapper.Room.Container") == 1 && first.count("MMapper.Char.Container") == 1,
          "a container whose first page is shown again is published once");
    check(first.has("MMapper.Char.Container", R"("target":"chest")")
              && first.has("MMapper.Char.Container", R"("listingMode":"grouped")"),
          "with the target and the mode of the look");
    check(!first.has("MMapper.Room.Container", R"("complete")")
              && !first.has("MMapper.Char.Container", R"("complete")")
              && first.has("MMapper.Room.Container",
                           R"(chest (here) :\na gold ring\na silver rod\na brass key")"),
          "whole and with each row once");

    Game back;
    back.type("look in chest");
    back.feed(chest + pagerAt(40));
    back.type("");
    back.feed("a silver rod\r\n\r\n" + pagerAt(80));
    back.type("b");
    back.feed(chest + pagerAt(40));
    back.type("");
    back.feed("a silver rod\r\n\r\n" + pagerAt(80));
    back.type("");
    back.feed("a brass key\r\n\r\n" + PROMPT);
    check(back.count("MMapper.Room.Container") == 1 && back.count("MMapper.Char.Container") == 1
              && back.has("MMapper.Char.Container", R"("target":"chest")")
              && !back.has("MMapper.Char.Container", R"("complete")"),
          "back to the first page starts the same listing over");

    Game later;
    later.type("look in chest");
    later.feed(chest + pagerAt(40));
    later.type("");
    later.feed("a silver rod\r\n\r\n" + pagerAt(80));
    later.type("r");
    later.feed("a silver rod\r\n\r\n" + pagerAt(80));
    later.type("");
    later.feed("a brass key\r\n\r\n" + PROMPT);
    check(later.count("MMapper.Room.Container", R"("complete":false)") == 1
              && later.count("MMapper.Char.Container", R"("complete":false)") == 1,
          "a container whose later page is shown again is not called whole");

    Game worn;
    worn.type("equipment");
    worn.feed(WORN + "\r\n" + pagerAt(40));
    worn.type("");
    worn.feed(WORN_REST + "\r\n" + pagerAt(80));
    worn.feed("\r\nA hungry warg leaves up.\r\n\r\n" + pagerAt(80));
    worn.type("");
    worn.feed(WORN_REST + "\r\n" + PROMPT);
    check(worn.count("MMapper.Char.Equipment") == 1
              && !worn.has("MMapper.Char.Equipment", R"("complete")"),
          "a pager that comes again after someone's line shows no page again");
}

void sheetShownAgainTest()
{
    Game stat;
    stat.type("stat");
    stat.feed(STAT + "\r\n" + pagerAt(40));
    stat.type("r");
    stat.feed(STAT + "\r\n" + pagerAt(40));
    stat.type("");
    stat.feed(STAT_REST + "\r\n" + PROMPT);
    check(stat.count("MMapper.Char.Stat") == 1
              && stat.has("MMapper.Char.Stat", R"("affects":["armour","shield","strength"])")
              && !stat.has("MMapper.Char.Stat", R"("complete")"),
          "a stat whose first page is shown again is whole");
    stat.clear();
    stat.type("stat");
    stat.feed(STAT + "\r\n" + pagerAt(40));
    stat.type("");
    stat.feed("- shield\r\n\r\n" + pagerAt(80));
    stat.type("r");
    stat.feed("- shield\r\n\r\n" + pagerAt(80));
    stat.type("");
    stat.feed("- bless\r\n\r\n" + PROMPT);
    check(stat.count("MMapper.Char.Stat", R"("complete":false)") == 1,
          "a stat whose later page is shown again is not");

    const std::string head = "You are a male Dwarf.\r\n"
                             "Offensive Bonus: 60%, Dodging Bonus: 62%, Parrying Bonus: 60%.\r\n"
                             "You are speaking Westron.\r\n"
                             "You are subjected to the following temporary effects:\r\n"
                             "- armour\r\n";
    Game info;
    info.type("info");
    info.feed(head + "\r\n" + pagerAt(40));
    info.type("r");
    info.feed(head + "\r\n" + pagerAt(40));
    info.type("");
    info.feed("- shield\r\n\r\n" + PROMPT);
    check(info.count("MMapper.Char.Score") == 1
              && info.has("MMapper.Char.Score", R"("effects":["armour","shield"])")
              && !info.has("MMapper.Char.Score", R"("complete")"),
          "a sheet whose first page is shown again has each effect once");
    info.clear();
    info.type("info");
    info.feed(head + "\r\n" + pagerAt(40));
    info.type("");
    info.feed("- shield\r\n\r\n" + pagerAt(80));
    info.type("r");
    info.feed("- shield\r\n\r\n" + pagerAt(80));
    info.type("");
    info.feed("- bless\r\n\r\n" + PROMPT);
    check(info.count("MMapper.Char.Score", R"("complete":false)") == 1
              && !info.has("MMapper.Char.Score", R"("effects")"),
          "a sheet whose later page is shown again says so and tells no effects");
}

void otherHeaderTest()
{
    Game game;
    game.type("equipment");
    game.feed(WORN + "\r\n" + PAGER);
    game.feed("You are carrying:\r\na brass lantern\r\n\r\n" + PROMPT);
    check(game.count("MMapper.Char.Equipment", R"("complete":false)") == 1,
          "a waiting listing ended by another header says it was cut");
    check(game.count("MMapper.Char.Inventory") == 1
              && !game.has("MMapper.Char.Inventory", R"("complete")"),
          "and the other one is whole");

    Game chests;
    chests.type("look in chest");
    chests.feed("chest (here) :\r\na gold ring\r\n\r\n" + PAGER);
    chests.feed("box (here) :\r\na brass key\r\n\r\n" + PROMPT);
    check(chests.count("MMapper.Room.Container", R"("complete":false)") == 1
              && chests.count("MMapper.Room.Container") == 2
              && !chests.has("MMapper.Room.Container", "box (here) :\",\"text"),
          "a waiting container ended by another container's header says so too");

    Game peek;
    peek.type("look ranger");
    peek.feed("The ranger is using:\r\n&lt;wielded&gt;            a long sword\r\n\r\n" + PAGER);
    peek.type("");
    peek.feed("You attempt to peek at the inventory:\r\na loaf of bread\r\n\r\n" + PROMPT);
    check(peek.count("MMapper.Char.Equipment") == 1
              && !peek.has("MMapper.Char.Equipment", R"("complete")")
              && peek.count("MMapper.Char.Inventory", "loaf of bread") == 1,
          "a peek after the pager ends someone's equipment as whole");
}

void shopTest()
{
    const std::string list = "You can buy:\r\n"
                             "1. a spiked collar (satisfactory, new) for one silver.\r\n";
    const std::string second = "2. a brass lamp up to two silver.\r\n";
    Game game;
    game.type("list lamp");
    game.feed(list + "\r\n" + pagerAt(40));
    game.type("r");
    game.feed(list + "\r\n" + pagerAt(40));
    game.type("");
    game.feed(second + "\r\n" + PROMPT);
    check(game.count("MMapper.Shop.List") == 1 && game.has("MMapper.Shop.List", R"("query":"lamp")")
              && game.has("MMapper.Shop.List", R"("complete":true)"),
          "a shop list whose first page is shown again is published once with its query");
}

const std::string PRAC = "You have 2 practice sessions left.\r\n"
                         "Skill / Spell       Knowledge  Difficulty  Class    Mana  Casting time\r\n"
                         "----------------------------------------------------------------------\r\n"
                         "Climb               Good       Very easy   None\r\n"
                         "Rescue              Fair       Easy        Warrior\r\n";
const std::string PRAC_REST = "Two-handed weapons *Average    Normal      Warrior\r\n";

void practiceTest()
{
    Game game;
    game.type("prac");
    game.feed(PRAC + "\r\n" + PAGER);
    check(game.count("MMapper.Char.Skills") == 0, "a practice table waits for its next page");
    game.type("");
    game.feed(PRAC_REST + "\r\n" + PROMPT);
    check(game.count("MMapper.Char.Skills") == 1
              && game.has("MMapper.Char.Skills", R"("complete":true)")
              && game.has("MMapper.Char.Skills", "Rescue")
              && game.has("MMapper.Char.Skills", "Two-handed weapons"),
          "and is published once, whole");
    game.clear();
    game.type("prac");
    game.feed(PRAC + "\r\n" + PROMPT);
    check(game.count("MMapper.Char.Skills") == 1
              && game.has("MMapper.Char.Skills", R"("complete":true)"),
          "without a pager the prompt has it out");
}

void quietPracticeTest()
{
    Game game;
    check(!game.request("MMapper.Input.Quiet", R"({"id":"q","text":"prac"})").empty(),
          "the game may read prac on its own");
    game.clear();
    game.feed(PRAC + "\r\n" + PAGER);
    game.feed(PRAC_REST + "\r\n" + PROMPT);
    check(game.count("MMapper.Char.Skills") == 1
              && game.has("MMapper.Char.Skills", R"("complete":true)")
              && game.has("MMapper.Char.Skills", "Two-handed weapons"),
          "a hidden practice table over a pager is published once, whole");
    check(!game.has("MMapper.Terminal.Output", "Climb")
              && !game.has("MMapper.Terminal.Output", "Two-handed")
              && !game.has("MMapper.Terminal.Output", "Return: continue"),
          "and neither its rows nor the pager are shown");
    game.clear();
    game.type("prac");
    game.feed(PRAC + "\r\n" + PROMPT);
    check(game.has("MMapper.Terminal.Output", "Climb"), "the player's own prac after it is shown");
}

void quietItemsTest()
{
    Game game;
    check(!game.request("MMapper.Input.Quiet", R"({"id":"q","text":"equipment"})").empty(),
          "the game may read equipment on its own");
    game.clear();
    game.feed(WORN + "\r\n" + PAGER);
    game.feed("\r\n" + WORN_REST + "\r\n" + PROMPT);
    check(!game.has("MMapper.Terminal.Output", "small pouch"),
          "a hidden listing that goes on after a pager and a blank line stays hidden");
    check(game.has("MMapper.Input.Reply", "small pouch")
              && game.count("MMapper.Char.Equipment") == 1,
          "and is answered whole");

    Game stat;
    std::ignore = stat.request("MMapper.Input.Quiet", R"({"id":"s","text":"stat"})");
    stat.clear();
    stat.feed(STAT + "\r\n" + PAGER);
    stat.feed("\r\n" + STAT_REST + "\r\n" + PROMPT);
    check(!stat.has("MMapper.Terminal.Output", "shield")
              && stat.has("MMapper.Input.Reply", "strength"),
          "and so does a hidden stat");

    const std::string invHead = "You are carrying:\r\na brass lantern\r\na loaf of bread\r\n";
    const std::string invRest = "a small pouch\r\n";
    Game inv;
    check(!inv.request("MMapper.Input.Quiet", R"({"id":"i","text":"inventory"})").empty(),
          "the game may read inventory on its own");
    inv.clear();
    inv.feed(invHead + "\r\n" + PAGER);
    inv.feed("\r\n" + invRest + "\r\n" + PROMPT);
    check(!inv.has("MMapper.Terminal.Output", "small pouch")
              && !inv.has("MMapper.Terminal.Output", "Return: continue"),
          "a hidden inventory over a pager stays hidden");
    check(inv.has("MMapper.Input.Reply", "small pouch") && inv.count("MMapper.Char.Inventory") == 1
              && inv.has("MMapper.Char.Inventory", "brass lantern")
              && inv.has("MMapper.Char.Inventory", "small pouch"),
          "and is answered and published whole");
}

void peekShownAgainTest()
{
    const std::string rows = "The ranger is using:\r\n&lt;wielded&gt;            a long sword\r\n";
    const std::string rest = "&lt;worn on belt&gt;       a small pouch\r\n\r\n"
                             "You attempt to peek at the inventory:\r\na loaf of bread\r\n\r\n";
    const std::string end = "a brass lantern\r\n\r\n";
    Game one;
    one.type("look ranger");
    one.feed(rows + rest + pagerAt(60));
    one.type("r");
    one.feed(rows + rest + pagerAt(60));
    one.type("");
    one.feed(end + PROMPT);
    check(one.count("MMapper.Char.Equipment") == 1
              && !one.has("MMapper.Char.Equipment", R"("complete")"),
          "equipment before a peek is told once when its page is shown again");
    check(one.count("MMapper.Char.Inventory") == 1
              && !one.has("MMapper.Char.Inventory", R"("complete")")
              && one.has("MMapper.Char.Inventory", R"(\na loaf of bread\na brass lantern")"),
          "and so is the peek, whole");

    Game back;
    back.type("look ranger");
    back.feed(rows + "\r\n" + pagerAt(40));
    back.type("");
    back.feed(rest + pagerAt(80));
    back.type("r");
    back.feed(rest + pagerAt(80));
    back.type("b");
    back.feed(rows + "\r\n" + pagerAt(40));
    back.type("");
    back.feed(rest + pagerAt(80));
    back.type("");
    back.feed(end + PROMPT);
    check(back.count("MMapper.Char.Equipment") == 1
              && !back.has("MMapper.Char.Equipment", R"("complete")")
              && back.has("MMapper.Char.Equipment", "small pouch"),
          "nor is it told again after going back over two pages");
    check(back.count("MMapper.Char.Inventory") == 1
              && !back.has("MMapper.Char.Inventory", R"("complete")")
              && back.has("MMapper.Char.Inventory", R"(\na loaf of bread\na brass lantern")"),
          "and the peek is told once with each row once");
    back.clear();
    back.type("look ranger");
    back.feed(rows + rest + PROMPT);
    check(back.count("MMapper.Char.Equipment") == 1, "the next look tells the equipment anew");
}

} // namespace

int main()
{
    equipmentTest();
    replayTest();
    plainTest();
    quitTest();
    statTest();
    cutShortTest();
    infoTest();
    containerTest();
    shownAgainTest();
    sheetShownAgainTest();
    otherHeaderTest();
    shopTest();
    practiceTest();
    quietPracticeTest();
    quietItemsTest();
    peekShownAgainTest();
    std::printf("%d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
