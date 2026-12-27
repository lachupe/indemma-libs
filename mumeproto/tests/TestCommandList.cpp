// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 The MMapper Authors

#include "TestCommandList.h"

#include "mumeproto/CommandList.h"
#include "mumeproto/gameobserver.h"

#include <map>
#include <memory>
#include <vector>

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QtTest/QtTest>

namespace {

using M = MudLineMarkEnum;

struct NODISCARD Channel final
{
    GameObserver observer;
    int64_t clock = 1000;
    QStringList pending;
    QStringList sent;
    std::vector<QJsonObject> states;
    std::unique_ptr<CommandList> list;

    Channel()
    {
        list = std::make_unique<CommandList>(
            observer,
            [this](const QString &line) {
                pending << line;
                sent << line;
            },
            [this](const GmcpMessage &msg) {
                states.push_back(QJsonDocument::fromJson(msg.getJson()->toQByteArray()).object());
            },
            [this]() { return clock; },
            mumeproto::HostTimerFactory{},
            [this]() { return !pending.isEmpty(); });
        observer.observeConnected();
        observer.observeGameState(GameStateEnum::PLAYING);
    }

    void submit(const QString &text, const QString &id)
    {
        CommandRequest request;
        request.text = text;
        request.id = id;
        request.sender = QStringLiteral("typed");
        list->submit(request);
    }
    void flush()
    {
        while (!pending.isEmpty()) {
            observer.observeSentToMud(pending.takeFirst() + QStringLiteral("\n"));
        }
    }
    void send(const char *const text, const char *const id)
    {
        submit(QString::fromUtf8(text), QString::fromUtf8(id));
        flush();
    }
    void line(const char *const text, const M mark = M::PLAIN)
    {
        observer.observeMudLine(MudLine{QString::fromUtf8(text) + QStringLiteral("\n"), mark});
    }
    void prompt() { observer.observeRealPrompt(); }
    void deal(const ShopDealKindEnum kind)
    {
        ShopDeal one;
        one.kind = kind;
        observer.observeShopDeal(one);
    }
    void offer(const bool asksToRepeat = false)
    {
        InnOffer one;
        one.retireAsksRepeat = asksToRepeat;
        line("The innkeeper tells you 'It will cost you 12 gold coins per day.'", M::KEEPER);
        observer.observeInnOffer(one);
        prompt();
    }
    void refuse()
    {
        line("There is no such thing here.");
        deal(ShopDealKindEnum::MISS);
        prompt();
    }
    void room(const uint32_t id, const CommandEnum moved)
    {
        RoomPosition position;
        position.serverId = ServerRoomId{id};
        position.moved = moved;
        observer.observeRoomPosition(position);
    }
    void wait(const int64_t ms)
    {
        clock += ms;
        list->expire();
    }

    NODISCARD QJsonObject last(const char *const id) const
    {
        for (auto it = states.rbegin(); it != states.rend(); ++it) {
            if ((*it)["id"].toString() == QString::fromUtf8(id)) {
                return *it;
            }
        }
        return {};
    }
    NODISCARD QString state(const char *const id) const
    {
        const QJsonObject one = last(id);
        QStringList words{one["state"].toString()};
        for (const char *const field : {"reason", "ground"}) {
            if (!one[field].toString().isEmpty()) {
                words << one[field].toString();
            }
        }
        return words.join(QStringLiteral(": "));
    }
    NODISCARD QString answer(const char *const id) const
    {
        QStringList lines;
        for (const QJsonValue &one : last(id)["answer"].toArray()) {
            lines << one.toString();
        }
        return lines.join(QLatin1Char('|'));
    }
};

} // namespace

void TestCommandList::typedLineTest()
{
    Channel mume;
    mume.submit("look", "t-1");
    QCOMPARE(mume.sent, QStringList{"look"});
    QCOMPARE(mume.state("t-1"), QStringLiteral("waiting: leaving"));
    QCOMPARE(mume.last("t-1")["mayHaveHappened"].toBool(), false);
    mume.clock += 3;
    mume.flush();
    QCOMPARE(mume.state("t-1"), QStringLiteral("sent"));
    QCOMPARE(mume.last("t-1")["mayHaveHappened"].toBool(), true);
    QCOMPARE(mume.last("t-1")["sentMs"].toInt(), 3);
    QVERIFY(!mume.last("t-1").contains("answeredMs"));
    mume.clock += 90;
    mume.line("The Common Room", M::ROOM);
    mume.line("A round table stands here.", M::ROOM);
    mume.prompt();
    QCOMPARE(mume.state("t-1"), QStringLiteral("done: order"));
    QCOMPARE(mume.answer("t-1"), QStringLiteral("The Common Room|A round table stands here."));
    QCOMPARE(mume.last("t-1")["answeredMs"].toInt(), 93);
    QCOMPARE(mume.last("t-1")["sender"].toString(), QStringLiteral("typed"));
    QCOMPARE(mume.last("t-1")["costs"].toBool(), false);
    QVERIFY(!mume.last("t-1").contains("operation"));
    QVERIFY(!mume.last("t-1").contains("answerCut"));
    QCOMPARE(mume.states.size(), size_t{3});
}

void TestCommandList::costsTest_data()
{
    QTest::addColumn<QString>("line");
    QTest::addColumn<bool>("costs");
    const std::map<const char *, bool> lines{
        {"buy 3", true},
        {"bu 3", true},
        {"BUY 3", true},
        {"sell helm", true},
        {"se helm", true},
        {"mend sword", true},
        {"men sword", true},
        {"resize coif", true},
        {"rent", true},
        {"ren", true},
        {"rent retire", true},
        {"prac bash", true},
        {"practise bash", true},
        {"practice bash 2", true},
        {"give coin bob", true},
        {"giv coin bob", true},
        {"drop helm", true},
        {"dro helm", true},
        {"quit", true},
        {"prac", false},
        {"b orc", false},
        {"s", false},
        {"d", false},
        {"me", false},
        {"qui", false},
        {"q", false},
        {"re", false},
        {"value helm", false},
        {"offer", false},
        {"list", false},
        {"get all", false},
        {"butcher corpse", false},
        {"buys 3", false},
        {"say buy 3", false},
        {"put coin sack", false},
        {"wear helm", false},
    };
    for (const auto &[line, costs] : lines) {
        QTest::newRow(line) << QString::fromUtf8(line) << costs;
    }
}

void TestCommandList::costsTest()
{
    QFETCH(QString, line);
    QFETCH(bool, costs);
    QCOMPARE(commandTraitsOf(line).costs, costs);
}

void TestCommandList::unaskedBlockWaitsTest()
{
    Channel mume;
    mume.send("prac", "p");
    mume.line("");
    mume.line("The lamp-lighter lights the lamp.");
    mume.prompt();
    QCOMPARE(mume.state("p"), QStringLiteral("sent"));
    mume.line("Skill / Spell          Knowledge  Difficulty");
    mume.observer.observeCharSkills(CharSkills{});
    mume.prompt();
    QCOMPARE(mume.state("p"), QStringLiteral("done: words"));
}

void TestCommandList::markedLineWaitsTest()
{
    Channel mume;
    mume.send("buy 3", "b");
    mume.line("A dwarf has arrived from the west.", M::OTHER);
    mume.prompt();
    QCOMPARE(mume.state("b"), QStringLiteral("sent"));
    mume.line("An armourer tells you 'That'll be 2 gold.'", M::KEEPER);
    mume.line("You now have a helmet.");
    mume.deal(ShopDealKindEnum::BUY);
    mume.prompt();
    QCOMPARE(mume.state("b"), QStringLiteral("done: words"));
    QCOMPARE(mume.answer("b"),
             QStringLiteral("An armourer tells you 'That'll be 2 gold.'|You now have a helmet."));
}

void TestCommandList::unknownRefusalEndsAtOnceTest()
{
    Channel mume;
    mume.send("buy 3", "b");
    mume.line("You can't carry that many items.");
    mume.prompt();
    QCOMPARE(mume.state("b"), QStringLiteral("unclear: unknown answer"));
    QCOMPARE(mume.answer("b"), QStringLiteral("You can't carry that many items."));
    QCOMPARE(mume.last("b")["mayHaveHappened"].toBool(), true);
    QCOMPARE(mume.last("b")["costs"].toBool(), true);
}

void TestCommandList::okIsNoReadingTest()
{
    Channel mume;
    mume.send("prac", "p");
    mume.send("label 1 sword", "l");
    mume.line("Ok.");
    mume.prompt();
    QCOMPARE(mume.state("p"), QStringLiteral("sent"));
    QCOMPARE(mume.state("l"), QStringLiteral("done: order"));

    Channel first;
    first.send("label 1 sword", "l");
    first.send("prac", "p");
    first.line("Ok.");
    first.prompt();
    QCOMPARE(first.state("l"), QStringLiteral("done: order"));
    QCOMPARE(first.state("p"), QStringLiteral("sent"));
}

void TestCommandList::okGoesToTheOlderLineTest()
{
    Channel mume;
    mume.send("label 1 sword", "l");
    mume.send("give coin bob", "g");
    mume.line("Ok.");
    mume.prompt();
    QCOMPARE(mume.state("l"), QStringLiteral("done: order"));
    QCOMPARE(mume.state("g"), QStringLiteral("sent"));
}

void TestCommandList::okDoesNotGiveTest()
{
    Channel mume;
    mume.send("give coin bob", "g");
    mume.send("label 1 sword", "l");
    mume.line("Ok.");
    mume.prompt();
    QCOMPARE(mume.state("g"), QStringLiteral("unclear: unknown answer"));
    QCOMPARE(mume.answer("g"), QStringLiteral("Ok."));
    QCOMPARE(mume.state("l"), QStringLiteral("sent"));
}

void TestCommandList::refusalClosesTheCastTest()
{
    Channel mume;
    mume.send("cast 'armour'", "c");
    mume.send("time", "t");
    mume.line("You can't summon enough energy to cast the spell.");
    mume.prompt();
    QCOMPARE(mume.state("c"), QStringLiteral("done: order"));
    QCOMPARE(mume.state("t"), QStringLiteral("sent"));
    mume.line("It is 3 pm.");
    mume.prompt();
    QCOMPARE(mume.answer("t"), QStringLiteral("It is 3 pm."));
}

void TestCommandList::unaskedPromptIsNotCountedTest()
{
    Channel mume;
    mume.send("time", "t");
    mume.send("buy 3", "b");
    mume.line("");
    mume.line("The wind blows.");
    mume.prompt();
    mume.prompt();
    QCOMPARE(mume.state("t"), QStringLiteral("sent"));
    QCOMPARE(mume.state("b"), QStringLiteral("sent"));
    mume.line("It is 3 pm.");
    mume.prompt();
    QCOMPARE(mume.state("t"), QStringLiteral("done: order"));
    QCOMPARE(mume.state("b"), QStringLiteral("sent"));
}

void TestCommandList::silentLineIsPassedOverTest()
{
    Channel mume;
    mume.send("label 1 sword", "l");
    mume.wait(3500);
    mume.send("buy 3", "b");
    mume.line("You now have a helmet.");
    mume.deal(ShopDealKindEnum::BUY);
    mume.prompt();
    QCOMPARE(mume.state("b"), QStringLiteral("done: words"));
    QCOMPARE(mume.state("l"), QStringLiteral("unclear: passed over"));
}

void TestCommandList::lateAnswerCorrectsTest()
{
    Channel mume;
    mume.send("buy 3", "b");
    mume.wait(CommandList::STEP_TIMEOUT_MS - 1);
    QCOMPARE(mume.state("b"), QStringLiteral("sent"));
    mume.wait(1);
    QCOMPARE(mume.state("b"), QStringLiteral("unclear: no answer"));
    mume.wait(1000);
    mume.line("You now have a helmet.");
    mume.deal(ShopDealKindEnum::BUY);
    mume.prompt();
    QCOMPARE(mume.state("b"), QStringLiteral("done: words"));
}

void TestCommandList::lateAnswerTooLateTest()
{
    Channel mume;
    mume.send("buy 3", "b");
    mume.wait(CommandList::STEP_TIMEOUT_MS);
    mume.wait(CommandList::STEP_TIMEOUT_MS);
    mume.deal(ShopDealKindEnum::BUY);
    mume.prompt();
    QCOMPARE(mume.state("b"), QStringLiteral("unclear: no answer"));
}

void TestCommandList::lineThatNeverLeavesTest()
{
    Channel mume;
    mume.submit("buy 3", "b");
    mume.pending.clear();
    mume.wait(CommandList::STEP_TIMEOUT_MS);
    QCOMPARE(mume.state("b"), QStringLiteral("dropped: never left"));
    QCOMPARE(mume.last("b")["mayHaveHappened"].toBool(), false);
    mume.send("buy 3", "c");
    QCOMPARE(mume.state("b"), QStringLiteral("dropped: never left"));
    QCOMPARE(mume.state("c"), QStringLiteral("sent"));

    mume.submit("buy 4", "d");
    mume.pending.clear();
    mume.send("look", "e");
    QCOMPARE(mume.state("d"), QStringLiteral("dropped: never left"));
    QCOMPARE(mume.state("e"), QStringLiteral("sent"));
}

void TestCommandList::twoPurchasesOpenTest()
{
    Channel mume;
    mume.send("buy 3", "a");
    mume.send("buy 4", "b");
    mume.line("There is no such thing for sale.");
    mume.deal(ShopDealKindEnum::MISS);
    mume.prompt();
    QCOMPARE(mume.state("a"), QStringLiteral("refused: no such thing: words"));
    QCOMPARE(mume.state("b"), QStringLiteral("sent"));
    mume.line("You now have a helmet.");
    mume.deal(ShopDealKindEnum::BUY);
    mume.prompt();
    QCOMPARE(mume.state("b"), QStringLiteral("done: words"));
}

void TestCommandList::barePromptTest()
{
    Channel mume;
    int number = 0;
    for (const char *const answered :
         {"look north", "look North", "l n", "L N", "flee", "change mood normal", "kill orc"}) {
        const QByteArray id = QByteArray::number(++number);
        mume.send(answered, id.constData());
        mume.prompt();
        QCOMPARE(mume.state(id.constData()), QStringLiteral("done: order"));
    }
    for (const char *const waiting : {"look", "buy 3", "time", "look in sack"}) {
        Channel one;
        one.send(waiting, "w");
        one.prompt();
        QCOMPARE(one.state("w"), QStringLiteral("sent"));
    }
    Channel fight;
    fight.send("kill orc", "k");
    fight.line("An orc slashes Bob.", M::OTHER);
    fight.prompt();
    QCOMPARE(fight.state("k"), QStringLiteral("sent"));
    fight.line("You slash an orc.", M::OTHER);
    fight.prompt();
    QCOMPARE(fight.state("k"), QStringLiteral("done: order"));
}

void TestCommandList::readingWordsTest()
{
    Channel mume;
    mume.send("inventory", "i");
    mume.line("Some rain falls.");
    mume.prompt();
    QCOMPARE(mume.state("i"), QStringLiteral("unclear: unknown answer"));
    mume.line("You are carrying:");
    mume.line("a sable pouch");
    mume.prompt();
    QCOMPARE(mume.state("i"), QStringLiteral("done: words"));
    QCOMPARE(mume.answer("i"), QStringLiteral("Some rain falls.|You are carrying:|a sable pouch"));

    Channel list;
    list.send("list", "l");
    list.line("A grocer tells you 'Sorry, we are closed.'", M::KEEPER);
    list.deal(ShopDealKindEnum::CLOSED);
    list.prompt();
    QCOMPARE(list.state("l"), QStringLiteral("refused: closed: words"));
}

void TestCommandList::itemWordsTest()
{
    const auto event = [](const ItemActionEnum action) {
        ItemEvent one;
        one.action = action;
        return one;
    };
    Channel mume;
    mume.send("get all", "g");
    mume.line("You get a helm.");
    mume.observer.observeItemEvent(event(ItemActionEnum::GET));
    mume.line("The chest is too heavy.");
    mume.observer.observeItemEvent(event(ItemActionEnum::REFUSED));
    mume.prompt();
    QCOMPARE(mume.state("g"), QStringLiteral("done: partly refused: words"));

    mume.send("open chest", "c");
    mume.line("It's already open!");
    mume.prompt();
    QCOMPARE(mume.state("c"), QStringLiteral("done: words"));

    mume.send("time", "t");
    mume.send("take helm", "h");
    mume.line("You can't find a helm.");
    mume.prompt();
    QCOMPARE(mume.state("h"), QStringLiteral("sent"));
    QCOMPARE(mume.state("t"), QStringLiteral("done: order"));
    mume.line("You can't find a helm.");
    mume.prompt();
    QCOMPARE(mume.state("h"), QStringLiteral("refused: refused: words"));

    mume.send("open gate", "o");
    mume.line("Ok.");
    mume.prompt();
    QCOMPARE(mume.state("o"), QStringLiteral("done: order"));

    mume.send("quaff potion", "q");
    mume.line("Ok.");
    mume.line("You feel a made-up warmth.");
    mume.prompt();
    QCOMPARE(mume.state("q"), QStringLiteral("done: order"));

    mume.send("draw bow", "d");
    mume.line("You remove a plain test blade.");
    mume.observer.observeItemEvent(event(ItemActionEnum::REMOVE));
    mume.line("You swiftly draw a test bow from across your back.");
    mume.prompt();
    QCOMPARE(mume.state("d"), QStringLiteral("done: words"));
}

void TestCommandList::keeperMoneyTest()
{
    Channel mume;
    mume.send("mend sword", "m");
    mume.line("An armourer tells you 'I can't mend that.'", M::KEEPER);
    mume.prompt();
    QCOMPARE(mume.state("m"), QStringLiteral("unclear: unknown answer"));
    mume.wait(CommandList::STEP_TIMEOUT_MS);
    mume.send("mend helm", "n");
    mume.line("An armourer tells you 'That will be two silver, please.'", M::KEEPER);
    mume.prompt();
    QCOMPARE(mume.state("n"), QStringLiteral("done: words"));
    mume.send("value helm", "v");
    mume.line("Bob tells you 'I'd give you two silver for that.'", M::OTHER);
    mume.prompt();
    QCOMPARE(mume.state("v"), QStringLiteral("sent"));
    mume.line("An armourer tells you 'I'd give you two silver for that.'", M::KEEPER);
    mume.prompt();
    QCOMPARE(mume.state("v"), QStringLiteral("done: quote: words"));
    mume.send("offer", "o");
    mume.offer();
    QCOMPARE(mume.state("o"), QStringLiteral("done: quote: words"));
}

void TestCommandList::rentEndsByLeavingTest()
{
    Channel mume;
    mume.send("time", "t");
    mume.send("rent", "r");
    mume.line("It is 3 pm.");
    mume.prompt();
    mume.line("The innkeeper tells you 'It will cost you 12 gold coins per day.'", M::KEEPER);
    mume.observer.observeInnOffer(InnOffer{});
    mume.prompt();
    QCOMPARE(mume.state("r"), QStringLiteral("sent"));
    mume.send("say bye", "s");
    mume.observer.observeGameState(GameStateEnum::RENTED);
    QCOMPARE(mume.state("r"), QStringLiteral("done: state"));
    QCOMPARE(mume.state("s"), QStringLiteral("unclear: left the game"));

    Channel retire;
    retire.send("rent retire", "a");
    InnOffer again;
    again.retireAsksRepeat = true;
    retire.line("If you really want to retire, please repeat that request.");
    retire.observer.observeInnOffer(again);
    retire.prompt();
    QCOMPARE(retire.state("a"), QStringLiteral("refused: asks to repeat: words"));
    retire.send("rent retire", "b");
    retire.observer.observeGameState(GameStateEnum::RENTED);
    QCOMPARE(retire.state("a"), QStringLiteral("refused: asks to repeat: words"));
    QCOMPARE(retire.state("b"), QStringLiteral("done: state"));
}

void TestCommandList::quitRefusedTest()
{
    Channel mume;
    mume.send("quit", "q");
    mume.line("You cannot quit here.");
    mume.prompt();
    QCOMPARE(mume.state("q"), QStringLiteral("unclear: unknown answer"));
    mume.observer.observeDisconnected();
    QCOMPARE(mume.state("q"), QStringLiteral("unclear: unknown answer"));
}

void TestCommandList::hiddenTypingTest()
{
    Channel mume;
    mume.send("change password", "c");
    mume.submit("look", "l");
    mume.observer.observeToggledEchoMode(false);
    QCOMPARE(mume.state("c"), QStringLiteral("unclear: echo changed"));
    QCOMPARE(mume.state("l"), QStringLiteral("unclear: echo changed"));
    const size_t before = mume.states.size();
    mume.pending.clear();
    mume.submit("open sesame", "secret");
    QCOMPARE(mume.sent.back(), QStringLiteral("open sesame"));
    mume.flush();
    mume.prompt();
    mume.wait(CommandList::STEP_TIMEOUT_MS);
    QCOMPARE(mume.states.size(), before);
    for (const GmcpMessage &one : mume.list->states()) {
        QVERIFY(!one.getJson()->toQByteArray().contains("sesame"));
    }
    mume.observer.observeToggledEchoMode(true);
    mume.send("look", "after");
    QCOMPARE(mume.state("after"), QStringLiteral("sent"));
}

void TestCommandList::beforeTheGameTest()
{
    Channel mume;
    mume.observer.observeConnected();
    mume.send("Tester", "name");
    mume.observer.observeGameState(GameStateEnum::MENU);
    mume.send("someone@example.org", "mail");
    QCOMPARE(mume.sent, (QStringList{"Tester", "someone@example.org"}));
    QVERIFY(mume.states.empty());
    QVERIFY(mume.list->states().empty());

    mume.observer.observeGameState(GameStateEnum::PLAYING);
    LoginPrompt login;
    login.kind = LoginPromptKindEnum::NAME;
    mume.observer.observeLoginPrompt(login);
    mume.send("Tester", "again");
    QVERIFY(mume.states.empty());
}

void TestCommandList::linkLostTest()
{
    Channel mume;
    mume.send("buy 3", "s");
    mume.submit("buy 4", "w");
    mume.observer.observeDisconnected();
    QCOMPARE(mume.state("s"), QStringLiteral("unclear: disconnected"));
    QCOMPARE(mume.state("w"), QStringLiteral("unclear: disconnected"));
    QCOMPARE(mume.last("w")["mayHaveHappened"].toBool(), true);
    mume.pending.clear();
    mume.observer.observeConnected();
    mume.observer.observeGameState(GameStateEnum::PLAYING);
    mume.deal(ShopDealKindEnum::BUY);
    mume.prompt();
    QCOMPARE(mume.state("s"), QStringLiteral("unclear: disconnected"));

    Channel two;
    two.send("buy 3", "s");
    two.submit("buy 4", "lost");
    two.pending.clear();
    CommandRequest step;
    step.text = QStringLiteral("sell helm");
    step.id = QStringLiteral("held");
    step.owner = 7;
    step.step = 2;
    two.list->hold(step);
    two.observer.observeDisconnected();
    QCOMPARE(two.state("s"), QStringLiteral("unclear: disconnected"));
    QCOMPARE(two.state("lost"), QStringLiteral("dropped: disconnected"));
    QCOMPARE(two.state("held"), QStringLiteral("dropped: disconnected"));
    QCOMPARE(two.last("held")["mayHaveHappened"].toBool(), false);
    two.list->release(7, 2);
    QCOMPARE(two.sent, (QStringList{"buy 3", "buy 4"}));
}

void TestCommandList::pagerTest()
{
    Channel mume;
    mume.send("trophy", "t");
    mume.line("A long list");
    mume.observer.observePager(PagerLine{41, QStringLiteral("*** Return: continue")});
    QCOMPARE(mume.state("t"), QStringLiteral("sent"));
    mume.wait(20000);
    QCOMPARE(mume.state("t"), QStringLiteral("sent"));
    const size_t before = mume.states.size();
    mume.submit("", "");
    mume.flush();
    QCOMPARE(mume.states.size(), before);
    mume.wait(CommandList::STEP_TIMEOUT_MS - 1);
    QCOMPARE(mume.state("t"), QStringLiteral("sent"));
    mume.line("Total kills: 5 (3 distinct).");
    mume.observer.observeCharTrophies(CharTrophies{});
    mume.prompt();
    QCOMPARE(mume.state("t"), QStringLiteral("done: words"));
    QCOMPARE(mume.answer("t"), QStringLiteral("A long list|Total kills: 5 (3 distinct)."));

    mume.send("trophy", "u");
    mume.observer.observePager(PagerLine{41, QStringLiteral("*** Return: continue")});
    mume.send("look", "l");
    QCOMPARE(mume.state("l"), QStringLiteral("dropped: answered the pager"));
}

void TestCommandList::spinnerTest()
{
    Channel mume;
    mume.send("cook meat", "c");
    mume.clock += 2000;
    for (int i = 0; i < 20; ++i) {
        mume.observer.observeMudLine(MudLine{{}, M::OTHER, true});
        mume.wait(500);
    }
    QCOMPARE(mume.state("c"), QStringLiteral("sent: busy"));
    mume.wait(2400);
    QCOMPARE(mume.state("c"), QStringLiteral("sent: busy"));
    mume.wait(100);
    QCOMPARE(mume.state("c"), QStringLiteral("unclear: no answer"));
}

void TestCommandList::severalLinesTest()
{
    Channel mume;
    mume.submit("open chest\nget all chest;look", "a");
    QCOMPARE(mume.sent, QStringList{"open chest\nget all chest;look"});
    QCOMPARE(mume.last("a")["text"].toString(), QStringLiteral("open chest"));
    QCOMPARE(mume.last("a#2")["text"].toString(), QStringLiteral("get all chest;look"));
    mume.flush();
    QCOMPARE(mume.state("a"), QStringLiteral("sent"));
    QCOMPARE(mume.state("a#2"), QStringLiteral("sent"));
    QCOMPARE(mume.observer.leavingIds(), (QStringList{"a", "a#2"}));
}

void TestCommandList::idsTest()
{
    Channel mume;
    mume.send("look", "same");
    mume.send("time", "same");
    mume.send("who", "");
    const QStringList ids{mume.states[0]["id"].toString(),
                          mume.states[2]["id"].toString(),
                          mume.states[4]["id"].toString()};
    QCOMPARE(ids[0], QStringLiteral("same"));
    QVERIFY(!ids[1].isEmpty());
    QVERIFY(!ids[2].isEmpty());
    QCOMPARE(QSet<QString>(ids.begin(), ids.end()).size(), 3);
    QCOMPARE(mume.sent, (QStringList{"look", "time", "who"}));
}

void TestCommandList::otherProgramTest()
{
    Channel mume;
    mume.submit("look", "l");
    mume.observer.observeSentToMud(QStringLiteral("time\n"));
    QCOMPARE(mume.states.back()["sender"].toString(), QStringLiteral("other"));
    QCOMPARE(mume.states.back()["text"].toString(), QStringLiteral("time"));
    QVERIFY(!mume.states.back()["id"].toString().isEmpty());
    QCOMPARE(mume.state("l"), QStringLiteral("waiting: leaving"));
    mume.flush();
    mume.line("It is 3 pm.");
    mume.prompt();
    QCOMPARE(mume.states.back()["text"].toString(), QStringLiteral("time"));
    QCOMPARE(mume.states.back()["state"].toString(), QStringLiteral("done"));
    QCOMPARE(mume.state("l"), QStringLiteral("sent"));
}

void TestCommandList::heldStepsTest()
{
    Channel mume;
    CommandRequest step;
    step.operation = std::make_shared<CommandOperation>();
    step.operation->id = QStringLiteral("s");
    step.operation->steps = 3;
    step.owner = 7;
    for (int number = 1; number <= 3; ++number) {
        step.text = QStringLiteral("sell %1").arg(number);
        step.id = QStringLiteral("s#%1").arg(number);
        step.step = number;
        mume.list->hold(step);
    }
    QVERIFY(mume.sent.isEmpty());
    mume.wait(60000);
    QCOMPARE(mume.state("s#1"), QStringLiteral("waiting: earlier command"));
    mume.list->release(7, 1);
    QCOMPARE(mume.sent, QStringList{"sell 1"});
    QCOMPARE(mume.state("s#1"), QStringLiteral("waiting: leaving"));
    mume.flush();
    QVERIFY(mume.list->drop(QStringLiteral("s#1")) == CommandList::DropEnum::STANDS);
    QVERIFY(mume.list->drop(QStringLiteral("nobody")) == CommandList::DropEnum::UNKNOWN);
    QVERIFY(mume.list->drop(QStringLiteral("s#2")) == CommandList::DropEnum::TAKEN_BACK);
    QCOMPARE(mume.state("s#2"), QStringLiteral("dropped: taken back"));
    QVERIFY(!mume.last("s#2").contains("wireSequence"));
    mume.wait(CommandList::STEP_TIMEOUT_MS);
    QCOMPARE(mume.last("s#1")["operation"].toObject()["unclear"].toInt(), 1);
    mume.deal(ShopDealKindEnum::SELL);
    mume.prompt();
    const QJsonObject operation = mume.last("s#1")["operation"].toObject();
    QCOMPARE(operation["done"].toInt(), 1);
    QCOMPARE(operation["unclear"].toInt(), 0);
    QCOMPARE(operation["step"].toInt(), 1);
    QCOMPARE(operation["steps"].toInt(), 3);
}

void TestCommandList::answerLimitsTest()
{
    Channel mume;
    mume.send("time", "t");
    const QByteArray wide(5000, 'x');
    for (int i = 0; i < 40; ++i) {
        mume.line(wide.constData());
    }
    mume.prompt();
    const QJsonArray answer = mume.last("t")["answer"].toArray();
    QCOMPARE(answer.size(), CommandList::MAX_ANSWER_LINES);
    QCOMPARE(answer.at(0).toString().size(), CommandList::MAX_ANSWER_CHARS);
    QCOMPARE(mume.last("t")["answerCut"].toBool(), true);
}

void TestCommandList::memoryTest()
{
    Channel mume;
    mume.send("time", "t");
    mume.line("It is 3 pm.");
    mume.prompt();
    QCOMPARE(mume.list->states().size(), size_t{1});
    mume.wait(CommandList::STEP_TIMEOUT_MS);
    QVERIFY(mume.list->states().empty());
    mume.send("buy 3", "b");
    mume.wait(CommandList::STEP_TIMEOUT_MS);
    QCOMPARE(mume.list->states().size(), size_t{1});
    mume.wait(CommandList::STEP_TIMEOUT_MS);
    QVERIFY(mume.list->states().empty());
}

void TestCommandList::floodTest()
{
    Channel mume;
    for (size_t i = 0; i < CommandList::MAX_COMMANDS + 10; ++i) {
        mume.send("time", QByteArray::number(static_cast<int>(i)).constData());
    }
    QCOMPARE(mume.list->states().size(), CommandList::MAX_COMMANDS);
    QCOMPARE(mume.state("0"), QStringLiteral("unclear: list full"));
    QCOMPARE(mume.sent.size(), static_cast<qsizetype>(CommandList::MAX_COMMANDS + 10));
}

void TestCommandList::answerThatFitsTwoTest()
{
    const auto buyThatIsUnclear = [](Channel &mume) {
        mume.send("buy 1", "a");
        mume.line("A bell rings somewhere.");
        mume.prompt();
        QCOMPARE(mume.state("a"), QStringLiteral("unclear: unknown answer"));
    };

    Channel twice;
    buyThatIsUnclear(twice);
    twice.send("buy 2", "b");
    twice.line("You now have a helmet.");
    twice.deal(ShopDealKindEnum::BUY);
    twice.prompt();
    QCOMPARE(twice.state("a"), QStringLiteral("unclear: unknown answer"));
    QCOMPARE(twice.state("b"), QStringLiteral("unclear: fits two commands"));
    QCOMPARE(twice.answer("b"), QStringLiteral("You now have a helmet."));
    twice.refuse();
    QCOMPARE(twice.state("a"), QStringLiteral("unclear: unknown answer"));
    QCOMPARE(twice.state("b"), QStringLiteral("unclear: fits two commands"));

    Channel value;
    buyThatIsUnclear(value);
    value.send("value helm", "v");
    value.refuse();
    QCOMPARE(value.state("a"), QStringLiteral("unclear: unknown answer"));
    QCOMPARE(value.state("v"), QStringLiteral("refused: no such thing: words"));

    Channel sell;
    buyThatIsUnclear(sell);
    sell.send("sell helm", "s");
    sell.refuse();
    QCOMPARE(sell.state("a"), QStringLiteral("unclear: unknown answer"));
    QCOMPARE(sell.state("s"), QStringLiteral("unclear: fits two commands"));
    QCOMPARE(sell.answer("s"), QStringLiteral("There is no such thing here."));

    Channel late;
    late.send("buy 1", "a");
    late.wait(CommandList::STEP_TIMEOUT_MS);
    late.send("sell helm", "s");
    late.refuse();
    QCOMPARE(late.state("a"), QStringLiteral("unclear: no answer"));
    QCOMPARE(late.state("s"), QStringLiteral("unclear: fits two commands"));

    Channel alone;
    buyThatIsUnclear(alone);
    alone.send("sell helm", "s");
    alone.line("You now have a helmet.");
    alone.deal(ShopDealKindEnum::BUY);
    alone.prompt();
    QCOMPARE(alone.state("a"), QStringLiteral("done: words"));
    QCOMPARE(alone.answer("a"), QStringLiteral("A bell rings somewhere.|You now have a helmet."));
}

void TestCommandList::offerAfterRentTest()
{
    Channel mume;
    mume.send("rent", "r");
    mume.offer();
    QCOMPARE(mume.state("r"), QStringLiteral("sent"));
    mume.send("offer", "o");
    mume.offer();
    QCOMPARE(mume.state("o"), QStringLiteral("done: quote: words"));
    QCOMPARE(mume.state("r"), QStringLiteral("sent"));
    mume.observer.observeGameState(GameStateEnum::RENTED);
    QCOMPARE(mume.state("r"), QStringLiteral("done: state"));
}

void TestCommandList::heardWordsStayTest()
{
    Channel rent;
    rent.send("rent", "r");
    rent.offer();
    rent.wait(CommandList::STEP_TIMEOUT_MS);
    QCOMPARE(rent.state("r"), QStringLiteral("unclear: no answer"));
    QCOMPARE(rent.answer("r"),
             QStringLiteral("The innkeeper tells you 'It will cost you 12 gold coins per day.'"));

    Channel buy;
    buy.send("buy 3", "b");
    buy.line("A bell rings.");
    buy.prompt();
    buy.line("You can't carry that many items.");
    buy.prompt();
    QCOMPARE(buy.state("b"), QStringLiteral("unclear: unknown answer"));
    QCOMPARE(buy.answer("b"), QStringLiteral("A bell rings.|You can't carry that many items."));
    for (int i = 0; i < 2 * CommandList::MAX_ANSWER_LINES; ++i) {
        buy.line("More.");
        buy.prompt();
    }
    QCOMPARE(buy.last("b")["answer"].toArray().size(), CommandList::MAX_ANSWER_LINES);
    QCOMPARE(buy.last("b")["answerCut"].toBool(), true);
}

void TestCommandList::rentOrDeathTest()
{
    Channel death;
    death.send("rent", "r");
    death.observer.observeGameState(GameStateEnum::MENU);
    QCOMPARE(death.state("r"), QStringLiteral("unclear: left the game"));
    Channel quit;
    quit.send("quit", "q");
    quit.observer.observeGameState(GameStateEnum::MENU);
    QCOMPARE(quit.state("q"), QStringLiteral("unclear: left the game"));

    const auto retire = [](const int64_t pause, const bool walks) {
        Channel mume;
        mume.room(7, CommandEnum::LOOK);
        mume.send("rent retire", "a");
        mume.offer(true);
        mume.room(7, CommandEnum::LOOK);
        mume.wait(pause);
        if (walks) {
            mume.room(8, CommandEnum::NORTH);
        }
        mume.send("rent retire", "b");
        mume.observer.observeGameState(GameStateEnum::RENTED);
        return mume.state("b");
    };
    QCOMPARE(retire(CommandList::RETIRE_REPEAT_MS - 1, false), QStringLiteral("done: state"));
    QCOMPARE(retire(CommandList::RETIRE_REPEAT_MS, false), QStringLiteral("unclear: left the game"));
    QCOMPARE(retire(1000, true), QStringLiteral("unclear: left the game"));
}

void TestCommandList::fullOfWaitingLinesTest()
{
    Channel mume;
    CommandRequest step;
    step.owner = 7;
    step.text = QStringLiteral("value helm");
    step.id = QStringLiteral("cheap");
    step.step = 1;
    mume.list->hold(step);
    step.text = QStringLiteral("sell helm");
    for (size_t i = 1; i < CommandList::MAX_COMMANDS; ++i) {
        ++step.step;
        step.id = QStringLiteral("s%1").arg(i);
        mume.list->hold(step);
    }
    QCOMPARE(mume.list->states().size(), CommandList::MAX_COMMANDS);
    mume.submit("buy 1", "typed");
    QCOMPARE(mume.state("cheap"), QStringLiteral("dropped: list full"));
    QCOMPARE(mume.state("typed"), QStringLiteral("waiting: leaving"));
    step.id = QStringLiteral("core");
    mume.list->hold(step);
    QCOMPARE(mume.state("core"), QStringLiteral("dropped: list full"));
    mume.list->submit(step);
    QCOMPARE(mume.sent, QStringList{"buy 1"});
    mume.submit("buy 2", "more");
    QCOMPARE(mume.sent, (QStringList{"buy 1", "buy 2"}));
    QCOMPARE(mume.state("more"), QStringLiteral("unclear: list full"));
    QCOMPARE(mume.state("typed"), QStringLiteral("waiting: leaving"));
    QCOMPARE(mume.list->states().size(), CommandList::MAX_COMMANDS);
    mume.flush();
    QCOMPARE(mume.state("typed"), QStringLiteral("sent"));
}

void TestCommandList::settledAfterPagerAnswerTest()
{
    Channel mume;
    mume.prompt();
    mume.list->answerPager(QStringLiteral("q"));
    QVERIFY(!mume.list->settled());
    mume.pending.clear();
    mume.clock += CommandList::STEP_TIMEOUT_MS;
    QVERIFY(mume.list->settled());
}

void TestCommandList::lineOnItsWayTest()
{
    Channel mume;
    mume.submit("buy 3", "b");
    mume.wait(7000);
    QCOMPARE(mume.state("b"), QStringLiteral("waiting: leaving"));
    mume.flush();
    QCOMPARE(mume.state("b"), QStringLiteral("sent"));
    mume.wait(7000);
    QCOMPARE(mume.state("b"), QStringLiteral("unclear: no answer"));
    QCOMPARE(mume.last("b")["mayHaveHappened"].toBool(), true);

    Channel hidden;
    hidden.submit("buy 3", "b");
    hidden.observer.observeToggledEchoMode(false);
    QCOMPARE(hidden.state("b"), QStringLiteral("unclear: echo changed"));
    hidden.observer.observeToggledEchoMode(true);
    const size_t told = hidden.states.size();
    hidden.flush();
    QCOMPARE(hidden.states.size(), told);

    Channel rewritten;
    rewritten.submit("buy odd", "b");
    rewritten.pending.clear();
    rewritten.observer.observeSentToMud(QStringLiteral("buy ?dd\n"));
    rewritten.wait(CommandList::STEP_TIMEOUT_MS);
    QCOMPARE(rewritten.state("b"), QStringLiteral("unclear: no answer"));
}

void TestCommandList::readerLookupTest()
{
    Channel mume;
    ItemCommandTracker items;
    items.setCommandQuery([&mume](const CommandMatchFn &accepts, const CommandMatchEnum match) {
        return mume.observer.findCommand(accepts, match);
    });
    items.setCommandPending(
        [&mume](const QString &id) { return mume.observer.commandPending(id); });

    mume.send("get sword", "g");
    SentCommand getCmd{QStringLiteral("get sword"), mume.clock};
    getCmd.id = QStringLiteral("g");
    QVERIFY(items.accept(getCmd).has_value());

    mume.send("wear ring", "w");
    SentCommand wearCmd{QStringLiteral("wear ring"), mume.clock};
    wearCmd.id = QStringLiteral("w");
    QVERIFY(items.accept(wearCmd).has_value());

    const QString worn = QStringLiteral("You put a ruby ring on your right finger.");
    mume.observer.observeMudLine(MudLine{worn, MudLineMarkEnum::PLAIN});
    items.receiveLine(worn);
    const auto wearEvent = parseItemEvent(worn);
    QVERIFY(wearEvent.has_value());
    mume.observer.observeItemEvent(*wearEvent);
    items.receiveEvent(*wearEvent);
    QVERIFY(!mume.list->findCommand({}, CommandMatchEnum::ANSWERED).has_value());
    const auto done = items.finish(true);
    QCOMPARE(done.size(), size_t{1});
    QCOMPARE(done.front().id, QStringLiteral("w"));
    QCOMPARE(done.front().status, QStringLiteral("observed"));
    mume.prompt();
    QCOMPARE(mume.state("g"), QStringLiteral("unclear: passed over"));
    QCOMPARE(mume.list->commandPending(QStringLiteral("g")), CommandPendingEnum::PENDING);
    QVERIFY(items.expire(mume.clock).empty());

    mume.wait(CommandList::STEP_TIMEOUT_MS - 1);
    QCOMPARE(mume.list->commandPending(QStringLiteral("g")), CommandPendingEnum::PENDING);
    QVERIFY(items.expire(mume.clock).empty());

    mume.wait(1);
    QCOMPARE(mume.list->commandPending(QStringLiteral("g")), CommandPendingEnum::TIMED_OUT);
    const auto timedOut = items.expire(mume.clock);
    QCOMPARE(timedOut.size(), size_t{1});
    QCOMPARE(timedOut.front().id, QStringLiteral("g"));
    QCOMPARE(timedOut.front().status, QStringLiteral("unknown"));
    QCOMPARE(timedOut.front().text.size(), 1);
    QVERIFY(timedOut.front().text.front().contains(QStringLiteral("timed out")));

    mume.send("get dagger", "d");
    SentCommand daggerCmd{QStringLiteral("get dagger"), mume.clock};
    daggerCmd.id = QStringLiteral("d");
    QVERIFY(items.accept(daggerCmd).has_value());
    mume.list->end(QStringLiteral("manual"));
    QCOMPARE(mume.list->commandPending(QStringLiteral("d")), CommandPendingEnum::CLOSED);
    const auto closed = items.expire(mume.clock);
    QCOMPARE(closed.size(), size_t{1});
    QCOMPARE(closed.front().id, QStringLiteral("d"));
    QCOMPARE(closed.front().status, QStringLiteral("unknown"));
    QVERIFY(closed.front().text.empty());

    Channel dropping;
    ItemCommandTracker dropItems;
    dropItems.setCommandPending(
        [&dropping](const QString &id) { return dropping.observer.commandPending(id); });
    dropping.submit("drop helm", "dh");
    CommandRequest held;
    held.text = QStringLiteral("drop boots");
    held.id = QStringLiteral("db");
    held.sender = QStringLiteral("typed");
    held.owner = 1;
    held.step = 2;
    dropping.list->hold(held);
    SentCommand bootsCmd{QStringLiteral("drop boots"), dropping.clock};
    bootsCmd.id = QStringLiteral("db");
    QVERIFY(dropItems.accept(bootsCmd).has_value());
    QCOMPARE(dropping.list->drop(QStringLiteral("db")), CommandList::DropEnum::TAKEN_BACK);
    QCOMPARE(dropping.list->commandPending(QStringLiteral("db")), CommandPendingEnum::CLOSED);
    const auto dropped = dropItems.expire(dropping.clock);
    QCOMPARE(dropped.size(), size_t{1});
    QCOMPARE(dropped.front().id, QStringLiteral("db"));
    QCOMPARE(dropped.front().status, QStringLiteral("unknown"));
    QVERIFY(dropped.front().text.empty());

    QVERIFY(commandTraitsOf(QStringLiteral("L N")).textOnly);
    QVERIFY(commandTraitsOf(QStringLiteral("look North")).textOnly);
}

void TestCommandList::fightAndQuietClockTest()
{
    struct NODISCARD FightListener final : CommandListener
    {
        int fights = 0;
        int ticks = 0;
        void onCommandLeft(const ListedCommand &) final {}
        void onEmptyLineLeft() final {}
        void onCommandChanged(const ListedCommand &) final {}
        void onClockRanOut(const ListedCommand &) final {}
        void onEnding(const QString &) final {}
        void onPrompt() final {}
        void onFightStarted() final { ++fights; }
        void onTick() final { ++ticks; }
        NODISCARD bool onPager(const PagerLine &) final { return false; }
    };

    const auto gmcp = [](const char *const text) {
        return GmcpMessage::fromRawBytes(QByteArray{text});
    };

    Channel mume;
    FightListener listener;
    mume.list->setListener(&listener);

    QVERIFY(!mume.list->fightInRoom());
    QVERIFY(mume.list->isQuiet());
    QVERIFY(!mume.list->hasUnanswered());

    mume.observer.observeSentToUserGmcp(gmcp(R"(Char.Vitals {"opponent":"an orc"})"));
    QVERIFY(mume.list->fightInRoom());
    QVERIFY(!mume.list->isQuiet());
    QCOMPARE(listener.fights, 1);

    mume.observer.observeSentToUserGmcp(gmcp(R"(Char.Vitals {"hp":90})"));
    QVERIFY(mume.list->fightInRoom());
    QCOMPARE(listener.fights, 1);

    mume.observer.observeSentToUserGmcp(gmcp(R"(Char.Vitals {"opponent":"   "})"));
    QCOMPARE(listener.ticks, 1);
    QVERIFY(!mume.list->fightInRoom());
    QVERIFY(!mume.list->isQuiet());
    mume.wait(CommandList::QUIET_MS - 1);
    QCOMPARE(listener.ticks, 2);
    QVERIFY(!mume.list->isQuiet());
    mume.wait(1);
    QVERIFY(mume.list->isQuiet());

    mume.observer.observeSentToUserGmcp(gmcp(R"(Char.Vitals {"waiting":true})"));
    QVERIFY(!mume.list->isQuiet());
    mume.observer.observeSentToUserGmcp(gmcp(R"(Char.Vitals {"waiting":false})"));
    mume.wait(CommandList::QUIET_MS - 1);
    QVERIFY(!mume.list->isQuiet());
    mume.wait(1);
    QVERIFY(mume.list->isQuiet());

    mume.observer.observeSentToUserGmcp(gmcp(R"(Char.Vitals {"waiting":2})"));
    QVERIFY(!mume.list->isQuiet());
    mume.observer.observeSentToUserGmcp(gmcp(R"(Char.Vitals {"waiting":0})"));
    mume.wait(CommandList::QUIET_MS);
    QVERIFY(mume.list->isQuiet());

    mume.observer.observeSentToUserGmcp(gmcp(R"(Char.Vitals {"bashed":1})"));
    QVERIFY(!mume.list->isQuiet());
    mume.observer.observeSentToUserGmcp(gmcp(R"(Char.Vitals {"bashed":0})"));
    mume.wait(CommandList::QUIET_MS - 1);
    QVERIFY(!mume.list->isQuiet());
    mume.wait(1);
    QVERIFY(mume.list->isQuiet());

    mume.observer.observeSentToUserGmcp(
        gmcp(R"(Room.Chars.Set [{"id":1,"fighting":null},{"id":2,"fighting":false},)"
             R"({"id":3,"fighting":""},{"id":4,"fighting":0}])"));
    QVERIFY(!mume.list->fightInRoom());
    QCOMPARE(listener.fights, 1);

    mume.observer.observeSentToUserGmcp(gmcp(R"(Room.Chars.Add {"id":5,"fighting":7})"));
    QVERIFY(mume.list->fightInRoom());
    QCOMPARE(listener.fights, 2);
    mume.observer.observeSentToUserGmcp(gmcp(R"(Room.Chars.Update {"id":5,"pos":"standing"})"));
    QVERIFY(mume.list->fightInRoom());
    mume.observer.observeSentToUserGmcp(gmcp(R"(Room.Chars.Update {"id":5,"fighting":false})"));
    QVERIFY(!mume.list->fightInRoom());

    mume.observer.observeSentToUserGmcp(gmcp(R"(Room.Chars.Add {"id":6,"fighting":"Bob"})"));
    QVERIFY(mume.list->fightInRoom());
    QCOMPARE(listener.fights, 3);
    mume.observer.observeSentToUserGmcp(gmcp(R"(Room.Chars.Remove 6)"));
    QVERIFY(!mume.list->fightInRoom());

    mume.observer.observeSentToUserGmcp(gmcp(R"(Room.Chars.Set [{"id":9,"fighting":true}])"));
    QVERIFY(mume.list->fightInRoom());
    mume.observer.observeSentToUserGmcp(gmcp(R"(Room.Chars.Set [{"id":9,"fighting":null}])"));
    QVERIFY(!mume.list->fightInRoom());
    mume.observer.observeSentToUserGmcp(
        gmcp(R"(Room.Chars.Set [{"id":10,"fighting":{}},{"id":11,"fighting":[]},)"
             R"({"id":1e20,"fighting":true},{"id":-1,"fighting":true},{"id":1.5,"fighting":true}])"));
    QVERIFY(!mume.list->fightInRoom());
    mume.observer.observeSentToUserGmcp(gmcp(R"(Room.Chars.Remove 1e20)"));
    mume.observer.observeSentToUserGmcp(gmcp(R"(Room.Chars.Remove -1)"));
    mume.wait(CommandList::QUIET_MS);
    QVERIFY(mume.list->isQuiet());

    CommandRequest coreCmd;
    coreCmd.text = QStringLiteral("change prompt pretype on");
    coreCmd.id = QStringLiteral("core-1");
    coreCmd.sender = QStringLiteral("core");
    mume.list->submit(coreCmd);
    mume.flush();
    mume.line("Ok.");
    mume.prompt();
    mume.wait(CommandList::SETTLE_MS - 1);
    QVERIFY(!mume.list->isQuiet());
    mume.wait(1);
    QVERIFY(mume.list->isQuiet());

    mume.room(100, CommandEnum::NORTH);
    QVERIFY(!mume.list->isQuiet());
    mume.wait(CommandList::QUIET_MS - 1);
    QVERIFY(!mume.list->isQuiet());
    mume.wait(1);
    QVERIFY(mume.list->isQuiet());

    mume.submit("look", "l");
    QVERIFY(mume.list->hasUnanswered());
    QVERIFY(!mume.list->isQuiet());
    mume.flush();
    QVERIFY(mume.list->hasUnanswered());
    QVERIFY(!mume.list->isQuiet());
    mume.line("The Common Room", M::ROOM);
    mume.prompt();
    QVERIFY(!mume.list->hasUnanswered());
    mume.wait(CommandList::QUIET_MS - 1);
    QVERIFY(!mume.list->isQuiet());
    mume.wait(1);
    QVERIFY(mume.list->isQuiet());

    mume.observer.observeSentToUserGmcp(gmcp(R"(Char.Vitals {"opponent":"wolf","bashed":true})"));
    QVERIFY(mume.list->fightInRoom());
    mume.observer.observeDisconnected();
    QVERIFY(!mume.list->fightInRoom());
    QVERIFY(mume.list->isQuiet());

    mume.observer.observeConnected();
    mume.observer.observeGameState(GameStateEnum::PLAYING);
    mume.observer.observeSentToUserGmcp(gmcp(R"(Room.Chars.Add {"id":12,"fighting":3})"));
    QVERIFY(mume.list->fightInRoom());
    mume.observer.observeGameState(GameStateEnum::MENU);
    QVERIFY(!mume.list->fightInRoom());
    QVERIFY(mume.list->isQuiet());

    mume.list->setListener(nullptr);
}

void TestCommandList::waitingReadReasonAndDropTest()
{
    Channel mume;
    CommandRequest first;
    first.text = QStringLiteral("prac");
    first.id = QStringLiteral("r-1");
    first.sender = QStringLiteral("read");
    first.owner = 42;
    first.step = 1;
    mume.list->hold(first, QStringLiteral("not quiet"));
    QCOMPARE(mume.state("r-1"), QStringLiteral("waiting: not quiet"));

    mume.list->setWaitingReason(42, 1, QStringLiteral("fight"));
    QCOMPARE(mume.state("r-1"), QStringLiteral("waiting: fight"));
    const size_t published = mume.states.size();
    mume.list->setWaitingReason(42, 1, QStringLiteral("fight"));
    QCOMPARE(mume.states.size(), published);

    QCOMPARE(mume.list->drop(QStringLiteral("r-1")), CommandList::DropEnum::TAKEN_BACK);
    QCOMPARE(mume.state("r-1"), QStringLiteral("dropped: taken back"));

    CommandRequest second;
    second.text = QStringLiteral("sell helm");
    second.id = QStringLiteral("s#2");
    second.sender = QStringLiteral("dialog");
    second.owner = 77;
    second.step = 2;
    mume.list->hold(second, QStringLiteral("earlier command"));
    CommandRequest third = second;
    third.text = QStringLiteral("sell sword");
    third.id = QStringLiteral("s#3");
    third.step = 3;
    mume.list->hold(third, QStringLiteral("pager open"));
    QCOMPARE(mume.list->dropHeld(77, QStringLiteral("fight")), 2);
    QCOMPARE(mume.list->dropHeld(77, QStringLiteral("fight")), 0);
    QCOMPARE(mume.state("s#2"), QStringLiteral("dropped: fight"));
    QCOMPARE(mume.state("s#3"), QStringLiteral("dropped: fight"));
}

void TestCommandList::commandPendingNonOwedTest()
{
    Channel mume;
    mume.send("give coin bob", "g");
    mume.line("Ok.");
    mume.prompt();
    QCOMPARE(mume.state("g"), QStringLiteral("unclear: unknown answer"));
    mume.wait(CommandList::STEP_TIMEOUT_MS);
    QCOMPARE(mume.list->commandPending(QStringLiteral("g")), CommandPendingEnum::CLOSED);

    Channel two;
    two.send("buy 3", "b1");
    two.wait(CommandList::STEP_TIMEOUT_MS);
    two.send("buy 3", "b2");
    two.line("You now have a helmet.");
    two.deal(ShopDealKindEnum::BUY);
    two.prompt();
    QCOMPARE(two.state("b2"), QStringLiteral("unclear: fits two commands"));
    QCOMPARE(two.list->commandPending(QStringLiteral("b1")), CommandPendingEnum::TIMED_OUT);
    two.wait(CommandList::STEP_TIMEOUT_MS);
    QCOMPARE(two.list->commandPending(QStringLiteral("b2")), CommandPendingEnum::CLOSED);
}

void TestCommandList::letsDialogContinueTest()
{
    for (const char *const ok : {"say hi",
                                 "'hello",
                                 "' hello",
                                 "tell bob hi",
                                 "te bob hi",
                                 "narrate ok",
                                 "na ok",
                                 "shout help",
                                 "sho help",
                                 "yell hey",
                                 "ye hey",
                                 "gtell ready",
                                 "gt ready",
                                 "gsay ready",
                                 "gs ready",
                                 "whisper bob psst",
                                 "whi bob psst",
                                 "ask bob where",
                                 "reply ok",
                                 "beep bob",
                                 "bee bob",
                                 "emote waves",
                                 "emo waves",
                                 ":waves",
                                 ": waves",
                                 "look",
                                 "l",
                                 "l n",
                                 "examine sword",
                                 "exa sword",
                                 "score",
                                 "sc",
                                 "stat",
                                 "info",
                                 "inf",
                                 "time",
                                 "ti",
                                 "weather",
                                 "weat",
                                 "who",
                                 "wh",
                                 "where",
                                 "whe",
                                 "exits",
                                 "ex",
                                 "group",
                                 "gro",
                                 "help",
                                 "hel",
                                 "affect",
                                 "affects",
                                 "aff",
                                 "equipment",
                                 "eq",
                                 "inventory",
                                 "i",
                                 "consider orc",
                                 "con orc",
                                 "read sign",
                                 "rea sign",
                                 "news",
                                 "new",
                                 "say hi\nscore\n"}) {
        QVERIFY2(letsDialogContinue(QString::fromUtf8(ok)), ok);
    }

    for (const char *const stop : {"n",
                                   "e",
                                   "s",
                                   "w",
                                   "u",
                                   "d",
                                   "north",
                                   "flee",
                                   "kill orc",
                                   "bash orc",
                                   "cast 'heal'",
                                   "get sword",
                                   "drop helm",
                                   "put coin bag",
                                   "give coin bob",
                                   "wear helm",
                                   "remove helm",
                                   "buy 3",
                                   "sell helm",
                                   "open door",
                                   "close door",
                                   "quit",
                                   "rent",
                                   "as bob",
                                   "rep sword",
                                   "repa sword",
                                   "em flask",
                                   "be",
                                   "sh sword",
                                   "gr sword",
                                   "sa",
                                   "wea helm",
                                   "whet sword",
                                   "say hi;flee",
                                   "say hi\nnorth",
                                   "say hi\n\n",
                                   "say hi\n\nscore",
                                   "group bob",
                                   "group me",
                                   "group bob remove",
                                   "group bob transfer",
                                   "",
                                   "   ",
                                   "xyzzy"}) {
        QVERIFY2(!letsDialogContinue(QString::fromUtf8(stop)), stop);
    }
}

void TestCommandList::checkStateAndResolveTest()
{
    Channel mume;
    CommandRequest step;
    step.text = QStringLiteral("buy 3");
    step.id = QStringLiteral("b#1");
    step.sender = QStringLiteral("dialog");
    step.source = QStringLiteral("shop");
    step.operation = std::make_shared<CommandOperation>();
    step.operation->id = QStringLiteral("b");
    step.operation->action = QStringLiteral("shop.buy");
    step.operation->steps = 1;
    step.owner = 5;
    step.step = 1;
    mume.list->hold(step);
    mume.list->release(5, 1);
    mume.flush();
    QVERIFY(!mume.last("b#1").contains("check"));
    mume.wait(CommandList::STEP_TIMEOUT_MS);
    QCOMPARE(mume.state("b#1"), QStringLiteral("unclear: no answer"));
    QCOMPARE(mume.list->commandPending(QStringLiteral("b#1")), CommandPendingEnum::TIMED_OUT);

    mume.list->setCheck(QStringLiteral("b#1"), QStringLiteral("due"));
    QCOMPARE(mume.last("b#1")["check"].toString(), QStringLiteral("due"));
    QCOMPARE(mume.list->commandPending(QStringLiteral("b#1")), CommandPendingEnum::TIMED_OUT);
    const size_t published = mume.states.size();
    mume.list->setCheck(QStringLiteral("b#1"), QStringLiteral("due"));
    QCOMPARE(mume.states.size(), published);

    mume.wait(CommandList::STEP_TIMEOUT_MS * 2);
    QVERIFY(mume.list->stateOf(QStringLiteral("b#1")).has_value());
    mume.list->setCheck(QStringLiteral("b#1"), QStringLiteral("running"));
    QCOMPARE(mume.last("b#1")["check"].toString(), QStringLiteral("running"));
    QCOMPARE(mume.list->commandPending(QStringLiteral("b#1")), CommandPendingEnum::TIMED_OUT);
    mume.wait(CommandList::STEP_TIMEOUT_MS * 2);
    QVERIFY(mume.list->stateOf(QStringLiteral("b#1")).has_value());

    QVERIFY(mume.list->resolveByState(QStringLiteral("b#1"), QStringLiteral("confirmed")));
    QCOMPARE(mume.state("b#1"), QStringLiteral("done: state"));
    QCOMPARE(mume.last("b#1")["check"].toString(), QStringLiteral("confirmed"));
    QCOMPARE(mume.last("b#1")["operation"].toObject()["done"].toInt(), 1);
    QCOMPARE(mume.last("b#1")["operation"].toObject()["unclear"].toInt(), 0);
    QVERIFY(!mume.list->resolveByState(QStringLiteral("b#1"), QStringLiteral("confirmed")));
    mume.wait(CommandList::STEP_TIMEOUT_MS - 1);
    QVERIFY(mume.list->stateOf(QStringLiteral("b#1")).has_value());
    mume.wait(1);
    QVERIFY(!mume.list->stateOf(QStringLiteral("b#1")).has_value());

    Channel unchanged;
    unchanged.send("buy 3", "u");
    unchanged.wait(CommandList::STEP_TIMEOUT_MS);
    unchanged.list->setCheck(QStringLiteral("u"), QStringLiteral("due"));
    unchanged.wait(CommandList::STEP_TIMEOUT_MS * 2);
    unchanged.list->setCheck(QStringLiteral("u"), QStringLiteral("unchanged"));
    unchanged.wait(CommandList::STEP_TIMEOUT_MS - 1);
    QVERIFY(unchanged.list->stateOf(QStringLiteral("u")).has_value());
    unchanged.wait(1);
    QVERIFY(!unchanged.list->stateOf(QStringLiteral("u")).has_value());

    Channel lateWords;
    lateWords.send("buy 3", "w");
    lateWords.wait(CommandList::STEP_TIMEOUT_MS);
    lateWords.list->setCheck(QStringLiteral("w"), QStringLiteral("due"));
    lateWords.wait(CommandList::STEP_TIMEOUT_MS * 2);
    lateWords.line("You now have a helmet.");
    lateWords.deal(ShopDealKindEnum::BUY);
    lateWords.prompt();
    QCOMPARE(lateWords.state("w"), QStringLiteral("done: words"));
    lateWords.wait(CommandList::STEP_TIMEOUT_MS);
    QVERIFY(!lateWords.list->stateOf(QStringLiteral("w")).has_value());

    Channel ended;
    ended.send("buy 3", "e");
    ended.wait(CommandList::STEP_TIMEOUT_MS);
    ended.list->setCheck(QStringLiteral("e"), QStringLiteral("due"));
    ended.observer.observeDisconnected();
    QVERIFY(!ended.list->resolveByState(QStringLiteral("e"), QStringLiteral("confirmed")));
    ended.wait(CommandList::STEP_TIMEOUT_MS);
    QVERIFY(!ended.list->stateOf(QStringLiteral("e")).has_value());

    struct NODISCARD EvictSpy final : CommandListener
    {
        QStringList evicted;
        void onCommandLeft(const ListedCommand &) final {}
        void onEmptyLineLeft() final {}
        void onCommandChanged(const ListedCommand &) final {}
        void onClockRanOut(const ListedCommand &) final {}
        void onEnding(const QString &) final {}
        void onPrompt() final {}
        void onCommandEvicted(const ListedCommand &command) final { evicted << command.request.id; }
        NODISCARD bool onPager(const PagerLine &) final { return false; }
    };
    Channel fullChecks;
    EvictSpy spy;
    fullChecks.list->setListener(&spy);
    for (size_t i = 0; i < CommandList::MAX_COMMANDS; ++i) {
        const QByteArray id = QByteArrayLiteral("c") + QByteArray::number(static_cast<qulonglong>(i));
        fullChecks.send("buy 3", id.constData());
    }
    fullChecks.wait(CommandList::STEP_TIMEOUT_MS);
    for (size_t i = 0; i < CommandList::MAX_COMMANDS; ++i) {
        fullChecks.list->setCheck(QStringLiteral("c%1").arg(i), QStringLiteral("due"));
    }
    fullChecks.send("buy 3", "c-extra");
    QCOMPARE(spy.evicted, QStringList{"c0"});
    QVERIFY(!fullChecks.list->stateOf(QStringLiteral("c0")).has_value());
    QVERIFY(fullChecks.list->stateOf(QStringLiteral("c-extra")).has_value());
    fullChecks.send("buy 3", "c0");
    QCOMPARE(fullChecks.state("c0"), QStringLiteral("sent"));
    QCOMPARE(spy.evicted, (QStringList{"c0", "c-extra"}));
    fullChecks.list->setListener(nullptr);
}

void TestCommandList::scriptAndActionLimitTest()
{
    const auto submitAs = [](Channel &c,
                             const char *const sender,
                             const char *const id,
                             const char *const text) {
        CommandRequest req;
        req.sender = QString::fromUtf8(sender);
        req.id = QString::fromUtf8(id);
        req.text = QString::fromUtf8(text);
        c.list->submit(req);
    };

    Channel pool;
    submitAs(pool, "script", "s1", "say one");
    submitAs(pool, "action", "a2", "say two");
    pool.flush();
    QCOMPARE(pool.sent, (QStringList{"say one", "say two"}));
    QCOMPARE(pool.state("s1"), QStringLiteral("sent"));
    QCOMPARE(pool.state("a2"), QStringLiteral("sent"));
    submitAs(pool, "script", "s3", "say three");
    submitAs(pool, "action", "a4", "say four");
    QCOMPARE(pool.sent, (QStringList{"say one", "say two"}));
    QCOMPARE(pool.state("s3"), QStringLiteral("waiting: script limit"));
    QVERIFY(!pool.last("s3").contains("sentMs"));
    QCOMPARE(pool.last("s3")["mayHaveHappened"].toBool(), false);
    QCOMPARE(pool.state("a4"), QStringLiteral("waiting: script limit"));
    QVERIFY(!pool.last("a4").contains("sentMs"));
    QCOMPARE(pool.last("a4")["mayHaveHappened"].toBool(), false);
    QVERIFY(pool.list->hasUnanswered());
    QVERIFY(!pool.list->settled());
    QVERIFY(!pool.list->isQuiet());
    pool.wait(CommandList::QUIET_MS);
    QVERIFY(!pool.list->settled());
    QVERIFY(!pool.list->isQuiet());

    Channel clockTest;
    submitAs(clockTest, "script", "s1", "say one");
    submitAs(clockTest, "action", "s2", "say two");
    clockTest.flush();
    submitAs(clockTest, "script", "s3", "say three");
    submitAs(clockTest, "action", "s4", "say four");
    clockTest.clock += 2000;
    clockTest.observer.observeMudLine(MudLine{QStringLiteral("|\n"), M::PLAIN, true});
    clockTest.clock += 2000;
    clockTest.observer.observeMudLine(MudLine{QStringLiteral("|\n"), M::PLAIN, true});
    clockTest.clock += 2000;
    clockTest.observer.observeMudLine(MudLine{QStringLiteral("|\n"), M::PLAIN, true});
    clockTest.list->expire();
    QCOMPARE(clockTest.state("s1"), QStringLiteral("sent: busy"));
    QCOMPARE(clockTest.state("s2"), QStringLiteral("sent: busy"));
    QCOMPARE(clockTest.state("s3"), QStringLiteral("waiting: script limit"));
    QCOMPARE(clockTest.state("s4"), QStringLiteral("waiting: script limit"));
    clockTest.line("You say 'one'");
    clockTest.prompt();
    QCOMPARE(clockTest.state("s1"), QStringLiteral("done: order"));
    QCOMPARE(clockTest.state("s3"), QStringLiteral("waiting: leaving"));
    QCOMPARE(clockTest.state("s4"), QStringLiteral("waiting: script limit"));
    clockTest.clock += 100;
    clockTest.flush();
    QCOMPARE(clockTest.state("s3"), QStringLiteral("sent"));
    QCOMPARE(clockTest.last("s3")["sentMs"].toInt(), 6100);
    clockTest.wait(CommandList::STEP_TIMEOUT_MS - 1);
    QCOMPARE(clockTest.state("s3"), QStringLiteral("sent"));
    clockTest.wait(1);
    QCOMPARE(clockTest.state("s3"), QStringLiteral("unclear: no answer"));
    QCOMPARE(clockTest.state("s4"), QStringLiteral("waiting: leaving"));
    clockTest.flush();
    QCOMPARE(clockTest.sent, (QStringList{"say one", "say two", "say three", "say four"}));

    Channel cap;
    submitAs(cap, "script", "f1", "say 1");
    submitAs(cap, "action", "f2", "say 2");
    cap.flush();
    for (int i = 1; i <= static_cast<int>(CommandList::MAX_SCRIPT_WAITING); ++i) {
        const QByteArray id = QByteArrayLiteral("w") + QByteArray::number(i);
        const QByteArray text = QByteArrayLiteral("say w") + QByteArray::number(i);
        submitAs(cap, (i % 2 == 0) ? "action" : "script", id.constData(), text.constData());
        QCOMPARE(cap.state(id.constData()), QStringLiteral("waiting: script limit"));
    }
    QCOMPARE(cap.sent, (QStringList{"say 1", "say 2"}));
    submitAs(cap, "script", "w11", "say overflow");
    QCOMPARE(cap.state("w11"), QStringLiteral("dropped: script limit"));
    QCOMPARE(cap.last("w11")["mayHaveHappened"].toBool(), false);
    QVERIFY(!cap.list->stateOf(QStringLiteral("w11")).has_value());
    QCOMPARE(cap.sent, (QStringList{"say 1", "say 2"}));
    QCOMPARE(cap.list->drop(QStringLiteral("w3")), CommandList::DropEnum::TAKEN_BACK);
    QCOMPARE(cap.state("w3"), QStringLiteral("dropped: taken back"));
    submitAs(cap, "action", "w12", "say replacement");
    QCOMPARE(cap.state("w12"), QStringLiteral("waiting: script limit"));
    QVERIFY(cap.list->stateOf(QStringLiteral("w12")).has_value());
    submitAs(cap, "script", "w13", "say overflow2");
    QCOMPARE(cap.state("w13"), QStringLiteral("dropped: script limit"));
    QVERIFY(!cap.list->stateOf(QStringLiteral("w13")).has_value());

    Channel multi;
    QStringList parts;
    for (int i = 1; i <= 14; ++i) {
        parts << QStringLiteral("say %1").arg(i);
    }
    const QByteArray joined = parts.join(QLatin1Char('\n')).toUtf8();
    submitAs(multi, "script", "m", joined.constData());
    multi.flush();
    QCOMPARE(multi.sent, (QStringList{"say 1", "say 2"}));
    QCOMPARE(multi.state("m"), QStringLiteral("sent"));
    QCOMPARE(multi.state("m#2"), QStringLiteral("sent"));
    for (int i = 3; i <= 12; ++i) {
        const QByteArray id = QByteArrayLiteral("m#") + QByteArray::number(i);
        QCOMPARE(multi.state(id.constData()), QStringLiteral("waiting: script limit"));
    }
    QCOMPARE(multi.state("m#13"), QStringLiteral("dropped: script limit"));
    QCOMPARE(multi.state("m#14"), QStringLiteral("dropped: script limit"));
    QVERIFY(!multi.list->stateOf(QStringLiteral("m#13")).has_value());
    QVERIFY(!multi.list->stateOf(QStringLiteral("m#14")).has_value());

    Channel flee;
    submitAs(flee, "script", "s1", "say 1");
    submitAs(flee, "action", "s2", "say 2");
    submitAs(flee, "script", "s3", "say 3");
    flee.flush();
    submitAs(flee, "typed", "fl1", "flee");
    submitAs(flee, "button", "fl2", "flee");
    flee.flush();
    QCOMPARE(flee.sent, (QStringList{"say 1", "say 2", "flee", "flee"}));
    QCOMPARE(flee.state("fl1"), QStringLiteral("sent"));
    QCOMPARE(flee.state("fl2"), QStringLiteral("sent"));
    QCOMPARE(flee.state("s3"), QStringLiteral("waiting: script limit"));

    Channel fight;
    fight.observer.observeSentToUserGmcp(
        GmcpMessage::fromRawBytes(QByteArray{R"(Char.Vitals {"opponent":"an orc"})"}));
    QVERIFY(fight.list->fightInRoom());
    submitAs(fight, "script", "s1", "say 1");
    submitAs(fight, "action", "a2", "say 2");
    fight.flush();
    QCOMPARE(fight.sent, (QStringList{"say 1", "say 2"}));
    QCOMPARE(fight.state("s1"), QStringLiteral("sent"));
    QCOMPARE(fight.state("a2"), QStringLiteral("sent"));
    submitAs(fight, "script", "s3", "say 3");
    QCOMPARE(fight.state("s3"), QStringLiteral("waiting: script limit"));

    Channel exp;
    submitAs(exp, "script", "s1", "say 1");
    submitAs(exp, "action", "s2", "say 2");
    submitAs(exp, "script", "s3", "say 3");
    submitAs(exp, "action", "s4", "say 4");
    exp.flush();
    exp.wait(CommandList::STEP_TIMEOUT_MS);
    QCOMPARE(exp.state("s1"), QStringLiteral("unclear: no answer"));
    QCOMPARE(exp.state("s2"), QStringLiteral("unclear: no answer"));
    exp.flush();
    QCOMPARE(exp.sent, (QStringList{"say 1", "say 2", "say 3", "say 4"}));
    QCOMPARE(exp.state("s3"), QStringLiteral("sent"));
    QCOMPARE(exp.state("s4"), QStringLiteral("sent"));

    Channel pass;
    submitAs(pass, "script", "s1", "say 1");
    submitAs(pass, "action", "s2", "say 2");
    submitAs(pass, "script", "s3", "say 3");
    submitAs(pass, "action", "s4", "say 4");
    pass.flush();
    submitAs(pass, "typed", "b", "get sword");
    pass.flush();
    pass.line("You get a sword.");
    ItemEvent got;
    got.action = ItemActionEnum::GET;
    pass.observer.observeItemEvent(got);
    pass.prompt();
    QCOMPARE(pass.state("s1"), QStringLiteral("unclear: passed over"));
    QCOMPARE(pass.state("s2"), QStringLiteral("unclear: passed over"));
    QCOMPARE(pass.state("b"), QStringLiteral("done: words"));
    pass.flush();
    QCOMPARE(pass.state("s3"), QStringLiteral("sent"));
    QCOMPARE(pass.state("s4"), QStringLiteral("sent"));

    Channel ending;
    submitAs(ending, "script", "s1", "say 1");
    submitAs(ending, "action", "s2", "say 2");
    submitAs(ending, "script", "s3", "say 3");
    submitAs(ending, "action", "s4", "say 4");
    ending.flush();
    ending.list->end(QStringLiteral("disconnected"));
    QCOMPARE(ending.state("s1"), QStringLiteral("unclear: disconnected"));
    QCOMPARE(ending.state("s2"), QStringLiteral("unclear: disconnected"));
    QCOMPARE(ending.state("s3"), QStringLiteral("dropped: disconnected"));
    QCOMPARE(ending.state("s4"), QStringLiteral("dropped: disconnected"));
    QCOMPARE(ending.sent, (QStringList{"say 1", "say 2"}));

    Channel stalled;
    submitAs(stalled, "script", "s1", "say 1");
    submitAs(stalled, "action", "a2", "say 2");
    submitAs(stalled, "script", "s3", "say 3");
    QCOMPARE(stalled.state("s1"), QStringLiteral("waiting: leaving"));
    QCOMPARE(stalled.state("a2"), QStringLiteral("waiting: leaving"));
    QCOMPARE(stalled.state("s3"), QStringLiteral("waiting: script limit"));
    QCOMPARE(stalled.sent, (QStringList{"say 1", "say 2"}));
    QVERIFY(stalled.list->hasUnanswered());
    QVERIFY(!stalled.list->settled());
    QVERIFY(!stalled.list->isQuiet());
    stalled.flush();
    QCOMPARE(stalled.state("s1"), QStringLiteral("sent"));
    QCOMPARE(stalled.state("a2"), QStringLiteral("sent"));
    QCOMPARE(stalled.state("s3"), QStringLiteral("waiting: script limit"));
    QVERIFY(stalled.list->hasUnanswered());
    QVERIFY(!stalled.list->settled());
    QVERIFY(!stalled.list->isQuiet());

    Channel evictScript;
    submitAs(evictScript, "script", "sc1", "say 1");
    submitAs(evictScript, "action", "sc2", "say 2");
    submitAs(evictScript, "script", "sc3", "say 3");
    QCOMPARE(evictScript.state("sc1"), QStringLiteral("waiting: leaving"));
    QCOMPARE(evictScript.state("sc2"), QStringLiteral("waiting: leaving"));
    QCOMPARE(evictScript.state("sc3"), QStringLiteral("waiting: script limit"));
    for (size_t i = 0; i + 3 < CommandList::MAX_COMMANDS; ++i) {
        CommandRequest held;
        held.id = QStringLiteral("h%1").arg(i);
        held.text = QStringLiteral("buy 3");
        held.sender = QStringLiteral("dialog");
        held.owner = 100;
        held.step = static_cast<int>(i + 1);
        evictScript.list->hold(held);
    }
    submitAs(evictScript, "typed", "t", "look");
    QCOMPARE(evictScript.state("sc3"), QStringLiteral("dropped: list full"));
    QVERIFY(!evictScript.list->stateOf(QStringLiteral("sc3")).has_value());
    QCOMPARE(evictScript.state("t"), QStringLiteral("waiting: leaving"));
}

QTEST_MAIN(TestCommandList)
