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
            [this]() { return clock; });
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
         {"look north", "l n", "flee", "change mood normal", "kill orc"}) {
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
    QCOMPARE(mume.answer("i"), QStringLiteral("You are carrying:|a sable pouch"));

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
}

void TestCommandList::keeperMoneyTest()
{
    Channel mume;
    mume.send("mend sword", "m");
    mume.line("An armourer tells you 'I can't mend that.'", M::KEEPER);
    mume.prompt();
    QCOMPARE(mume.state("m"), QStringLiteral("unclear: unknown answer"));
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
    QCOMPARE(mume.state("v"), QStringLiteral("done: words"));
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
    QCOMPARE(mume.state("l"), QStringLiteral("dropped: echo changed"));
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
    QCOMPARE(mume.state("w"), QStringLiteral("dropped: disconnected"));
    mume.pending.clear();
    mume.observer.observeConnected();
    mume.observer.observeGameState(GameStateEnum::PLAYING);
    mume.deal(ShopDealKindEnum::BUY);
    mume.prompt();
    QCOMPARE(mume.state("s"), QStringLiteral("unclear: disconnected"));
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

QTEST_MAIN(TestCommandList)
