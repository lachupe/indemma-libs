// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 The MMapper Authors

#include "CoreGame.h"

#include <cstdio>
#include <string>
#include <string_view>
#include <vector>

#include <QByteArray>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QString>
#include <QStringList>

namespace {

struct Fake final
{
    const char *line;
    const char *package;
    const char *needle;
    bool logged = true;
};

const Fake g_acted[] = {
    {"A wight-noble disappears into nothing.", "MMapper.Combat.Event", R"("detail":"disappeared")"},
    {"You receive your share of experience.", "MMapper.Combat.Event", R"("kind":"experience")", false},
    {"Bob stores your stuff in the safe, and helps you into your chamber.",
     "MMapper.Session.State",
     R"("game":"rented")"},
    {"Bob &gt; You have been idle, and are pulled into a void.",
     "MMapper.Session.State",
     R"("game":"void")"},
    {"Bob is dead! R.I.P.", "MMapper.Combat.Event", R"("kind":"death")"},
    {"Bob sends you sprawling.", "MMapper.Combat.Event", R"("kind":"bash")"},
    {"Bob slashes your head extremely hard and shatters it.",
     "MMapper.Combat.Event",
     R"("kind":"blow")"},
    {"Bob bites you!", "MMapper.Combat.Event", R"("kind":"blow")"},
    {"Bob opens the gate.", "MMapper.Room.Door", ""},
    {"Bob gives you a sword.", "MMapper.Char.Item", "sword"},
    {"Bob gives you a puzzled look.", "MMapper.Char.Item", "look"},
    {"Bob now follows you.", "MMapper.Char.Followers", "Bob"},
    {"Bob magically creates a mushroom.", "MMapper.Room.Event", "mushroom"},
};

const Fake g_said[] = {
    {"You stored it.", "MMapper.Combat.Event", R"("kind":"stored")"},
    {"Your mind feels empty for a while.", "MMapper.Combat.Event", R"("kind":"stored")"},
    {"A wight-noble disappears into nothing.", "MMapper.Combat.Event", R"("detail":"disappeared")"},
    {"You receive your share of experience.", "MMapper.Combat.Event", R"("kind":"experience")"},
    {"You are hungry.", "MMapper.Char.Needs", "hungry"},
    {"You are dead! Sorry...", "MMapper.Combat.Event", ""},
    {"Alas, you cannot go that way...", "MMapper.Char.Refused", ""},
    {"3 pm on Highday, the 18th of Halimath, year 2950 of the Third Age.",
     "MMapper.Time.State",
     "2950"},
    {"OB: 60%, DB: 62%, PB: 60%, Armour: 66%. Wimpy: 120. Mood: wimpy.", "MMapper.Char.Stat", ""},
    {"Goodbye, friend.. Come back soon!", "MMapper.Session.State", R"("game":"quit")"},
    {"You can buy:", "MMapper.Shop.List", ""},
    {"There is no such thing for sale.", "MMapper.Shop.Deal", ""},
    {"You see some apparent, bloody tracks of *an Orc* leading east, done less than 1 hour ago.",
     "MMapper.Char.Track",
     R"("kind":"trail")"},
    {"Aha, you have found your victim!", "MMapper.Char.Track", R"("kind":"end")"},
};

void factsTest()
{
    Game game;
    for (const Fake &fake : g_acted) {
        const std::string line = fake.line;
        for (const std::string tag : {"emote", "social"}) {
            const std::string open = "<" + tag + ">";
            const std::string close = "</" + tag + ">";
            game.enter();
            game.feed(open + line + close + "\r\n" + PROMPT);
            check(!game.has(fake.package, fake.needle), open + line + " is no " + fake.package);
            check(game.has("MMapper.Xml.Element", R"("tag":")" + tag),
                  open + line + " is still Xml.Element");
            if (fake.logged) {
                check(game.has("MMapper.Log.Line", R"("comm.)" + tag),
                      open + line + " keeps its tag in the Log");
            } else {
                check(!game.has("MMapper.Log.Line", line),
                      open + line + " still follows the priority-zero XP rule");
            }
            game.enter();
            game.feed(open + line + "\r\n" + close + PROMPT);
            check(!game.has(fake.package, fake.needle),
                  open + line + " closed on the next line is no " + fake.package);
        }
    }
    for (const Fake &fake : g_said) {
        const std::string line = fake.line;
        game.enter();
        game.feed("<say>Bob says 'I was told\r\n" + line + "</say>\r\n" + PROMPT);
        check(!game.has(fake.package, fake.needle), "the last line of a say is no fact: " + line);
        check(game.has("MMapper.Terminal.Output", line.substr(0, 10)),
              "and it is in the terminal: " + line);
        game.enter();
        game.feed("<narrate>Bob narrates 'I was told\r\n" + line + "\r\nand more'</narrate>\r\n"
                  + PROMPT);
        check(!game.has(fake.package, fake.needle),
              "the middle line of a narrate is no fact: " + line);
    }
    Game bare;
    const auto alone = [&bare](const Fake &fake) {
        bare.enter();
        bare.feed(std::string(fake.line) + "\r\n" + PROMPT);
        check(bare.has(fake.package, fake.needle),
              std::string(fake.line) + " alone is " + fake.package);
    };
    for (const Fake &fake : g_acted) {
        alone(fake);
    }
    for (const Fake &fake : g_said) {
        alone(fake);
    }
    Game own;
    own.feed("<emote>Tester is dead! R.I.P.</emote>\r\n" + PROMPT);
    check(!own.has("MMapper.Combat.Event"), "the player's own emote is speech too");

    Game after;
    after.feed("<say>Bob says 'You are hungry.'\r\n</say>You are hungry.\r\n" + PROMPT);
    check(after.has("MMapper.Char.Needs", "hungry"),
          "a fact on the line that begins with the closing tag is read");
}

std::string tell(const std::string &speaker, const std::string &said)
{
    return "<tell>" + speaker + " tells you '" + said + "'</tell>\r\n";
}

void keeperTest()
{
    const std::string innkeeper = "The <character>innkeeper</character>";
    const std::string armourer = "An <character>armourer</character>";
    const std::string dori = "<character>Dori the armourer</character>";
    const std::string erienal = "<character>Erienal</character>";
    const std::string bob = "<character><player>Bob</player></character>";
    const std::string cost = "It will cost you <status>27</status> copper pennies per day.";
    const std::string lasts = "You have enough money for five months.\r\n";
    const std::string shut = "Sorry, we are closed. We will open at 6am.";

    Game game;
    for (const std::string &keeper : {innkeeper, erienal}) {
        game.enter();
        game.feed(tell(keeper, cost) + lasts + PROMPT);
        check(game.has("MMapper.Inn.Offer", R"("perDayCopper":27)"), keeper + " names a rent");
    }
    Game old;
    old.feed("<tell>Erienal tells you 'It will cost you 27 copper pennies per day.'\r\n</tell>"
             + lasts + PROMPT);
    check(old.has("MMapper.Inn.Offer", R"("lastsText":"You have)"),
          "the offer whose tag closes on the next line keeps both its lines");

    for (const std::string &keeper : {armourer, dori}) {
        game.enter();
        game.feed(tell(keeper, shut) + PROMPT);
        check(game.has("MMapper.Shop.Deal", R"("kind":"closed")"), keeper + " says it is closed");
        game.clear();
        game.feed(tell(keeper, "That'll be two gold, please.") + "You now have a sword.\r\n"
                  + PROMPT);
        check(game.has("MMapper.Shop.Deal", R"("amountCopper":4000)"), keeper + " names a price");
        game.clear();
        game.feed("<tell>" + keeper
                  + " tells you 'That will be two gold\r\nand 11 silver, please.'</tell>\r\n"
                    "You now have a sword.\r\n"
                  + PROMPT);
        check(game.has("MMapper.Shop.Deal", R"("amountText":"two gold and 11 silver")"),
              keeper + " names a price over two lines");
    }

    for (const std::string &player : {bob,
                                      std::string("Bob"),
                                      std::string("Kili"),
                                      std::string("Ranger"),
                                      std::string("A friend"),
                                      std::string("*an Orc*")}) {
        game.enter();
        game.feed(tell(player, cost) + lasts + PROMPT);
        check(!game.has("MMapper.Inn.Offer"), player + " names no rent");
        game.feed(tell(player, shut) + PROMPT);
        check(!game.has("MMapper.Shop.Deal"), player + " closes no shop");
        game.feed(tell(player, "I sold mine for 900 gold") + "You now have a sword.\r\n" + PROMPT);
        check(!game.has("MMapper.Shop.Deal"), player + " names no price");
    }

    Game emote;
    emote.feed("<emote>Dori the armourer tells you 'Sorry, we are closed'</emote>\r\n" + PROMPT);
    check(!emote.has("MMapper.Shop.Deal"), "an emote in a keeper's words closes no shop");
    Game wrapped;
    wrapped.feed("<tell>" + bob
                 + " tells you 'I heard this:\r\n"
                   "An armourer tells you 'Sorry, we are closed'</tell>\r\n"
                 + PROMPT);
    check(!wrapped.has("MMapper.Shop.Deal"),
          "a player's wrapped tell quoting a keeper is no keeper's");

    Game value;
    check(!value
               .request("MMapper.Trade.Request",
                        R"({"id":"v","action":"shop.value","item":"sword"})")
               .empty(),
          "a value request goes to MUME");
    value.feed(tell(bob, "I give 900 gold for it") + PROMPT);
    check(!value.has("MMapper.Shop.Deal"), "a player's price answers no value request");
    value.feed(tell(bob, "I give 900 gold for it")
               + "<emote>Bob resizes a helm to fit you.</emote>\r\n"
               + tell(armourer, "I'll give you two gold for that.") + PROMPT);
    check(value.has("MMapper.Shop.Deal", R"("amountCopper":4000)"), "the armourer's price does");
    check(value.has("MMapper.Shop.Deal", R"("keeper":"An armourer")"), "and names the armourer");
    check(!value.has("MMapper.Shop.Deal", "900"), "and Bob's words are not in it");
}

void communicationTest()
{
    Game quoted;
    quoted.feed("<tell>Bob tells you 'Kili tells the group 'come''</tell>\r\n" + PROMPT);
    check(!quoted.has("MMapper.Comm.Group"), "a tell that quotes a group tell is no Comm.Group");
    check(quoted.has("MMapper.Log.Line", R"("comm.tell")"), "the Log files it as a tell");
    check(!quoted.has("MMapper.Log.Line", R"("comm.gtell")"), "and not as a group tell");
    Game group;
    group.feed("<tell>Kili tells the group 'come'</tell>\r\n" + PROMPT);
    check(group.has("MMapper.Comm.Group", R"("speaker":"Kili")"), "a group tell is Comm.Group");
    check(group.has("MMapper.Log.Line", R"("comm.gtell")"), "and a group tell in the Log");

    Game hand;
    hand.feed("<social>Bob raises his hand.</social>\r\n" + PROMPT);
    check(hand.has("MMapper.Room.HandRaised", "Bob"), "the raise social raises a hand");
    Game acted;
    acted.feed("<emote>Bob raises his hand.</emote>\r\n" + PROMPT);
    check(!acted.has("MMapper.Room.HandRaised"), "an emote raises none");

    Game pager;
    pager.type("prac");
    pager.feed("<say>Bob says 'see\r\n*** Return: continue, b: back, r: refresh, q: quit, 41% ***"
               "You are hungry.'</say>\r\n"
               + PROMPT);
    check(!pager.has("MMapper.Char.Needs"), "a pager written in a say frees no fact after it");
    check(pager.has("MMapper.Terminal.Output", "41%"), "and stays in the terminal");
}

void colourTest()
{
    const std::string green = "\x1b[32m";
    const std::string plain = "\x1b[0m";
    Game group;
    group.feed("<tell>" + green + "Kili" + plain + " tells the group '" + green + "come" + plain
               + "'</tell>\r\n" + PROMPT);
    check(group.has("MMapper.Comm.Group", R"("line":"Kili tells the group 'come'")")
              && group.has("MMapper.Comm.Group", R"("speaker":"Kili")")
              && group.has("MMapper.Comm.Group", R"("text":"come")"),
          "a coloured group tell is Comm.Group without the colour");
    Game own;
    own.feed("<tell>" + green + "You tell the group 'come'" + plain + "</tell>\r\n" + PROMPT);
    check(own.has("MMapper.Comm.Group", R"("speaker":"you")"),
          "the player's own coloured group tell is Comm.Group");
    check(own.has("MMapper.Log.Line", R"("comm.gtell")"), "and a group tell in the Log");
    Game social;
    social.feed("<social>" + green + "Bob" + plain + " agrees with you." + plain + "</social>\r\n"
                + PROMPT);
    check(social.has("MMapper.Room.Social", R"("actor":"Bob")"), "a coloured social is Room.Social");
}

void listingTest()
{
    const std::string shout = "<tell>Bob tells you 'You can buy:'</tell>\r\n";
    Game shop;
    shop.type("list");
    shop.feed("You can buy:\r\n"
              "1. a spiked collar (satisfactory, new) for one silver and 25 copper.\r\n"
              + shout + "2. a brass lamp up to two silver.\r\n\r\n" + PROMPT);
    check(shop.count("MMapper.Shop.List") == 1, "a tell in a shop list makes no second list");
    check(shop.has("MMapper.Shop.List", "spiked collar")
              && shop.has("MMapper.Shop.List", "brass lamp"),
          "the list has the rows before and after the tell");
    check(!shop.has("MMapper.Shop.List", "Bob"), "and not the tell");

    Game carried;
    carried.type("inventory");
    carried.feed("You are carrying:\r\na brass lantern\r\n"
                 "<say>Bob says 'I have\r\na golden crown\r\n\r\n'</say>\r\n"
                 "a leather bag\r\n\r\n"
                 + PROMPT);
    check(carried.has("MMapper.Char.Inventory", "brass lantern")
              && carried.has("MMapper.Char.Inventory", "leather bag"),
          "the inventory has the rows before and after the say");
    check(!carried.has("MMapper.Char.Inventory", "golden crown"), "and not the say's");

    Game stat;
    stat.type("stat");
    stat.feed(
        "OB: 60%, DB: 62%, PB: 60%, Armour: 66%. Wimpy: 120. Mood: wimpy.\r\n"
        "<tell>Bob tells you 'my stat is\r\nNeeded: 5 xp, 0 tp. Gold: 1. Alert: normal.'</tell>\r\n"
        "Needed: 1,136,776 xp, 0 tp. Gold: 103. Alert: normal.\r\n\r\n"
        + PROMPT);
    check(stat.has("MMapper.Char.Stat", R"("neededXp":1136776)"), "the stat goes on after a tell");
}

void wrappedTest()
{
    Game game;
    game.feed("<tell>Bob tells you 'bring\r\nrope'</tell>\r\n" + PROMPT);
    check(game.has("MMapper.Log.Line", R"(bring rope'\r\n")"),
          "the rows of a wrapped tell are one line");
    game.enter();
    game.feed("<say>Bob says 'bring\r\nthe long\r\nrope'</say>\r\n" + PROMPT);
    check(game.has("MMapper.Log.Line", R"(bring the long rope'\r\n")"),
          "three rows of a say are one line");
    game.enter();
    game.feed("<say>Bob says 'bring\r\n\r\nrope'</say>\r\n" + PROMPT);
    check(game.has("MMapper.Log.Line", R"(bring rope'\r\n")"),
          "a blank row inside a say leaves no empty line in the Log");
    game.enter();
    game.feed("<tell>\x1b[32mBob tells you 'bring\x1b[0m\r\n\x1b[32mrope'\x1b[0m</tell>\r\n"
              + PROMPT);
    check(game.has("MMapper.Log.Line", R"('bring\u001b[0m \u001b[32mrope'\u001b[0m\r\n")"),
          "a wrapped tell keeps the colours of its rows");
}

QString logOf(const Game &game)
{
    QStringList lines;
    for (const std::string &json : game.all("MMapper.Log.Line")) {
        const QJsonObject line = QJsonDocument::fromJson(QByteArray::fromStdString(json)).object();
        QStringList comm;
        for (const QJsonValue &tag : line["tags"].toArray()) {
            if (tag.toString().startsWith(QStringLiteral("comm."))) {
                comm.append(tag.toString());
            }
        }
        const QString text = line["text"].toString();
        const bool oneLine = text.count(QLatin1Char('\n')) == 1 && text.endsWith(QLatin1Char('\n'));
        lines.append(line["plain"].toString() + QLatin1Char('[') + comm.join(QLatin1Char(','))
                     + QLatin1Char(']') + (oneLine ? QString{} : QStringLiteral(" broken")));
    }
    return lines.join(QLatin1Char('|'));
}

void closedLaterTest()
{
    const std::string sky = "The sky is grey.";
    const std::string blow = "Bob slashes your head extremely hard and shatters it.";
    Game game;
    const auto logs = [&game](const std::string &sent, const std::string &wanted) {
        game.enter();
        game.feed(sent);
        const std::string got = logOf(game).toStdString();
        check(got == wanted, "the Log of " + sent + " is " + wanted + ", got " + got);
    };
    for (const std::string tag :
         {"say", "tell", "narrate", "shout", "yell", "song", "pray", "emote", "social"}) {
        const std::string open = "<" + tag + ">";
        const std::string close = "</" + tag + ">";
        const std::string words = "Bob tells you 'hi'";
        const std::string row = open + words + "\r\n";
        const std::string line = words + "[comm." + tag + "]";
        const std::string text = "|" + sky + "[]";
        logs(open + words + close + "\r\n" + PROMPT, line);
        logs(row + close + "\r\n" + PROMPT, line);
        logs(row + close + PROMPT, line);
        logs(row + "\r\n" + close + "\r\n" + PROMPT, line);
        logs(row + "\x1b[0m" + close + "\r\n" + PROMPT, line);
        logs(row + close + "\r\n" + sky + "\r\n" + PROMPT, line + text);
        logs(row + close + sky + "\r\n" + PROMPT, line + text);
        logs(open + words + close + " " + sky + "\r\n" + PROMPT, line + text);
        logs(row + close + "You are hungry.\r\n" + PROMPT, line + "|You are hungry.[]");
        logs(row + close + "Ok.\r\n" + PROMPT, line);
        logs(row + close + "\r\nOk.\r\n" + PROMPT, line);
        logs(row + close + row + close + "\r\n" + PROMPT, line + "|" + line);
        logs(open + "Bob tells you 'hi\r\nho\r\nhey'\r\n" + close + sky + "\r\n" + PROMPT,
             "Bob tells you 'hi ho hey'[comm." + tag + "]" + text);
        logs(open + "Bob tells you 'hi\r\nhey'" + close + " " + sky + "\r\n" + PROMPT,
             "Bob tells you 'hi hey'[comm." + tag + "]" + text);
        logs(row + PROMPT, line);
        for (const std::string &between : {std::string("\r\n"), std::string()}) {
            game.enter();
            game.feed(row + close + between + blow + "\r\n" + PROMPT);
            const std::string got = logOf(game).toStdString();
            check(got == line || got.starts_with(line + "|" + blow + "[]"),
                  "a blow after " + tag + " leaves it whole: " + got);
            check(game.has("MMapper.Combat.Event", R"("kind":"blow")"), "and is a blow");
        }
    }

    const std::string whole = "<tell>Bob tells you 'hi\r\nhey'\r\n</tell>" + sky + "\r\n" + PROMPT;
    for (size_t cut = 0; cut <= whole.size(); ++cut) {
        game.enter();
        game.feed(whole.substr(0, cut));
        game.feed(whole.substr(cut));
        const std::string got = logOf(game).toStdString();
        if (got != "Bob tells you 'hi hey'[comm.tell]|" + sky + "[]") {
            check(false, "a tell cut at " + std::to_string(cut) + " is logged as " + got);
        }
    }

    game.enter();
    check(!game.request("MMapper.Input.Quiet", R"({"id":"q","text":"score"})").empty(),
          "a hidden read goes out before a tell");
    game.feed("<tell>Bob tells you 'hi'\r\n</tell>100/100 hits, 50/50 mana, and 90/90 moves.\r\n"
              + PROMPT);
    check(logOf(game) == QStringLiteral("Bob tells you 'hi'[comm.tell]"),
          "a hidden answer behind the closing tag leaves the tell: " + logOf(game).toStdString());

    Game watched;
    watched.feed("You feel aware of this room.\r\n" + PROMPT);
    watched.clear();
    watched.feed("[remote] <tell>Bob tells you 'hi'\r\n</tell>\r\n" + PROMPT);
    check(watched.count("MMapper.Log.Line") == 1, "a watched tell leaves no empty line in the Log");
}

void unclosedTest()
{
    Game game;
    game.feed("<tell>Bob tells you 'hello'\r\n" + PROMPT);
    game.clear();
    game.feed("Bob is dead! R.I.P.\r\nYou are hungry.\r\n" + PROMPT);
    check(game.has("MMapper.Combat.Event", R"("kind":"death")"),
          "after an unclosed tell and a prompt a death is read");
    check(game.has("MMapper.Char.Needs", "hungry"), "and a need");
    game.clear();
    game.feed("You are carrying:\r\na brass lantern\r\n\r\n" + PROMPT);
    check(game.has("MMapper.Char.Inventory", "brass lantern"), "and a listing");
    Game account;
    account.feed("<tell>Bob tells you 'hello'\r\nAccount&gt; \xff\xf9");
    check(account.has("MMapper.Session.State", R"("game":"menu")"),
          "a prompt without its tag ends an unclosed tell too");
    check(logOf(account).startsWith(QStringLiteral("Bob tells you 'hello'[comm.tell]"))
              && !logOf(account).contains(QStringLiteral("hello' Account")),
          "and the Log has the tell alone: " + logOf(account).toStdString());
}

void quietTest()
{
    Game game;
    check(!game.request("MMapper.Input.Quiet", R"({"id":"q","text":"score"})").empty(),
          "a hidden read goes to MUME");
    game.feed("<say>Bob says 'You are hungry.\r\nYou are hungry.'</say>\r\n"
              "100/100 hits, 50/50 mana, and 90/90 moves.\r\n"
              + PROMPT);
    check(game.has("MMapper.Terminal.Output", "Bob says"), "speech in a hidden read is shown");
    check(!game.has("MMapper.Terminal.Output", "100/100"), "its answer is not");
    check(game.has("MMapper.Xml.Element", R"("tag":"say")"), "and the say is Xml.Element");
    check(!game.has("MMapper.Char.Needs"), "and no fact");
}

void colouredTellInQuietTest()
{
    Game game;
    check(!game.request("MMapper.Input.Quiet", R"({"id":"q","text":"examine ranger"})").empty(),
          "a hidden examine goes out");
    game.feed("The ranger looks tired.\r\n"
              "<tell>\x1b[32mA \x1b[1myoung ranger\x1b[0;32m tells you 'hi'\x1b[0m</tell>\r\n"
              "The ranger is in an excellent condition.\r\n\r\n"
              + PROMPT);
    check(game.has("MMapper.Terminal.Output", "tells you 'hi'"),
          "a coloured tell inside the answer is shown");
    check(!game.has("MMapper.Terminal.Output", "looks tired")
              && !game.has("MMapper.Terminal.Output", "excellent condition"),
          "the answer around it is not");
    check(game.has("MMapper.Input.Reply", R"("status":"done")")
              && game.has("MMapper.Input.Reply", "excellent condition")
              && !game.has("MMapper.Input.Reply", "tells you"),
          "and the reply holds the answer alone");
}

void roomInQuietTest()
{
    Game game;
    check(!game.request("MMapper.Input.Quiet", R"({"id":"q","text":"score"})").empty(),
          "a hidden read goes out before a move");
    game.feed("Bob leads you north.\r\n"
              "<room><name>Common Room</name>\r\n<description>A fire burns.\r\n</description>"
              "<exits>Exits: north.\r\n</exits></room>"
              + PROMPT);
    const int name = game.find("MMapper.Terminal.Output", "Common Room");
    const int exits = game.find("MMapper.Terminal.Output", "Exits:");
    check(name >= 0 && exits > name, "a room shown during it has its exits after its name");
}

} // namespace

int main()
{
    factsTest();
    keeperTest();
    communicationTest();
    colourTest();
    listingTest();
    wrappedTest();
    closedLaterTest();
    unclosedTest();
    quietTest();
    colouredTellInQuietTest();
    roomInQuietTest();
    std::printf("%d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
