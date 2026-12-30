// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 The MMapper Authors

#include "TestCommandRunner.h"

#include "TradeReaders.h"
#include "mumeproto/CommandRunner.h"
#include "mumeproto/FrontendSubscriptions.h"
#include "mumeproto/GmcpMessage.h"
#include "mumeproto/TradeMessages.h"
#include "mumeproto/gameobserver.h"
#include "mumetext/CharLines.h"
#include "mumetext/ChunkFrame.h"
#include "mumetext/GameStateLines.h"
#include "mumetext/ItemLines.h"
#include "mumetext/MarkedInfo.h"
#include "mumetext/QuietCapture.h"
#include "mumetext/TradeLines.h"

#include <memory>
#include <vector>

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QtTest/QtTest>

namespace {

NODISCARD QJsonObject payloadOf(const GmcpMessage &msg)
{
    const auto &optJson = msg.getJson();
    if (!optJson.has_value()) {
        return QJsonObject{};
    }
    return QJsonDocument::fromJson(optJson->toQByteArray()).object();
}

NODISCARD QJsonObject json(const char *const text)
{
    return QJsonDocument::fromJson(QByteArray{text}).object();
}

/// A scripted MUME: what the runner sends waits in `pending` until flush() lets it reach MUME
/// (sig2_sentToMudString, as the proxy reports it, newline and all), and MUME's side is played
/// through the observer's line, pager, reader and prompt signals.
struct NODISCARD Mume final
{
    GameObserver observer;
    QStringList pending;
    QStringList sent;
    std::vector<QJsonObject> ops;
    std::vector<QString> names;
    int64_t clock = 1000;
    int viewerChanges = 0;
    /// What the runner told the parser about its quiet command (sig2_quietCommand), in order:
    /// "begin", "foreign", "end".
    QStringList quiet;
    Signal2Lifetime lifetime;
    std::vector<QJsonObject> states;
    std::unique_ptr<CommandList> commands;
    std::unique_ptr<CommandRunner> trade;

    Mume()
    {
        observer.sig2_quietCommand.connect(lifetime,
                                           [this](const QuietCommandEnum what, const QString &) {
                                               switch (what) {
                                               case QuietCommandEnum::BEGIN:
                                               case QuietCommandEnum::BEGIN_ROOM:
                                               case QuietCommandEnum::BEGIN_SHOWN:
                                                   quiet << QStringLiteral("begin");
                                                   break;
                                               case QuietCommandEnum::FOREIGN:
                                                   quiet << QStringLiteral("foreign");
                                                   break;
                                               case QuietCommandEnum::END:
                                                   quiet << QStringLiteral("end");
                                                   break;
                                               }
                                           });
        observer.sig2_shopDeal.connect(lifetime, [this](const ShopDeal &deal) {
            if (!deal.request.isEmpty()) {
                names.push_back(QStringLiteral("MMapper.Shop.Deal"));
                ops.push_back(payloadOf(frontend_messages::makeShopDeal(deal)));
            }
        });
        commands = std::make_unique<CommandList>(
            observer,
            [this](const QString &line) {
                pending << line;
                sent << line;
            },
            [this](const GmcpMessage &msg) { states.push_back(payloadOf(msg)); },
            [this]() { return clock; },
            mumeproto::HostTimerFactory{},
            [this]() { return !pending.isEmpty(); });
        trade = std::make_unique<CommandRunner>(observer, *commands, [this](const GmcpMessage &msg) {
            names.push_back(msg.getName().toQString());
            ops.push_back(payloadOf(msg));
        });
        trade->setViewerChanged([this]() { ++viewerChanges; });
        observer.observeConnected();
        observer.observeGameState(GameStateEnum::PLAYING);
        trade->setDriving(true);
    }

    NODISCARD static CommandRunner::Context context()
    {
        CommandRunner::Context ctx;
        ctx.driving = true;
        ctx.connected = true;
        ctx.echo = true;
        ctx.game = GameStateEnum::PLAYING;
        return ctx;
    }

    void request(const char *const payload) { trade->request(json(payload), context()); }
    void requestQuiet(const char *const payload) { trade->requestQuiet(json(payload), context()); }
    void requestQuiet(const std::string &payload) { requestQuiet(payload.c_str()); }

    /// Everything waiting reaches MUME, in order.
    void flush()
    {
        while (!pending.isEmpty()) {
            observer.observeSentToMud(pending.takeFirst() + QStringLiteral("\n"));
        }
    }
    /// The player types `line` in the driving frontend: FrontendServer::handleInput's order.
    void player(const QString &line)
    {
        trade->beforePlayerLine(line);
        CommandRequest request;
        request.text = line;
        request.sender = QStringLiteral("typed");
        commands->submit(request);
    }
    void line(const QString &text, const MudLineMarkEnum mark = MudLineMarkEnum::PLAIN)
    {
        observer.observeMudLine(MudLine{text + QStringLiteral("\n"), mark});
        observer.observeSentToUserTerminal(SendToUserSourceEnum::FromMud,
                                           text + QStringLiteral("\n"),
                                           false);
    }
    void pager(const int percent)
    {
        const QString text = QStringLiteral(
                                 "*** Return: continue, b: back, r: redisplay, q: quit (%1%) ***")
                                 .arg(percent);
        observer.observeSentToUserTerminal(SendToUserSourceEnum::FromMud, text, true);
        observer.observePager(PagerLine{percent, text});
    }
    void prompt()
    {
        observer.observeSentToUserTerminal(SendToUserSourceEnum::FromMud,
                                           QStringLiteral("> "),
                                           true);
        observer.observeRealPrompt();
    }
    /// A line of a quiet command's reply, as the parser reports what it kept from the terminal.
    void quietLine(const QString &text)
    {
        observer.observeMudLine(MudLine{text + QStringLiteral("\n"), MudLineMarkEnum::PLAIN});
        observer.observeQuietLine(text + QStringLiteral("\n"));
    }
    /// The pager of that reply: published, marked hidden, and never sent to the terminal.
    void quietPager(const int percent)
    {
        PagerLine pager;
        pager.percent = percent;
        pager.text = QStringLiteral("*** Return: continue, b: back, r: redisplay, q: quit (%1%) ***")
                         .arg(percent);
        pager.hidden = true;
        observer.observePager(pager);
    }
    /// The prompt that ends it, which the parser hid as well: the end, then the prompt.
    void quietPrompt()
    {
        observer.observeQuietEnded();
        observer.observeRealPrompt();
    }

    NODISCARD const QJsonObject &last() const { return ops.back(); }
    NODISCARD QString status() const { return last()["status"].toString(); }
    NODISCARD QString reason() const { return last()["reason"].toString(); }
};

NODISCARD QString stateOf(const Mume &mume, const char *const id)
{
    for (auto it = mume.states.rbegin(); it != mume.states.rend(); ++it) {
        if ((*it)["id"].toString() == QString::fromUtf8(id)) {
            const QString reason = (*it)["reason"].toString();
            return (*it)["state"].toString()
                   + (reason.isEmpty() ? QString{} : QStringLiteral(": ") + reason);
        }
    }
    return {};
}

NODISCARD ShopDeal deal(const ShopDealKindEnum kind)
{
    ShopDeal d;
    d.kind = kind;
    return d;
}

NODISCARD GuildPractised practised(const int64_t used, const int64_t most)
{
    GuildPractised p;
    p.used = used;
    p.most = most;
    p.knowledgePct = 50;
    return p;
}

/// MUME, the parser's readers and the runner together: what MumeXmlParser::parse() does with
/// each chunk (see TestTradeLines' Terminal), with the runner's lines reaching MUME at flush().
/// `shown` is the terminal.
struct NODISCARD Whole final
{
    GameObserver observer;
    Signal2Lifetime lifetime;
    TradeReaders readers{observer};
    CharLinesTracker chars;
    QStringList pending;
    QStringList sent;
    QStringList shown;
    QStringList packages;
    std::vector<QJsonObject> replies;
    int64_t clock = 1000;
    std::vector<QJsonObject> states;
    std::unique_ptr<CommandList> commands;
    std::unique_ptr<CommandRunner> trade;

    Whole()
    {
        observer.sig2_quietCommand.connect(lifetime,
                                           [this](const QuietCommandEnum what, const QString &line) {
                                               readers.receiveQuietCommand(what, line);
                                           });
        observer.sig2_sentToMudString.connect(lifetime, [this](const QString &line) {
            std::ignore = readers.receiveCommand(line);
        });
        observer.sig2_charSkills.connect(lifetime, [this](const CharSkills &skills) {
            packages << QStringLiteral("skills:%1:%2").arg(skills.rows.size()).arg(skills.complete);
        });
        commands = std::make_unique<CommandList>(
            observer,
            [this](const QString &line) {
                pending << line;
                sent << line;
            },
            [this](const GmcpMessage &msg) { states.push_back(payloadOf(msg)); },
            [this]() { return clock; },
            mumeproto::HostTimerFactory{},
            [this]() { return !pending.isEmpty(); });
        trade = std::make_unique<CommandRunner>(observer, *commands, [this](const GmcpMessage &msg) {
            packages << msg.getName().toQString();
            replies.push_back(payloadOf(msg));
        });
        observer.observeConnected();
        observer.observeGameState(GameStateEnum::PLAYING);
        trade->setDriving(true);
    }

    void requestQuiet(const char *const payload)
    {
        trade->requestQuiet(json(payload), Mume::context());
    }
    void flush()
    {
        while (!pending.isEmpty()) {
            observer.observeSentToMud(pending.takeFirst() + QStringLiteral("\n"));
        }
    }
    void player(const QString &line)
    {
        trade->beforePlayerLine(line);
        CommandRequest request;
        request.text = line;
        request.sender = QStringLiteral("typed");
        commands->submit(request);
    }
    void stats(const CharReplies &r)
    {
        for (const CharStat &stat : r.stats) {
            packages << QStringLiteral("stat:%1").arg(stat.ob.value_or(-1));
        }
    }
    void chunk(const bool goAhead,
               const QString &text,
               const QuietTrafficEnum traffic = QuietTrafficEnum::REPLY,
               const bool backspace = false)
    {
        const MudChunk c = readers.beginChunk(goAhead, backspace, text);
        if (!goAhead) {
            observer.observeMudLine(MudLine{c.plain,
                                            traffic == QuietTrafficEnum::OTHER
                                                ? MudLineMarkEnum::OTHER
                                                : MudLineMarkEnum::PLAIN});
        }
        const auto show = [this, text, goAhead]() {
            shown << text;
            observer.observeSentToUserTerminal(SendToUserSourceEnum::FromMud, text, goAhead);
        };
        if (!c.hidden && !c.held) {
            show();
        }
        if (c.kind == MudChunkKindEnum::LINE) {
            stats(chars.receiveLine(c.plain));
            readers.receiveLine(c.plain);
        }
        if (c.kind == MudChunkKindEnum::PROMPT) {
            stats(chars.receivePrompt());
            readers.receivePrompt();
        }
        if (c.held) {
            readers.hold(c, traffic, [this, show, plain = c.plain](const bool answer) {
                if (answer) {
                    observer.observeQuietLine(plain);
                } else {
                    show();
                }
            });
        }
        readers.endChunk();
    }
    void lines(const std::initializer_list<const char *> all)
    {
        for (const char *const one : all) {
            chunk(false, QString::fromUtf8(one) + QStringLiteral("\n"));
        }
    }
    /// A line MUME wrapped in an element of other traffic.
    void other(const char *const text)
    {
        chunk(false, QString::fromUtf8(text) + QStringLiteral("\n"), QuietTrafficEnum::OTHER);
    }
    void status(const QString &figure, const QString &text)
    {
        XmlElement element;
        element.tag = XmlTagEnum::STATUS;
        element.text = figure;
        chunk(false, text + QStringLiteral("\n"), quietTrafficOf(false, text, {element}, {}));
    }
    void prompt() { chunk(true, QStringLiteral("o W C Mana:Hot>")); }
    void pager(const int percent)
    {
        chunk(true,
              QStringLiteral("*** Return: continue, b: back, r: redisplay, q: quit (%1%) *** ")
                  .arg(percent));
    }

    NODISCARD const QJsonObject &last() const { return replies.back(); }
    NODISCARD QString status() const { return last()["status"].toString(); }
    NODISCARD QString reason() const { return last()["reason"].toString(); }
    NODISCARD QStringList replyLines() const
    {
        QStringList result;
        for (const QJsonValue &value : last()["lines"].toArray()) {
            result << value.toString();
        }
        return result;
    }
};

// elvenrunes 2020-12-30_..._Aquator.txt:1716-1747, as in TestTradeLines: the table's two pages.
const std::initializer_list<const char *>
    g_pageOne{"You have 1 practice session left.",
              "Skill / Spell          Knowledge  Difficulty  Class       Mana  Casting time",
              "Climb                  Good       Very easy   None       ",
              "Cure blindness         Fair       Normal      Cleric         4  Very short"};
const std::initializer_list<const char *>
    g_pageTwo{"Dispel evil            Superb     Hard        Cleric        17  Very short",
              "Pick                   Poor       Normal      Thief      ",
              ""};

} // namespace

void TestCommandRunner::operationMessageTest()
{
    TradeOperationState state;
    state.id = QStringLiteral("r1");
    state.action = QStringLiteral("shop.sell");
    state.status = TradeStatusEnum::STOPPED;
    state.step = 2;
    state.steps = 3;
    state.reason = QStringLiteral("closed");
    state.text << QStringLiteral("A grocer tells you 'Sorry, we are closed.'");
    const GmcpMessage msg = makeTradeOperation(state);
    QCOMPARE(msg.getName().toQString(), QStringLiteral("MMapper.Trade.Operation"));
    QVERIFY(msg.isMMapperTradeOperation());
    const QJsonObject obj = payloadOf(msg);
    QCOMPARE(obj["id"].toString(), QStringLiteral("r1"));
    QCOMPARE(obj["action"].toString(), QStringLiteral("shop.sell"));
    QCOMPARE(obj["status"].toString(), QStringLiteral("stopped"));
    QCOMPARE(obj["step"].toInt(), 2);
    QCOMPARE(obj["steps"].toInt(), 3);
    QCOMPARE(obj["reason"].toString(), QStringLiteral("closed"));
    QCOMPARE(obj["text"].toArray().size(), 1);

    // Every status has its protocol name.
    QCOMPARE(tradeStatusName(TradeStatusEnum::RUNNING), QStringLiteral("running"));
    QCOMPARE(tradeStatusName(TradeStatusEnum::DONE), QStringLiteral("done"));
    QCOMPARE(tradeStatusName(TradeStatusEnum::REFUSED), QStringLiteral("refused"));
    QCOMPARE(tradeStatusName(TradeStatusEnum::FAILED), QStringLiteral("failed"));
    QCOMPARE(tradeStatusName(TradeStatusEnum::CANCELLED), QStringLiteral("cancelled"));
}

void TestCommandRunner::shopListTest()
{
    Mume mume;
    mume.request(R"({"id":"a","action":"shop.list","filter":"helm"})");
    QCOMPARE(mume.sent, QStringList{"list helm"});
    QCOMPARE(mume.names.back(), QStringLiteral("MMapper.Trade.Operation"));
    QCOMPARE(mume.status(), QStringLiteral("running"));
    QCOMPARE(mume.last()["step"].toInt(), 1);
    QCOMPARE(mume.last()["steps"].toInt(), 1);
    QVERIFY(mume.trade->busy());

    // A prompt, and a list, before the command has even reached MUME answer something else.
    mume.observer.observeShopList(ShopList{});
    mume.prompt();
    QCOMPARE(mume.status(), QStringLiteral("running"));

    mume.flush();
    // A bare prompt was already on its way when the command went: not judged.
    mume.prompt();
    QCOMPARE(mume.status(), QStringLiteral("running"));

    mume.line(QStringLiteral("You can buy:"));
    mume.line(QStringLiteral(" 470. forty-one blood-encrusted helms (flawless, new) up to 4 gold."));
    mume.observer.observeShopList(ShopList{});
    mume.prompt();
    QCOMPARE(mume.status(), QStringLiteral("done"));
    QCOMPARE(mume.reason(), QString{});
    QVERIFY(!mume.trade->busy());
    QCOMPARE(mume.sent, QStringList{"list helm"});

    // Without a filter, a bare `list`; a miss is an answer too.
    Mume bare;
    bare.request(R"({"id":"b","action":"shop.list"})");
    QCOMPARE(bare.sent, QStringList{"list"});
    bare.flush();
    bare.line(QStringLiteral("There is no such thing for sale."));
    bare.observer.observeShopDeal(deal(ShopDealKindEnum::MISS));
    bare.prompt();
    QCOMPARE(bare.status(), QStringLiteral("done"));

    // The pieces of a stack are `list <number>`; a bad number is refused.
    Mume pieces;
    pieces.request(R"({"id":"p","action":"shop.pieces","number":547})");
    QCOMPARE(pieces.sent, QStringList{"list 547"});
    pieces.flush();
    pieces.line(QStringLiteral("You can buy:"));
    pieces.observer.observeShopList(ShopList{});
    pieces.prompt();
    QCOMPARE(pieces.status(), QStringLiteral("done"));
    Mume bad;
    bad.request(R"({"id":"q","action":"shop.pieces","number":"gloves"})");
    QCOMPARE(bad.status(), QStringLiteral("refused"));
    QCOMPARE(bad.reason(), QStringLiteral("invalid arguments"));

    Mume odd;
    odd.request(R"({"id":"c","action":"shop.list"})");
    odd.flush();
    odd.line(QStringLiteral("Huh?!"));
    odd.prompt();
    QCOMPARE(odd.status(), QStringLiteral("running"));
    odd.clock += CommandList::STEP_TIMEOUT_MS;
    odd.commands->expire();
    QCOMPARE(odd.status(), QStringLiteral("failed"));
    QCOMPARE(odd.reason(), QStringLiteral("no reply"));
    QCOMPARE(odd.last()["text"].toArray().at(0).toString(), QStringLiteral("Huh?!"));
}

void TestCommandRunner::shopBuyTest()
{
    Mume mume;
    mume.request(R"({"id":"a","action":"shop.buy","number":470,"count":3})");
    QCOMPARE(mume.sent, QStringList{"buy 3 470"});
    mume.flush();
    mume.line(QStringLiteral("Angdil tells you 'May it serve you well!'"));
    mume.observer.observeShopDeal(deal(ShopDealKindEnum::BUY));
    mume.prompt();
    QCOMPARE(mume.status(), QStringLiteral("done"));

    Mume one;
    one.request(R"({"id":"b","action":"shop.buy","number":513})");
    QCOMPARE(one.sent, QStringList{"buy 513"});
    one.flush();
    one.line(QStringLiteral("There is no such thing for sale."));
    one.observer.observeShopDeal(deal(ShopDealKindEnum::MISS));
    one.prompt();
    QCOMPARE(one.status(), QStringLiteral("refused"));
    QCOMPARE(one.reason(), QStringLiteral("no such thing"));
    QCOMPARE(one.last()["step"].toInt(), 1);
    QCOMPARE(one.last()["text"].toArray().at(0).toString(),
             QStringLiteral("There is no such thing for sale."));

    // Out of range or of the wrong type: nothing is sent.
    Mume bad;
    bad.request(R"({"id":"c","action":"shop.buy","number":470,"count":21})");
    QCOMPARE(bad.status(), QStringLiteral("refused"));
    QCOMPARE(bad.reason(), QStringLiteral("invalid arguments"));
    bad.request(R"({"id":"d","action":"shop.buy","number":"470"})");
    QCOMPARE(bad.reason(), QStringLiteral("invalid arguments"));
    bad.request(R"({"id":"e","action":"shop.buy","number":4.5})");
    QCOMPARE(bad.reason(), QStringLiteral("invalid arguments"));
    bad.request(R"({"id":"f","action":"shop.buy","number":1e300})");
    QCOMPARE(bad.reason(), QStringLiteral("invalid arguments"));
    QVERIFY(bad.sent.isEmpty());
}

void TestCommandRunner::shopSellTest()
{
    Mume mume;
    mume.request(R"({"id":"s","action":"shop.sell","items":["2.sword","helm","all.metal"]})");
    QCOMPARE(mume.last()["steps"].toInt(), 3);
    // One at a time: the next only after the first is judged.
    QCOMPARE(mume.sent, QStringList{"sell 2.sword"});
    mume.flush();
    mume.line(QStringLiteral("An armourer tells you 'Here you have 38 gold for that.'"));
    mume.line(QStringLiteral("You sell a sword."));
    mume.observer.observeShopDeal(deal(ShopDealKindEnum::SELL));
    mume.prompt();
    QCOMPARE(mume.status(), QStringLiteral("running"));
    QCOMPARE(mume.last()["step"].toInt(), 2);
    QCOMPARE(mume.sent, (QStringList{"sell 2.sword", "sell helm"}));

    // A refusal on a later step stops what has not gone out.
    mume.flush();
    mume.line(QStringLiteral("A grocer tells you 'Sorry, we are closed.'"));
    mume.observer.observeShopDeal(deal(ShopDealKindEnum::CLOSED));
    mume.prompt();
    QCOMPARE(mume.status(), QStringLiteral("stopped"));
    QCOMPARE(mume.reason(), QStringLiteral("closed"));
    QCOMPARE(mume.last()["step"].toInt(), 2);
    QCOMPARE(mume.sent.size(), 2);

    // A selector that would end the line, or an empty list, is refused.
    Mume bad;
    bad.request(R"({"id":"t","action":"shop.sell","items":["sword\nquit"]})");
    QCOMPARE(bad.reason(), QStringLiteral("invalid arguments"));
    bad.request(R"({"id":"u","action":"shop.sell","items":[]})");
    QCOMPARE(bad.reason(), QStringLiteral("invalid arguments"));
    QVERIFY(bad.sent.isEmpty());
}

void TestCommandRunner::shopValueMendResizeTest()
{
    // value: one Shop.Deal with the request's id and item, before the operation is done; the
    // price and the mending quote apart (Indemma FIX.351).
    Mume mume;
    mume.request(R"({"id":"v","action":"shop.value","item":"2.jerkin"})");
    QCOMPARE(mume.sent, QStringList{"value 2.jerkin"});
    mume.flush();
    mume.line(
        QStringLiteral("An armourer tells you 'Well ... I wouldn't give more than one silver and"));
    mume.line(QStringLiteral("thirty-six copper for that.'"));
    mume.line(QStringLiteral("An armourer tells you 'Mending will cost you two copper'"));
    mume.prompt();
    QCOMPARE(mume.status(), QStringLiteral("done"));
    QCOMPARE(mume.last()["text"].toArray().size(), 3);
    QVERIFY(mume.names.size() >= 2);
    const QJsonObject reply = mume.ops[mume.ops.size() - 2];
    QCOMPARE(mume.names[mume.names.size() - 2], QStringLiteral("MMapper.Shop.Deal"));
    QCOMPARE(reply["kind"].toString(), QStringLiteral("value"));
    QCOMPARE(reply["request"].toString(), QStringLiteral("v"));
    QCOMPARE(reply["item"].toString(), QStringLiteral("2.jerkin"));
    QCOMPARE(reply["amountCopper"].toInt(), 136);
    QCOMPARE(reply["mendCopper"].toInt(), 2);

    // mend and resize send their verb with the item; a closed shop refuses.
    Mume mend;
    mend.request(R"({"id":"m","action":"shop.mend","item":"shield"})");
    QCOMPARE(mend.sent, QStringList{"mend shield"});
    mend.flush();
    mend.line(QStringLiteral("An armourer tells you 'Sorry, we are closed.'"));
    mend.observer.observeShopDeal(deal(ShopDealKindEnum::CLOSED));
    mend.prompt();
    QCOMPARE(mend.status(), QStringLiteral("refused"));
    QCOMPARE(mend.reason(), QStringLiteral("closed"));

    Mume resize;
    resize.request(R"({"id":"r","action":"shop.resize","item":"helm"})");
    QCOMPARE(resize.sent, QStringList{"resize helm"});
    resize.flush();
    resize.line(QStringLiteral("You don't have that."));
    resize.prompt();
    QCOMPARE(resize.status(), QStringLiteral("running"));
    resize.line(QStringLiteral("An armourer tells you 'That will be two silver, please.'"));
    resize.prompt();
    QCOMPARE(resize.status(), QStringLiteral("done"));
    QCOMPARE(resize.names[resize.names.size() - 2], QStringLiteral("MMapper.Shop.Deal"));
    QCOMPARE(resize.ops[resize.ops.size() - 2]["kind"].toString(), QStringLiteral("resize"));

    // An item that would end the line is refused.
    Mume bad;
    bad.request(R"({"id":"x","action":"shop.mend","item":"sword\nquit"})");
    QCOMPARE(bad.reason(), QStringLiteral("invalid arguments"));
    QVERIFY(bad.sent.isEmpty());
}

void TestCommandRunner::guildListTest()
{
    Mume mume;
    mume.request(R"({"id":"g","action":"guild.list"})");
    QCOMPARE(mume.sent, QStringList{"prac"});
    mume.flush();
    mume.line(QStringLiteral("You have eleven practice sessions left."));
    GuildTeacher teacher;
    teacher.sessionsLeft = 11;
    mume.observer.observeGuildTeacher(teacher);
    mume.prompt();
    QCOMPARE(mume.status(), QStringLiteral("done"));

    // Away from a teacher, `prac` lists the character's own skills: an answer as well.
    mume.request(R"({"id":"h","action":"guild.list"})");
    mume.flush();
    mume.line(QStringLiteral("You know the following skills:"));
    mume.observer.observeCharSkills(CharSkills{});
    mume.prompt();
    QCOMPARE(mume.status(), QStringLiteral("done"));
}

void TestCommandRunner::practiseTimesTest()
{
    Mume mume;
    mume.request(R"({"id":"p","action":"guild.practise","name":"block door","times":3})");
    QCOMPARE(mume.last()["steps"].toInt(), 3);
    for (int i = 0; i < 3; ++i) {
        QCOMPARE(mume.sent.size(), i + 1);
        QCOMPARE(mume.sent.back(), QStringLiteral("prac block door"));
        mume.flush();
        mume.line(QStringLiteral("You took some sessions in this skill."));
        mume.observer.observeGuildPractised(practised(4 + i, 11));
        mume.prompt();
    }
    QCOMPARE(mume.status(), QStringLiteral("done"));
    QCOMPARE(mume.reason(), QString{});
    QCOMPARE(mume.last()["step"].toInt(), 3);
    QCOMPARE(mume.sent.size(), 3);

    // It stops at the teacher's most, before `times`.
    Mume most;
    most.request(R"({"id":"q","action":"guild.practise","name":"portal","times":5})");
    most.flush();
    most.line(QStringLiteral("You took 10 out of 11 sessions in this skill."));
    most.observer.observeGuildPractised(practised(10, 11));
    most.prompt();
    QCOMPARE(most.status(), QStringLiteral("running"));
    most.flush();
    most.line(QStringLiteral("You took 11 out of 11 sessions in this skill."));
    most.observer.observeGuildPractised(practised(11, 11));
    most.prompt();
    QCOMPARE(most.status(), QStringLiteral("done"));
    QCOMPARE(most.reason(), QStringLiteral("limit reached"));
    QCOMPARE(most.sent.size(), 2);
}

void TestCommandRunner::practiseLimitTest()
{
    // "limit": as far as the teacher goes, with no count known ahead.
    Mume mume;
    mume.request(R"({"id":"p","action":"guild.practise","name":"portal","times":"limit"})");
    QCOMPARE(mume.last()["steps"].toInt(), 0);
    int64_t used = 8;
    while (mume.trade->busy()) {
        mume.flush();
        mume.line(QStringLiteral("You took sessions in this skill."));
        mume.observer.observeGuildPractised(practised(++used, 11));
        mume.prompt();
        QVERIFY(mume.sent.size() <= 3);
    }
    QCOMPARE(mume.status(), QStringLiteral("done"));
    QCOMPARE(mume.reason(), QStringLiteral("limit reached"));
    QCOMPARE(mume.sent.size(), 3);

    // With the sessions left known from the teacher's table, it stops when they are used up.
    Mume sessions;
    GuildTeacher teacher;
    teacher.sessionsLeft = 2;
    sessions.observer.observeGuildTeacher(teacher);
    sessions.request(R"({"id":"s","action":"guild.practise","name":"portal","times":"limit"})");
    for (int i = 0; i < 2; ++i) {
        sessions.flush();
        sessions.line(QStringLiteral("You took sessions in this skill."));
        sessions.observer.observeGuildPractised(practised(1 + i, 22));
        sessions.prompt();
    }
    QCOMPARE(sessions.status(), QStringLiteral("done"));
    QCOMPARE(sessions.reason(), QStringLiteral("limit reached"));
    QCOMPARE(sessions.sent.size(), 2);

    Mume other;
    teacher.sessionsLeft = 1;
    other.observer.observeGuildTeacher(teacher);
    other.observer.observeGameState(GameStateEnum::RENTED);
    other.observer.observeGameState(GameStateEnum::PLAYING);
    other.request(R"({"id":"o","action":"guild.practise","name":"portal","times":"limit"})");
    other.flush();
    other.line(QStringLiteral("You took sessions in this skill."));
    other.observer.observeGuildPractised(practised(1, 22));
    other.prompt();
    QCOMPARE(other.sent.size(), 2);

    // A refusal after the first step is the limit too.
    Mume refused;
    refused.request(R"({"id":"r","action":"guild.practise","name":"portal","times":"limit"})");
    refused.flush();
    refused.line(QStringLiteral("You took 3 out of 22 sessions in this skill."));
    refused.observer.observeGuildPractised(practised(3, 22));
    refused.prompt();
    refused.flush();
    refused.line(QStringLiteral("You cannot practise any more."));
    GuildPractised no;
    no.refused = QStringLiteral("You cannot practise any more.");
    refused.observer.observeGuildPractised(no);
    refused.prompt();
    QCOMPARE(refused.status(), QStringLiteral("done"));
    QCOMPARE(refused.reason(), QStringLiteral("limit reached"));
}

void TestCommandRunner::practiseRefusalTest()
{
    Mume mume;
    mume.request(R"({"id":"p","action":"guild.practise","name":"portal","times":4})");
    mume.flush();
    mume.line(QStringLiteral("You have to stand in order to practice anything."));
    GuildPractised no;
    no.refused = QStringLiteral("You have to stand in order to practice anything.");
    mume.observer.observeGuildPractised(no);
    mume.prompt();
    QCOMPARE(mume.status(), QStringLiteral("refused"));
    QCOMPARE(mume.reason(), QStringLiteral("refused"));
    QCOMPARE(mume.last()["text"].toArray().at(0).toString(), no.refused);
    QCOMPARE(mume.sent.size(), 1);

    // After a first success, a refusal with a count asked for stops the rest.
    Mume later;
    later.request(R"({"id":"q","action":"guild.practise","name":"portal","times":4})");
    later.flush();
    later.line(QStringLiteral("You took 3 out of 22 sessions in this skill."));
    later.observer.observeGuildPractised(practised(3, 22));
    later.prompt();
    later.flush();
    later.line(no.refused);
    later.observer.observeGuildPractised(no);
    later.prompt();
    QCOMPARE(later.status(), QStringLiteral("stopped"));
    QCOMPARE(later.reason(), QStringLiteral("refused"));
    QCOMPARE(later.sent.size(), 2);

    Mume bad;
    bad.request(R"({"id":"r","action":"guild.practise","name":"portal","times":0})");
    QCOMPARE(bad.reason(), QStringLiteral("invalid arguments"));
    bad.request(R"({"id":"s","action":"guild.practise","times":2})");
    QCOMPARE(bad.reason(), QStringLiteral("invalid arguments"));
}

void TestCommandRunner::dialogReplyParsingTest()
{
    // Drive the real readers and operation runner together, as the XML parser does.
    for (const char *const request :
         {R"({"id":"list","action":"guild.list"})",
          R"({"id":"practice","action":"guild.practise","name":"dodge","times":4})"}) {
        Mume mume;
        TradeReaders readers{mume.observer};
        mume.request(request);
        mume.flush();
        QVERIFY(readers.receiveCommand(mume.sent.back()));
        const QString reply = QStringLiteral("You do not seem to be able to practice now.");
        mume.line(reply);
        std::ignore = readers.beginChunk(false, false, reply);
        readers.receiveLine(reply);
        readers.endChunk();
        std::ignore = readers.beginChunk(true, false, QStringLiteral("> "));
        readers.receivePrompt();
        readers.endChunk();
        QCOMPARE(mume.status(), QStringLiteral("refused"));
        QCOMPARE(mume.last()["text"].toArray().at(0).toString(), reply);
        QCOMPARE(mume.sent.size(), 1);
    }

    Mume trophies;
    TradeReaders readers{trophies.observer};
    trophies.request(R"({"id":"trophy","action":"char.trophies"})");
    trophies.flush();
    QVERIFY(readers.receiveCommand(trophies.sent.back()));
    for (const char *const line :
         {"Alas, you cannot go that way...",
          "|   1,  1%,  a tiny spider             |   1,  1%,  a brown fox               |",
          "|   2,  3%,  a fallow deer             |   5,  5%,  a rooster"}) {
        const QString text = QString::fromUtf8(line);
        trophies.line(text);
        std::ignore = readers.beginChunk(false, false, text);
        readers.receiveLine(text);
        readers.endChunk();
    }
    std::ignore = readers.beginChunk(true, false, QStringLiteral("> "));
    readers.receivePrompt();
    readers.endChunk();
    QCOMPARE(trophies.status(), QStringLiteral("done"));
}

void TestCommandRunner::innOfferAndRentTest()
{
    Mume mume;
    mume.request(R"({"id":"o","action":"inn.offer"})");
    QCOMPARE(mume.sent, QStringList{"offer"});
    mume.flush();
    mume.line(QStringLiteral("Erienal tells you 'It will cost you 12 gold coins per day.'"));
    mume.observer.observeInnOffer(InnOffer{});
    mume.prompt();
    QCOMPARE(mume.status(), QStringLiteral("done"));

    // Renting is done when the character leaves the game.
    mume.request(R"({"id":"r","action":"inn.rent"})");
    QCOMPARE(mume.sent.back(), QStringLiteral("rent"));
    mume.flush();
    mume.line(
        QStringLiteral("Erienal stores your stuff in the safe, and helps you into your chamber."));
    mume.observer.observeGameState(GameStateEnum::RENTED);
    QCOMPARE(mume.status(), QStringLiteral("done"));
    QCOMPARE(mume.last()["action"].toString(), QStringLiteral("inn.rent"));

    Mume no;
    no.request(R"({"id":"s","action":"inn.rent"})");
    no.flush();
    no.line(QStringLiteral("You can't rent here."));
    no.prompt();
    QCOMPARE(no.status(), QStringLiteral("running"));
    no.clock += CommandList::STEP_TIMEOUT_MS;
    no.commands->expire();
    QCOMPARE(no.status(), QStringLiteral("stopped"));
    QCOMPARE(no.reason(), QStringLiteral("no clear answer"));
}

void TestCommandRunner::innRetireTest()
{
    Mume mume;
    mume.request(R"({"id":"x","action":"inn.retire"})");
    QCOMPARE(mume.last()["steps"].toInt(), 2);
    QCOMPARE(mume.sent, QStringList{"rent retire"});
    mume.flush();
    mume.line(QStringLiteral("If you really want to retire, please repeat that request."));
    InnOffer repeat;
    repeat.retireAsksRepeat = true;
    mume.observer.observeInnOffer(repeat);
    // The repeat goes only once the prompt has closed MUME's request for it.
    QCOMPARE(mume.sent.size(), 1);
    mume.prompt();
    QCOMPARE(mume.status(), QStringLiteral("running"));
    QCOMPARE(mume.last()["step"].toInt(), 2);
    QCOMPARE(mume.sent, (QStringList{"rent retire", "rent retire"}));
    mume.flush();
    mume.line(
        QStringLiteral("Erienal stores your stuff in the safe, and helps you into your chamber."));
    mume.observer.observeGameState(GameStateEnum::RENTED);
    QCOMPARE(mume.status(), QStringLiteral("done"));
    QCOMPARE(mume.last()["step"].toInt(), 2);

    // Without MUME's request to repeat, the second is never sent.
    Mume other;
    other.request(R"({"id":"y","action":"inn.retire"})");
    other.flush();
    other.line(QStringLiteral("You can't retire here."));
    other.prompt();
    other.clock += CommandList::STEP_TIMEOUT_MS;
    other.commands->expire();
    QCOMPARE(other.status(), QStringLiteral("stopped"));
    QCOMPARE(other.sent.size(), 1);

    // Leaving the game on the first step is not what was asked: it stops.
    Mume early;
    early.request(R"({"id":"z","action":"inn.retire"})");
    early.flush();
    early.observer.observeGameState(GameStateEnum::RENTED);
    QCOMPARE(early.status(), QStringLiteral("stopped"));
    QCOMPARE(early.reason(), QStringLiteral("left the game"));
}

void TestCommandRunner::trophiesPagerTest()
{
    Mume mume;
    mume.request(R"({"id":"t","action":"char.trophies"})");
    QCOMPARE(mume.sent, QStringList{"trop"});
    mume.flush();
    for (int i = 0; i < 10; ++i) {
        mume.line(QStringLiteral("   1,  1%,  goblin %1  |").arg(i));
    }
    mume.pager(30);
    // Answered with Return, once.
    QCOMPARE(mume.sent, (QStringList{"trop", ""}));
    QVERIFY(mume.commands->pagerOpen());
    mume.flush();
    QVERIFY(!mume.commands->pagerOpen());

    // Something happens meanwhile, and MUME shows the same pager again: not a new page.
    mume.line(QStringLiteral("Gandalf arrives from the north."));
    mume.pager(30);
    QCOMPARE(mume.sent.size(), 2);

    // The next page.
    for (int i = 0; i < 10; ++i) {
        mume.line(QStringLiteral("   2,  5%,  orc %1  |").arg(i));
    }
    mume.pager(60);
    QCOMPARE(mume.sent, (QStringList{"trop", "", ""}));
    mume.flush();
    mume.line(QStringLiteral("Total kills: 63 (53 distinct)."));
    mume.observer.observeCharTrophies(CharTrophies{});
    mume.prompt();
    QCOMPARE(mume.status(), QStringLiteral("done"));
    QVERIFY(!mume.commands->pagerOpen());

    // A pager in the player's own reply is the player's: not answered.
    mume.player(QStringLiteral("help"));
    mume.flush();
    mume.pager(20);
    QCOMPARE(mume.sent.size(), 4);
}

void TestCommandRunner::quietReplyMessageTest()
{
    QuietReplyState state;
    state.id = QStringLiteral("k1");
    state.text = QStringLiteral("prac");
    state.status = TradeStatusEnum::DONE;
    state.lines << QStringLiteral("You have 0 practice sessions left.") << QStringLiteral("Skill");
    state.paged = true;
    state.complete = true;
    const GmcpMessage msg = makeQuietReply(state);
    QCOMPARE(msg.getName().toQString(), QStringLiteral("MMapper.Input.Reply"));
    QVERIFY(msg.isMMapperInputReply());
    QCOMPARE(msg.toRawBytes(),
             QByteArray(R"(MMapper.Input.Reply {"complete":true,"id":"k1","lines":)"
                        R"(["You have 0 practice sessions left.","Skill"],"paged":true,)"
                        R"("reason":"","status":"done","text":"prac"})"));
}

void TestCommandRunner::quietHiddenTest()
{
    // One MMapper.Terminal.Hidden for a quiet command whose reply was kept from the terminal:
    // which command, whose request, how many lines. The lines are in the reply, not here too.
    QuietReplyState state;
    state.id = QStringLiteral("k1");
    state.text = QStringLiteral("prac");
    state.lines << QStringLiteral("You have 0 practice sessions left.") << QStringLiteral("Skill");
    const GmcpMessage msg = makeQuietHidden(state);
    QVERIFY(msg.isMMapperTerminalHidden());
    QCOMPARE(msg.toRawBytes(),
             QByteArray(R"(MMapper.Terminal.Hidden {"command":"prac","count":2,"id":"k1",)"
                        R"("kind":"quiet.command"})"));

    Mume mume;
    mume.requestQuiet(R"({"id":"k","text":"prac"})");
    mume.flush();
    mume.quietLine(QStringLiteral("You have 0 practice sessions left."));
    mume.quietLine(QStringLiteral("Skill / Spell        Knowledge  Difficulty  Class"));
    mume.quietPrompt();
    QCOMPARE(mume.names,
             (std::vector<QString>{QStringLiteral("MMapper.Terminal.Hidden"),
                                   QStringLiteral("MMapper.Input.Reply")}));
    QCOMPARE(mume.ops.front()["kind"].toString(), QStringLiteral("quiet.command"));
    QCOMPARE(mume.ops.front()["id"].toString(), QStringLiteral("k"));
    QCOMPARE(mume.ops.front()["command"].toString(), QStringLiteral("prac"));
    QCOMPARE(mume.ops.front()["count"].toInt(), 2);
    QVERIFY(!mume.ops.front().contains("lines"));
    QVERIFY(!mume.ops.front().contains("text"));

    // Stopped with a part of the reply hidden: said as well.
    Mume held;
    held.requestQuiet(R"({"id":"l","text":"prac"})");
    held.flush();
    held.quietLine(QStringLiteral("You have 0 practice sessions left."));
    held.quietPager(40);
    held.player(QStringLiteral("flee"));
    QCOMPARE(held.status(), QStringLiteral("stopped"));
    QCOMPARE(held.names.front(), QStringLiteral("MMapper.Terminal.Hidden"));
    QCOMPARE(held.ops.front()["count"].toInt(), 1);

    // Nothing was hidden: nothing is said. A timeout with no line, and a refusal.
    Mume late;
    late.requestQuiet(R"({"id":"m","text":"prac"})");
    late.flush();
    late.clock += CommandList::STEP_TIMEOUT_MS;
    late.commands->expire();
    QCOMPARE(late.names, std::vector<QString>{QStringLiteral("MMapper.Input.Reply")});
    Mume refused;
    refused.requestQuiet(R"({"id":"n","text":""})");
    QCOMPARE(refused.names, std::vector<QString>{QStringLiteral("MMapper.Input.Reply")});
}

void TestCommandRunner::quietCommandTest()
{
    // The quiet command: MMapper sends the frontend's line itself and tells the parser once
    // it has reached MUME; the reply is what the parser reports of it.
    Mume mume;
    mume.requestQuiet(R"({"id":"k","text":"prac"})");
    QCOMPARE(mume.sent, QStringList{"prac"});
    // Nothing is published until it is over.
    QVERIFY(mume.ops.empty());
    QVERIFY(mume.trade->busy());
    QVERIFY(mume.quiet.isEmpty());
    mume.flush();
    QCOMPARE(mume.quiet, QStringList{"begin"});

    // A prompt, and lines the terminal was shown, are other traffic to it: it waits.
    mume.line(QStringLiteral("Gandalf tells you 'hi'"));
    mume.prompt();
    QVERIFY(mume.ops.empty());

    mume.quietLine(QStringLiteral(""));
    mume.quietLine(QStringLiteral("You have 0 practice sessions left."));
    mume.quietLine(QStringLiteral("Skill / Spell        Knowledge  Difficulty  Class"));
    mume.quietLine(QStringLiteral("Bandage              Average    Easy        None"));
    mume.quietLine(QStringLiteral(""));
    mume.quietPrompt();
    // What was hidden is said first, then the reply.
    QCOMPARE(mume.ops.size(), size_t{2});
    QCOMPARE(mume.names.front(), QStringLiteral("MMapper.Terminal.Hidden"));
    QCOMPARE(mume.names.back(), QStringLiteral("MMapper.Input.Reply"));
    QCOMPARE(mume.last()["id"].toString(), QStringLiteral("k"));
    QCOMPARE(mume.last()["text"].toString(), QStringLiteral("prac"));
    QCOMPARE(mume.status(), QStringLiteral("done"));
    QCOMPARE(mume.reason(), QString{});
    QVERIFY(!mume.last()["paged"].toBool());
    QVERIFY(mume.last()["complete"].toBool());
    // The blank lines around the reply are spacing, and left out; those inside it are kept.
    const QJsonArray lines = mume.last()["lines"].toArray();
    QCOMPARE(lines.size(), 3);
    QCOMPARE(lines.at(0).toString(), QStringLiteral("You have 0 practice sessions left."));
    QCOMPARE(lines.at(2).toString(),
             QStringLiteral("Bandage              Average    Easy        None"));
    QCOMPARE(mume.quiet, (QStringList{"begin", "end"}));
    QVERIFY(!mume.trade->busy());
    QCOMPARE(mume.sent, QStringList{"prac"});

    // Any line: the runner knows nothing of the command. Here `stat`, right after.
    mume.clock += CommandList::STEP_TIMEOUT_MS;
    mume.requestQuiet(R"({"id":"l","text":"stat"})");
    QCOMPARE(mume.sent.back(), QStringLiteral("stat"));
    mume.flush();
    mume.quietLine(
        QStringLiteral("OB: 131%, DB: 24%, PB: 0%, Armour: 0%. Wimpy: 111. Mood: wimpy."));
    mume.quietLine(QStringLiteral("Needed: 1,108,995 xp, 0 tp. Gold: 0. Alert: normal."));
    mume.quietPrompt();
    QCOMPARE(mume.status(), QStringLiteral("done"));
    QCOMPARE(mume.last()["text"].toString(), QStringLiteral("stat"));
    QCOMPARE(mume.last()["lines"].toArray().size(), 2);

    // A trade operation's id is its own: Trade.Cancel does not reach a quiet command.
    mume.clock += CommandList::STEP_TIMEOUT_MS;
    mume.requestQuiet(R"({"id":"m","text":"info"})");
    mume.trade->cancel(QStringLiteral("m"));
    QVERIFY(mume.trade->busy());
}

void TestCommandRunner::quietAllowedTest()
{
    // A command the player never sees may only read. Each of these is sent.
    for (const char *const line : {"prac",
                                   "practice",
                                   "sc",
                                   "score",
                                   "inf",
                                   "info",
                                   "info MMXP %l %x %X %t %T",
                                   "stat",
                                   "eq",
                                   "equipment",
                                   "i",
                                   "inv",
                                   "inventory",
                                   "time",
                                   "who",
                                   "trop",
                                   "trophy",
                                   "exits",
                                   "exa sword",
                                   "examine sword",
                                   "l",
                                   "look",
                                   "look in pack",
                                   "list",
                                   "list helm",
                                   "PRAC",
                                   "  Look north  "}) {
        Mume mume;
        mume.trade->requestQuiet(QJsonObject{{"id", "k"}, {"text", QString::fromUtf8(line)}},
                                 Mume::context());
        QVERIFY2(mume.ops.empty(), line);
        // As it was asked, without the space around it.
        QCOMPARE(mume.sent, QStringList{QString::fromUtf8(line).trimmed()});
        QVERIFY2(mume.trade->busy(), line);
    }

    // Anything else is refused whole, as `not allowed`, and nothing of it goes to MUME: not
    // an action, not a second command joined to an allowed one, not an empty line.
    for (const char *const line : {"drop all",
                                   "say x",
                                   "kill orc",
                                   "north",
                                   "cast 'armour'",
                                   "rent",
                                   "buy bread",
                                   "prac bash",
                                   "prac; drop all",
                                   "prac\ndrop all",
                                   "look\r\nflee",
                                   "",
                                   "   ",
                                   " drop all",
                                   "_help",
                                   "practise"}) {
        Mume mume;
        mume.trade->requestQuiet(QJsonObject{{"id", "k"}, {"text", QString::fromUtf8(line)}},
                                 Mume::context());
        QCOMPARE(mume.ops.size(), size_t{1});
        QCOMPARE(mume.names.back(), QStringLiteral("MMapper.Input.Reply"));
        QCOMPARE(mume.status(), QStringLiteral("refused"));
        QCOMPARE(mume.reason(), QStringLiteral("not allowed"));
        QCOMPARE(mume.last()["text"].toString(), QString::fromUtf8(line).trimmed());
        QVERIFY2(mume.sent.isEmpty(), line);
        QVERIFY2(mume.pending.isEmpty(), line);
        QVERIFY2(!mume.trade->busy(), line);
        QVERIFY2(mume.quiet.isEmpty(), line);
        // Nor later: there is nothing waiting to be sent when MUME is idle.
        mume.clock += CommandList::STEP_TIMEOUT_MS;
        mume.commands->expire();
        mume.prompt();
        QVERIFY2(mume.sent.isEmpty(), line);
    }
}

void TestCommandRunner::quietIdleTest()
{
    Mume mume;
    mume.player(QStringLiteral("look"));
    mume.flush();
    mume.requestQuiet(R"({"id":"k","text":"prac"})");
    QCOMPARE(mume.sent, QStringList{"look"});
    QVERIFY(!mume.trade->busy());
    QVERIFY(mume.ops.empty());
    QCOMPARE(stateOf(mume, "k"), QStringLiteral("waiting: earlier command"));
    mume.line(QStringLiteral("A dark cave"));
    mume.prompt();
    QCOMPARE(mume.sent, QStringList{"look"});
    QCOMPARE(stateOf(mume, "k"), QStringLiteral("waiting: not quiet"));
    mume.clock += CommandList::SETTLE_MS - 1;
    mume.commands->expire();
    QCOMPARE(mume.sent, QStringList{"look"});
    mume.clock += 1;
    mume.commands->expire();
    QCOMPARE(mume.sent, (QStringList{"look", "prac"}));
    QVERIFY(mume.trade->busy());

    Mume two;
    two.player(QStringLiteral("north"));
    two.player(QStringLiteral("look"));
    two.flush();
    two.line(QStringLiteral("A dark cave"));
    two.prompt();
    two.clock += CommandList::SETTLE_MS;
    two.requestQuiet(R"({"id":"l","text":"prac"})");
    QCOMPARE(two.sent.size(), 2);
    QCOMPARE(stateOf(two, "l"), QStringLiteral("waiting: earlier command"));
    two.line(QStringLiteral("A dark cave"));
    two.prompt();
    two.clock += CommandList::SETTLE_MS;
    two.commands->expire();
    QCOMPARE(two.sent.back(), QStringLiteral("prac"));

    Mume fight;
    fight.player(QStringLiteral("look"));
    fight.flush();
    for (int i = 0; i < 9; ++i) {
        fight.clock += 1000;
        fight.line(QStringLiteral("You hit a wolf."));
    }
    fight.requestQuiet(R"({"id":"m","text":"prac"})");
    QCOMPARE(fight.sent, QStringList{"look"});
    QVERIFY(fight.ops.empty());
    QCOMPARE(stateOf(fight, "m"), QStringLiteral("waiting: earlier command"));
    fight.clock += CommandList::STEP_TIMEOUT_MS;
    fight.commands->expire();
    QCOMPARE(fight.sent, (QStringList{"look", "prac"}));

    Mume silent;
    silent.player(QStringLiteral("look"));
    silent.flush();
    silent.clock += CommandList::STEP_TIMEOUT_MS - 1;
    silent.requestQuiet(R"({"id":"n","text":"prac"})");
    QCOMPARE(silent.sent, QStringList{"look"});
    QCOMPARE(stateOf(silent, "n"), QStringLiteral("waiting: earlier command"));
    silent.clock += 1;
    silent.commands->expire();
    QCOMPARE(silent.sent, (QStringList{"look", "prac"}));
}

void TestCommandRunner::quietPagerTest()
{
    // The pager the parser hid is the runner's: answered with Return, page by page.
    Mume mume;
    mume.requestQuiet(R"({"id":"k","text":"prac"})");
    mume.flush();
    for (int i = 0; i < 10; ++i) {
        mume.quietLine(QStringLiteral("Skill %1   Good   Easy   None").arg(i));
    }
    mume.quietPager(40);
    QCOMPARE(mume.sent, (QStringList{"prac", ""}));
    QVERIFY(mume.commands->pagerOpen());
    mume.flush();
    // The same pager again after other output is not a new page.
    mume.line(QStringLiteral("Gandalf arrives from the north."));
    mume.quietPager(40);
    QCOMPARE(mume.sent.size(), 2);
    for (int i = 0; i < 10; ++i) {
        mume.quietLine(QStringLiteral("Spell %1   Good   Easy   Cleric").arg(i));
    }
    mume.quietPager(80);
    QCOMPARE(mume.sent, (QStringList{"prac", "", ""}));
    mume.flush();
    mume.quietLine(QStringLiteral("Wilderness   Good   Easy   None"));
    mume.quietPrompt();
    QCOMPARE(mume.status(), QStringLiteral("done"));
    QVERIFY(mume.last()["paged"].toBool());
    QVERIFY(mume.last()["complete"].toBool());
    QCOMPARE(mume.last()["lines"].toArray().size(), 21);
    QCOMPARE(mume.sent.size(), 3);

    // Each page has its own four seconds.
    Mume slow;
    slow.requestQuiet(R"({"id":"l","text":"prac"})");
    slow.flush();
    slow.clock += CommandList::STEP_TIMEOUT_MS - 1;
    slow.quietLine(QStringLiteral("Skill   Good   Easy   None"));
    slow.quietPager(40);
    slow.flush();
    slow.clock += CommandList::STEP_TIMEOUT_MS - 1;
    slow.commands->expire();
    QVERIFY(slow.trade->busy());

    // A pager the terminal was shown is in a reply of the player's, whatever the runner waits
    // for: not answered.
    Mume other;
    other.requestQuiet(R"({"id":"m","text":"prac"})");
    other.flush();
    other.line(QStringLiteral("   1,  1%,  goblin  |"));
    other.pager(30);
    QCOMPARE(other.sent, QStringList{"prac"});

    // More pages than a reply may have: quit, and what came is handed over.
    Mume many;
    many.requestQuiet(R"({"id":"n","text":"prac"})");
    many.flush();
    for (int i = 0; i <= CommandRunner::MAX_PAGES; ++i) {
        many.quietLine(QStringLiteral("row %1").arg(i));
        many.quietPager(i + 1);
        many.flush();
    }
    QCOMPARE(many.status(), QStringLiteral("stopped"));
    QCOMPARE(many.reason(), QStringLiteral("too many pages"));
    QCOMPARE(many.sent.back(), QStringLiteral("q"));
    QVERIFY(many.last()["paged"].toBool());
    QVERIFY(!many.last()["complete"].toBool());
    QCOMPARE(many.quiet, (QStringList{"begin", "end"}));
}

void TestCommandRunner::quietOverlapTest()
{
    // The player's own lines, and anything else going to MUME, do not stop a quiet command:
    // MUME answers in order. The parser is told, so that its window ends at the next prompt.
    Mume mume;
    mume.requestQuiet(R"({"id":"k","text":"prac"})");
    mume.flush();
    mume.player(QStringLiteral("kill wolf"));
    QCOMPARE(mume.pending, QStringList{"kill wolf"});
    mume.flush();
    QCOMPARE(mume.quiet, (QStringList{"begin", "foreign"}));
    QVERIFY(mume.trade->busy());
    mume.quietLine(QStringLiteral("You have 0 practice sessions left."));
    mume.quietPrompt();
    QCOMPARE(mume.status(), QStringLiteral("done"));
    // The player's reply follows; nothing more is said about it.
    const size_t published = mume.ops.size();
    mume.line(QStringLiteral("You hit a wolf."));
    mume.prompt();
    QCOMPARE(mume.ops.size(), published);

    // The window closed with no line of the reply (the prompt after another line went out):
    // no reply.
    Mume none;
    none.requestQuiet(R"({"id":"l","text":"prac"})");
    none.flush();
    none.observer.observeSentToMud(QStringLiteral("inventory\n"));
    none.quietPrompt();
    QCOMPARE(none.status(), QStringLiteral("failed"));
    QCOMPARE(none.reason(), QStringLiteral("no reply"));
    QVERIFY(!none.last()["complete"].toBool());

    // While the runner holds the hidden pager, the player's line would answer it: `q` first,
    // and the command stops with what had come.
    Mume held;
    held.requestQuiet(R"({"id":"m","text":"prac"})");
    held.flush();
    held.quietLine(QStringLiteral("You have 0 practice sessions left."));
    held.quietPager(40);
    held.flush();
    held.line(QStringLiteral("A black wolf arrives from the north."));
    held.quietPager(40);
    held.player(QStringLiteral("flee"));
    QCOMPARE(held.pending, (QStringList{"q", "flee"}));
    QCOMPARE(held.status(), QStringLiteral("stopped"));
    QCOMPARE(held.reason(), QStringLiteral("player input"));
    QVERIFY(held.last()["paged"].toBool());
    QVERIFY(!held.last()["complete"].toBool());
    QCOMPARE(held.last()["lines"].toArray().size(), 1);
    QCOMPARE(held.quiet, (QStringList{"begin", "end"}));

    // Another line reached MUME between the command being submitted and its reaching MUME:
    // that reply comes first, so the window is never opened, and MUME's answer is shown.
    Mume raced;
    raced.requestQuiet(R"({"id":"n","text":"prac"})");
    raced.observer.observeSentToMud(QStringLiteral("look\n"));
    raced.flush();
    QCOMPARE(raced.status(), QStringLiteral("failed"));
    QCOMPARE(raced.reason(), QStringLiteral("overlapping command"));
    QVERIFY(raced.quiet.isEmpty());

    // One thing at a time, either way round.
    Mume busy;
    busy.requestQuiet(R"({"id":"o","text":"prac"})");
    busy.request(R"({"id":"p","action":"shop.list"})");
    QCOMPARE(busy.names.back(), QStringLiteral("MMapper.Trade.Operation"));
    QCOMPARE(busy.status(), QStringLiteral("refused"));
    QCOMPARE(busy.reason(), QStringLiteral("busy"));
    busy.requestQuiet(R"({"id":"q","text":"stat"})");
    QCOMPARE(stateOf(busy, "q"), QStringLiteral("waiting: earlier command"));
    QCOMPARE(busy.sent, QStringList{"prac"});
    Mume shop;
    shop.request(R"({"id":"r","action":"shop.list"})");
    shop.requestQuiet(R"({"id":"s","text":"prac"})");
    QCOMPARE(stateOf(shop, "s"), QStringLiteral("waiting: earlier command"));
    QCOMPARE(shop.sent, QStringList{"list"});

    Mume paging;
    paging.player(QStringLiteral("trop"));
    paging.flush();
    paging.pager(20);
    paging.requestQuiet(R"({"id":"t","text":"prac"})");
    QCOMPARE(stateOf(paging, "t"), QStringLiteral("waiting: pager open"));
    QCOMPARE(paging.sent, QStringList{"trop"});
    paging.line(QStringLiteral("done"));
    paging.prompt();
    paging.clock += CommandList::SETTLE_MS;
    paging.commands->expire();
    QCOMPARE(paging.sent, (QStringList{"trop", "prac"}));
}

void TestCommandRunner::quietFailuresTest()
{
    // No reply in time: failed, and the parser is told at once that it is over.
    Mume mume;
    mume.requestQuiet(R"({"id":"k","text":"prac"})");
    mume.flush();
    mume.clock += CommandList::STEP_TIMEOUT_MS - 1;
    mume.commands->expire();
    QVERIFY(mume.ops.empty());
    mume.clock += 1;
    mume.commands->expire();
    QCOMPARE(mume.status(), QStringLiteral("failed"));
    QCOMPARE(mume.reason(), QStringLiteral("timeout"));
    QVERIFY(mume.last()["lines"].toArray().isEmpty());
    QVERIFY(!mume.last()["complete"].toBool());
    QCOMPARE(mume.quiet, (QStringList{"begin", "end"}));
    QVERIFY(!mume.trade->busy());

    // Timing out at the hidden pager quits it, and hands over what came.
    Mume paged;
    paged.requestQuiet(R"({"id":"l","text":"prac"})");
    paged.flush();
    paged.quietLine(QStringLiteral("You have 0 practice sessions left."));
    paged.quietPager(40);
    paged.flush();
    paged.quietPager(40);
    paged.clock += CommandList::STEP_TIMEOUT_MS;
    paged.commands->expire();
    QCOMPARE(paged.status(), QStringLiteral("failed"));
    QCOMPARE(paged.sent.back(), QStringLiteral("q"));
    QCOMPARE(paged.last()["lines"].toArray().at(0).toString(),
             QStringLiteral("You have 0 practice sessions left."));

    // A line that never reaches MUME (MMapper kept or rewrote it on the way): the window is
    // never opened, it times out, and what is sent afterwards is still matched.
    Mume lost;
    lost.requestQuiet(R"({"id":"m","text":"look"})");
    lost.pending.clear();
    lost.clock += CommandList::STEP_TIMEOUT_MS;
    lost.commands->expire();
    QCOMPARE(lost.reason(), QStringLiteral("timeout"));
    QVERIFY(lost.quiet.isEmpty());
    lost.requestQuiet(R"({"id":"n","text":"prac"})");
    lost.flush();
    QCOMPARE(lost.quiet, QStringList{"begin"});

    // What is no line at all, or cannot go now.
    Mume bad;
    bad.requestQuiet(R"({"id":"a","text":"info )" + std::string(100, 'x') + R"("})");
    QCOMPARE(bad.status(), QStringLiteral("refused"));
    QCOMPARE(bad.reason(), QStringLiteral("invalid arguments"));
    bad.requestQuiet(R"({"id":"c"})");
    QCOMPARE(bad.reason(), QStringLiteral("invalid arguments"));
    bad.requestQuiet(R"({"id":"d","text":7})");
    QCOMPARE(bad.reason(), QStringLiteral("invalid arguments"));
    QVERIFY(bad.sent.isEmpty());
    CommandRunner::Context ctx = Mume::context();
    ctx.game = GameStateEnum::MENU;
    bad.trade->requestQuiet(json(R"({"id":"e","text":"prac"})"), ctx);
    QCOMPARE(bad.reason(), QStringLiteral("not in the game"));
    // A quiet read would bring a character back from the void: refused, with nothing sent.
    ctx.game = GameStateEnum::IN_VOID;
    bad.trade->requestQuiet(json(R"({"id":"v","text":"prac"})"), ctx);
    QCOMPARE(bad.reason(), QStringLiteral("in the void"));
    ctx = Mume::context();
    ctx.echo = false;
    bad.trade->requestQuiet(json(R"({"id":"f","text":"prac"})"), ctx);
    QCOMPARE(bad.reason(), QStringLiteral("echo off"));
    ctx = Mume::context();
    ctx.connected = false;
    bad.trade->requestQuiet(json(R"({"id":"g","text":"prac"})"), ctx);
    QCOMPARE(bad.reason(), QStringLiteral("not connected"));
    ctx = Mume::context();
    ctx.driving = false;
    bad.trade->requestQuiet(json(R"({"id":"h","text":"prac"})"), ctx);
    QCOMPARE(bad.reason(), QStringLiteral("observing"));
    QVERIFY(bad.sent.isEmpty());

    // The link lost, and the session released.
    Mume gone;
    gone.requestQuiet(R"({"id":"o","text":"prac"})");
    gone.flush();
    gone.observer.observeDisconnected();
    QCOMPARE(gone.status(), QStringLiteral("stopped"));
    QCOMPARE(gone.quiet, (QStringList{"begin", "end"}));
    Mume released;
    released.requestQuiet(R"({"id":"p","text":"prac"})");
    released.flush();
    released.trade->setDriving(false);
    QCOMPARE(released.reason(), QStringLiteral("session released"));
    QCOMPARE(released.quiet, (QStringList{"begin", "end"}));
}

void TestCommandRunner::markedListingTest()
{
    const char *request = R"({"id":"read","text":"inventory","auto":true,"bracket":true})";
    const auto answer = [](Whole &game, QuietTrafficEnum traffic = QuietTrafficEnum::REPLY) {
        game.flush();
        game.chunk(false,
                   game.sent.back().mid(5).replace(QStringLiteral("%l"), QStringLiteral("10"))
                       + QLatin1Char('\n'),
                   traffic);
        game.prompt();
    };
    Whole game;
    game.requestQuiet(request);
    QCOMPARE(game.sent.size(), 1);
    QVERIFY(game.sent.first().startsWith(QStringLiteral("info B")));
    answer(game);
    QCOMPARE(game.sent.size(), 2);
    QCOMPARE(game.sent.back(), QStringLiteral("inventory"));
    game.flush();
    game.other("A pony leaves.");
    game.prompt();
    QCOMPARE(game.sent.size(), 2);
    game.lines({"You are carrying:", "a lantern", ""});
    game.observer.observeItemBlock(ItemBlock{});
    game.prompt();
    QCOMPARE(game.sent.size(), 3);
    QVERIFY(game.sent.first() != game.sent.back());
    answer(game);
    QVERIFY(!game.replies.empty());
    QCOMPARE(game.status(), QStringLiteral("done"));
    QVERIFY(game.last()["processed"].toBool());
    QVERIFY(game.last()["complete"].toBool());
    QCOMPARE(game.replyLines(), (QStringList{"You are carrying:", "a lantern"}));
    QVERIFY(game.shown.contains(QStringLiteral("A pony leaves.\n")));
    QVERIFY(!game.shown.join(QString{}).contains(game.sent.first().mid(5, 17)));
    game.requestQuiet(request);
    QCOMPARE(game.reason(), QStringLiteral("marker budget"));
    QCOMPARE(game.sent.size(), 3);

    Whole shop;
    shop.trade->request(json(R"({"id":"l","action":"shop.list","bracket":true})"), Mume::context());
    QCOMPARE(shop.sent.size(), 1);
    answer(shop);
    QCOMPARE(shop.sent.back(), QStringLiteral("list"));
    shop.flush();
    shop.other("A pony leaves.");
    shop.prompt();
    QCOMPARE(shop.sent.size(), 2);
    shop.lines({"Huh?!"});
    shop.prompt();
    QCOMPARE(shop.sent.size(), 3);
    answer(shop);
    QCOMPARE(shop.status(), QStringLiteral("failed"));
    QVERIFY(shop.last()["processed"].toBool());
    QVERIFY(shop.shown.contains(QStringLiteral("A pony leaves.\n")));
    QVERIFY(shop.shown.contains(QStringLiteral("Huh?!\n")));
    for (const int index : {0, 2}) {
        QVERIFY(!shop.shown.join(QString{}).contains(shop.sent.at(index).mid(5, 17)));
    }

    Whole missing;
    missing.requestQuiet(R"({"id":"eq","text":"equipment","auto":true,"bracket":true})");
    QCOMPARE(missing.sent.size(), 1);
    answer(missing);
    QCOMPARE(missing.sent.back(), QStringLiteral("equipment"));
    missing.flush();
    missing.lines({"Unknown equipment format."});
    missing.prompt();
    QCOMPARE(missing.sent.size(), 3);
    answer(missing);
    QVERIFY(!missing.replies.empty());
    QCOMPARE(missing.status(), QStringLiteral("failed"));
    QCOMPARE(missing.reason(), QStringLiteral("unrecognised listing"));
    QVERIFY(missing.last()["processed"].toBool());
    QVERIFY(!missing.last()["complete"].toBool());
    QVERIFY(missing.shown.contains(QStringLiteral("Unknown equipment format.\n")));

    Whole delayed;
    delayed.requestQuiet(request);
    QCOMPARE(delayed.sent.size(), 1);
    delayed.clock += CommandList::STEP_TIMEOUT_MS - 1;
    answer(delayed);
    delayed.flush();
    delayed.lines({"Unknown inventory format."});
    delayed.prompt();
    QCOMPARE(delayed.sent.size(), 3);
    answer(delayed, QuietTrafficEnum::OTHER);
    ++delayed.clock;
    delayed.commands->expire();
    QVERIFY(!delayed.replies.empty());
    QVERIFY(!delayed.last()["processed"].toBool());
    QCOMPARE(delayed.reason(), QStringLiteral("timeout"));
    QCOMPARE(delayed.sent.size(), 3);
}

void TestCommandRunner::markedInfoTest()
{
    const char *request = R"({"id":"sheet","text":"info","sheet":true})";
    Whole game;
    game.requestQuiet(request);
    game.flush();
    QCOMPARE(game.sent.size(), 1);
    const QString command = game.sent.first();
    QVERIFY(command.size() <= CommandRunner::MAX_ARGUMENT_CHARS);
    const QString token = command.section(QLatin1Char(' '), 1, 1).chopped(1);
    QVERIFY(!token.isEmpty());
    QCOMPARE(command,
             QStringLiteral("info ") + token
                 + QStringLiteral(
                     "[ %c| %K| %P | %O | %D | %k | %A | %y | %z | %Z | %e | %E | %j | %J ]")
                 + token);
    const QString start = token
                          + QStringLiteral("[ GoblinTown| warlord (19)| 1,234 | -12 | 42 |");
    const QString end = QStringLiteral("45 | 66 | 22 | xxx | 200 | 0 | 0 | 91 | 105 ]") + token;
    const QString spoof = start + QLatin1Char(' ') + end + QLatin1Char('\n');
    game.chunk(false, spoof, QuietTrafficEnum::OTHER);
    game.lines({"A bell rings."});
    game.chunk(false, start.section(QStringLiteral(" ("), 0, 0) + QLatin1Char('\n'));
    game.chunk(false, start.mid(start.indexOf(QLatin1Char('('))) + QLatin1Char('\n'));
    game.chunk(false, end + QLatin1Char('\n'));
    game.other("A pony leaves.");
    game.prompt();
    QVERIFY(!game.replies.empty());
    QCOMPARE(game.status(), QStringLiteral("done"));
    QVERIFY(game.last()["complete"].toBool());
    QVERIFY(game.replyLines().isEmpty());
    QCOMPARE(game.last()["text"].toString(), QStringLiteral("info"));
    QVERIFY(!game.states.empty());
    QCOMPARE(game.states.back()["text"].toString(), QStringLiteral("info"));
    QCOMPARE(game.last()["checkpoint"].toInt(), 1);
    QCOMPARE(game.last()["wireThrough"].toInt(), 1);
    QCOMPARE(game.states.back()["wireSequence"].toInt(), 1);
    QCOMPARE(game.states.back()["state"].toString(), QStringLiteral("done"));
    QVERIFY(game.states.back()["answer"].toArray().isEmpty());
    const auto sheet = game.last()["sheet"].toObject();
    QCOMPARE(sheet["citizen"].toString(), QStringLiteral("GoblinTown"));
    QCOMPARE(sheet["warFame"].toString(), QStringLiteral("warlord (19)"));
    QCOMPARE(sheet["playedHours"].toInt(), 1234);
    QCOMPARE(sheet["ob"].toInt(), -12);
    QCOMPARE(sheet["db"].toInt(), 42);
    QCOMPARE(sheet["pb"].toInt(), 45);
    QCOMPARE(sheet["armour"].toInt(), 66);
    QCOMPARE(sheet["wimpy"].toInt(), 22);
    QVERIFY(!sheet.contains("hp"));
    QCOMPARE(sheet["maxhp"].toInt(), 200);
    QCOMPARE(sheet["mana"].toInt(-1), 0);
    QCOMPARE(sheet["maxmana"].toInt(-1), 0);
    QCOMPARE(sheet["mp"].toInt(), 91);
    QCOMPARE(sheet["maxmp"].toInt(), 105);
    QCOMPARE(game.shown,
             (QStringList{spoof, "A bell rings.\n", "A pony leaves.\n", "o W C Mana:Hot>"}));

    Whole miss;
    miss.requestQuiet(request);
    miss.flush();
    QCOMPARE(miss.sent.size(), 1);
    const auto next = miss.sent.front().section(QLatin1Char(' '), 1, 1).chopped(1);
    QVERIFY(next != token);
    miss.chunk(false, spoof);
    QString first = start;
    first.replace(token, next);
    miss.chunk(false, first + QLatin1Char('\n'));
    miss.prompt();
    QVERIFY(!miss.replies.empty());
    QCOMPARE(miss.status(), QStringLiteral("failed"));
    QVERIFY(!miss.last().contains("sheet"));
    QVERIFY(!miss.last().contains("checkpoint"));
    QVERIFY(!miss.last().contains("wireThrough"));
    QVERIFY(miss.shown.contains(spoof));
    QVERIFY(!miss.shown.join(QString{}).contains(next));

    for (const bool overflow : {false, true}) {
        Whole mixed;
        mixed.requestQuiet(request);
        mixed.flush();
        QCOMPARE(mixed.sent.size(), 1);
        const auto fresh = mixed.sent.front().section(QLatin1Char(' '), 1, 1).chopped(1);
        const QString first = fresh + QStringLiteral("[ Bree\n");
        mixed.chunk(false, first);
        if (overflow) {
            mixed.chunk(false, QString(1025, QLatin1Char('x')) + QLatin1Char('\n'));
        }
        mixed.lines({"A bell rings."});
        QString rest = spoof;
        rest.replace(token, fresh);
        if (!overflow) {
            rest = rest.mid(rest.indexOf(QLatin1Char('|')));
        }
        mixed.chunk(false, rest);
        mixed.prompt();
        QVERIFY(!mixed.replies.empty());
        QCOMPARE(mixed.status(), QStringLiteral("failed"));
        QVERIFY(!mixed.last().contains("sheet"));
        QVERIFY(!mixed.last().contains("checkpoint"));
        QVERIFY(!mixed.last().contains("wireThrough"));
        QVERIFY(!mixed.shown.contains(first));
        QVERIFY(mixed.shown.contains(QStringLiteral("A bell rings.\n")));
        // A line that starts with the sent token is ours even when the read fails.
        QCOMPARE(mixed.shown.contains(rest), !overflow);
    }

    Mume fight;
    fight.observer.observeSentToUserGmcp(
        GmcpMessage::fromRawBytes(QByteArray{R"(Char.Vitals {"opponent":"orc"})"}));
    fight.requestQuiet(request);
    QCOMPARE(fight.sent.size(), 1);
    QVERIFY(fight.sent.front().startsWith(QStringLiteral("info I")));
    fight.requestQuiet(R"({"id":"x","text":"equipment","sheet":true})");
    QCOMPARE(fight.reason(), QStringLiteral("invalid arguments"));
    QCOMPARE(fight.sent.size(), 1);
}

void TestCommandRunner::markedUnknownWordTest()
{
    const char *request = R"({"id":"sheet","text":"info","sheet":true})";
    const QString figures = QStringLiteral("| 3 | 9 | 16 | 0 | 0 | 38 | 39 | 39 |");
    const QString last = QStringLiteral("79 | 79 | 129 | 129 ]");
    const auto read = [request](Whole &mume) {
        mume.requestQuiet(request);
        mume.flush();
        return mume.sent.back().section(QLatin1Char(' '), 1, 1).chopped(1);
    };
    const auto say = [](Whole &mume, const QString &line) {
        mume.chunk(false, line + QLatin1Char('\n'));
    };
    const auto hidden = [](const Whole &mume, const QString &token) {
        return !mume.shown.join(QString{}).contains(token)
               && !mume.shown.join(QString{}).contains(QStringLiteral("129"));
    };
    {
        Whole mume;
        const QString token = read(mume);
        say(mume, token + QStringLiteral("[ Tharbad| unknown at war") + figures);
        say(mume, last + token);
        mume.prompt();
        QCOMPARE(mume.status(), QStringLiteral("done"));
        QVERIFY(hidden(mume, token));
        const auto sheet = mume.last()["sheet"].toObject();
        QCOMPARE(sheet["citizen"].toString(), QStringLiteral("Tharbad"));
        QCOMPARE(sheet["warFame"].toString(), QStringLiteral("unknown at war"));
        QCOMPARE(sheet["maxmp"].toInt(), 129);
    }
    {
        Whole mume;
        const QString token = read(mume);
        say(mume, token + QStringLiteral("[ Tharbad| unknown at"));
        say(mume, QStringLiteral("war ") + figures);
        say(mume, last + token);
        mume.prompt();
        QCOMPARE(mume.status(), QStringLiteral("done"));
        QVERIFY(hidden(mume, token));
        QCOMPARE(mume.last()["sheet"].toObject()["warFame"].toString(),
                 QStringLiteral("unknown at war"));
    }
    {
        Whole mume;
        const QString token = read(mume);
        say(mume, token + QStringLiteral("[ Tharbad (exiled)| 7 wars!") + figures);
        say(mume, last + token);
        mume.prompt();
        QCOMPARE(mume.status(), QStringLiteral("done"));
        QVERIFY(hidden(mume, token));
        const auto sheet = mume.last()["sheet"].toObject();
        QVERIFY(!sheet.contains("citizen"));
        QVERIFY(!sheet.contains("warFame"));
        QCOMPARE(sheet["playedHours"].toInt(), 3);
        QCOMPARE(sheet["maxmp"].toInt(), 129);
    }
    {
        Whole mume;
        const QString token = read(mume);
        say(mume, token + QStringLiteral("[ Tharbad| unknown at war") + figures);
        say(mume, QStringLiteral("79 | 129 | 129 ]") + token);
        mume.prompt();
        QCOMPARE(mume.status(), QStringLiteral("failed"));
        QCOMPARE(mume.reason(), QStringLiteral("invalid marked info"));
        QVERIFY(!mume.last().contains("sheet"));
        QVERIFY(hidden(mume, token));
    }
    {
        Whole mume;
        const QString token = read(mume);
        say(mume, token + QStringLiteral("[ Tharbad| unknown at war") + figures);
        mume.other("A stranger speaks.");
        say(mume, last + token);
        mume.lines({"A bell rings."});
        mume.prompt();
        QCOMPARE(mume.status(), QStringLiteral("done"));
        QVERIFY(hidden(mume, token));
        QVERIFY(mume.shown.contains(QStringLiteral("A stranger speaks.\n")));
        QVERIFY(mume.shown.contains(QStringLiteral("A bell rings.\n")));
    }
}

void TestCommandRunner::markedLateAnswerTest()
{
    const char *request = R"({"id":"sheet","text":"info","sheet":true})";
    const QString first = QStringLiteral("[ Tharbad| known (5)| 3 | 9 | 16 | 0 | 0 |");
    const QString rest = QStringLiteral("38 | 39 | 39 | 79 | 79 | 129 | 129 ]");
    const auto read = [request](Whole &mume) {
        mume.requestQuiet(request);
        mume.flush();
        return mume.sent.back().section(QLatin1Char(' '), 1, 1).chopped(1);
    };
    const auto say = [](Whole &mume, const QString &line) {
        mume.chunk(false, line + QLatin1Char('\n'));
    };
    const auto shown = [](const Whole &mume, const QString &text) {
        return mume.shown.join(QString{}).contains(text);
    };
    const auto end = [](Whole &mume, const bool stopped) {
        if (stopped) {
            mume.observer.observeGameState(GameStateEnum::IN_VOID);
        } else {
            mume.clock += CommandList::STEP_TIMEOUT_MS;
            mume.commands->expire();
        }
    };

    for (const bool late : {false, true}) {
        Whole mume;
        const QString token = read(mume);
        if (late) {
            end(mume, false);
        }
        say(mume, token + first);
        say(mume, QStringLiteral("Bob | healthy | tired"));
        say(mume, QStringLiteral("A bell rings."));
        say(mume, rest + token);
        mume.prompt();
        QCOMPARE(mume.status(), late ? QStringLiteral("failed") : QStringLiteral("done"));
        QVERIFY(!shown(mume, token));
        QVERIFY(!shown(mume, QStringLiteral("129")));
        QVERIFY(shown(mume, QStringLiteral("Bob | healthy | tired\n")));
        QVERIFY(shown(mume, QStringLiteral("A bell rings.\n")));
    }
    for (const bool stopped : {false, true}) {
        Whole mume;
        const QString token = read(mume);
        end(mume, stopped);
        QVERIFY(!mume.replies.empty());
        QCOMPARE(mume.status(), stopped ? QStringLiteral("stopped") : QStringLiteral("failed"));
        const auto replies = mume.replies.size();
        const auto sent = mume.sent.size();

        say(mume, token + first + rest + token);
        QVERIFY(!shown(mume, token));

        say(mume, token + first);
        mume.other("A stranger speaks.");
        say(mume, rest + token);
        say(mume, QStringLiteral("A bell rings."));
        QVERIFY(!shown(mume, token));
        QVERIFY(!shown(mume, QStringLiteral("129")));
        QVERIFY(shown(mume, QStringLiteral("A stranger speaks.\n")));
        QVERIFY(shown(mume, QStringLiteral("A bell rings.\n")));

        const QString tell = QStringLiteral("Bob tells you '") + token + QStringLiteral("[ 1 ]'");
        const QString quote = QStringLiteral("Bob says '") + token + QStringLiteral("[ 2 ]'");
        const QString never = QStringLiteral("I0000000000[ 3 ]I0000000000");
        mume.other(tell.toUtf8().constData());
        say(mume, quote);
        say(mume, never);
        QVERIFY(shown(mume, tell));
        QVERIFY(shown(mume, quote));
        QVERIFY(shown(mume, never));
        mume.prompt();
        QCOMPARE(mume.replies.size(), replies);
        QCOMPARE(mume.sent.size(), sent);

        mume.clock += 60001;
        const QString old = token + QStringLiteral("[ 4 ]") + token;
        say(mume, old);
        QVERIFY(shown(mume, old));
    }
    {
        Whole mume;
        const QString token = read(mume);
        end(mume, false);
        mume.observer.observeDisconnected();
        const QString line = token + first + rest + token;
        say(mume, line);
        QVERIFY(shown(mume, line));
    }
    {
        Whole mume;
        const QString token = read(mume);
        say(mume, token + first);
        say(mume, QStringLiteral("A bell rings."));
        say(mume, token + first);
        end(mume, false);
        say(mume, rest + token);
        QVERIFY(!shown(mume, token));
        QVERIFY(shown(mume, QStringLiteral("A bell rings.\n")));
    }
    {
        Whole mume;
        const QString token = read(mume);
        const QString table = QStringLiteral("| 1 | 2 | 3 | 4 | 5 | 6 | 7 | 8 | 9 | 10 | 11 |");
        say(mume, token + first);
        say(mume, table);
        mume.prompt();
        QCOMPARE(mume.status(), QStringLiteral("failed"));
        QVERIFY(!shown(mume, token));
        QVERIFY(shown(mume, table));
    }
    {
        Whole mume;
        const QString old = read(mume);
        end(mume, false);
        mume.prompt();
        mume.clock += CommandList::QUIET_MS;
        mume.commands->expire();
        const QString token = read(mume);
        QCOMPARE(mume.sent.size(), 2);
        QVERIFY(token != old);
        say(mume, old + first + rest + old);
        say(mume, token + first + rest + token);
        mume.prompt();
        QCOMPARE(mume.status(), QStringLiteral("done"));
        QVERIFY(!shown(mume, old));
        QVERIFY(!shown(mume, token));
    }
    for (const bool stopped : {false, true}) {
        Whole mume;
        mume.requestQuiet(R"({"id":"read","text":"inventory","auto":true,"bracket":true})");
        mume.flush();
        const QString marker = mume.sent.back();
        QVERIFY(marker.startsWith(QStringLiteral("info B")));
        end(mume, stopped);
        const auto replies = mume.replies.size();
        const auto sent = mume.sent.size();
        const QString token = marker.mid(5, 17);
        say(mume, token + QStringLiteral("[10]"));
        QVERIFY(!shown(mume, token));
        mume.prompt();
        QCOMPARE(mume.replies.size(), replies);
        QCOMPARE(mume.sent.size(), sent);
    }
}

void TestCommandRunner::markedCheckpointTest()
{
    const char *request = R"({"id":"sheet","text":"info","sheet":true})";
    Mume game;
    game.player(QStringLiteral("look"));
    game.flush();
    QCOMPARE(game.states.back()["wireSequence"].toInt(), 1);
    game.requestQuiet(request);
    QCOMPARE(stateOf(game, "sheet"), QStringLiteral("waiting: earlier command"));
    QVERIFY(!game.states.back().contains("wireSequence"));
    game.player(QStringLiteral("north"));
    game.flush();
    QCOMPARE(game.states.back()["wireSequence"].toInt(), 2);
    game.clock += CommandList::STEP_TIMEOUT_MS;
    game.commands->expire();
    QCOMPARE(game.sent.size(), 2);
    game.clock += CommandList::QUIET_MS;
    game.commands->expire();
    QCOMPARE(game.sent.size(), 3);
    game.flush();
    QCOMPARE(game.states.back()["id"].toString(), QStringLiteral("sheet"));
    QCOMPARE(game.states.back()["wireSequence"].toInt(), 3);
    const QString token = game.sent.back().section(QLatin1Char(' '), 1, 1).chopped(1);
    const QString answer = token
                           + QStringLiteral(
                               "[ Bree| hero (7)| 1 | 2 | 3 | 4 | 5 | 6 | 7 | 8 | 9 | 10 | 11 | 12 ]")
                           + token;
    game.player(QStringLiteral("east"));
    game.flush();
    QCOMPARE(game.states.back()["wireSequence"].toInt(), 4);
    game.quietLine(answer);
    game.quietPrompt();
    QCOMPARE(game.status(), QStringLiteral("done"));
    QCOMPARE(game.last()["checkpoint"].toInt(), 3);
    QCOMPARE(game.last()["wireThrough"].toInt(), 4);
    QCOMPARE(game.sent.size(), 4);

    Mume gone;
    gone.requestQuiet(request);
    gone.flush();
    gone.observer.observeDisconnected();
    QVERIFY(!gone.ops.empty());
    QVERIFY(!gone.last().contains("checkpoint"));
    QVERIFY(!gone.last().contains("wireThrough"));
}

void TestCommandRunner::quietWholeTest()
{
    // The readers and the runner together, as in MMapper: a short `prac`. Nothing of it
    // reaches the terminal; MMapper.Char.Skills is published as for a typed one, before the
    // reply.
    {
        Whole mume;
        mume.prompt();
        mume.requestQuiet(R"({"id":"k","text":"prac"})");
        mume.flush();
        mume.lines({"You have 0 practice sessions left.",
                    "Skill / Spell        Knowledge  Difficulty  Class       Mana  Casting time",
                    "Bandage              Average    Easy        None       ",
                    "Cure light           Average    Easy        Cleric        13  Very short",
                    ""});
        mume.prompt();
        QCOMPARE(mume.shown, QStringList{"o W C Mana:Hot>"});
        QCOMPARE(mume.packages,
                 (QStringList{"skills:2:1", "MMapper.Terminal.Hidden", "MMapper.Input.Reply"}));
        QCOMPARE(mume.status(), QStringLiteral("done"));
        QCOMPARE(mume.replyLines().size(), qsizetype{4});
        QCOMPARE(mume.replyLines().front(), QStringLiteral("You have 0 practice sessions left."));
        QVERIFY(mume.last()["complete"].toBool());
        QCOMPARE(mume.sent, QStringList{"prac"});
        QVERIFY(!mume.readers.quietOpen());
    }

    // A table longer than the player's page: the pager is answered and never seen, and the
    // table comes whole.
    {
        Whole mume;
        mume.requestQuiet(R"({"id":"k","text":"prac"})");
        mume.flush();
        mume.lines(g_pageOne);
        mume.pager(73);
        QCOMPARE(mume.sent, (QStringList{"prac", ""}));
        mume.flush();
        mume.lines(g_pageTwo);
        mume.prompt();
        QVERIFY(mume.shown.isEmpty());
        QCOMPARE(mume.packages,
                 (QStringList{"skills:4:1", "MMapper.Terminal.Hidden", "MMapper.Input.Reply"}));
        QCOMPARE(mume.status(), QStringLiteral("done"));
        QVERIFY(mume.last()["paged"].toBool());
        QVERIFY(mume.last()["complete"].toBool());
        QCOMPARE(mume.replyLines().size(), qsizetype{6});
        // The next line the player sends is a command again, not a pager's answer.
        QVERIFY(mume.readers.receiveCommand(QStringLiteral("look")));
    }

    // A second command, `stat` (powwow/logs/stolb.balrog.txt, as in TestCharLines): hidden,
    // handed over, and MMapper.Char.Stat's reader still reads it.
    {
        Whole mume;
        mume.requestQuiet(R"({"id":"s","text":"stat"})");
        mume.flush();
        mume.lines({"OB: 131%, DB: 24%, PB: 0%, Armour: 0%. Wimpy: 111. Mood: wimpy.",
                    "Needed: 1,108,995 xp, 0 tp. Gold: 0. Alert: normal.",
                    ""});
        mume.prompt();
        QVERIFY(mume.shown.isEmpty());
        QCOMPARE(mume.packages,
                 (QStringList{"stat:131", "MMapper.Terminal.Hidden", "MMapper.Input.Reply"}));
        QCOMPARE(mume.replyLines(),
                 (QStringList{"OB: 131%, DB: 24%, PB: 0%, Armour: 0%. Wimpy: 111. Mood: wimpy.",
                              "Needed: 1,108,995 xp, 0 tp. Gold: 0. Alert: normal."}));
        QCOMPARE(mume.last()["text"].toString(), QStringLiteral("stat"));
    }

    {
        Whole mume;
        mume.requestQuiet(R"({"id":"k","text":"prac"})");
        mume.flush();
        mume.lines(g_pageOne);
        mume.pager(73);
        mume.lines({""});
        mume.other("Gandalf tells you 'are you there?'");
        mume.pager(73);
        mume.flush();
        mume.lines(g_pageTwo);
        mume.prompt();
        QCOMPARE(mume.shown,
                 (QStringList{"\n", "Gandalf tells you 'are you there?'\n", "o W C Mana:Hot>"}));
        QCOMPARE(mume.sent, (QStringList{"prac", ""}));
        QCOMPARE(mume.packages,
                 (QStringList{"skills:4:1", "MMapper.Terminal.Hidden", "MMapper.Input.Reply"}));
        QCOMPARE(mume.status(), QStringLiteral("done"));
        QVERIFY(!mume.replyLines().contains(QStringLiteral("Gandalf tells you 'are you there?'")));
    }

    // The player types right after the command went: the player's reply comes after the
    // command's prompt, and is shown whole.
    {
        Whole mume;
        mume.requestQuiet(R"({"id":"k","text":"stat"})");
        mume.flush();
        mume.player(QStringLiteral("inventory"));
        mume.flush();
        mume.lines({"OB: 131%, DB: 24%, PB: 0%, Armour: 0%. Wimpy: 111. Mood: wimpy.", ""});
        mume.prompt();
        QCOMPARE(mume.status(), QStringLiteral("done"));
        mume.lines({"You are carrying:", "a lantern", ""});
        mume.prompt();
        QCOMPARE(mume.shown,
                 (QStringList{"You are carrying:\n", "a lantern\n", "\n", "o W C Mana:Hot>"}));
    }

    // The player types while the runner holds the pager: `q`, then the player's line. The
    // window is closed at once, and the player's reply is shown.
    {
        Whole mume;
        mume.requestQuiet(R"({"id":"k","text":"prac"})");
        mume.flush();
        mume.lines(g_pageOne);
        mume.pager(73);
        mume.flush();
        mume.pager(73);
        mume.player(QStringLiteral("look"));
        QCOMPARE(mume.pending, (QStringList{"q", "look"}));
        QCOMPARE(mume.status(), QStringLiteral("stopped"));
        QVERIFY(!mume.readers.quietOpen());
        mume.flush();
        mume.prompt();
        mume.lines({"A dark cave"});
        mume.prompt();
        QCOMPARE(mume.shown, (QStringList{"o W C Mana:Hot>", "A dark cave\n", "o W C Mana:Hot>"}));
    }

    // The player's own `prac` is the player's: shown, its pager shown and left alone.
    {
        Whole mume;
        mume.player(QStringLiteral("prac"));
        mume.flush();
        mume.lines(g_pageOne);
        mume.pager(73);
        QCOMPARE(mume.shown.size(), qsizetype{5});
        QCOMPARE(mume.sent, QStringList{"prac"});
        QVERIFY(mume.readers.pagerOpen());
        mume.player(QStringLiteral(""));
        mume.flush();
        mume.lines(g_pageTwo);
        mume.prompt();
        QCOMPARE(mume.shown.size(), qsizetype{9});
        QCOMPARE(mume.packages, QStringList{"skills:4:1"});
        QVERIFY(mume.replies.empty());
    }

    // The reply never comes: after four seconds the window is closed, and whatever MUME says
    // from then on is shown, the late reply included.
    {
        Whole mume;
        mume.requestQuiet(R"({"id":"k","text":"prac"})");
        mume.flush();
        mume.clock += CommandList::STEP_TIMEOUT_MS;
        mume.commands->expire();
        QCOMPARE(mume.status(), QStringLiteral("failed"));
        QCOMPARE(mume.reason(), QStringLiteral("timeout"));
        QVERIFY(!mume.readers.quietOpen());
        mume.lines(g_pageOne);
        QCOMPARE(mume.shown.size(), qsizetype{4});
    }
}

void TestCommandRunner::quietSpamTest_data()
{
    QTest::addColumn<QStringList>("script");
    QTest::addColumn<QStringList>("shown");
    QTest::addColumn<QStringList>("answers");
    QTest::addColumn<QStringList>("packages");

    const QStringList lamp{"", "The lamp-lighter snuffs a lit street-lamp.", "", "@prompt"};
    const QStringList hungry{"", "You are hungry.", "You are thirsty.", "", "@prompt"};
    const QString oneLine = "OB: 14%, DB: 25%, PB: 12%, Armour: 9%. Wimpy: 40. Mood: normal.";
    const QString twoLine = "Needed: 2,991 xp, 9 tp. Gold: 12. Alert: normal. "
                            "Condition: hungry thirsty.";
    const QStringList stat{oneLine, twoLine, "Affected by:", "- hunger", "- thirst", "", "@prompt"};
    const QString statAnswer = QStringLiteral("stat done 5");
    const QString left = "@status -1 You have -1 practice sessions left.";
    const QString heading = "Skill             Knowledge  Difficulty  Class";
    const QString rule = QString(48, QChar{0x2500});
    const QString bandage = "Bandage           Bad        Easy        None";
    const QString climb = "Climb             Bad        Very easy   None";
    const QString slashing = "Slashing weapons  Fair       Normal      Warrior";
    const QStringList prac{left, "", heading, rule, bandage, climb, slashing, "", "@prompt"};
    const QString pracAnswer = QStringLiteral("prac done 6");

    QTest::newRow("prac alone") << (QStringList{"@ask prac"} + prac) << QStringList{}
                                << QStringList{pracAnswer} << QStringList{"skills:3:1"};
    QTest::newRow("lamp-lighter before stat") << (QStringList{"@ask stat"} + lamp + stat) << lamp
                                              << QStringList{statAnswer} << QStringList{"stat:14"};
    QTest::newRow("lamp-lighter before prac")
        << (QStringList{"@ask prac"} + lamp + prac) << lamp << QStringList{pracAnswer}
        << QStringList{"skills:3:1"};
    QTest::newRow("hungry before stat") << (QStringList{"@ask stat"} + hungry + stat) << hungry
                                        << QStringList{statAnswer} << QStringList{"stat:14"};
    QTest::newRow("hungry before examine")
        << (QStringList{"@ask examine lamp-lighter"} + hungry
            + QStringList{"The lamp-lighter looks tired.",
                          "The lamp-lighter is in an excellent condition.",
                          "",
                          "@prompt"})
        << hungry << QStringList{"examine lamp-lighter done 2"} << QStringList{};
    QTest::newRow("spinner before examine")
        << (QStringList{"@ask examine lamp-lighter", "@spinner", "@prompt"}
            + QStringList{"The lamp-lighter looks tired.", "", "@prompt"})
        << QStringList{"|", "@prompt"} << QStringList{"examine lamp-lighter done 1"}
        << QStringList{};
    QTest::newRow("a fight line inside examine")
        << QStringList{"@ask examine lamp-lighter",
                       "The lamp-lighter looks tired.",
                       "@unsure A black wolf hits your arm.",
                       "",
                       "@prompt"}
        << QStringList{"A black wolf hits your arm.", "", "@prompt"}
        << QStringList{"examine lamp-lighter done 1"} << QStringList{};
    QTest::newRow("line inside stat") << QStringList{"@ask stat",
                                                     oneLine,
                                                     twoLine,
                                                     "You are hungry.",
                                                     "Affected by:",
                                                     "- hunger",
                                                     "- thirst",
                                                     "",
                                                     "@prompt"}
                                      << QStringList{"You are hungry.", "@prompt"}
                                      << QStringList{statAnswer} << QStringList{"stat:14"};
    QTest::newRow("line inside prac")
        << QStringList{"@ask prac",
                       left,
                       "",
                       heading,
                       rule,
                       bandage,
                       "The lamp-lighter snuffs a lit street-lamp.",
                       climb,
                       slashing,
                       "",
                       "@prompt"}
        << QStringList{"The lamp-lighter snuffs a lit street-lamp.", "@prompt"}
        << QStringList{pracAnswer} << QStringList{"skills:3:1"};
    QTest::newRow("two reads with spam between")
        << (QStringList{"@ask stat"} + stat + lamp + QStringList{"@ask prac"} + hungry + prac)
        << (lamp + hungry) << QStringList{statAnswer, pracAnswer}
        << QStringList{"stat:14", "skills:3:1"};
    QTest::newRow("split by the pager")
        << (QStringList{"@ask prac", left, "", heading, rule, bandage, "@pager 73"}
            + QStringList{"@flush", climb, slashing, "", "@prompt"})
        << QStringList{} << QStringList{pracAnswer} << QStringList{"skills:3:1"};
    QTest::newRow("line at the pager")
        << (QStringList{"@ask prac", left, "", heading, rule, bandage, "@pager 73"}
            + QStringList{"", "You are hungry.", "", "@pager 73"}
            + QStringList{"@flush", climb, slashing, "", "@prompt"})
        << QStringList{"", "You are hungry.", "", "@prompt"} << QStringList{pracAnswer}
        << QStringList{"skills:3:1"};
    QTest::newRow("never comes") << (QStringList{"@ask stat"} + lamp + hungry
                                     + QStringList{"@timeout"} + lamp)
                                 << (lamp + hungry + lamp) << QStringList{"stat timeout 0"}
                                 << QStringList{};
    QTest::newRow("cut off by the timeout")
        << (QStringList{"@ask stat", oneLine, "@timeout", twoLine, "", "@prompt"})
        << QStringList{oneLine, twoLine, "", "@prompt"} << QStringList{"stat timeout 0"}
        << QStringList{"stat:14"};
    const QStringList refused{"Sorry, but you cannot do that here!", "", "@prompt"};
    QTest::newRow("not recognised")
        << (QStringList{"@ask list"} + refused + QStringList{"@timeout"}) << refused
        << QStringList{"list timeout 0"} << QStringList{};
    const QStringList carrying{"You are carrying:", "a lantern", "", "@prompt"};
    QTest::newRow("player's line while waiting")
        << (QStringList{"@ask stat", "@player inventory"} + lamp + stat + carrying)
        << (lamp + carrying) << QStringList{statAnswer} << QStringList{"stat:14"};
    QTest::newRow("player's same line while waiting")
        << (QStringList{"@ask stat", "@player stat"} + hungry + stat + stat) << (hungry + stat)
        << QStringList{statAnswer} << QStringList{"stat:14", "stat:14"};
    QTest::newRow("player's line, answer not recognised")
        << (QStringList{"@ask list", "@player list"} + refused + refused) << (refused + refused)
        << QStringList{"list no reply 0"} << QStringList{};
}

void TestCommandRunner::quietSpamTest()
{
    QFETCH(const QStringList, script);
    QFETCH(const QStringList, shown);
    QFETCH(const QStringList, answers);
    QFETCH(const QStringList, packages);

    Whole mume;
    for (const QString &step : script) {
        const QString rest = step.section(QLatin1Char(' '), 1);
        if (step.startsWith(QStringLiteral("@ask "))) {
            mume.clock += 1000;
            mume.requestQuiet(
                QStringLiteral(R"({"id":"k","text":"%1"})").arg(rest).toUtf8().constData());
            mume.flush();
        } else if (step.startsWith(QStringLiteral("@player "))) {
            mume.player(rest);
            mume.flush();
        } else if (step.startsWith(QStringLiteral("@pager "))) {
            mume.pager(rest.toInt());
        } else if (step.startsWith(QStringLiteral("@status "))) {
            mume.status(rest.section(QLatin1Char(' '), 0, 0), rest.section(QLatin1Char(' '), 1));
        } else if (step.startsWith(QStringLiteral("@unsure "))) {
            mume.chunk(false, rest + QStringLiteral("\n"), QuietTrafficEnum::UNSURE);
        } else if (step == QStringLiteral("@prompt")) {
            mume.prompt();
        } else if (step == QStringLiteral("@spinner")) {
            mume.chunk(false, QStringLiteral("|\b"), QuietTrafficEnum::REPLY, true);
        } else if (step == QStringLiteral("@flush")) {
            mume.flush();
        } else if (step == QStringLiteral("@timeout")) {
            mume.clock += CommandList::STEP_TIMEOUT_MS;
            mume.commands->expire();
        } else {
            mume.chunk(false, step + QStringLiteral("\n"));
        }
    }

    QStringList seen;
    for (const QString &text : mume.shown) {
        seen << (text == QStringLiteral("o W C Mana:Hot>") ? QStringLiteral("@prompt")
                                                           : text.chopped(1));
    }
    QCOMPARE(seen, shown);
    QStringList got;
    for (const QJsonObject &reply : mume.replies) {
        if (!reply.contains("status")) {
            continue;
        }
        const QString reason = reply["reason"].toString();
        int count = 0;
        for (const QJsonValue &value : reply["lines"].toArray()) {
            count += value.toString().trimmed().isEmpty() ? 0 : 1;
        }
        got << QStringLiteral("%1 %2 %3")
                   .arg(reply["text"].toString(),
                        reason.isEmpty() ? reply["status"].toString() : reason)
                   .arg(count);
    }
    QCOMPARE(got, answers);
    QStringList read;
    for (const QString &one : mume.packages) {
        if (!one.startsWith(QStringLiteral("MMapper."))) {
            read << one;
        }
    }
    QCOMPARE(read, packages);
}

void TestCommandRunner::tooManyPagesTest()
{
    Mume mume;
    mume.request(R"({"id":"t","action":"char.trophies"})");
    mume.flush();
    for (int page = 1; page <= CommandRunner::MAX_PAGES; ++page) {
        mume.line(QStringLiteral("row"));
        mume.pager(page * 4);
        QCOMPARE(mume.sent.size(), page + 1);
        QCOMPARE(mume.sent.back(), QString{});
        mume.flush();
    }
    mume.line(QStringLiteral("row"));
    mume.pager(90);
    QCOMPARE(mume.sent.back(), QStringLiteral("q"));
    QCOMPARE(mume.status(), QStringLiteral("stopped"));
    QCOMPARE(mume.reason(), QStringLiteral("too many pages"));
    mume.flush();
    QVERIFY(mume.ops.size() == 2);
}

void TestCommandRunner::playerPreemptionTest()
{
    Mume mume;
    mume.request(R"({"id":"t","action":"char.trophies"})");
    mume.flush();
    mume.line(QStringLiteral("row"));
    mume.pager(30);
    mume.flush();
    // The pager is showing again and the runner holds it when the player types.
    mume.line(QStringLiteral("Gandalf arrives from the north."));
    mume.pager(30);
    mume.player(QStringLiteral("north"));
    QCOMPARE(mume.pending, (QStringList{"q", "north"}));
    QCOMPARE(mume.status(), QStringLiteral("stopped"));
    QCOMPARE(mume.reason(), QStringLiteral("player input"));
    const size_t published = mume.ops.size();
    mume.flush();
    QCOMPARE(mume.ops.size(), published);
    QVERIFY(!mume.trade->busy());

    Mume plain;
    plain.request(R"({"id":"u","action":"shop.list"})");
    plain.flush();
    plain.player(QStringLiteral("look"));
    QCOMPARE(plain.pending, QStringList{"look"});
    QCOMPARE(plain.status(), QStringLiteral("running"));
    plain.player(QStringLiteral("north"));
    QCOMPARE(plain.status(), QStringLiteral("stopped"));
    QCOMPARE(plain.reason(), QStringLiteral("player input"));
}

void TestCommandRunner::foreignLineTest()
{
    Mume mume;
    mume.request(R"({"id":"s","action":"shop.sell","items":["sword","helm"]})");
    mume.flush();
    mume.observer.observeSentToMud(QStringLiteral("inventory\n"));
    QCOMPARE(mume.status(), QStringLiteral("running"));
    mume.observer.observeSentToMud(QStringLiteral("drop torch\n"));
    QCOMPARE(mume.status(), QStringLiteral("stopped"));
    QCOMPARE(mume.reason(), QStringLiteral("overlapping command"));
    QVERIFY(!mume.trade->busy());
    mume.observer.observeShopDeal(deal(ShopDealKindEnum::SELL));
    mume.prompt();
    QCOMPARE(mume.sent.size(), 1);

    // The runner's own lines, in flight while the foreign one overtakes nothing, are its own:
    // a new operation right after is not disturbed by the old line's echo.
    Mume order;
    order.request(R"({"id":"a","action":"shop.list"})");
    order.flush();
    order.line(QStringLiteral("You can buy:"));
    order.observer.observeShopList(ShopList{});
    order.prompt();
    order.request(R"({"id":"b","action":"char.trophies"})");
    QCOMPARE(order.status(), QStringLiteral("running"));
    order.flush();
    QCOMPARE(order.status(), QStringLiteral("running"));
}

void TestCommandRunner::timeoutTest()
{
    Mume mume;
    mume.request(R"({"id":"t","action":"char.trophies"})");
    mume.flush();
    mume.clock += CommandList::STEP_TIMEOUT_MS - 1;
    mume.commands->expire();
    QCOMPARE(mume.status(), QStringLiteral("running"));
    mume.clock += 2;
    mume.commands->expire();
    QCOMPARE(mume.status(), QStringLiteral("failed"));
    QCOMPARE(mume.reason(), QStringLiteral("timeout"));
    QVERIFY(!mume.trade->busy());

    // A pager answer gives the step its time again; timing out while holding a pager quits it.
    Mume paged;
    paged.request(R"({"id":"u","action":"char.trophies"})");
    paged.flush();
    paged.clock += CommandList::STEP_TIMEOUT_MS * 2 / 3;
    paged.line(QStringLiteral("row"));
    paged.pager(40);
    paged.flush();
    paged.clock += CommandList::STEP_TIMEOUT_MS * 2 / 3;
    paged.commands->expire();
    QCOMPARE(paged.status(), QStringLiteral("running"));
    paged.line(QStringLiteral("Someone shouts 'hi'"));
    paged.pager(40);
    paged.clock += CommandList::STEP_TIMEOUT_MS / 2;
    paged.commands->expire();
    QCOMPARE(paged.status(), QStringLiteral("failed"));
    QCOMPARE(paged.sent.back(), QStringLiteral("q"));
}

void TestCommandRunner::buyBehindTypedLineTest()
{
    Mume mume;
    mume.player(QStringLiteral("look"));
    mume.flush();
    mume.request(R"({"id":"b","action":"shop.buy","number":470})");
    mume.flush();
    mume.line(QStringLiteral("The Armoury"));
    mume.prompt();
    QCOMPARE(mume.status(), QStringLiteral("running"));
    mume.line(QStringLiteral("Angdil tells you 'May it serve you well!'"));
    mume.observer.observeShopDeal(deal(ShopDealKindEnum::BUY));
    mume.prompt();
    QCOMPARE(mume.status(), QStringLiteral("done"));
}

void TestCommandRunner::buyBehindTwoTypedLinesTest()
{
    Mume mume;
    mume.player(QStringLiteral("look"));
    mume.player(QStringLiteral("inventory"));
    mume.flush();
    mume.request(R"({"id":"b","action":"shop.buy","number":470})");
    mume.flush();
    mume.line(QStringLiteral("The Armoury"));
    mume.prompt();
    QCOMPARE(mume.status(), QStringLiteral("running"));
    mume.line(QStringLiteral("You are carrying:"));
    mume.prompt();
    QCOMPARE(mume.status(), QStringLiteral("running"));
    mume.line(QStringLiteral("There is no such thing for sale."));
    mume.observer.observeShopDeal(deal(ShopDealKindEnum::MISS));
    mume.prompt();
    QCOMPARE(mume.status(), QStringLiteral("refused"));
    QCOMPARE(mume.reason(), QStringLiteral("no such thing"));
    QCOMPARE(mume.last()["text"].toArray().size(), 1);
}

void TestCommandRunner::earlierAnswerIsNotTheStepsTest()
{
    Mume mume;
    mume.player(QStringLiteral("buy 9"));
    mume.flush();
    mume.request(R"({"id":"b","action":"shop.buy","number":470})");
    mume.flush();
    mume.line(QStringLiteral("There is no such thing for sale."));
    mume.observer.observeShopDeal(deal(ShopDealKindEnum::MISS));
    mume.prompt();
    QCOMPARE(mume.status(), QStringLiteral("running"));
    mume.line(QStringLiteral("Angdil tells you 'May it serve you well!'"));
    mume.observer.observeShopDeal(deal(ShopDealKindEnum::BUY));
    mume.prompt();
    QCOMPARE(mume.status(), QStringLiteral("done"));

    Mume paged;
    paged.player(QStringLiteral("help"));
    paged.flush();
    paged.request(R"({"id":"l","action":"shop.list"})");
    paged.flush();
    paged.line(QStringLiteral("A page of help"));
    paged.pager(40);
    QCOMPARE(paged.sent, (QStringList{"help", "list"}));
}

void TestCommandRunner::arrivalDuringStepTest()
{
    const QString arrival = QStringLiteral("A dwarf has arrived from the north.");

    Mume value;
    value.request(R"({"id":"v","action":"shop.value","item":"jerkin"})");
    value.flush();
    value.line(arrival);
    value.prompt();
    QCOMPARE(value.status(), QStringLiteral("running"));
    value.line(QStringLiteral("An armourer tells you 'I'd give you two silver for that.'"));
    value.prompt();
    QCOMPARE(value.status(), QStringLiteral("done"));
    QCOMPARE(value.names[value.names.size() - 2], QStringLiteral("MMapper.Shop.Deal"));
    QVERIFY(!value.ops[value.ops.size() - 2]["text"].toString().contains(arrival));
    QCOMPARE(value.last()["text"].toArray().size(), 1);

    Mume buy;
    buy.request(R"({"id":"b","action":"shop.buy","number":470})");
    buy.flush();
    buy.line(arrival);
    buy.prompt();
    QCOMPARE(buy.status(), QStringLiteral("running"));
    buy.observer.observeShopDeal(deal(ShopDealKindEnum::BUY));
    buy.prompt();
    QCOMPARE(buy.status(), QStringLiteral("done"));

    Mume list;
    list.request(R"({"id":"l","action":"shop.list"})");
    list.flush();
    list.line(arrival);
    list.prompt();
    QCOMPARE(list.status(), QStringLiteral("running"));
    list.observer.observeShopList(ShopList{});
    list.prompt();
    QCOMPARE(list.status(), QStringLiteral("done"));

    Mume rent;
    rent.request(R"({"id":"r","action":"inn.rent"})");
    rent.flush();
    rent.line(arrival);
    rent.prompt();
    QCOMPARE(rent.status(), QStringLiteral("running"));
    rent.observer.observeGameState(GameStateEnum::RENTED);
    QCOMPARE(rent.status(), QStringLiteral("done"));

    Mume retire;
    retire.request(R"({"id":"x","action":"inn.retire"})");
    retire.flush();
    InnOffer repeat;
    repeat.retireAsksRepeat = true;
    retire.line(arrival);
    retire.prompt();
    QCOMPARE(retire.status(), QStringLiteral("running"));
    retire.observer.observeInnOffer(repeat);
    retire.prompt();
    QCOMPARE(retire.last()["step"].toInt(), 2);
    retire.flush();
    retire.line(arrival);
    retire.prompt();
    QCOMPARE(retire.status(), QStringLiteral("running"));
    retire.observer.observeGameState(GameStateEnum::RENTED);
    QCOMPARE(retire.status(), QStringLiteral("done"));
}

void TestCommandRunner::answerNeverComesTest()
{
    for (const char *const request : {R"({"id":"a","action":"shop.buy","number":470})",
                                      R"({"id":"a","action":"shop.sell","items":["helm"]})",
                                      R"({"id":"a","action":"shop.mend","item":"helm"})",
                                      R"({"id":"a","action":"shop.resize","item":"helm"})",
                                      R"({"id":"a","action":"guild.practise","name":"x","times":1})",
                                      R"({"id":"a","action":"inn.rent"})",
                                      R"({"id":"a","action":"inn.retire"})"}) {
        Mume mume;
        mume.request(request);
        mume.flush();
        mume.clock += CommandList::STEP_TIMEOUT_MS - 1;
        mume.commands->expire();
        QCOMPARE(mume.status(), QStringLiteral("running"));
        mume.clock += 1;
        mume.commands->expire();
        QCOMPARE(mume.status(), QStringLiteral("stopped"));
        QCOMPARE(mume.reason(), QStringLiteral("no clear answer"));
        QVERIFY(!mume.trade->busy());
    }

    Mume unsent;
    unsent.request(R"({"id":"a","action":"shop.buy","number":470})");
    unsent.pending.clear();
    unsent.clock += CommandList::STEP_TIMEOUT_MS;
    unsent.commands->expire();
    QCOMPARE(unsent.status(), QStringLiteral("failed"));
    QCOMPARE(unsent.reason(), QStringLiteral("timeout"));
}

void TestCommandRunner::unclearAnswerTest()
{
    Mume buy;
    buy.request(R"({"id":"b","action":"shop.buy","number":470})");
    buy.flush();
    buy.line(QStringLiteral("You cannot carry that."));
    buy.prompt();
    QCOMPARE(buy.status(), QStringLiteral("running"));
    buy.clock += CommandList::STEP_TIMEOUT_MS;
    buy.commands->expire();
    QCOMPARE(buy.status(), QStringLiteral("stopped"));
    QCOMPARE(buy.reason(), QStringLiteral("no clear answer"));
    QCOMPARE(buy.last()["text"].toArray().at(0).toString(),
             QStringLiteral("You cannot carry that."));

    Mume value;
    value.request(R"({"id":"v","action":"shop.value","item":"helm"})");
    value.flush();
    value.line(QStringLiteral("A dwarf has arrived from the north."));
    value.prompt();
    value.clock += CommandList::STEP_TIMEOUT_MS;
    value.commands->expire();
    QCOMPARE(value.status(), QStringLiteral("failed"));
    QCOMPARE(value.reason(), QStringLiteral("no reply"));
    QVERIFY(!value.names.empty());
    for (const QString &name : value.names) {
        QCOMPARE(name, QStringLiteral("MMapper.Trade.Operation"));
    }
}

void TestCommandRunner::silentLineIsNotOwedTest()
{
    Mume mume;
    mume.player(QStringLiteral("a line without a prompt"));
    mume.flush();
    mume.clock += CommandList::STEP_TIMEOUT_MS;
    mume.request(R"({"id":"b","action":"shop.buy","number":470})");
    mume.flush();
    mume.observer.observeShopDeal(deal(ShopDealKindEnum::BUY));
    mume.prompt();
    QCOMPARE(mume.status(), QStringLiteral("done"));
}

void TestCommandRunner::unansweredTest()
{
    const auto unanswered = [](const Mume &mume) { return mume.last()["unanswered"]; };
    const char *const request = R"({"id":"b","action":"shop.buy","number":470})";

    Mume typed;
    typed.request(request);
    QCOMPARE(unanswered(typed), QJsonValue(false));
    typed.flush();
    typed.player(QStringLiteral("north"));
    QCOMPARE(typed.reason(), QStringLiteral("player input"));
    QCOMPARE(unanswered(typed), QJsonValue(true));

    Mume cancelled;
    cancelled.request(request);
    cancelled.trade->cancel(QStringLiteral("b"));
    QCOMPARE(cancelled.status(), QStringLiteral("cancelled"));
    QCOMPARE(unanswered(cancelled), QJsonValue(true));
    cancelled.flush();
    cancelled.request(R"({"id":"c","action":"shop.buy","number":471})");
    cancelled.flush();
    cancelled.observer.observeShopDeal(deal(ShopDealKindEnum::MISS));
    cancelled.prompt();
    QCOMPARE(cancelled.status(), QStringLiteral("running"));
    cancelled.request(R"({"id":"d","action":"shop.buy","number":472})");
    QCOMPARE(cancelled.status(), QStringLiteral("refused"));
    QCOMPARE(cancelled.reason(), QStringLiteral("busy"));
    QCOMPARE(unanswered(cancelled), QJsonValue(false));
    cancelled.observer.observeShopDeal(deal(ShopDealKindEnum::BUY));
    cancelled.prompt();
    QCOMPARE(cancelled.status(), QStringLiteral("done"));
    QCOMPARE(cancelled.last()["id"].toString(), QStringLiteral("c"));
    QCOMPARE(unanswered(cancelled), QJsonValue(false));

    Mume late;
    late.request(request);
    late.flush();
    late.clock += CommandList::STEP_TIMEOUT_MS;
    late.commands->expire();
    QCOMPARE(unanswered(late), QJsonValue(true));
    const size_t published = late.ops.size();
    late.observer.observeShopDeal(deal(ShopDealKindEnum::BUY));
    late.prompt();
    QCOMPARE(late.ops.size(), published);

    Mume unsent;
    unsent.request(request);
    unsent.pending.clear();
    unsent.clock += CommandList::STEP_TIMEOUT_MS;
    unsent.commands->expire();
    QCOMPARE(unsent.status(), QStringLiteral("failed"));
    QCOMPARE(unanswered(unsent), QJsonValue(false));
}

void TestCommandRunner::refusalsTest()
{
    Mume mume;
    mume.request(R"({"id":"a","action":"shop.show","number":3})");
    QCOMPARE(mume.status(), QStringLiteral("refused"));
    QCOMPARE(mume.reason(), QStringLiteral("unsupported"));
    QCOMPARE(mume.last()["id"].toString(), QStringLiteral("a"));
    QCOMPARE(mume.last()["step"].toInt(), 0);
    mume.request(R"({"id":"b","action":"dance"})");
    QCOMPARE(mume.reason(), QStringLiteral("unsupported"));

    auto ctx = Mume::context();
    ctx.connected = false;
    mume.trade->request(json(R"({"id":"c","action":"shop.list"})"), ctx);
    QCOMPARE(mume.reason(), QStringLiteral("not connected"));
    ctx = Mume::context();
    ctx.game = GameStateEnum::MENU;
    mume.trade->request(json(R"({"id":"d","action":"shop.list"})"), ctx);
    QCOMPARE(mume.reason(), QStringLiteral("not in the game"));
    ctx.game = GameStateEnum::IN_VOID;
    mume.trade->request(json(R"({"id":"v","action":"shop.list"})"), ctx);
    QCOMPARE(mume.reason(), QStringLiteral("in the void"));
    ctx = Mume::context();
    ctx.driving = false;
    mume.trade->request(json(R"({"id":"e","action":"shop.list"})"), ctx);
    QCOMPARE(mume.reason(), QStringLiteral("observing"));
    ctx = Mume::context();
    ctx.echo = false;
    mume.trade->request(json(R"({"id":"f","action":"shop.list"})"), ctx);
    QCOMPARE(mume.reason(), QStringLiteral("echo off"));
    QVERIFY(mume.sent.isEmpty());

    // One at a time overall.
    mume.request(R"({"id":"g","action":"shop.list"})");
    mume.request(R"({"id":"h","action":"char.trophies"})");
    QCOMPARE(mume.last()["id"].toString(), QStringLiteral("h"));
    QCOMPARE(mume.reason(), QStringLiteral("busy"));
    QCOMPARE(mume.sent, QStringList{"list"});
    mume.flush();
    mume.observer.observeShopList(ShopList{});
    mume.line(QStringLiteral("You can buy:"));
    mume.prompt();
    QCOMPARE(mume.last()["id"].toString(), QStringLiteral("g"));
    QCOMPARE(mume.status(), QStringLiteral("done"));

    // The player's reply is at a pager: whatever the runner sent would answer it.
    mume.player(QStringLiteral("help"));
    mume.flush();
    mume.pager(10);
    mume.request(R"({"id":"i","action":"shop.list"})");
    QCOMPARE(mume.reason(), QStringLiteral("pager open"));
    // Once the player answered it, the way is free.
    mume.player(QStringLiteral("q"));
    mume.flush();
    mume.request(R"({"id":"j","action":"shop.list"})");
    QCOMPARE(mume.status(), QStringLiteral("running"));

    // Nothing can be sent while no frontend drives.
    Mume released;
    released.trade->setDriving(false);
    released.request(R"({"id":"k","action":"shop.list"})");
    QCOMPARE(released.reason(), QStringLiteral("observing"));
}

void TestCommandRunner::cancelTest()
{
    Mume mume;
    mume.request(R"({"id":"s","action":"shop.sell","items":["sword","helm"]})");
    mume.flush();
    mume.trade->cancel(QStringLiteral("other"));
    QCOMPARE(mume.status(), QStringLiteral("running"));
    mume.trade->cancel(QStringLiteral("s"));
    QCOMPARE(mume.status(), QStringLiteral("cancelled"));
    QVERIFY(!mume.trade->busy());
    // The reply to what already went out comes, and nothing more is sent.
    mume.observer.observeShopDeal(deal(ShopDealKindEnum::SELL));
    mume.line(QStringLiteral("You sell a sword."));
    mume.prompt();
    QCOMPARE(mume.sent, QStringList{"sell sword"});
    // A second cancel is ignored: the last status has gone out.
    const size_t published = mume.ops.size();
    mume.trade->cancel(QStringLiteral("s"));
    QCOMPARE(mume.ops.size(), published);

    // Cancelling while the runner holds a pager quits it.
    Mume paged;
    paged.request(R"({"id":"t","action":"char.trophies"})");
    paged.flush();
    paged.line(QStringLiteral("row"));
    paged.pager(30);
    paged.flush();
    paged.line(QStringLiteral("Someone arrives."));
    paged.pager(30);
    paged.trade->cancel(QStringLiteral("t"));
    QCOMPARE(paged.sent.back(), QStringLiteral("q"));
    QCOMPARE(paged.status(), QStringLiteral("cancelled"));
}

void TestCommandRunner::abortTest()
{
    {
        Mume mume;
        mume.request(R"({"id":"a","action":"shop.list"})");
        mume.observer.observeDisconnected();
        QCOMPARE(mume.status(), QStringLiteral("stopped"));
        QCOMPARE(mume.reason(), QStringLiteral("disconnected"));
    }
    {
        Mume mume;
        mume.request(R"({"id":"b","action":"shop.list"})");
        mume.flush();
        mume.observer.observeGameState(GameStateEnum::QUIT);
        QCOMPARE(mume.reason(), QStringLiteral("left the game"));
    }
    {
        Mume mume;
        mume.request(R"({"id":"c","action":"shop.list"})");
        mume.observer.observeToggledEchoMode(false);
        QCOMPARE(mume.reason(), QStringLiteral("echo changed"));
    }
    {
        Mume mume;
        mume.request(R"({"id":"d","action":"shop.list"})");
        mume.trade->setDriving(false);
        QCOMPARE(mume.reason(), QStringLiteral("session released"));
        mume.trade->abort(QStringLiteral("again"));
        QCOMPARE(mume.reason(), QStringLiteral("session released"));
    }
}

void TestCommandRunner::viewerClaimTest()
{
    FrontendSubscriptions viewer;
    QVERIFY(viewer.applySupports(GmcpMessage::fromRawBytes(
        QByteArray{R"(Core.Supports.Set ["MMapper.View 1", "MMapper.Trade 1"])"})));
    FrontendSubscriptions other;
    QVERIFY(other.applySupports(
        GmcpMessage::fromRawBytes(QByteArray{R"(Core.Supports.Set ["MMapper.Trade 1"])"})));

    QVERIFY(viewer.subscribes("MMapper.View"));
    QVERIFY(viewer.subscribes("mmapper.view"));
    QVERIFY(!viewer.subscribes("MMapper"));
    QVERIFY(!other.subscribes("MMapper.View"));

    // Only the driving frontend claims the viewer, so an observer never takes viewed texts away
    // from a telnet player.
    QVERIFY(claimsViewer(viewer, true));
    QVERIFY(!claimsViewer(viewer, false));
    QVERIFY(!claimsViewer(other, true));

    QVERIFY(viewer.applySupports(
        GmcpMessage::fromRawBytes(QByteArray{R"(Core.Supports.Remove ["MMapper.View"])"})));
    QVERIFY(!claimsViewer(viewer, true));
}

void TestCommandRunner::viewerSettingTest()
{
    Mume mume;
    // Not claimed: never set.
    mume.prompt();
    QVERIFY(mume.sent.isEmpty());
    QCOMPARE(mume.trade->viewerState(), QStringLiteral("unknown"));

    // Claimed: set at the first real prompt in the game, once.
    mume.observer.setViewerClaimed(true);
    mume.prompt();
    QCOMPARE(mume.sent, (QStringList{"change prompt pretype on", "change viewer external"}));
    QCOMPARE(mume.trade->viewerState(), QStringLiteral("external"));
    QCOMPARE(mume.viewerChanges, 1);
    mume.flush();
    mume.prompt();
    QCOMPARE(mume.sent.size(), 2);

    // A new login sets it again.
    mume.observer.observeGameState(GameStateEnum::MENU);
    mume.prompt();
    QCOMPARE(mume.sent.size(), 2);
    mume.observer.observeGameState(GameStateEnum::PLAYING);
    mume.prompt();
    QCOMPARE(mume.sent.size(), 4);
    mume.flush();

    // Not while an operation runs, nor at the player's pager: it waits for a free prompt.
    mume.observer.observeGameState(GameStateEnum::MENU);
    mume.observer.observeGameState(GameStateEnum::PLAYING);
    mume.request(R"({"id":"a","action":"shop.list"})");
    mume.flush();
    mume.prompt();
    mume.prompt();
    QCOMPARE(mume.sent.back(), QStringLiteral("list"));
    // The prompt that ends the operation is free again.
    mume.line(QStringLiteral("You can buy:"));
    mume.observer.observeShopList(ShopList{});
    mume.prompt();
    QCOMPARE(mume.status(), QStringLiteral("done"));
    QCOMPARE(mume.sent.mid(mume.sent.size() - 2),
             (QStringList{"change prompt pretype on", "change viewer external"}));
    mume.flush();

    // Nor while the player's reply is at a pager.
    mume.observer.observeGameState(GameStateEnum::MENU);
    mume.observer.observeGameState(GameStateEnum::PLAYING);
    mume.player(QStringLiteral("help"));
    mume.flush();
    mume.pager(10);
    QCOMPARE(mume.sent.back(), QStringLiteral("help"));

    // The player turns it back: recorded, and never set again in this connection.
    mume.player(QStringLiteral("cha vie simp"));
    mume.flush();
    QCOMPARE(mume.trade->viewerState(), QStringLiteral("simple"));
    mume.observer.observeGameState(GameStateEnum::MENU);
    mume.observer.observeGameState(GameStateEnum::PLAYING);
    mume.prompt();
    QCOMPARE(mume.sent.mid(mume.sent.size() - 2),
             (QStringList{"cha vie simp", "change prompt pretype on"}));
    mume.flush();
    mume.player(QStringLiteral("change viewer off"));
    mume.flush();
    QCOMPARE(mume.trade->viewerState(), QStringLiteral("off"));
    // Not a value MUME knows: nothing changes.
    mume.player(QStringLiteral("change viewer purple"));
    mume.flush();
    QCOMPARE(mume.trade->viewerState(), QStringLiteral("off"));

    // A new connection starts again from nothing.
    mume.observer.observeConnected();
    QCOMPARE(mume.trade->viewerState(), QStringLiteral("unknown"));
    mume.observer.observeGameState(GameStateEnum::PLAYING);
    mume.prompt();
    QCOMPARE(mume.sent.mid(mume.sent.size() - 2),
             (QStringList{"change prompt pretype on", "change viewer external"}));
}

void TestCommandRunner::pretypeSettingTest()
{
    Mume mume;
    mume.observer.setViewerClaimed(true);
    mume.player(QStringLiteral("change prompt pretype off"));
    mume.flush();
    mume.prompt();
    QCOMPARE(mume.sent, (QStringList{"change prompt pretype off", "change viewer external"}));
    mume.flush();
    mume.prompt();
    mume.observer.observeGameState(GameStateEnum::MENU);
    mume.observer.observeGameState(GameStateEnum::PLAYING);
    mume.prompt();
    QCOMPARE(mume.sent.size(), 3);
    QCOMPARE(mume.sent.back(), QStringLiteral("change viewer external"));
    mume.flush();

    mume.observer.observeConnected();
    mume.observer.observeGameState(GameStateEnum::PLAYING);
    mume.prompt();
    QCOMPARE(mume.sent.mid(mume.sent.size() - 2),
             (QStringList{"change prompt pretype on", "change viewer external"}));
}

void TestCommandRunner::playerSpeechTest()
{
    Mume value;
    value.request(R"({"id":"v","action":"shop.value","item":"sword"})");
    value.flush();
    value.line(QStringLiteral("Bob tells you 'I give 900 gold for it'"), MudLineMarkEnum::OTHER);
    value.prompt();
    QCOMPARE(value.status(), QStringLiteral("running"));
    value.line(QStringLiteral("Bob tells you 'I give 900 gold for it'"), MudLineMarkEnum::OTHER);
    value.line(QStringLiteral("An armourer tells you 'I'd give you two silver for that.'"));
    value.prompt();
    QCOMPARE(value.status(), QStringLiteral("done"));
    const QJsonObject reply = value.ops[value.ops.size() - 2];
    QCOMPARE(reply["keeper"].toString(), QStringLiteral("An armourer"));
    QCOMPARE(reply["amountCopper"].toInt(), 200);
    QCOMPARE(value.last()["text"].toArray().size(), 2);
}

namespace {

const char *const g_sellThree = R"({"id":"s","action":"shop.sell","items":["helm","sword","coif"]})";

void sellOne(Mume &mume)
{
    mume.flush();
    mume.line(QStringLiteral("You sell a helm."));
    mume.observer.observeShopDeal(deal(ShopDealKindEnum::SELL));
    mume.prompt();
}

} // namespace

void TestCommandRunner::seriesInTheListTest()
{
    Mume mume;
    mume.request(g_sellThree);
    QCOMPARE(mume.sent, QStringList{"sell helm"});
    QCOMPARE(stateOf(mume, "s#1"), QStringLiteral("waiting: leaving"));
    QCOMPARE(stateOf(mume, "s#2"), QStringLiteral("waiting: earlier command"));
    QCOMPARE(stateOf(mume, "s#3"), QStringLiteral("waiting: earlier command"));
    sellOne(mume);
    QCOMPARE(mume.sent, (QStringList{"sell helm", "sell sword"}));
    QCOMPARE(stateOf(mume, "s#1"), QStringLiteral("done"));
    mume.flush();
    mume.line(QStringLiteral("You can't sell cursed items."));
    mume.prompt();
    QCOMPARE(stateOf(mume, "s#2"), QStringLiteral("unclear: unknown answer"));
    QCOMPARE(stateOf(mume, "s#3"), QStringLiteral("waiting: earlier command"));
    QCOMPARE(mume.status(), QStringLiteral("running"));
    mume.clock += CommandList::STEP_TIMEOUT_MS;
    mume.commands->expire();
    QCOMPARE(mume.status(), QStringLiteral("stopped"));
    QCOMPARE(mume.reason(), QStringLiteral("no clear answer"));
    QCOMPARE(stateOf(mume, "s#2"), QStringLiteral("unclear: unknown answer"));
    QCOMPARE(stateOf(mume, "s#3"), QStringLiteral("dropped: cancelled"));
    const QJsonObject last = mume.states.back()["operation"].toObject();
    QCOMPARE(last["id"].toString(), QStringLiteral("s"));
    QCOMPARE(last["action"].toString(), QStringLiteral("shop.sell"));
    QCOMPARE(last["done"].toInt(), 1);
    QCOMPARE(last["unclear"].toInt(), 1);
    QCOMPARE(last["steps"].toInt(), 3);
    QCOMPARE(mume.states.back()["sender"].toString(), QStringLiteral("dialog"));
    QCOMPARE(mume.states.back()["source"].toString(), QStringLiteral("shop"));
    QCOMPARE(mume.sent.size(), 2);
}

void TestCommandRunner::typedLineBetweenStepsTest()
{
    Mume mume;
    mume.request(g_sellThree);
    sellOne(mume);
    mume.flush();
    mume.player(QStringLiteral("get helm"));
    QCOMPARE(mume.sent, (QStringList{"sell helm", "sell sword", "get helm"}));
    QCOMPARE(mume.status(), QStringLiteral("stopped"));
    QCOMPARE(mume.reason(), QStringLiteral("player input"));
    QCOMPARE(stateOf(mume, "s#3"), QStringLiteral("dropped: cancelled"));
    mume.flush();
    QCOMPARE(stateOf(mume, "s#2"), QStringLiteral("sent"));
    mume.line(QStringLiteral("You sell a sword."));
    mume.observer.observeShopDeal(deal(ShopDealKindEnum::SELL));
    mume.prompt();
    QCOMPARE(stateOf(mume, "s#2"), QStringLiteral("done"));
    QCOMPARE(mume.states.back()["operation"].toObject()["done"].toInt(), 2);
    QCOMPARE(mume.sent.size(), 3);
}

void TestCommandRunner::lateAnswerAfterTheOperationTest()
{
    Mume mume;
    mume.request(R"({"id":"b","action":"shop.buy","number":470})");
    mume.flush();
    mume.clock += CommandList::STEP_TIMEOUT_MS;
    mume.commands->expire();
    QCOMPARE(mume.status(), QStringLiteral("stopped"));
    QCOMPARE(mume.last()["unanswered"].toBool(), true);
    QCOMPARE(stateOf(mume, "b#1"), QStringLiteral("unclear: no answer"));
    const size_t operations = mume.ops.size();
    mume.clock += 1000;
    mume.line(QStringLiteral("You now have a helmet."));
    mume.observer.observeShopDeal(deal(ShopDealKindEnum::BUY));
    mume.prompt();
    QCOMPARE(stateOf(mume, "b#1"), QStringLiteral("done"));
    QCOMPARE(mume.states.back()["operation"].toObject()["id"].toString(), QStringLiteral("b"));
    QCOMPARE(mume.states.back()["operation"].toObject()["unclear"].toInt(), 0);
    QCOMPARE(mume.ops.size(), operations);
    QCOMPARE(mume.sent.size(), 1);
}

void TestCommandRunner::linkLostInASeriesTest()
{
    Mume mume;
    mume.request(g_sellThree);
    sellOne(mume);
    mume.flush();
    mume.observer.observeDisconnected();
    QCOMPARE(mume.status(), QStringLiteral("stopped"));
    QCOMPARE(mume.reason(), QStringLiteral("disconnected"));
    QCOMPARE(stateOf(mume, "s#1"), QStringLiteral("done"));
    QCOMPARE(stateOf(mume, "s#2"), QStringLiteral("unclear: disconnected"));
    QCOMPARE(stateOf(mume, "s#3"), QStringLiteral("dropped: disconnected"));
}

void TestCommandRunner::stepTakenBackTest()
{
    Mume mume;
    mume.request(g_sellThree);
    mume.flush();
    QVERIFY(mume.commands->drop(QStringLiteral("s#2")) == CommandList::DropEnum::TAKEN_BACK);
    QCOMPARE(mume.status(), QStringLiteral("stopped"));
    QCOMPARE(mume.reason(), QStringLiteral("taken back"));
    QCOMPARE(stateOf(mume, "s#1"), QStringLiteral("sent"));
    QCOMPARE(stateOf(mume, "s#2"), QStringLiteral("dropped: taken back"));
    QCOMPARE(stateOf(mume, "s#3"), QStringLiteral("dropped: cancelled"));
    sellOne(mume);
    QCOMPARE(stateOf(mume, "s#1"), QStringLiteral("done"));
    QCOMPARE(mume.sent.size(), 1);
}

void TestCommandRunner::hiddenReadInTheListTest()
{
    Mume mume;
    mume.requestQuiet(R"({"id":"q","text":"prac"})");
    mume.flush();
    QCOMPARE(mume.states.back()["sender"].toString(), QStringLiteral("read"));
    mume.line(QString{});
    mume.line(QStringLiteral("The lamp-lighter lights the lamp."));
    mume.prompt();
    QCOMPARE(stateOf(mume, "q"), QStringLiteral("sent"));
    QVERIFY(mume.trade->busy());
    mume.quietLine(QStringLiteral("You have 1 practice session left."));
    mume.observer.observeCharSkills(CharSkills{});
    mume.quietPrompt();
    QCOMPARE(stateOf(mume, "q"), QStringLiteral("done"));
    QCOMPARE(mume.status(), QStringLiteral("done"));
}

void TestCommandRunner::hiddenReadWithoutItsEndTest()
{
    Mume mume;
    mume.requestQuiet(R"({"id":"q","text":"look"})");
    mume.flush();
    mume.line(QStringLiteral("The Common Room"), MudLineMarkEnum::ROOM);
    mume.prompt();
    QCOMPARE(stateOf(mume, "q"), QStringLiteral("done"));
    QVERIFY(mume.trade->busy());
    mume.clock += CommandList::STEP_TIMEOUT_MS;
    mume.commands->expire();
    QCOMPARE(mume.status(), QStringLiteral("failed"));
    QCOMPARE(mume.reason(), QStringLiteral("timeout"));
    QVERIFY(!mume.trade->busy());
    QVERIFY(mume.commands->states().empty());
}

void TestCommandRunner::strayLineInASeriesTest()
{
    Mume mume;
    mume.request(g_sellThree);
    sellOne(mume);
    mume.flush();
    mume.line(QStringLiteral("A dwarf has arrived from the north."));
    mume.prompt();
    QCOMPARE(mume.status(), QStringLiteral("running"));
    QCOMPARE(stateOf(mume, "s#2"), QStringLiteral("unclear: unknown answer"));
    sellOne(mume);
    QCOMPARE(stateOf(mume, "s#2"), QStringLiteral("done"));
    sellOne(mume);
    QCOMPARE(mume.status(), QStringLiteral("done"));
    QCOMPARE(mume.sent, (QStringList{"sell helm", "sell sword", "sell coif"}));
    const QJsonObject operation = mume.states.back()["operation"].toObject();
    QCOMPARE(operation["done"].toInt(), 3);
    QCOMPARE(operation["unclear"].toInt(), 0);
}

void TestCommandRunner::refusalInASeriesTest()
{
    Mume mume;
    mume.request(g_sellThree);
    sellOne(mume);
    mume.flush();
    mume.line(QStringLiteral("You don't have that."));
    mume.observer.observeShopDeal(deal(ShopDealKindEnum::MISS));
    mume.prompt();
    QCOMPARE(mume.status(), QStringLiteral("stopped"));
    QCOMPARE(stateOf(mume, "s#2"), QStringLiteral("refused: no such thing"));
    QCOMPARE(stateOf(mume, "s#3"), QStringLiteral("dropped: cancelled"));
    QCOMPARE(mume.sent.size(), 2);
    const QJsonObject operation = mume.states.back()["operation"].toObject();
    QCOMPARE(operation["done"].toInt(), 1);
    QCOMPARE(operation["refused"].toInt(-1), 1);
    QCOMPARE(operation["unclear"].toInt(), 0);
}

void TestCommandRunner::earlierWordsInTheEndTest()
{
    Mume rent;
    rent.request(R"({"id":"r","action":"inn.rent"})");
    rent.flush();
    rent.line(QStringLiteral("Erienal tells you 'It will cost you 12 gold coins per day.'"));
    rent.observer.observeInnOffer(InnOffer{});
    rent.prompt();
    QCOMPARE(rent.status(), QStringLiteral("running"));
    rent.clock += CommandList::STEP_TIMEOUT_MS;
    rent.commands->expire();
    QCOMPARE(rent.status(), QStringLiteral("stopped"));
    QCOMPARE(rent.reason(), QStringLiteral("no clear answer"));
    QCOMPARE(rent.last()["text"].toArray().at(0).toString(),
             QStringLiteral("Erienal tells you 'It will cost you 12 gold coins per day.'"));

    Mume mend;
    mend.request(R"({"id":"m","action":"shop.mend","item":"helm"})");
    mend.flush();
    mend.line(QStringLiteral("A dwarf has arrived from the north."));
    mend.prompt();
    QCOMPARE(mend.status(), QStringLiteral("running"));
    mend.line(QStringLiteral("An armourer tells you 'I can't mend that.'"));
    mend.prompt();
    QCOMPARE(mend.status(), QStringLiteral("done"));
    QCOMPARE(stateOf(mend, "m#1"), QStringLiteral("unclear: unknown answer"));
}

void TestCommandRunner::pagerAfterAStrayLineTest()
{
    Mume mume;
    mume.request(R"({"id":"l","action":"shop.list"})");
    mume.flush();
    mume.line(QStringLiteral("A dwarf has arrived from the north."));
    mume.prompt();
    QCOMPARE(mume.status(), QStringLiteral("running"));
    mume.line(QStringLiteral("You can buy:"));
    mume.pager(40);
    QCOMPARE(mume.sent, (QStringList{"list", ""}));
}

void TestCommandRunner::emptyLineInAHiddenReadTest()
{
    Mume mume;
    mume.requestQuiet(R"({"id":"q","text":"prac"})");
    mume.flush();
    mume.player(QString{});
    mume.flush();
    QCOMPARE(mume.quiet, (QStringList{"begin", "foreign"}));
}

void TestCommandRunner::dialogHarmlessAndHarmfulTest()
{
    constexpr const char *sellFive =
        R"({"id":"s","action":"shop.sell","items":["a","b","c","d","e"]})";

    for (const char *const harmless : {"say hi", "tell bob hi", "look", "score", "examine helm"}) {
        Mume mume;
        mume.request(sellFive);
        sellOne(mume);
        mume.flush();
        mume.player(QString::fromUtf8(harmless));
        mume.flush();
        QCOMPARE(mume.status(), QStringLiteral("running"));
        mume.line(QStringLiteral("You sell b."));
        mume.observer.observeShopDeal(deal(ShopDealKindEnum::SELL));
        mume.prompt();
        QCOMPARE(mume.sent, (QStringList{"sell a", "sell b", QString::fromUtf8(harmless)}));
        QCOMPARE(stateOf(mume, "s#3"), QStringLiteral("waiting: earlier command"));
        mume.line(QLatin1String{harmless} == QLatin1String{"score"}
                      ? QStringLiteral("100/100 hits, 50/50 mana, and 90/90 moves.")
                      : QStringLiteral("Ok."));
        mume.prompt();
        QCOMPARE(mume.sent.back(), QStringLiteral("sell c"));
        sellOne(mume);
        sellOne(mume);
        sellOne(mume);
        QCOMPARE(mume.status(), QStringLiteral("done"));
        QCOMPARE(mume.last()["done"].toInt(), 5);
        QCOMPARE(mume.last()["unclear"].toInt(), 0);
        QCOMPARE(mume.last()["notSent"].toInt(), 0);
    }

    for (const char *const harmful : {"north", "flee", "get sword", "kill orc", "drop helm"}) {
        Mume mume;
        mume.request(sellFive);
        sellOne(mume);
        sellOne(mume);
        mume.flush();
        mume.player(QString::fromUtf8(harmful));
        QCOMPARE(mume.status(), QStringLiteral("stopped"));
        QCOMPARE(mume.reason(), QStringLiteral("player input"));
        QCOMPARE(mume.last()["done"].toInt(), 2);
        QCOMPARE(mume.last()["unclear"].toInt(), 1);
        QCOMPARE(mume.last()["notSent"].toInt(), 2);
        QCOMPARE(stateOf(mume, "s#4"), QStringLiteral("dropped: cancelled"));
        QCOMPARE(stateOf(mume, "s#5"), QStringLiteral("dropped: cancelled"));
    }

    Mume unclear;
    unclear.request(sellFive);
    sellOne(unclear);
    unclear.flush();
    unclear.line(QStringLiteral("A dwarf has arrived from the north."));
    unclear.prompt();
    QCOMPARE(stateOf(unclear, "s#2"), QStringLiteral("unclear: unknown answer"));
    unclear.player(QStringLiteral("drop helm"));
    QCOMPARE(unclear.status(), QStringLiteral("stopped"));
    QCOMPARE(unclear.last()["done"].toInt(), 1);
    QCOMPARE(unclear.last()["unclear"].toInt(), 1);
    QCOMPARE(unclear.last()["notSent"].toInt(), 3);

    Mume paged;
    paged.request(R"({"id":"l","action":"shop.list"})");
    paged.flush();
    paged.line(QStringLiteral("You can buy:"));
    paged.pager(40);
    paged.flush();
    paged.line(QStringLiteral("A dwarf arrives."));
    paged.pager(40);
    paged.player(QStringLiteral("say hi"));
    QCOMPARE(paged.pending, (QStringList{"q", "say hi"}));
    QCOMPARE(paged.status(), QStringLiteral("stopped"));
    QCOMPARE(paged.reason(), QStringLiteral("player input"));

    Mume beforeFlush;
    beforeFlush.request(sellFive);
    beforeFlush.player(QStringLiteral("north"));
    QCOMPARE(beforeFlush.status(), QStringLiteral("stopped"));
    QCOMPARE(beforeFlush.last()["done"].toInt(), 0);
    QCOMPARE(beforeFlush.last()["unclear"].toInt(), 1);
    QCOMPARE(beforeFlush.last()["notSent"].toInt(), 4);

    Mume neverLeft;
    neverLeft.request(sellFive);
    neverLeft.pending.clear();
    neverLeft.clock += CommandList::STEP_TIMEOUT_MS;
    neverLeft.commands->expire();
    QCOMPARE(neverLeft.status(), QStringLiteral("failed"));
    QCOMPARE(neverLeft.reason(), QStringLiteral("timeout"));
    QCOMPARE(neverLeft.last()["done"].toInt(), 0);
    QCOMPARE(neverLeft.last()["unclear"].toInt(), 0);
    QCOMPARE(neverLeft.last()["notSent"].toInt(), 5);
}

void TestCommandRunner::fightStopsDialogTest()
{
    Mume mume;
    mume.request(R"({"id":"s","action":"shop.sell","items":["a","b","c","d","e"]})");
    sellOne(mume);
    sellOne(mume);
    mume.flush();

    mume.observer.observeSentToUserGmcp(
        GmcpMessage::fromRawBytes(QByteArray{R"(Char.Vitals {"opponent":"an orc"})"}));
    QCOMPARE(mume.status(), QStringLiteral("stopped"));
    QCOMPARE(mume.reason(), QStringLiteral("fight"));
    QCOMPARE(mume.last()["unanswered"].toBool(), true);
    QCOMPARE(mume.last()["done"].toInt(), 2);
    QCOMPARE(mume.last()["unclear"].toInt(), 1);
    QCOMPARE(mume.last()["notSent"].toInt(), 2);
    QCOMPARE(stateOf(mume, "s#4"), QStringLiteral("dropped: fight"));
    QCOMPARE(stateOf(mume, "s#5"), QStringLiteral("dropped: fight"));
    QCOMPARE(stateOf(mume, "s#3"), QStringLiteral("sent"));

    mume.line(QStringLiteral("You sell c."));
    mume.observer.observeShopDeal(deal(ShopDealKindEnum::SELL));
    mume.prompt();
    QCOMPARE(stateOf(mume, "s#3"), QStringLiteral("done"));

    mume.request(R"({"id":"t","action":"shop.list"})");
    QCOMPARE(mume.status(), QStringLiteral("refused"));
    QCOMPARE(mume.reason(), QStringLiteral("fight"));

    Mume beforeFlush;
    beforeFlush.request(R"({"id":"s","action":"shop.sell","items":["a","b","c","d","e"]})");
    beforeFlush.observer.observeSentToUserGmcp(
        GmcpMessage::fromRawBytes(QByteArray{R"(Char.Vitals {"opponent":"an orc"})"}));
    QCOMPARE(beforeFlush.status(), QStringLiteral("stopped"));
    QCOMPARE(beforeFlush.reason(), QStringLiteral("fight"));
    QCOMPARE(beforeFlush.last()["unanswered"].toBool(), true);
    QCOMPARE(beforeFlush.last()["done"].toInt(), 0);
    QCOMPARE(beforeFlush.last()["unclear"].toInt(), 1);
    QCOMPARE(beforeFlush.last()["notSent"].toInt(), 4);
    QCOMPARE(stateOf(beforeFlush, "s#2"), QStringLiteral("dropped: fight"));
    QCOMPARE(stateOf(beforeFlush, "s#5"), QStringLiteral("dropped: fight"));

    Mume waitStep;
    waitStep.request(R"({"id":"s","action":"shop.sell","items":["a","b","c","d","e"]})");
    sellOne(waitStep);
    waitStep.flush();
    waitStep.player(QStringLiteral("say wait"));
    waitStep.flush();
    waitStep.line(QStringLiteral("You sell b."));
    waitStep.observer.observeShopDeal(deal(ShopDealKindEnum::SELL));
    waitStep.prompt();
    QCOMPARE(stateOf(waitStep, "s#3"), QStringLiteral("waiting: earlier command"));
    waitStep.observer.observeSentToUserGmcp(
        GmcpMessage::fromRawBytes(QByteArray{R"(Char.Vitals {"opponent":"an orc"})"}));
    QCOMPARE(waitStep.status(), QStringLiteral("stopped"));
    QCOMPARE(waitStep.reason(), QStringLiteral("fight"));
    QCOMPARE(waitStep.last()["unanswered"].toBool(), false);
    QCOMPARE(waitStep.last()["done"].toInt(), 2);
    QCOMPARE(waitStep.last()["unclear"].toInt(), 0);
    QCOMPARE(waitStep.last()["notSent"].toInt(), 3);
}

void TestCommandRunner::combatReadsTest()
{
    const auto fight = GmcpMessage::fromRawBytes(QByteArray{R"(Char.Vitals {"opponent":"orc"})"});
    Mume game;
    game.observer.observeSentToUserGmcp(fight);
    for (const char *const text : {"score", "inf", "info %l", "info MMXP %l", "change language",
                                   "inventory", "alias", "alias escape flee", "stat; flee"}) {
        game.trade->requestQuiet(QJsonObject{{"id", "no"}, {"text", QString::fromUtf8(text)},
                                             {"auto", true}},
                                 Mume::context());
        QCOMPARE(game.status(), QStringLiteral("refused"));
        QVERIFY(game.sent.isEmpty());
    }

    const auto answer = [&game]() {
        game.flush();
        game.quietLine(QStringLiteral("A reply."));
        game.quietPrompt();
        game.clock += CommandList::SETTLE_MS;
    };
    game.requestQuiet(R"({"id":"a","text":"info","auto":true})");
    QCOMPARE(game.sent, QStringList{"info"});
    game.requestQuiet(R"({"id":"busy","text":"stat","auto":true})");
    QCOMPARE(game.status(), QStringLiteral("refused"));
    QCOMPARE(game.sent.size(), 1);
    answer();
    game.requestQuiet(R"({"id":"b","text":"stat","auto":true})");
    QCOMPARE(game.sent.size(), 2);
    answer();
    game.requestQuiet(R"({"id":"c","text":"info MMXP %l %x %X %t %T","auto":true})");
    QCOMPARE(game.sent.size(), 3);
    answer();
    game.requestQuiet(R"({"id":"four","text":"info","sheet":true})");
    QCOMPARE(game.status(), QStringLiteral("refused"));
    QCOMPARE(game.last()["id"].toString(), QStringLiteral("four"));
    game.requestQuiet(R"({"id":"held","text":"stat","auto":true,"hold":true})");
    QCOMPARE(stateOf(game, "held"), QStringLiteral("waiting: not quiet"));
    game.clock += CommandRunner::INSTANT_WINDOW_MS - 3 * CommandList::SETTLE_MS - 1;
    game.commands->expire();
    QCOMPARE(game.sent.size(), 3);
    ++game.clock;
    game.commands->expire();
    QCOMPARE(game.sent.size(), 4);
    QCOMPARE(game.sent.back(), QStringLiteral("stat"));
    game.flush();
    QCOMPARE(stateOf(game, "held"), QStringLiteral("sent"));

    Mume blocked;
    blocked.observer.observeSentToUserGmcp(fight);
    blocked.player(QStringLiteral("look"));
    blocked.requestQuiet(R"({"id":"unsafe","text":"stat","auto":true})");
    QCOMPARE(blocked.status(), QStringLiteral("refused"));
    blocked.flush();
    blocked.requestQuiet(R"({"id":"later","text":"info","auto":true,"hold":true})");
    QCOMPARE(stateOf(blocked, "later"), QStringLiteral("waiting: earlier command"));
    blocked.line(QStringLiteral("The Common Room"), MudLineMarkEnum::ROOM);
    blocked.prompt();
    blocked.clock += CommandList::QUIET_MS - 1;
    blocked.commands->expire();
    QCOMPARE(blocked.sent.size(), 1);
    blocked.observer.observeSentToUserGmcp(
        GmcpMessage::fromRawBytes(QByteArray{R"(Char.Vitals {"waiting":true,"bashed":true})"}));
    blocked.clock += CommandList::QUIET_MS;
    blocked.commands->expire();
    QCOMPARE(blocked.sent.size(), 1);
    blocked.observer.observeSentToUserGmcp(
        GmcpMessage::fromRawBytes(QByteArray{R"(Char.Vitals {"waiting":false,"bashed":false})"}));
    blocked.clock += CommandList::QUIET_MS;
    blocked.commands->expire();
    QCOMPARE(blocked.sent, (QStringList{"look", "info"}));

    Mume pager;
    pager.observer.observeSentToUserGmcp(fight);
    pager.pager(40);
    pager.requestQuiet(R"({"id":"p","text":"info","auto":true})");
    QCOMPARE(pager.status(), QStringLiteral("refused"));
    pager.prompt();
    pager.clock += CommandList::QUIET_MS;
    pager.commands->expire();
    QVERIFY(pager.sent.isEmpty());
}

void TestCommandRunner::queuedReadsRulesTest()
{
    Mume fast;
    fast.requestQuiet(R"({"id":"a","text":"score"})");
    fast.flush();
    fast.quietLine(QStringLiteral("100/100 hits, 50/50 mana, and 90/90 moves."));
    fast.quietPrompt();
    fast.requestQuiet(R"({"id":"b","text":"prac"})");
    QCOMPARE(stateOf(fast, "b"), QStringLiteral("waiting: not quiet"));
    fast.clock += CommandList::SETTLE_MS;
    fast.commands->expire();
    QCOMPARE(fast.sent, (QStringList{"score", "prac"}));

    Mume autoRead;
    autoRead.player(QStringLiteral("look"));
    autoRead.flush();
    autoRead.line(QStringLiteral("The Common Room"), MudLineMarkEnum::ROOM);
    autoRead.prompt();
    autoRead.clock += CommandList::SETTLE_MS;
    autoRead.requestQuiet(R"({"id":"au","text":"stat","auto":true,"hold":true,"source":"hud"})");
    QCOMPARE(stateOf(autoRead, "au"), QStringLiteral("waiting: not quiet"));
    QCOMPARE(autoRead.sent, QStringList{"look"});
    autoRead.clock += CommandList::QUIET_MS - CommandList::SETTLE_MS - 1;
    autoRead.commands->expire();
    QCOMPARE(autoRead.sent, QStringList{"look"});
    autoRead.clock += 1;
    autoRead.commands->expire();
    QCOMPARE(autoRead.sent, (QStringList{"look", "stat"}));

    Mume twoAuto;
    twoAuto.requestQuiet(R"({"id":"a1","text":"prac","auto":true,"hold":true})");
    twoAuto.requestQuiet(R"({"id":"a2","text":"stat","auto":true,"hold":true})");
    twoAuto.flush();
    twoAuto.quietLine(QStringLiteral("You have 0 practice sessions left."));
    twoAuto.quietPrompt();
    QCOMPARE(stateOf(twoAuto, "a2"), QStringLiteral("waiting: not quiet"));
    twoAuto.clock += CommandList::SETTLE_MS - 1;
    twoAuto.commands->expire();
    QCOMPARE(twoAuto.sent, QStringList{"prac"});
    twoAuto.clock += 1;
    twoAuto.commands->expire();
    QCOMPARE(twoAuto.sent, (QStringList{"prac", "stat"}));

    Mume urgent;
    urgent.player(QStringLiteral("look"));
    urgent.flush();
    urgent.line(QStringLiteral("Room"), MudLineMarkEnum::ROOM);
    urgent.prompt();
    urgent.clock += CommandList::SETTLE_MS;
    urgent.requestQuiet(R"({"id":"u1","text":"stat","auto":true,"hold":true})");
    QCOMPARE(stateOf(urgent, "u1"), QStringLiteral("waiting: not quiet"));
    urgent.requestQuiet(R"({"id":"u2","text":"prac"})");
    QCOMPARE(urgent.sent, (QStringList{"look", "prac"}));
    QCOMPARE(stateOf(urgent, "u1"), QStringLiteral("waiting: earlier command"));
    urgent.requestQuiet(R"({"id":"u3","text":"prac"})");
    QCOMPARE(urgent.status(), QStringLiteral("refused"));
    QCOMPARE(urgent.reason(), QStringLiteral("already queued"));

    Mume badOpts;
    badOpts.requestQuiet(R"({"id":"o1","text":"prac","auto":"yes"})");
    QCOMPARE(badOpts.status(), QStringLiteral("refused"));
    QCOMPARE(badOpts.reason(), QStringLiteral("invalid arguments"));
    badOpts.requestQuiet(R"({"id":"o2","text":"prac","auto":1})");
    QCOMPARE(badOpts.reason(), QStringLiteral("invalid arguments"));
    badOpts.requestQuiet(R"({"id":"o3","text":"prac","hold":"true"})");
    QCOMPARE(badOpts.reason(), QStringLiteral("invalid arguments"));
    badOpts.requestQuiet(R"({"id":"o4","text":"prac","source":42})");
    QCOMPARE(badOpts.reason(), QStringLiteral("invalid arguments"));

    Mume fightHold;
    fightHold.observer.observeSentToUserGmcp(
        GmcpMessage::fromRawBytes(QByteArray{R"(Char.Vitals {"opponent":"orc"})"}));
    fightHold.requestQuiet(R"({"id":"f1","text":"prac","auto":true,"hold":false})");
    QCOMPARE(fightHold.status(), QStringLiteral("refused"));
    QCOMPARE(fightHold.reason(), QStringLiteral("fight"));
    fightHold.requestQuiet(R"({"id":"f2","text":"score","auto":true,"hold":true})");
    QCOMPARE(stateOf(fightHold, "f2"), QStringLiteral("waiting: fight"));
    fightHold.observer.observeSentToUserGmcp(
        GmcpMessage::fromRawBytes(QByteArray{R"(Char.Vitals {"opponent":""})"}));
    QCOMPARE(stateOf(fightHold, "f2"), QStringLiteral("waiting: not quiet"));
    fightHold.clock += CommandList::SETTLE_MS;
    fightHold.commands->expire();
    QCOMPARE(stateOf(fightHold, "f2"), QStringLiteral("waiting: not quiet"));
    fightHold.clock += CommandList::QUIET_MS - CommandList::SETTLE_MS;
    fightHold.commands->expire();
    QCOMPARE(fightHold.sent, QStringList{"score"});

    Mume fightMid;
    fightMid.player(QStringLiteral("look"));
    fightMid.flush();
    fightMid.requestQuiet(R"({"id":"d1","text":"prac","auto":true,"hold":false})");
    fightMid.requestQuiet(R"({"id":"h1","text":"stat","auto":true,"hold":true})");
    fightMid.observer.observeSentToUserGmcp(
        GmcpMessage::fromRawBytes(QByteArray{R"(Room.Chars.Add {"id":4,"fighting":true})"}));
    QCOMPARE(stateOf(fightMid, "d1"), QStringLiteral("dropped: fight"));
    QCOMPARE(fightMid.last()["id"].toString(), QStringLiteral("d1"));
    QCOMPARE(fightMid.status(), QStringLiteral("stopped"));
    QCOMPARE(fightMid.reason(), QStringLiteral("fight"));
    QCOMPARE(stateOf(fightMid, "h1"), QStringLiteral("waiting: earlier command"));

    Mume overtake;
    overtake.player(QStringLiteral("look"));
    overtake.flush();
    overtake.requestQuiet(R"({"id":"q1","text":"prac","auto":true,"hold":true})");
    overtake.requestQuiet(R"({"id":"q2","text":"prac","auto":true,"hold":true})");
    QCOMPARE(overtake.status(), QStringLiteral("refused"));
    QCOMPARE(overtake.reason(), QStringLiteral("already queued"));
    overtake.line(QStringLiteral("Room"), MudLineMarkEnum::ROOM);
    overtake.prompt();
    overtake.player(QStringLiteral("north"));
    QCOMPARE(overtake.sent, (QStringList{"look", "north"}));
    overtake.flush();
    overtake.line(QStringLiteral("Next"), MudLineMarkEnum::ROOM);
    overtake.prompt();
    overtake.request(R"({"id":"shop","action":"shop.list"})");
    QCOMPARE(overtake.status(), QStringLiteral("running"));
    QCOMPARE(overtake.sent, (QStringList{"look", "north", "list"}));
    QCOMPARE(stateOf(overtake, "q1"), QStringLiteral("waiting: earlier command"));

    Mume cap;
    cap.player(QStringLiteral("look"));
    cap.flush();
    const char *const cmds[9] = {"prac",
                                 "stat",
                                 "score",
                                 "info",
                                 "equipment",
                                 "inventory",
                                 "time",
                                 "who",
                                 "exits"};
    for (int i = 0; i < 8; ++i) {
        cap.requestQuiet(
            QStringLiteral(R"({"id":"c%1","text":"%2"})").arg(i).arg(cmds[i]).toUtf8().constData());
    }
    cap.requestQuiet(R"({"id":"c8","text":"exits"})");
    QCOMPARE(cap.status(), QStringLiteral("refused"));
    QCOMPARE(cap.reason(), QStringLiteral("queue full"));
    QCOMPARE(cap.commands->drop(QStringLiteral("c0")), CommandList::DropEnum::TAKEN_BACK);
    QCOMPARE(stateOf(cap, "c0"), QStringLiteral("dropped: taken back"));
    QCOMPARE(cap.last()["id"].toString(), QStringLiteral("c0"));
    QCOMPARE(cap.status(), QStringLiteral("stopped"));
    QCOMPARE(cap.reason(), QStringLiteral("taken back"));

    for (const char *const cause : {"disconnect", "leave", "echo", "release"}) {
        Mume end;
        end.player(QStringLiteral("look"));
        end.flush();
        end.requestQuiet(R"({"id":"e1","text":"prac"})");
        end.requestQuiet(R"({"id":"e2","text":"stat"})");
        end.ops.clear();
        const QString kind = QString::fromLatin1(cause);
        if (kind == QStringLiteral("disconnect")) {
            end.observer.observeDisconnected();
        } else if (kind == QStringLiteral("leave")) {
            end.observer.observeGameState(GameStateEnum::MENU);
        } else if (kind == QStringLiteral("echo")) {
            end.observer.observeToggledEchoMode(false);
        } else {
            end.trade->setDriving(false);
        }
        QCOMPARE(stateOf(end, "e1").section(QLatin1Char(':'), 0, 0), QStringLiteral("dropped"));
        QCOMPARE(stateOf(end, "e2").section(QLatin1Char(':'), 0, 0), QStringLiteral("dropped"));
        QCOMPARE(end.ops.size(), size_t{2});
        QCOMPARE(end.ops[0]["status"].toString(), QStringLiteral("stopped"));
        QCOMPARE(end.ops[1]["status"].toString(), QStringLiteral("stopped"));
    }
}

void TestCommandRunner::openQuestionTest()
{
    const Question question{QStringLiteral("Really?"),
                            {QStringLiteral("yes"), QStringLiteral("no")}};
    const char *const autoStat = R"({"id":"a","text":"stat","auto":true,"hold":true})";
    const auto quiet = [](Mume &mume) {
        mume.clock += CommandList::QUIET_MS + CommandList::STEP_TIMEOUT_MS;
        mume.commands->expire();
    };

    // An automatic read waits, and goes out once the player has answered.
    Mume mume;
    quiet(mume);
    mume.observer.observeQuestion(question);
    mume.requestQuiet(autoStat);
    quiet(mume);
    QCOMPARE(mume.sent, QStringList{});
    QCOMPARE(stateOf(mume, "a"), QStringLiteral("waiting: question open"));
    mume.player(QStringLiteral("no"));
    QCOMPARE(mume.sent, QStringList{"no"});
    mume.flush();
    mume.observer.observeQuestionOver();
    mume.line(QStringLiteral("Ok."));
    mume.prompt();
    quiet(mume);
    QCOMPARE(mume.sent, (QStringList{"no", "stat"}));

    // What the player asked for does not wait, and no marker of ours goes before it.
    Mume own;
    quiet(own);
    own.observer.observeQuestion(question);
    own.requestQuiet(R"({"id":"m","text":"stat"})");
    QCOMPARE(own.sent, QStringList{"stat"});
    Mume shop;
    quiet(shop);
    shop.observer.observeQuestion(question);
    shop.request(R"({"id":"s","action":"shop.list","bracket":true})");
    QCOMPARE(shop.sent, QStringList{"list"});

    // A question that comes up inside a marked read stops it.
    Mume marked;
    quiet(marked);
    marked.requestQuiet(R"({"id":"b","text":"stat","auto":true,"bracket":true})");
    QCOMPARE(marked.sent.size(), 1);
    const QString marker = marked.sent.front();
    marked.flush();
    marked.quietLine(marked_info::tokenOf(marker) + QStringLiteral("[56]"));
    marked.observer.observeQuestion(question);
    marked.quietPrompt();
    QCOMPARE(marked.sent, QStringList{marker});
    QCOMPARE(marked.reason(), QStringLiteral("question open"));

    // The settings the core makes by itself wait too.
    Mume viewer;
    viewer.observer.setViewerClaimed(true);
    viewer.observer.observeQuestion(question);
    viewer.prompt();
    QCOMPARE(viewer.sent, QStringList{});
    viewer.observer.observeQuestionOver();
    viewer.prompt();
    QVERIFY(!viewer.sent.isEmpty());

    // Nor does a series of ours go on into it: its next line would be the answer.
    Mume series;
    series.request(R"({"id":"s","action":"shop.sell","items":["sword","helm"]})");
    series.flush();
    series.line(QStringLiteral("You sell a sword."));
    series.observer.observeShopDeal(deal(ShopDealKindEnum::SELL));
    series.observer.observeQuestion(question);
    series.prompt();
    QCOMPARE(series.sent, QStringList{"sell sword"});
    QCOMPARE(series.status(), QStringLiteral("stopped"));
    QCOMPARE(series.reason(), QStringLiteral("question open"));
    QCOMPARE(series.last()["step"].toInt(), 1);
    QCOMPARE(stateOf(series, "s#1"), QStringLiteral("done"));
    QVERIFY(!series.trade->busy());
    series.observer.observeQuestionOver();
    series.prompt();
    QCOMPARE(series.sent, QStringList{"sell sword"});

    // A lost connection ends the wait; time alone does not.
    Mume lost;
    quiet(lost);
    lost.observer.observeQuestion(question);
    lost.observer.observeDisconnected();
    lost.observer.observeConnected();
    lost.observer.observeGameState(GameStateEnum::PLAYING);
    quiet(lost);
    lost.requestQuiet(autoStat);
    QCOMPARE(lost.sent, QStringList{"stat"});
    Mume idle;
    quiet(idle);
    idle.observer.observeQuestion(question);
    idle.requestQuiet(autoStat);
    idle.clock += int64_t{24} * 60 * 60 * 1000;
    idle.commands->expire();
    idle.prompt();
    QCOMPARE(idle.sent, QStringList{});
    QCOMPARE(stateOf(idle, "a"), QStringLiteral("waiting: question open"));
    idle.observer.observeQuestionOver();
    quiet(idle);
    QCOMPARE(idle.sent, QStringList{"stat"});
}

void TestCommandRunner::unclearCostlyCheckTest()
{
    const auto lastState = [](const Mume &mume, const char *const id) -> QJsonObject {
        for (auto it = mume.states.rbegin(); it != mume.states.rend(); ++it) {
            if ((*it)["id"].toString() == QString::fromUtf8(id)) {
                return *it;
            }
        }
        return {};
    };
    const auto makeInfo = [](const int64_t gold, const int64_t silver, const int64_t copper) {
        CharScore score;
        score.reply = QStringLiteral("info");
        score.gold = gold;
        score.silver = silver;
        score.copper = copper;
        score.complete = true;
        return score;
    };
    const auto makeInv = [](const std::initializer_list<std::pair<const char *, int>> items) {
        ItemBlock block;
        block.kind = ItemBlockKindEnum::INVENTORY;
        block.peek = false;
        block.complete = true;
        for (const auto &[name, count] : items) {
            ListedItem one;
            one.name = QString::fromUtf8(name);
            one.count = count;
            block.items.push_back(one);
        }
        return block;
    };
    const auto submitButton = [](Mume &mume, const char *const id, const char *const text) {
        CommandRequest req;
        req.id = QString::fromUtf8(id);
        req.text = QString::fromUtf8(text);
        req.sender = QStringLiteral("button");
        req.source = QStringLiteral("hud");
        mume.commands->submit(req);
    };
    const auto countReplies = [](const Mume &mume) {
        int count = 0;
        for (const QString &name : mume.names) {
            count += name == QStringLiteral("MMapper.Input.Reply") ? 1 : 0;
        }
        return count;
    };

    Mume buyConfirm;
    buyConfirm.observer.observeCharScore(makeInfo(5, 0, 0));
    buyConfirm.observer.observeItemBlock(makeInv({{"a lantern", 1}}));
    buyConfirm.request(R"({"id":"b","action":"shop.buy","number":3})");
    buyConfirm.flush();
    buyConfirm.line(QStringLiteral("You can't carry that many items."));
    buyConfirm.prompt();
    QCOMPARE(lastState(buyConfirm, "b#1")["check"].toString(), QStringLiteral("due"));
    buyConfirm.clock += CommandList::STEP_TIMEOUT_MS;
    buyConfirm.commands->expire();
    QCOMPARE(lastState(buyConfirm, "b#1")["check"].toString(), QStringLiteral("running"));
    QCOMPARE(buyConfirm.sent, (QStringList{"buy 3", "inventory"}));
    buyConfirm.flush();
    buyConfirm.quietLine(QStringLiteral("You are carrying:"));
    buyConfirm.quietLine(QStringLiteral("a lantern"));
    buyConfirm.observer.observeItemBlock(makeInv({{"a lantern", 1}}));
    buyConfirm.quietPrompt();
    buyConfirm.clock += CommandList::SETTLE_MS;
    buyConfirm.commands->expire();
    QCOMPARE(buyConfirm.sent, (QStringList{"buy 3", "inventory", "info"}));
    buyConfirm.flush();
    buyConfirm.quietLine(QStringLiteral("You have 3 gold."));
    buyConfirm.observer.observeCharScore(makeInfo(3, 0, 0));
    buyConfirm.quietPrompt();
    QCOMPARE(stateOf(buyConfirm, "b#1"), QStringLiteral("done"));
    QCOMPARE(lastState(buyConfirm, "b#1")["ground"].toString(), QStringLiteral("state"));
    QCOMPARE(lastState(buyConfirm, "b#1")["check"].toString(), QStringLiteral("confirmed"));
    QCOMPARE(lastState(buyConfirm, "b#1")["operation"].toObject()["done"].toInt(), 1);
    QCOMPARE(lastState(buyConfirm, "b#1")["operation"].toObject()["unclear"].toInt(), 0);
    QCOMPARE(countReplies(buyConfirm), 0);

    Mume buyPackFirst;
    buyPackFirst.observer.observeCharScore(makeInfo(5, 0, 0));
    buyPackFirst.observer.observeItemBlock(makeInv({{"a lantern", 1}}));
    submitButton(buyPackFirst, "bp", "buy 3");
    buyPackFirst.flush();
    buyPackFirst.line(QStringLiteral("You can't carry that many items."));
    buyPackFirst.prompt();
    buyPackFirst.clock += CommandList::QUIET_MS;
    buyPackFirst.commands->expire();
    buyPackFirst.flush();
    buyPackFirst.quietLine(QStringLiteral("You are carrying:"));
    buyPackFirst.observer.observeItemBlock(makeInv({{"a lantern", 1}, {"a helm", 1}}));
    buyPackFirst.quietPrompt();
    QCOMPARE(stateOf(buyPackFirst, "bp"), QStringLiteral("done"));
    QCOMPARE(lastState(buyPackFirst, "bp")["check"].toString(), QStringLiteral("confirmed"));
    buyPackFirst.clock += CommandList::SETTLE_MS;
    buyPackFirst.commands->expire();
    QCOMPARE(buyPackFirst.sent, (QStringList{"buy 3", "inventory", "info"}));
    buyPackFirst.flush();
    buyPackFirst.quietLine(QStringLiteral("You have 5 gold."));
    buyPackFirst.observer.observeCharScore(makeInfo(5, 0, 0));
    buyPackFirst.quietPrompt();
    QCOMPARE(stateOf(buyPackFirst, "bp"), QStringLiteral("done"));
    QCOMPARE(lastState(buyPackFirst, "bp")["check"].toString(), QStringLiteral("confirmed"));
    QCOMPARE(countReplies(buyPackFirst), 0);

    Mume buyInconcThenConfirm;
    buyInconcThenConfirm.observer.observeCharScore(makeInfo(5, 0, 0));
    buyInconcThenConfirm.observer.observeItemBlock(makeInv({{"a lantern", 1}}));
    submitButton(buyInconcThenConfirm, "bi", "buy 3");
    buyInconcThenConfirm.flush();
    buyInconcThenConfirm.line(QStringLiteral("You can't carry that many items."));
    buyInconcThenConfirm.prompt();
    buyInconcThenConfirm.clock += CommandList::QUIET_MS;
    buyInconcThenConfirm.commands->expire();
    buyInconcThenConfirm.flush();
    buyInconcThenConfirm.quietLine(QStringLiteral("Huh?"));
    buyInconcThenConfirm.quietPrompt();
    buyInconcThenConfirm.clock += CommandList::SETTLE_MS;
    buyInconcThenConfirm.commands->expire();
    QCOMPARE(buyInconcThenConfirm.sent, (QStringList{"buy 3", "inventory", "info"}));
    buyInconcThenConfirm.flush();
    buyInconcThenConfirm.quietLine(QStringLiteral("You have 4 gold."));
    buyInconcThenConfirm.observer.observeCharScore(makeInfo(4, 0, 0));
    buyInconcThenConfirm.quietPrompt();
    QCOMPARE(stateOf(buyInconcThenConfirm, "bi"), QStringLiteral("done"));
    QCOMPARE(lastState(buyInconcThenConfirm, "bi")["check"].toString(), QStringLiteral("confirmed"));

    Mume buyInconc;
    buyInconc.observer.observeCharScore(makeInfo(5, 0, 0));
    buyInconc.observer.observeItemBlock(makeInv({{"a lantern", 1}}));
    submitButton(buyInconc, "bx", "buy 3");
    buyInconc.flush();
    buyInconc.line(QStringLiteral("You can't carry that many items."));
    buyInconc.prompt();
    buyInconc.clock += CommandList::QUIET_MS;
    buyInconc.commands->expire();
    buyInconc.flush();
    buyInconc.quietLine(QStringLiteral("You are carrying:"));
    buyInconc.observer.observeItemBlock(makeInv({{"a lantern", 1}}));
    buyInconc.quietPrompt();
    buyInconc.clock += CommandList::SETTLE_MS;
    buyInconc.commands->expire();
    buyInconc.flush();
    buyInconc.clock += CommandList::STEP_TIMEOUT_MS;
    buyInconc.commands->expire();
    QCOMPARE(stateOf(buyInconc, "bx"), QStringLiteral("unclear: unknown answer"));
    QCOMPARE(lastState(buyInconc, "bx")["check"].toString(), QStringLiteral("inconclusive"));

    Mume buyUnchanged;
    buyUnchanged.observer.observeCharScore(makeInfo(5, 0, 0));
    buyUnchanged.observer.observeItemBlock(makeInv({{"a lantern", 1}}));
    submitButton(buyUnchanged, "bu", "buy 3");
    buyUnchanged.flush();
    buyUnchanged.line(QStringLiteral("You can't carry that many items."));
    buyUnchanged.prompt();
    buyUnchanged.clock += CommandList::QUIET_MS;
    buyUnchanged.commands->expire();
    buyUnchanged.flush();
    buyUnchanged.quietLine(QStringLiteral("You are carrying:"));
    buyUnchanged.observer.observeItemBlock(makeInv({{"a lantern", 1}}));
    buyUnchanged.quietPrompt();
    buyUnchanged.clock += CommandList::SETTLE_MS;
    buyUnchanged.commands->expire();
    buyUnchanged.flush();
    buyUnchanged.quietLine(QStringLiteral("You have 5 gold."));
    buyUnchanged.observer.observeCharScore(makeInfo(5, 0, 0));
    buyUnchanged.quietPrompt();
    QCOMPARE(stateOf(buyUnchanged, "bu"), QStringLiteral("unclear: unknown answer"));
    QCOMPARE(lastState(buyUnchanged, "bu")["check"].toString(), QStringLiteral("unchanged"));

    Mume buyNoBase;
    buyNoBase.request(R"({"id":"nb","action":"shop.buy","number":3})");
    buyNoBase.flush();
    buyNoBase.line(QStringLiteral("You can't carry that many items."));
    buyNoBase.prompt();
    QCOMPARE(lastState(buyNoBase, "nb#1")["check"].toString(), QStringLiteral("no baseline"));
    buyNoBase.clock += CommandList::STEP_TIMEOUT_MS * 2;
    buyNoBase.commands->expire();
    QCOMPARE(buyNoBase.sent, QStringList{"buy 3"});

    Mume sellConfirm;
    sellConfirm.observer.observeItemBlock(makeInv({{"a lantern", 1}, {"a helm", 1}}));
    sellConfirm.request(R"({"id":"sl","action":"shop.sell","items":["helm"]})");
    sellConfirm.flush();
    sellConfirm.line(QStringLiteral("Huh?"));
    sellConfirm.prompt();
    sellConfirm.clock += CommandList::STEP_TIMEOUT_MS;
    sellConfirm.commands->expire();
    QCOMPARE(sellConfirm.sent, (QStringList{"sell helm", "inventory"}));
    sellConfirm.flush();
    sellConfirm.quietLine(QStringLiteral("You are carrying:"));
    sellConfirm.observer.observeItemBlock(makeInv({{"a lantern", 1}}));
    sellConfirm.quietPrompt();
    QCOMPARE(stateOf(sellConfirm, "sl#1"), QStringLiteral("done"));
    QCOMPARE(lastState(sellConfirm, "sl#1")["ground"].toString(), QStringLiteral("state"));
    QCOMPARE(lastState(sellConfirm, "sl#1")["check"].toString(), QStringLiteral("confirmed"));

    Mume pracConfirm;
    GuildTeacher teacher;
    teacher.sessionsLeft = 5;
    pracConfirm.observer.observeGuildTeacher(teacher);
    pracConfirm.request(R"({"id":"pr","action":"guild.practise","name":"bash","times":1})");
    pracConfirm.flush();
    pracConfirm.line(QStringLiteral("Huh?"));
    pracConfirm.prompt();
    pracConfirm.clock += CommandList::STEP_TIMEOUT_MS;
    pracConfirm.commands->expire();
    QCOMPARE(pracConfirm.sent, (QStringList{"prac bash", "prac"}));
    pracConfirm.flush();
    pracConfirm.quietLine(QStringLiteral("You have 4 practice sessions left."));
    GuildTeacher afterTeacher;
    afterTeacher.sessionsLeft = 4;
    pracConfirm.observer.observeGuildTeacher(afterTeacher);
    pracConfirm.quietPrompt();
    QCOMPARE(stateOf(pracConfirm, "pr#1"), QStringLiteral("done"));
    QCOMPARE(lastState(pracConfirm, "pr#1")["check"].toString(), QStringLiteral("confirmed"));

    Mume mendConfirm;
    mendConfirm.observer.observeCharScore(makeInfo(2, 0, 0));
    mendConfirm.request(R"({"id":"md","action":"shop.mend","item":"helm"})");
    mendConfirm.flush();
    mendConfirm.line(QStringLiteral("An armourer tells you 'I can't mend that.'"));
    mendConfirm.prompt();
    QCOMPARE(lastState(mendConfirm, "md#1")["check"].toString(), QStringLiteral("due"));
    mendConfirm.clock += CommandList::QUIET_MS;
    mendConfirm.commands->expire();
    QCOMPARE(mendConfirm.sent, (QStringList{"mend helm", "info"}));
    mendConfirm.flush();
    mendConfirm.quietLine(QStringLiteral("You have 1 gold."));
    mendConfirm.observer.observeCharScore(makeInfo(1, 0, 0));
    mendConfirm.quietPrompt();
    QCOMPARE(stateOf(mendConfirm, "md#1"), QStringLiteral("done"));
    QCOMPARE(lastState(mendConfirm, "md#1")["check"].toString(), QStringLiteral("confirmed"));
    mendConfirm.request(R"({"id":"md2","action":"shop.mend","item":"shield"})");
    mendConfirm.flush();
    mendConfirm.line(QStringLiteral("An armourer tells you 'That will be 1 silver, please.'"));
    mendConfirm.prompt();
    mendConfirm.request(R"({"id":"md3","action":"shop.mend","item":"boots"})");
    mendConfirm.flush();
    mendConfirm.line(QStringLiteral("An armourer tells you 'I can't mend that.'"));
    mendConfirm.prompt();
    QCOMPARE(lastState(mendConfirm, "md3#1")["check"].toString(), QStringLiteral("no baseline"));

    Mume giveConfirm;
    giveConfirm.observer.observeItemBlock(makeInv({{"a lantern", 1}, {"a loaf", 2}}));
    submitButton(giveConfirm, "gv", "give loaf bob");
    giveConfirm.flush();
    giveConfirm.line(QStringLiteral("Ok."));
    giveConfirm.prompt();
    QCOMPARE(lastState(giveConfirm, "gv")["check"].toString(), QStringLiteral("due"));
    giveConfirm.clock += CommandList::QUIET_MS;
    giveConfirm.commands->expire();
    QCOMPARE(giveConfirm.sent, (QStringList{"give loaf bob", "inventory"}));
    giveConfirm.flush();
    giveConfirm.quietLine(QStringLiteral("You are carrying:"));
    giveConfirm.observer.observeItemBlock(makeInv({{"a lantern", 1}, {"a loaf", 1}}));
    giveConfirm.quietPrompt();
    QCOMPARE(stateOf(giveConfirm, "gv"), QStringLiteral("done"));
    QCOMPARE(lastState(giveConfirm, "gv")["check"].toString(), QStringLiteral("confirmed"));

    Mume dropUnchanged;
    dropUnchanged.observer.observeItemBlock(makeInv({{"a helm", 1}}));
    submitButton(dropUnchanged, "dr", "drop helm");
    dropUnchanged.flush();
    dropUnchanged.line(QStringLiteral("Ok."));
    dropUnchanged.prompt();
    dropUnchanged.clock += CommandList::QUIET_MS;
    dropUnchanged.commands->expire();
    dropUnchanged.flush();
    dropUnchanged.quietLine(QStringLiteral("You are carrying:"));
    dropUnchanged.observer.observeItemBlock(makeInv({{"a helm", 1}}));
    dropUnchanged.quietPrompt();
    QCOMPARE(stateOf(dropUnchanged, "dr"), QStringLiteral("unclear: unknown answer"));
    QCOMPARE(lastState(dropUnchanged, "dr")["check"].toString(), QStringLiteral("unchanged"));

    Mume lateAnswer;
    lateAnswer.observer.observeCharScore(makeInfo(5, 0, 0));
    lateAnswer.observer.observeItemBlock(makeInv({{"a lantern", 1}}));
    submitButton(lateAnswer, "la", "buy 3");
    lateAnswer.flush();
    lateAnswer.line(QStringLiteral("You can't carry that many items."));
    lateAnswer.prompt();
    QCOMPARE(lastState(lateAnswer, "la")["check"].toString(), QStringLiteral("due"));
    lateAnswer.line(QStringLiteral("You now have a helmet."));
    lateAnswer.observer.observeShopDeal(deal(ShopDealKindEnum::BUY));
    lateAnswer.prompt();
    QCOMPARE(stateOf(lateAnswer, "la"), QStringLiteral("done"));
    QCOMPARE(lastState(lateAnswer, "la")["ground"].toString(), QStringLiteral("words"));
    lateAnswer.clock += CommandList::QUIET_MS * 2;
    lateAnswer.commands->expire();
    QCOMPARE(lateAnswer.sent, QStringList{"buy 3"});
    QCOMPARE(lastState(lateAnswer, "la")["check"].toString(), QStringLiteral("due"));

    Mume fightWait;
    fightWait.observer.observeCharScore(makeInfo(5, 0, 0));
    submitButton(fightWait, "fw", "buy 3");
    fightWait.flush();
    fightWait.line(QStringLiteral("You can't carry that many items."));
    fightWait.prompt();
    QCOMPARE(lastState(fightWait, "fw")["check"].toString(), QStringLiteral("due"));
    fightWait.observer.observeSentToUserGmcp(
        GmcpMessage::fromRawBytes(QByteArray{R"(Char.Vitals {"opponent":"an orc"})"}));
    fightWait.clock += CommandList::STEP_TIMEOUT_MS * 2;
    fightWait.commands->expire();
    QCOMPARE(fightWait.sent, QStringList{"buy 3"});
    QVERIFY(fightWait.commands->stateOf(QStringLiteral("fw")).has_value());
    fightWait.observer.observeSentToUserGmcp(
        GmcpMessage::fromRawBytes(QByteArray{R"(Char.Vitals {"opponent":""})"}));
    fightWait.clock += CommandList::QUIET_MS;
    fightWait.commands->expire();
    QCOMPARE(fightWait.sent, (QStringList{"buy 3", "info"}));
    fightWait.flush();
    fightWait.quietLine(QStringLiteral("You have 4 gold."));
    fightWait.observer.observeCharScore(makeInfo(4, 0, 0));
    fightWait.quietPrompt();
    QCOMPARE(stateOf(fightWait, "fw"), QStringLiteral("done"));
    QCOMPARE(lastState(fightWait, "fw")["check"].toString(), QStringLiteral("confirmed"));

    Mume typed;
    typed.observer.observeCharScore(makeInfo(5, 0, 0));
    typed.player(QStringLiteral("buy 3"));
    typed.flush();
    typed.line(QStringLiteral("You can't carry that many items."));
    typed.prompt();
    QJsonObject typedState;
    for (auto it = typed.states.rbegin(); it != typed.states.rend(); ++it) {
        if ((*it)["text"].toString() == QStringLiteral("buy 3")) {
            typedState = *it;
            break;
        }
    }
    QCOMPARE(typedState["state"].toString(), QStringLiteral("unclear"));
    QVERIFY(!typedState.contains("check"));
    typed.clock += CommandList::QUIET_MS * 2;
    typed.commands->expire();
    QCOMPARE(typed.sent, QStringList{"buy 3"});

    Mume ending;
    ending.observer.observeCharScore(makeInfo(5, 0, 0));
    submitButton(ending, "en", "buy 3");
    ending.flush();
    ending.line(QStringLiteral("You can't carry that many items."));
    ending.prompt();
    QCOMPARE(lastState(ending, "en")["check"].toString(), QStringLiteral("due"));
    ending.observer.observeDisconnected();
    QCOMPARE(countReplies(ending), 0);
    ending.observer.observeConnected();
    ending.observer.observeGameState(GameStateEnum::PLAYING);
    submitButton(ending, "en2", "buy 3");
    ending.flush();
    ending.line(QStringLiteral("You can't carry that many items."));
    ending.prompt();
    QCOMPARE(lastState(ending, "en2")["check"].toString(), QStringLiteral("no baseline"));

    Mume rentBtn;
    rentBtn.observer.observeCharScore(makeInfo(5, 0, 0));
    submitButton(rentBtn, "rn", "rent");
    rentBtn.flush();
    rentBtn.line(QStringLiteral("You cannot rent here."));
    rentBtn.prompt();
    QVERIFY(!lastState(rentBtn, "rn").contains("check"));
    rentBtn.clock += CommandList::QUIET_MS * 2;
    rentBtn.commands->expire();
    QCOMPARE(rentBtn.sent, QStringList{"rent"});
}

void TestCommandRunner::checkEvictionTest()
{
    const auto lastState = [](const Mume &mume, const char *const id) -> QJsonObject {
        for (auto it = mume.states.rbegin(); it != mume.states.rend(); ++it) {
            if ((*it)["id"].toString() == QString::fromUtf8(id)) {
                return *it;
            }
        }
        return {};
    };
    const auto makeInfo = [](const int64_t gold) {
        CharScore score;
        score.reply = QStringLiteral("info");
        score.gold = gold;
        score.silver = 0;
        score.copper = 0;
        score.complete = true;
        return score;
    };
    const auto submitButton = [](Mume &mume, const QString &id, const char *const text) {
        CommandRequest req;
        req.id = id;
        req.text = QString::fromUtf8(text);
        req.sender = QStringLiteral("button");
        req.source = QStringLiteral("hud");
        mume.commands->submit(req);
    };

    Mume keepActive;
    keepActive.observer.observeCharScore(makeInfo(5));
    submitButton(keepActive, QStringLiteral("bw"), "buy 3");
    keepActive.flush();
    keepActive.line(QStringLiteral("You can't carry that many items."));
    keepActive.prompt();
    QCOMPARE(lastState(keepActive, "bw")["check"].toString(), QStringLiteral("due"));
    for (size_t i = 0; i < CommandList::MAX_COMMANDS; ++i) {
        keepActive.player(QStringLiteral("look"));
        keepActive.flush();
        keepActive.line(QStringLiteral("Room"), MudLineMarkEnum::ROOM);
        keepActive.prompt();
    }
    QVERIFY(keepActive.commands->stateOf(QStringLiteral("bw")).has_value());
    QCOMPARE(lastState(keepActive, "bw")["check"].toString(), QStringLiteral("due"));
    keepActive.clock += CommandList::QUIET_MS;
    keepActive.commands->expire();
    QCOMPARE(keepActive.sent.back(), QStringLiteral("info"));
    keepActive.flush();
    keepActive.quietLine(QStringLiteral("You have 4 gold."));
    keepActive.observer.observeCharScore(makeInfo(4));
    keepActive.quietPrompt();
    QCOMPARE(stateOf(keepActive, "bw"), QStringLiteral("done"));
    QCOMPARE(lastState(keepActive, "bw")["check"].toString(), QStringLiteral("confirmed"));

    Mume sentEvict;
    sentEvict.observer.observeCharScore(makeInfo(5));
    for (size_t i = 0; i < CommandList::MAX_COMMANDS; ++i) {
        submitButton(sentEvict, QStringLiteral("s%1").arg(i), "buy 3");
        sentEvict.flush();
    }
    submitButton(sentEvict, QStringLiteral("s-extra"), "buy 3");
    sentEvict.flush();
    QCOMPARE(stateOf(sentEvict, "s0"), QStringLiteral("unclear: list full"));
    QVERIFY(!lastState(sentEvict, "s0").contains("check"));
    sentEvict.clock += CommandList::QUIET_MS * 2;
    sentEvict.commands->expire();
    QVERIFY(!sentEvict.sent.contains(QStringLiteral("info")));

    Mume queueEvict;
    queueEvict.observer.observeCharScore(makeInfo(5));
    constexpr size_t half = CommandList::MAX_COMMANDS / 2;
    for (size_t i = 0; i < half; ++i) {
        submitButton(queueEvict, QStringLiteral("q%1").arg(i), "buy 3");
        queueEvict.flush();
        queueEvict.line(QStringLiteral("You can't carry that many items."));
        queueEvict.prompt();
    }
    submitButton(queueEvict, QStringLiteral("q-overflow-1"), "look");
    queueEvict.flush();
    QCOMPARE(lastState(queueEvict, "q0")["check"].toString(), QStringLiteral("inconclusive"));
    submitButton(queueEvict, QStringLiteral("q-overflow-2"), "look");
    queueEvict.flush();
    QVERIFY(!queueEvict.commands->stateOf(QStringLiteral("q0")).has_value());
    queueEvict.observer.observeShopDeal(deal(ShopDealKindEnum::BUY));
    submitButton(queueEvict, QStringLiteral("q0"), "buy 3");
    queueEvict.flush();
    queueEvict.line(QStringLiteral("You can't carry that many items."));
    queueEvict.prompt();
    QCOMPARE(lastState(queueEvict, "q0")["check"].toString(), QStringLiteral("no baseline"));
}

void TestCommandRunner::scriptLimitInteractionTest()
{
    const auto submitScript = [](Mume &mume,
                                 const char *const sender,
                                 const char *const id,
                                 const char *const text) {
        CommandRequest req;
        req.sender = QString::fromUtf8(sender);
        req.id = QString::fromUtf8(id);
        req.text = QString::fromUtf8(text);
        mume.commands->submit(req);
    };
    const auto findOp = [](const Mume &mume, const char *const status) -> QJsonObject {
        for (auto it = mume.ops.rbegin(); it != mume.ops.rend(); ++it) {
            if ((*it)["status"].toString() == QString::fromUtf8(status)) {
                return *it;
            }
        }
        return {};
    };

    Mume prio;
    prio.request(R"({"id":"d","action":"shop.sell","items":["helm","sword"]})");
    prio.flush();
    submitScript(prio, "script", "sc1", "say one");
    submitScript(prio, "action", "sc2", "say two");
    prio.flush();
    submitScript(prio, "script", "sc3", "say three");
    prio.requestQuiet(R"({"id":"qr","text":"prac"})");
    QCOMPARE(stateOf(prio, "sc3"), QStringLiteral("waiting: script limit"));
    QCOMPARE(stateOf(prio, "qr"), QStringLiteral("waiting: earlier command"));
    prio.line(QStringLiteral("You sell a helm."));
    prio.observer.observeShopDeal(deal(ShopDealKindEnum::SELL));
    prio.prompt();
    QCOMPARE(stateOf(prio, "d#1"), QStringLiteral("done"));
    QCOMPARE(stateOf(prio, "d#2"), QStringLiteral("waiting: earlier command"));
    QCOMPARE(stateOf(prio, "sc3"), QStringLiteral("waiting: script limit"));
    QVERIFY(!prio.sent.contains(QStringLiteral("sell sword")));
    QVERIFY(!prio.sent.contains(QStringLiteral("prac")));
    prio.line(QStringLiteral("You say 'one'"));
    prio.prompt();
    prio.flush();
    QCOMPARE(stateOf(prio, "sc3"), QStringLiteral("sent"));
    QVERIFY(prio.sent.contains(QStringLiteral("say three")));
    QVERIFY(!prio.sent.contains(QStringLiteral("sell sword")));
    QVERIFY(!prio.sent.contains(QStringLiteral("prac")));
    prio.line(QStringLiteral("You say 'two'"));
    prio.prompt();
    prio.line(QStringLiteral("You say 'three'"));
    prio.prompt();
    prio.flush();
    QCOMPARE(stateOf(prio, "d#2"), QStringLiteral("sent"));
    QVERIFY(!prio.sent.contains(QStringLiteral("prac")));
    prio.line(QStringLiteral("You sell a sword."));
    prio.observer.observeShopDeal(deal(ShopDealKindEnum::SELL));
    prio.prompt();
    QCOMPARE(findOp(prio, "done")["id"].toString(), QStringLiteral("d"));
    QVERIFY(!prio.sent.contains(QStringLiteral("prac")));
    prio.clock += CommandList::SETTLE_MS;
    prio.commands->expire();
    prio.flush();
    QCOMPARE(stateOf(prio, "qr"), QStringLiteral("sent"));

    Mume heldDrop;
    heldDrop.request(R"({"id":"s","action":"shop.sell","items":["helm","sword"]})");
    heldDrop.flush();
    submitScript(heldDrop, "script", "sc1", "say one");
    submitScript(heldDrop, "action", "sc2", "say two");
    heldDrop.flush();
    submitScript(heldDrop, "script", "scBad", "get helm");
    QCOMPARE(stateOf(heldDrop, "scBad"), QStringLiteral("waiting: script limit"));
    QVERIFY(findOp(heldDrop, "stopped").isEmpty());
    QCOMPARE(heldDrop.commands->drop(QStringLiteral("scBad")), CommandList::DropEnum::TAKEN_BACK);
    QCOMPARE(stateOf(heldDrop, "scBad"), QStringLiteral("dropped: taken back"));
    heldDrop.line(QStringLiteral("You sell a helm."));
    heldDrop.observer.observeShopDeal(deal(ShopDealKindEnum::SELL));
    heldDrop.prompt();
    heldDrop.line(QStringLiteral("You say 'one'"));
    heldDrop.prompt();
    heldDrop.line(QStringLiteral("You say 'two'"));
    heldDrop.prompt();
    heldDrop.flush();
    QCOMPARE(stateOf(heldDrop, "s#2"), QStringLiteral("sent"));
    heldDrop.line(QStringLiteral("You sell a sword."));
    heldDrop.observer.observeShopDeal(deal(ShopDealKindEnum::SELL));
    heldDrop.prompt();
    QCOMPARE(findOp(heldDrop, "done")["id"].toString(), QStringLiteral("s"));
    QVERIFY(findOp(heldDrop, "stopped").isEmpty());

    Mume heldDispatch;
    submitScript(heldDispatch, "script", "sc1", "say one");
    submitScript(heldDispatch, "action", "sc2", "say two");
    heldDispatch.flush();
    heldDispatch.request(R"({"id":"s","action":"shop.sell","items":["helm","sword"]})");
    heldDispatch.flush();
    submitScript(heldDispatch, "script", "scBad", "get helm");
    QCOMPARE(stateOf(heldDispatch, "scBad"), QStringLiteral("waiting: script limit"));
    QVERIFY(findOp(heldDispatch, "stopped").isEmpty());
    heldDispatch.line(QStringLiteral("You say 'one'"));
    heldDispatch.prompt();
    const QJsonObject stopped = findOp(heldDispatch, "stopped");
    QCOMPARE(stopped["id"].toString(), QStringLiteral("s"));
    QCOMPARE(stopped["reason"].toString(), QStringLiteral("player input"));
    QCOMPARE(stopped["done"].toInt(), 0);
    QCOMPARE(stopped["unclear"].toInt(), 1);
    QCOMPARE(stopped["notSent"].toInt(), 1);
    QCOMPARE(stateOf(heldDispatch, "s#2"), QStringLiteral("dropped: cancelled"));
    heldDispatch.flush();
    QCOMPARE(stateOf(heldDispatch, "scBad"), QStringLiteral("sent"));
    QCOMPARE(heldDispatch.sent.back(), QStringLiteral("get helm"));

    Mume pgImm;
    pgImm.request(R"({"id":"t","action":"char.trophies"})");
    pgImm.flush();
    pgImm.pager(50);
    QVERIFY(pgImm.commands->pagerOwned());
    submitScript(pgImm, "script", "sc", "look");
    QVERIFY(pgImm.sent.size() >= 2);
    QCOMPARE(pgImm.sent.mid(pgImm.sent.size() - 2), (QStringList{"q", "look"}));
    QCOMPARE(findOp(pgImm, "stopped")["reason"].toString(), QStringLiteral("player input"));

    Mume pgDelay;
    pgDelay.requestQuiet(R"({"id":"q","text":"prac"})");
    pgDelay.flush();
    submitScript(pgDelay, "script", "sc1", "say one");
    submitScript(pgDelay, "action", "sc2", "say two");
    pgDelay.flush();
    pgDelay.clock += 100;
    pgDelay.quietPager(50);
    QVERIFY(pgDelay.commands->pagerOwned());
    submitScript(pgDelay, "script", "sc3", "look");
    QCOMPARE(stateOf(pgDelay, "sc3"), QStringLiteral("waiting: script limit"));
    QVERIFY(!pgDelay.sent.contains(QStringLiteral("q")));
    QVERIFY(!pgDelay.sent.contains(QStringLiteral("look")));
    pgDelay.clock += CommandList::STEP_TIMEOUT_MS - 100;
    pgDelay.commands->expire();
    QVERIFY(pgDelay.sent.size() >= 2);
    QCOMPARE(pgDelay.sent.mid(pgDelay.sent.size() - 2), (QStringList{"q", "look"}));
    QCOMPARE(findOp(pgDelay, "stopped")["reason"].toString(), QStringLiteral("player input"));

    Mume fight;
    submitScript(fight, "script", "sc1", "say one");
    submitScript(fight, "action", "sc2", "say two");
    fight.flush();
    fight.requestQuiet(R"({"id":"qa","text":"stat","auto":true})");
    submitScript(fight, "script", "sc3", "say three");
    QCOMPARE(stateOf(fight, "qa"), QStringLiteral("waiting: earlier command"));
    QCOMPARE(stateOf(fight, "sc3"), QStringLiteral("waiting: script limit"));
    fight.observer.observeSentToUserGmcp(
        GmcpMessage::fromRawBytes(QByteArray{R"(Char.Vitals {"opponent":"an orc"})"}));
    QCOMPARE(stateOf(fight, "qa"), QStringLiteral("dropped: fight"));
    QCOMPARE(stateOf(fight, "sc3"), QStringLiteral("waiting: script limit"));

    Mume emptyPager;
    emptyPager.request(R"({"id":"t","action":"char.trophies"})");
    emptyPager.flush();
    emptyPager.pager(50);
    QVERIFY(emptyPager.commands->pagerOwned());
    submitScript(emptyPager, "script", "e1", "");
    QVERIFY(emptyPager.sent.size() >= 2);
    QCOMPARE(emptyPager.sent.mid(emptyPager.sent.size() - 2), (QStringList{"q", ""}));
    QCOMPARE(findOp(emptyPager, "stopped")["reason"].toString(), QStringLiteral("player input"));

    Mume emptyDialog;
    emptyDialog.request(R"({"id":"d","action":"shop.sell","items":["helm","sword"]})");
    emptyDialog.flush();
    submitScript(emptyDialog, "script", "e2", "");
    QCOMPARE(findOp(emptyDialog, "stopped")["reason"].toString(), QStringLiteral("player input"));
    QCOMPARE(emptyDialog.sent.back(), QStringLiteral(""));

    Mume emptyThrottled;
    submitScript(emptyThrottled, "script", "sc1", "say one");
    submitScript(emptyThrottled, "action", "sc2", "say two");
    emptyThrottled.flush();
    const qsizetype beforeEmpty = emptyThrottled.sent.size();
    submitScript(emptyThrottled, "script", "e3", "");
    QCOMPARE(emptyThrottled.sent.size(), beforeEmpty);
}

namespace {
void answerMarker(Mume &game)
{
    QVERIFY(!game.sent.isEmpty() && game.sent.back().startsWith(QStringLiteral("info B")));
    game.flush();
    game.quietLine(game.sent.back().mid(5).replace(QStringLiteral("%l"), QStringLiteral("10")));
    game.quietPrompt();
}
} // namespace

void TestCommandRunner::markedTradeTest()
{
    const char *request = R"({"id":"read","action":"shop.list","bracket":true})";
    for (const int mode : {0, 1, 2}) {
        Mume game;
        game.request(request);
        answerMarker(game);
        QCOMPARE(game.sent.back(), QStringLiteral("list"));
        game.flush();
        game.prompt();
        QCOMPARE(game.sent.size(), 2);
        if (mode == 0) {
            game.line(QStringLiteral("Huh?!"));
        } else {
            game.line(QStringLiteral("You can buy:"));
            game.pager(40);
            QCOMPARE(game.sent.back(), QString{});
            game.flush();
            ShopList list;
            list.complete = mode == 2;
            game.observer.observeShopList(list);
        }
        game.prompt();
        QCOMPARE(game.status(), QStringLiteral("running"));
        QVERIFY(game.sent.first() != game.sent.back());
        answerMarker(game);
        QCOMPARE(game.status(), mode == 2 ? QStringLiteral("done") : QStringLiteral("failed"));
        QVERIFY(game.last()["processed"].toBool());
        QCOMPARE(game.last()["complete"].toBool(), mode == 2);
        QCOMPARE(game.last()["steps"].toInt(), 1);
        QCOMPARE(game.last()["done"].toInt(), mode == 2 ? 1 : 0);
        if (mode == 0) {
            QCOMPARE(game.last()["text"].toArray().at(0).toString(), QStringLiteral("Huh?!"));
        }
    }

    Mume value;
    value.request(R"({"id":"v","action":"shop.value","item":"2.jerkin","bracket":true})");
    answerMarker(value);
    value.flush();
    value.line(
        QStringLiteral("An armourer tells you 'Well ... I wouldn't give more than one silver and"));
    value.line(QStringLiteral("thirty-six copper for that.'"));
    value.prompt();
    answerMarker(value);
    QCOMPARE(value.status(), QStringLiteral("done"));
    QCOMPARE(value.last()["text"].toArray().size(), 2);
    QCOMPARE(value.ops[value.ops.size() - 2]["amountCopper"].toInt(), 136);

    for (const auto *read : {R"({"id":"g","action":"guild.list","bracket":true})",
                             R"({"id":"o","action":"inn.offer","bracket":true})",
                             R"({"id":"t","action":"char.trophies","bracket":true})"}) {
        Mume game;
        game.request(read);
        answerMarker(game);
        game.flush();
        if (game.sent.back() == QStringLiteral("prac")) {
            game.line(QStringLiteral("You have eleven practice sessions left."));
            game.observer.observeGuildTeacher(GuildTeacher{});
        } else if (game.sent.back() == QStringLiteral("offer")) {
            game.line(QStringLiteral("Erienal tells you 'It will cost you 12 gold coins per day.'"));
            game.observer.observeInnOffer(InnOffer{});
        } else {
            game.line(QStringLiteral("Total kills: 12 (3 distinct)."));
            game.observer.observeCharTrophies(CharTrophies{});
        }
        game.prompt();
        answerMarker(game);
        QCOMPARE(game.status(), QStringLiteral("done"));
        QVERIFY(game.last()["processed"].toBool());
    }

    Mume timeout;
    timeout.request(request);
    answerMarker(timeout);
    timeout.flush();
    timeout.line(QStringLiteral("You can buy:"));
    timeout.observer.observeShopList(ShopList{});
    timeout.prompt();
    timeout.flush();
    timeout.clock += CommandList::STEP_TIMEOUT_MS;
    timeout.commands->expire();
    QCOMPARE(timeout.status(), QStringLiteral("failed"));
    QCOMPARE(timeout.reason(), QStringLiteral("timeout"));
    QVERIFY(!timeout.last()["processed"].toBool());
    QCOMPARE(timeout.sent.size(), 3);

    Mume interrupted;
    interrupted.request(request);
    answerMarker(interrupted);
    interrupted.flush();
    interrupted.player(QStringLiteral("north"));
    QCOMPARE(interrupted.status(), QStringLiteral("stopped"));
    QCOMPARE(interrupted.sent.size(), 3);
    QCOMPARE(interrupted.sent.back(), QStringLiteral("north"));
    QVERIFY(!interrupted.last()["processed"].toBool());

    Mume fallback;
    fallback.request(request);
    answerMarker(fallback);
    fallback.flush();
    fallback.line(QStringLiteral("You can buy:"));
    fallback.observer.observeShopList(ShopList{});
    fallback.prompt();
    answerMarker(fallback);
    fallback.request(R"({"id":"p","action":"shop.pieces","number":23,"bracket":true})");
    QCOMPARE(fallback.sent.back(), QStringLiteral("list 23"));
    fallback.flush();
    fallback.line(QStringLiteral("You can buy:"));
    ShopList wrong;
    wrong.piecesOf = 24;
    fallback.observer.observeShopList(wrong);
    fallback.prompt();
    QCOMPARE(fallback.status(), QStringLiteral("failed"));
    QVERIFY(!fallback.last()["processed"].toBool());
    QCOMPARE(fallback.sent.size(), 4);

    Mume unsafe;
    unsafe.request(R"({"id":"x","action":"shop.buy","number":1,"bracket":true})");
    QVERIFY(unsafe.sent.isEmpty());
    QCOMPARE(unsafe.status(), QStringLiteral("refused"));
}

void TestCommandRunner::markedDetailTest()
{
    const char *request
        = R"({"id":"c","text":"examine inventory.2.backpack","bracket":true,"container":true})";
    for (const int mode : {0, 1, 2, 3}) {
        Mume game;
        game.requestQuiet(request);
        answerMarker(game);
        QCOMPARE(game.sent.back(), QStringLiteral("examine inventory.2.backpack"));
        game.flush();
        game.quietLine(QStringLiteral("A backpack contains:"));
        game.quietLine(QStringLiteral("a lantern"));
        if (mode != 0) {
            ItemBlock block;
            block.kind = ItemBlockKindEnum::CONTAINER;
            block.target = mode == 1 ? QStringLiteral("inventory.1.backpack")
                                     : QStringLiteral("inventory.2.backpack");
            block.complete = mode != 2;
            game.observer.observeItemBlock(block);
        }
        game.quietPrompt();
        answerMarker(game);
        QCOMPARE(game.status(), mode == 3 ? QStringLiteral("done") : QStringLiteral("failed"));
        QVERIFY(game.last()["processed"].toBool());
        QCOMPARE(game.last()["complete"].toBool(), mode == 3);
        QCOMPARE(game.last()["lines"].toArray().size(), 2);
        game.requestQuiet(request);
        QCOMPARE(game.reason(), QStringLiteral("marker budget"));
        QCOMPARE(game.sent.size(), 3);
    }

    for (const auto *detail : {R"({"id":"s","text":"show 12","bracket":true})",
                               R"({"id":"e","text":"examine cloak","auto":true,"bracket":true})"}) {
        Mume game;
        game.requestQuiet(detail);
        answerMarker(game);
        game.flush();
        game.quietLine(QStringLiteral("A blue cloak."));
        game.quietPrompt();
        answerMarker(game);
        QCOMPARE(game.status(), QStringLiteral("done"));
        QCOMPARE(game.last()["lines"].toArray().size(), 1);
        QVERIFY(game.last()["processed"].toBool());
    }

    for (const auto *read : {R"({"id":"s","text":"stat","bracket":true})",
                             R"({"id":"s","text":"score","bracket":true})",
                             R"({"id":"s","text":"prac","bracket":true})"}) {
        Mume game;
        game.requestQuiet(read);
        answerMarker(game);
        game.flush();
        game.quietLine(QStringLiteral("Readout"));
        if (game.sent.back() == QStringLiteral("stat")) {
            game.observer.observeCharStat(CharStat{});
        } else if (game.sent.back() == QStringLiteral("score")) {
            CharScore score;
            score.reply = QStringLiteral("score");
            game.observer.observeCharScore(score);
        } else {
            game.observer.observeCharSkills(CharSkills{});
        }
        game.quietPrompt();
        answerMarker(game);
        QCOMPARE(game.status(), QStringLiteral("done"));
        QVERIFY(game.last()["processed"].toBool());
    }
}

QTEST_MAIN(TestCommandRunner)
