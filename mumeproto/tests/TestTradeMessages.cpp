// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 The MMapper Authors

#include "TestTradeMessages.h"

#include "../../mumetext/tests/FakeCommandList.h"
#include "mumeproto/GmcpMessage.h"
#include "mumeproto/TradeMessages.h"
#include "mumetext/TradeLines.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QtTest/QtTest>

// The trade packages' JSON, from what mumetext's TradeLinesTracker reads (its own tests are in
// mumetext/tests/TestTradeLines). The reply is copied from a log, the file named above it.

namespace {

/// Marks where MUME's prompt came in a transcript fed to feed().
const char *const PROMPT = "\x01prompt";

/// Feeds `lines` through `tracker`, the way TradeReaders does: a prompt at each PROMPT, a pager
/// for a line that is one, and gathers what came out.
NODISCARD TradeReplies feedInto(TradeLinesTracker &tracker,
                                const std::initializer_list<const char *> lines)
{
    TradeReplies all;
    for (const char *const line : lines) {
        const QString text = QString::fromUtf8(line);
        if (QByteArray{line} == QByteArray{PROMPT}) {
            all.append(tracker.receivePrompt());
        } else if (const std::optional<PagerLine> pager = parsePagerLine(text)) {
            tracker.receivePager(*pager);
        } else {
            all.append(tracker.receiveLine(text));
        }
    }
    return all;
}

NODISCARD TradeReplies feed(const std::initializer_list<const char *> lines)
{
    TradeLinesTracker tracker;
    return feedInto(tracker, lines);
}

NODISCARD QJsonObject json(const GmcpMessage &msg)
{
    return QJsonDocument::fromJson(msg.getJson()->toQByteArray()).object();
}

// powwow logs/archives/log-2005.10.26-01.18.32.txt:1044-1051
const std::initializer_list<const char *>
    g_helms{"You can buy:",
            "",
            " 470. forty-one blood-encrusted helms (flawless, new) up to 4 gold 17 silver.",
            " 513. fourteen great helms (flawless, new) up to 8 gold 15 silver.",
            "-----",
            " 636. thirty-two reinforced leather helms (flawless, new) up to 4 silver 41 copper.",
            "-----",
            " 728. fourteen pot helms (flawless, new) up to one gold 2 silver.",
            ""};

} // namespace

TestTradeMessages::TestTradeMessages() = default;
TestTradeMessages::~TestTradeMessages() = default;

void TestTradeMessages::messagesTest()
{
    TradeReplies r = feed(g_helms);
    r.append(feed({"An armourer tells you 'Here you have 38 gold and 18 silver coins for that.'",
                   "You sell a fine metal breastplate, a great helm.",
                   PROMPT}));
    TradeLinesTracker tracker;
    FakeCommandList commands;
    commands.attach(tracker);
    std::ignore = commands.add(QStringLiteral("list helm"));
    r.append(feedInto(tracker, g_helms));
    r.append(feedInto(tracker, {PROMPT}));
    QCOMPARE(r.lists.size(), size_t{1});

    const GmcpMessage listMsg = frontend_messages::makeShopList(r.lists.front());
    QCOMPARE(listMsg.getName().getStdStringUtf8(), std::string{"MMapper.Shop.List"});
    const QJsonObject list = json(listMsg);
    QCOMPARE(list["query"].toString(), QStringLiteral("helm"));
    QCOMPARE(list["complete"].toBool(), true);
    QCOMPARE(list["paged"].toBool(), false);
    const QJsonObject row = list["rows"].toArray().at(0).toObject();
    QCOMPARE(row["number"].toInteger(), 470);
    QCOMPARE(row["count"].toInteger(), 41);
    QCOMPARE(row["singular"].toString(), QStringLiteral("blood-encrusted helm"));
    QCOMPARE(row["priceCopper"].toInteger(), 9700);
    QCOMPARE(row["priceText"].toString(), QStringLiteral("4 gold 17 silver"));
    QVERIFY(list["text"].toString().startsWith(QStringLiteral("You can buy:")));

    QCOMPARE(r.deals.size(), size_t{1});
    const QJsonObject deal = json(frontend_messages::makeShopDeal(r.deals.front()));
    QCOMPARE(deal["kind"].toString(), QStringLiteral("sell"));
    QCOMPARE(deal["keeper"].toString(), QStringLiteral("An armourer"));
    QCOMPARE(deal["amountCopper"].toInteger(), 77800);
    QCOMPARE(deal["items"].toArray().size(), 2);

    GuildPractised refused;
    refused.refused = QStringLiteral("You have to stand in order to practice anything.");
    refused.text = refused.refused;
    const GmcpMessage practisedMsg = frontend_messages::makeGuildPractised(refused);
    QCOMPARE(practisedMsg.getType(), GmcpMessageTypeEnum::MMAPPER_GUILD_PRACTISED);
    const QJsonObject practised = json(practisedMsg);
    QVERIFY(practised.contains(QStringLiteral("refused")));
    QVERIFY(!practised.contains(QStringLiteral("used")));

    CharSkills skills;
    skills.sessionsLeft = 3;
    CharSkillRow skill;
    skill.name = QStringLiteral("Swim");
    skill.knowledge = QStringLiteral("Good");
    skill.trained = false;
    skill.skillClass = QStringLiteral("None");
    skills.rows.push_back(skill);
    const QJsonObject skillsJson = json(frontend_messages::makeCharSkills(skills));
    QCOMPARE(skillsJson["sessionsLeft"].toInteger(), 3);
    const QJsonObject skillRow = skillsJson["rows"].toArray().at(0).toObject();
    QCOMPARE(skillRow["class"].toString(), QStringLiteral("None"));
    QCOMPARE(skillRow["trained"].toBool(), false);
    QVERIFY(!skillRow.contains(QStringLiteral("mana")));

    GuildTeacher teacher;
    teacher.teacher = QStringLiteral("Erestor");
    teacher.kind = QStringLiteral("spells");
    teacher.rows.push_back(GuildRow{QStringLiteral("Portal"),
                                    0,
                                    22,
                                    0,
                                    QStringLiteral("Very hard"),
                                    QStringLiteral("Takes a long time to learn")});
    const QJsonObject teacherJson = json(frontend_messages::makeGuildTeacher(teacher));
    QCOMPARE(teacherJson["rows"].toArray().at(0).toObject()["most"].toInteger(), 22);
    QVERIFY(!teacherJson.contains(QStringLiteral("sessionsLeft")));

    InnOffer offer;
    offer.keeper = QStringLiteral("The shady innkeeper");
    offer.perDayCopper = 24594;
    const QJsonObject inn = json(frontend_messages::makeInnOffer(offer));
    QCOMPARE(inn["perDayCopper"].toInteger(), 24594);
    QCOMPARE(inn["retireAsksRepeat"].toBool(), false);
    QCOMPARE(frontend_messages::makeInnOffer(offer).getName().getStdStringUtf8(),
             std::string{"MMapper.Inn.Offer"});

    CharTrophies trophies;
    trophies.rows.push_back(TrophyRow{QStringLiteral("Tuunbaq"), 1, 1, true});
    trophies.paged = true;
    trophies.complete = false;
    const QJsonObject trop = json(frontend_messages::makeCharTrophies(trophies));
    QCOMPARE(trop["rows"].toArray().at(0).toObject()["player"].toBool(), true);
    QCOMPARE(trop["complete"].toBool(), false);
    QCOMPARE(frontend_messages::makeCharTrophies(trophies).getName().getStdStringUtf8(),
             std::string{"MMapper.Char.Trophies"});

    const GmcpMessage view = frontend_messages::makeViewText(
        ViewText{QStringLiteral("Help"), QStringLiteral("Text")});
    QCOMPARE(view.getName().getStdStringUtf8(), std::string{"MMapper.View.Text"});
    QCOMPARE(json(view)["title"].toString(), QStringLiteral("Help"));

    // The names of package B's messages resolve too.
    QCOMPARE(GmcpMessage{GmcpMessageName{"MMapper.Trade.Request"}}.getType(),
             GmcpMessageTypeEnum::MMAPPER_TRADE_REQUEST);
    QCOMPARE(GmcpMessage{GmcpMessageName{"mmapper.trade.cancel"}}.getType(),
             GmcpMessageTypeEnum::MMAPPER_TRADE_CANCEL);
    QCOMPARE(GmcpMessage{GmcpMessageTypeEnum::MMAPPER_TRADE_OPERATION}.getName().getStdStringUtf8(),
             std::string{"MMapper.Trade.Operation"});
    // And the quiet command's.
    QCOMPARE(GmcpMessage{GmcpMessageName{"MMapper.Input.Quiet"}}.getType(),
             GmcpMessageTypeEnum::MMAPPER_INPUT_QUIET);
    QVERIFY(GmcpMessage::fromRawBytes(QByteArray{R"(MMapper.Input.Quiet {"id":"k","text":"prac"})"})
                .isMMapperInputQuiet());
    QCOMPARE(GmcpMessage{GmcpMessageTypeEnum::MMAPPER_INPUT_REPLY}.getName().getStdStringUtf8(),
             std::string{"MMapper.Input.Reply"});
}

QTEST_MAIN(TestTradeMessages)
