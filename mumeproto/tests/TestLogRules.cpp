// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 The MMapper Authors

#include "TestLogRules.h"

#include "TestHost.h"
#include "TradeReaders.h"
#include "mumeproto/GmcpMessage.h"
#include "mumeproto/ImportantLog.h"
#include "mumeproto/LogRules.h"
#include "mumeproto/gameobserver.h"
#include "mumetext/CharFollowers.h"
#include "mumetext/CharLines.h"
#include "mumetext/CharNeeds.h"
#include "mumetext/ChunkFrame.h"
#include "mumetext/CombatLines.h"
#include "mumetext/ItemLines.h"
#include "mumetext/LineTags.h"
#include "mumetext/LoginLines.h"
#include "mumetext/TradeLines.h"
#include "mumetext/XmlElement.h"

#include <QElapsedTimer>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QtTest/QtTest>

namespace {

NODISCARD QByteArray rulesDoc(const char *const rules)
{
    return QByteArray{R"({"version":1,"rules":)"} + QByteArray{rules} + QByteArray{"}"};
}

NODISCARD QJsonObject object(const char *const json)
{
    return QJsonDocument::fromJson(QByteArray{json}).object();
}

NODISCARD LineTagSet tagsOf(const QStringList &names)
{
    LineTagSet tags;
    for (const QString &name : names) {
        const auto tag = lineTagFromName(name);
        if (tag.has_value()) {
            tags.insert(*tag);
        }
    }
    return tags;
}

NODISCARD LogLine lineOf(const QString &plain,
                         const QStringList &tags = {},
                         const QString &about = QStringLiteral("other"))
{
    LogLine line;
    line.plain = plain;
    line.tags = tagsOf(tags);
    line.about = about;
    return line;
}

NODISCARD bool matches(const QString &templateText, const QString &line)
{
    LogRuleSet rules;
    const QJsonObject rule{{"id", "d.template"}, {"priority", 5}, {"text", templateText}};
    const QJsonObject doc{{"version", 1}, {"rules", QJsonArray{rule}}};
    return rules.loadDefaults(QJsonDocument{doc}.toJson())
           && rules.classify(lineOf(line.trimmed()), LogContext{}).rule != nullptr;
}

NODISCARD QJsonObject payloadOf(const GmcpMessage &msg)
{
    const auto &json = msg.getJson();
    return json.has_value() ? QJsonDocument::fromJson(json->toQByteArray()).object()
                            : QJsonObject{};
}

NODISCARD GmcpMessage gmcp(const char *const raw)
{
    return GmcpMessage::fromRawBytes(QByteArray{raw});
}

/// The user layer kept in `host` (TestHost::saveUserRules()), with `host` keeping the edits.
void loadUser(LogRuleSet &rules, TestHost &host)
{
    mumeproto::HostUserRules kept = host.loadUserRules();
    rules.loadUser(kept.json,
                   kept.unreadable,
                   kept.file,
                   [&host](const QJsonObject &json, QString *const error) {
                       return host.saveUserRules(json, error);
                   });
}

/// The readers as MumeXmlParser::parse() drives them, and the record it makes of each chunk:
/// the same order, the same claims (see the `facts` lines there).
struct NODISCARD Tagging final
{
    GameObserver observer;
    TradeReaders readers{observer};
    CharLinesTracker chars;
    CharFollowersTracker followers;
    ItemBlockTracker items;
    LineTagger tagger;
    std::vector<LineFacts> records;

    void chunk(const bool goAhead,
               const QString &text,
               const bool inRoom = false,
               const bool description = false,
               const std::vector<XmlElement> &elements = {},
               const bool commOpen = false)
    {
        const MudChunk c = readers.beginChunk(goAhead, false, text);
        LineFacts facts;
        const bool wants = !c.hidden && c.kind != MudChunkKindEnum::TWIDDLER
                           && !c.plain.trimmed().isEmpty();
        if (c.kind == MudChunkKindEnum::PROMPT) {
            facts.tags.insert(LineTagEnum::PROMPT);
        } else if (c.kind == MudChunkKindEnum::PAGER) {
            facts.tags.insert(LineTagEnum::PAGER);
        }
        if (inRoom) {
            facts.tags.insert(LineTagEnum::ROOM);
            if (description) {
                facts.tags.insert(LineTagEnum::ROOM_DESC);
            }
        }
        if (const auto combat = parseCombatLine(c.plain)) {
            tagCombat(facts, *combat);
        }
        if (!goAhead) {
            std::ignore = items.receiveLine(c.plain);
            if (items.lastLineClaimed()) {
                tagItemLine(facts, items.lastLineOwner());
            }
            std::ignore = chars.receiveLine(c.plain);
            switch (chars.lastLineKind()) {
            case CharLineKindEnum::STAT:
                facts.tags.insert(LineTagEnum::STAT);
                break;
            case CharLineKindEnum::SCORE:
                facts.tags.insert(LineTagEnum::SCORE);
                break;
            case CharLineKindEnum::INFO:
                facts.tags.insert(LineTagEnum::INFO);
                break;
            case CharLineKindEnum::NONE:
                break;
            }
            if (followers.receiveLine(c.plain, 0).has_value()) {
                facts.tags.insert(LineTagEnum::FOLLOWERS);
            }
            readers.receiveLine(c.plain);
            if (readers.lastLineKind() == TradeLineKindEnum::SHOP) {
                facts.tags.insert(LineTagEnum::SHOP);
            }
        }
        if (c.kind == MudChunkKindEnum::PROMPT) {
            std::ignore = items.receivePrompt();
            std::ignore = chars.receivePrompt();
            std::ignore = followers.receivePrompt(0);
            readers.receivePrompt();
        }
        if (!goAhead && parseItemEvent(c.plain)) {
            facts.tags.insert(LineTagEnum::ITEM);
        }
        if (!goAhead && parseNeedLine(c.plain)) {
            if (facts.kind.isEmpty()) {
                facts.kind = QStringLiteral("affect.need");
            }
        }
        if (!goAhead && facts.kind.isEmpty()) {
            const QString evKind = eventLineKindOf(c.plain);
            if (!evKind.isEmpty()) {
                facts.kind = evKind;
            }
        }
        if (!goAhead && isLoginBannerLine(c.plain)) {
            facts.tags.insert(LineTagEnum::LOGIN);
            if (facts.kind.isEmpty()) {
                facts.kind = QStringLiteral("login.banner");
            }
        }
        if (wants) {
            std::vector<XmlElement> made = elements;
            // As parse() does: someone coming or going on a plain line becomes a movement
            // element, unless markup already said what the line is.
            if (made.empty() && !goAhead && !inRoom) {
                QString plainLine = c.plain;
                if (auto movement = plainMovementElement(plainLine)) {
                    made.push_back(std::move(*movement));
                }
            }
            tagElements(facts, made);
            facts.text = text;
            facts.plain = c.plain.trimmed();
        }
        const auto finish = [this, wants, facts = std::move(facts), commOpen](const bool answer) {
            if (answer || !wants) {
                return;
            }
            for (LineFacts &record : tagger.finish(facts, commOpen)) {
                records.push_back(std::move(record));
            }
        };
        if (c.held) {
            readers.hold(c, QuietTrafficEnum::REPLY, finish);
        } else {
            finish(false);
        }
        readers.endChunk();
    }
    void line(const QString &text) { chunk(false, text + QStringLiteral("\n")); }
    void prompt() { chunk(true, QStringLiteral("o HP:Fine>")); }
    NODISCARD QStringList tagsOfLast() const
    {
        return records.empty() ? QStringList{} : records.back().tags.names();
    }
};

} // namespace

void TestLogRules::templateTest()
{
    QVERIFY(matches("<N> pats you on the head.", "Kili pats you on the head."));
    QVERIFY(matches("<N> pats you on the head.", "  Kili pats you on the head.  "));
    // Anchored at both ends.
    QVERIFY(!matches("<N> pats you on the head.", "Kili pats you on the head. Again."));
    QVERIFY(!matches("You flee <O>.", "Then You flee west."));
    // `*` is anything; a run of spaces any whitespace.
    QVERIFY(matches("The sun * east.", "The sun rises in the east."));
    QVERIFY(matches("You  flee <O>.", "You flee\t west."));
    QVERIFY(!matches("You flee <O>.", "Youflee west."));
    // `\` takes the next character as it is: a star, a placeholder's bracket.
    QVERIFY(matches("\\*<N>\\* is dead! R.I.P.", "*an Orc* is dead! R.I.P."));
    QVERIFY(!matches("\\*<N>\\* is dead! R.I.P.", "an Orc is dead! R.I.P."));
    QVERIFY(matches("a \\<N> b", "a <N> b"));
    QVERIFY(!matches("a \\<N> b", "a Kili b"));
    // Regular expression characters are literal.
    QVERIFY(matches("(buh) [x] 1+1?", "(buh) [x] 1+1?"));
    QVERIFY(!matches("1+1?", "11"));
    // Numbers and quoted words.
    QVERIFY(matches("You have <#> gold.", "You have 1,234 gold."));
    QVERIFY(!matches("You have <#> gold.", "You have many gold."));
    QVERIFY(matches("<N> says '<Q>'", "Kili says 'hi there'"));
    QVERIFY(!matches("<N> says '<Q>'", "Kili says 'it's'"));
    QVERIFY(!compileLogTemplate("   ").has_value());

    // What the index keys on.
    const auto first = compileLogTemplate("You flee <O>.");
    QCOMPARE(first->firstWord, QStringLiteral("You"));
    QVERIFY(first->lastWord.isEmpty());
    const auto last = compileLogTemplate("<N> pats you on the head.");
    QVERIFY(last->firstWord.isEmpty());
    QCOMPARE(last->lastWord, QStringLiteral("head."));
    QCOMPARE(compileLogTemplate("Ok.")->firstWord, QStringLiteral("Ok."));
}

void TestLogRules::precedenceTest()
{
    TestHost host;
    LogRuleSet rules;
    QVERIFY(rules.loadDefaults(rulesDoc(R"([
        {"id":"d.say","tags":["comm.say"],"priority":6},
        {"id":"d.text","text":"<N> says '<Q>'","priority":3},
        {"id":"d.fight","text":"<N> says '<Q>'","when":{"inFight":true},"priority":5},
        {"id":"d.long","text":"Kili says '<Q>'","priority":7},
        {"id":"d.newer","text":"<N> says '<Q>'","priority":4},
        {"id":"d.regex","regex":"tells the group","priority":8},
        {"id":"d.not","tags":["comm"],"notTags":["comm.say"],"priority":1}])")));
    loadUser(rules, host);
    const QStringList say{QStringLiteral("comm"), QStringLiteral("comm.say")};
    const LogContext calm;
    LogContext fight;
    fight.inFight = true;

    // A line no rule knows: 2, no rule.
    QCOMPARE(rules.classify(lineOf("Something odd."), calm).priority, 2);
    QVERIFY(rules.classify(lineOf("Something odd."), calm).rule == nullptr);
    // Tags only.
    QCOMPARE(rules.classify(lineOf("Bob sings."), calm).priority, 2);
    QCOMPARE(rules.classify(lineOf("Bob mumbles.", say), calm).rule->id, QStringLiteral("d.say"));
    // notTags.
    QCOMPARE(rules.classify(lineOf("Bob shouts.", {QStringLiteral("comm")}), calm).priority, 1);
    // A text rule beats a tags-only one; of equal texts, the newer.
    QCOMPARE(rules.classify(lineOf("Bob says 'x'", say), calm).rule->id, QStringLiteral("d.newer"));
    // The longer literal text.
    QCOMPARE(rules.classify(lineOf("Kili says 'x'", say), calm).rule->id, QStringLiteral("d.long"));
    // More `when` conditions beat the longer text.
    QCOMPARE(rules.classify(lineOf("Kili says 'x'", say), fight).rule->id,
             QStringLiteral("d.fight"));
    // A regex is unanchored.
    QCOMPARE(rules.classify(lineOf("Kili tells the group 'heal'"), calm).priority, 8);

    // A default switched off.
    QVERIFY(rules.deleteRule(QStringLiteral("d.newer")).ok);
    QCOMPARE(rules.disabled(), QStringList{QStringLiteral("d.newer")});
    QCOMPARE(rules.classify(lineOf("Bob says 'x'", say), calm).rule->id, QStringLiteral("d.text"));

    // The user's layer beats the defaults, even a tags-only rule of the user's.
    const auto edit = rules.setRule(object(R"({"tags":["comm.say"],"priority":9})"),
                                    QStringLiteral("2026-10-10T21:04:00Z"));
    QVERIFY(edit.ok);
    QCOMPARE(edit.id, QStringLiteral("u1"));
    QCOMPARE(rules.classify(lineOf("Kili says 'x'", say), fight).priority, 9);
    // Within the user's layer, the same order.
    QVERIFY(rules
                .setRule(object(R"({"text":"Kili says '<Q>'","priority":10,"route":"screen"})"),
                         QStringLiteral("2026-10-10T21:05:00Z"))
                .ok);
    const LogResult kili = rules.classify(lineOf("Kili says 'x'", say), fight);
    QCOMPARE(kili.priority, 10);
    QCOMPARE(kili.route, LogRouteEnum::SCREEN);
    QCOMPARE(kili.rule->id, QStringLiteral("u2"));
    // Replacing a rule by its id.
    QVERIFY(rules
                .setRule(object(R"({"id":"u2","text":"Kili says '<Q>'","priority":1})"),
                         QStringLiteral("2026-10-10T21:06:00Z"))
                .ok);
    QCOMPARE(rules.userRules().size(), size_t{2});
    QCOMPARE(rules.classify(lineOf("Kili says 'x'", say), fight).priority, 1);
    // Deleting a user rule.
    QVERIFY(rules.deleteRule(QStringLiteral("u2")).ok);
    QCOMPARE(rules.classify(lineOf("Kili says 'x'", say), fight).priority, 9);
}

void TestLogRules::whenTest()
{
    LogRuleSet rules;
    QVERIFY(rules.loadDefaults(rulesDoc(R"([
        {"id":"d.grouped","text":"Help!","when":{"grouped":true},"priority":7},
        {"id":"d.low","text":"Ouch.","when":{"hpBelow":0.5},"priority":6},
        {"id":"d.you","tags":["combat"],"when":{"who":["you","group"]},"priority":4},
        {"id":"d.blow","tags":["combat.blow"],"priority":0},
        {"id":"d.swim","text":"Glub.","when":{"swimming":true},"priority":9},
        {"id":"d.tag","tags":["no.such.tag"],"priority":9}])")));
    LogContext context;
    QCOMPARE(rules.classify(lineOf("Help!"), context).priority, 2);
    context.grouped = true;
    QCOMPARE(rules.classify(lineOf("Help!"), context).priority, 7);
    QCOMPARE(rules.classify(lineOf("Ouch."), context).priority, 2);
    context.hpFraction = 0.4;
    QCOMPARE(rules.classify(lineOf("Ouch."), context).priority, 6);
    const QStringList blow{QStringLiteral("combat"), QStringLiteral("combat.blow")};
    QCOMPARE(rules.classify(lineOf("An orc hits Bob.", blow), context).priority, 0);
    QCOMPARE(rules.classify(lineOf("An orc hits you.", blow, QStringLiteral("you")), context)
                 .priority,
             4);
    QCOMPARE(rules.classify(lineOf("An orc hits Kili.", blow, QStringLiteral("group")), context)
                 .priority,
             4);
    // A state MMapper does not know: loaded, listed, never matched.
    QCOMPARE(rules.classify(lineOf("Glub."), context).priority, 2);
    const QJsonArray inactive = rules.toRulesJson()["inactive"].toArray();
    QCOMPARE(inactive.size(), 2);
    QCOMPARE(inactive.at(0).toObject()["id"].toString(), QStringLiteral("d.swim"));
    QCOMPARE(inactive.at(0).toObject()["reason"].toString(), QStringLiteral("when.swimming"));
    QCOMPARE(inactive.at(1).toObject()["reason"].toString(), QStringLiteral("tag.no.such.tag"));
    QCOMPARE(rules.toRulesJson()["defaults"].toInt(), 6);
}

void TestLogRules::sunriseTest()
{
    // Whether the room is outdoors is the game's to know (FEAT.423 decision 4): a rule that asks
    // for it is ranked as if it did not, in both builds, so the troll's sunrise reaches the game
    // at its priority, and the rule is not inactive.
    LogRuleSet rules;
    QVERIFY(rules.loadDefaults(rulesDoc(R"([
        {"id":"d.sun","text":"The sun rises in the east.","priority":3},
        {"id":"d.sun.troll","text":"The sun rises in the east.",
         "when":{"race":["troll"],"outdoors":true},"priority":10,"route":"screen"}])")));
    QVERIFY(rules.toRulesJson()["inactive"].toArray().isEmpty());
    LogContext troll;
    troll.race = QStringLiteral("troll");
    const LogResult sunrise = rules.classify(lineOf("The sun rises in the east."), troll);
    QCOMPARE(sunrise.priority, 10);
    QCOMPARE(sunrise.route, LogRouteEnum::SCREEN);
    LogContext elf;
    elf.race = QStringLiteral("elf");
    QCOMPARE(rules.classify(lineOf("The sun rises in the east."), elf).priority, 3);
    // A race not known yet is no troll.
    QCOMPARE(rules.classify(lineOf("The sun rises in the east."), LogContext{}).priority, 3);
    // `outdoors` must still be a boolean.
    QVERIFY(!rules
                 .setRule(object(R"({"text":"Hot.","priority":1,"when":{"outdoors":"yes"}})"),
                          QStringLiteral("x"))
                 .ok);

    // Through the Log: the race from Char.StatusVars.
    TestHost host;
    std::vector<GmcpMessage> sent;
    ImportantLog log{[&sent](const GmcpMessage &msg) { sent.push_back(msg); }, host};
    log.loadDefaults(rulesDoc(R"([
        {"id":"d.sun.troll","text":"The sun rises in the east.",
         "when":{"race":["troll"],"outdoors":true},"priority":10,"route":"screen"}])"));
    log.receiveGmcp(gmcp(R"(Char.StatusVars {"name":"Ugluk","race":"Troll"})"));
    LineFacts facts;
    facts.plain = QStringLiteral("The sun rises in the east.");
    facts.text = facts.plain;
    facts.tags.insert(LineTagEnum::TEXT);
    log.receiveFacts(facts);
    QCOMPARE(sent.size(), size_t{1});
    QCOMPARE(payloadOf(sent.back())["priority"].toInt(), 10);
    QCOMPARE(payloadOf(sent.back())["route"].toString(), QStringLiteral("screen"));
    QCOMPARE(payloadOf(sent.back())["rule"].toString(), QStringLiteral("d.sun.troll"));
}

void TestLogRules::hpDropTest()
{
    TestHost host;
    std::vector<GmcpMessage> sent;
    ImportantLog log{[&sent](const GmcpMessage &msg) { sent.push_back(msg); }, host};
    log.loadDefaults(rulesDoc(R"([
        {"id":"d.drop","tags":["text"],"when":{"hpDrop":0.3},"priority":9}])"));
    LineFacts facts;
    facts.plain = QStringLiteral("You feel a sharp pain.");
    facts.text = facts.plain;
    facts.tags.insert(LineTagEnum::TEXT);

    log.receiveGmcp(gmcp(R"(Char.Vitals {"hp":100,"maxhp":100})"));
    log.receivePrompt();
    // Each line is ranked as it comes, with the hit points known then, measured from the last
    // prompt: a loss told after the line is the next line's.
    log.receiveGmcp(gmcp(R"(Char.Vitals {"hp":50})"));
    log.receiveFacts(facts);
    QCOMPARE(sent.size(), size_t{1});
    QCOMPARE(payloadOf(sent.back())["priority"].toInt(), 9);
    QCOMPARE(payloadOf(sent.back())["rule"].toString(), QStringLiteral("d.drop"));
    log.receivePrompt();
    // Measured from the previous prompt: a small loss now.
    log.receiveGmcp(gmcp(R"(Char.Vitals {"hp":45})"));
    log.receiveFacts(facts);
    QCOMPARE(sent.size(), size_t{2});
    QCOMPARE(payloadOf(sent.back())["priority"].toInt(), 2);
    QVERIFY(payloadOf(sent.back())["rule"].isNull());
}

void TestLogRules::rankedAtOnceTest()
{
    // No batching window (FEAT.423 decision 5): each line goes out as it is ranked, without a
    // prompt, a pager or a wait; a line ranked 0 does not, and still counts in `seq`.
    TestHost host;
    std::vector<GmcpMessage> sent;
    ImportantLog log{[&sent](const GmcpMessage &msg) { sent.push_back(msg); }, host};
    log.loadDefaults(rulesDoc(R"([{"id":"d.ok","text":"Ok.","priority":0}])"));
    const auto facts = [](const char *const plain) {
        LineFacts one;
        one.plain = QString::fromUtf8(plain);
        one.text = one.plain;
        one.tags.insert(LineTagEnum::TEXT);
        return one;
    };
    log.receiveFacts(facts("A crow caws."));
    QCOMPARE(sent.size(), size_t{1});
    QCOMPARE(payloadOf(sent.back())["seq"].toInt(), 1);
    log.receiveFacts(facts("Ok."));
    QCOMPARE(sent.size(), size_t{1});
    log.receiveFacts(facts("A wolf howls."));
    QCOMPARE(sent.size(), size_t{2});
    QCOMPARE(payloadOf(sent.back())["seq"].toInt(), 3);
    QCOMPARE(payloadOf(sent.back())["plain"].toString(), QStringLiteral("A wolf howls."));
    // MUME's pager line itself is ranked like any other, and closes nothing.
    LineFacts pager = facts("[ Return to continue, (q)uit, (r)efresh, (b)ack, or page number ]");
    pager.tags.insert(LineTagEnum::PAGER);
    log.receiveFacts(pager);
    QCOMPARE(sent.size(), size_t{3});
}

void TestLogRules::errorCodesTest()
{
    const QString now = QStringLiteral("2026-10-10T21:04:00Z");
    TestHost host;
    LogRuleSet rules;
    QVERIFY(rules.loadDefaults(rulesDoc("[]")));
    loadUser(rules, host);
    for (const char *const bad : {R"({"text":"Ok."})",
                                  R"({"text":"Ok.","priority":11})",
                                  R"({"text":"Ok.","priority":2.5})",
                                  R"({"text":"","priority":1})",
                                  R"({"regex":"Ok","priority":1})",
                                  R"({"priority":1})",
                                  R"({"tags":["no.such"],"priority":1})",
                                  R"({"text":"Ok.","priority":1,"route":"sky"})",
                                  R"({"text":"Ok.","priority":1,"when":{"swimming":true}})",
                                  R"({"text":"Ok.","priority":1,"when":{"hpBelow":3}})",
                                  R"({"text":"Ok.","regex":"Ok","priority":1})"}) {
        const auto edit = rules.setRule(object(bad), now);
        QVERIFY2(!edit.ok, bad);
        QCOMPARE(edit.error, QStringLiteral("invalid-rule"));
    }
    QCOMPARE(rules.deleteRule(QStringLiteral("d.none")).error, QStringLiteral("invalid-rule"));
    QCOMPARE(host.rulesSaved, 0);

    // Storage that cannot keep them (the GUI's file in a folder that is a file).
    TestHost full;
    full.refuse = QStringLiteral("Cannot make the folder");
    LogRuleSet stuck;
    QVERIFY(stuck.loadDefaults(rulesDoc(R"([{"id":"d.ok","text":"Ok.","priority":0}])")));
    loadUser(stuck, full);
    const auto unwritable = stuck.setRule(object(R"({"text":"Ok.","priority":1})"), now);
    QCOMPARE(unwritable.error, QStringLiteral("unwritable"));
    QCOMPARE(unwritable.message, QStringLiteral("Cannot make the folder"));
    QVERIFY(stuck.userRules().empty());
    QCOMPARE(stuck.deleteRule(QStringLiteral("d.ok")).error, QStringLiteral("unwritable"));
    QVERIFY(stuck.disabled().isEmpty());

    // A newer file.
    TestHost newer;
    newer.rules.json = R"({"version":2,"rules":[]})";
    LogRuleSet future;
    loadUser(future, newer);
    QCOMPARE(future.setRule(object(R"({"text":"Ok.","priority":1})"), now).error,
             QStringLiteral("newer-file"));
    QCOMPARE(future.deleteRule(QStringLiteral("u1")).error, QStringLiteral("newer-file"));

    // And the same through the package, with the request's id.
    ImportantLog log{[](const GmcpMessage &) {}, full};
    log.loadDefaults(rulesDoc("[]"));
    log.loadUserRules();
    const auto reply = log.handle(
        gmcp(R"(MMapper.Log.SetRule {"requestId":"r5","rule":{"text":"Ok.","priority":1}})"), true);
    QCOMPARE(reply.toClient.size(), size_t{1});
    const QJsonObject saved = payloadOf(reply.toClient.front());
    QCOMPARE(reply.toClient.front().getName().toQString(), QStringLiteral("MMapper.Log.RuleSaved"));
    QCOMPARE(saved["requestId"].toString(), QStringLiteral("r5"));
    QCOMPARE(saved["ok"].toBool(), false);
    QCOMPARE(saved["error"].toString(), QStringLiteral("unwritable"));
    QVERIFY(!reply.rulesChanged);
    const auto invalid
        = log.handle(gmcp(R"(MMapper.Log.SetRule {"requestId":"r6","rule":{"priority":1}})"), true);
    QCOMPARE(payloadOf(invalid.toClient.front())["error"].toString(),
             QStringLiteral("invalid-rule"));
    QCOMPARE(payloadOf(invalid.toClient.front())["requestId"].toString(), QStringLiteral("r6"));
}

void TestLogRules::saveLoadTest()
{
    // The user's layer is kept where the host keeps it, in MMapper's format, after every edit;
    // a host that kept it gives it back at the next start.
    TestHost host;
    host.rules.file = QStringLiteral("/somewhere/MMapper-log-rules.json");
    const QByteArray defaults = rulesDoc(R"([{"id":"d.ok","text":"Ok.","priority":0}])");
    LogRuleSet rules;
    QVERIFY(rules.loadDefaults(defaults));
    loadUser(rules, host);
    QVERIFY(
        rules
            .setRule(object(R"({"text":"<N> pats you on the head.","priority":1,"note":"kept"})"),
                     QStringLiteral("2026-10-10T21:04:00Z"))
            .ok);
    QCOMPARE(host.rulesSaved, 1);
    QVERIFY(rules
                .setRule(object(R"({"tags":["comm.social"],"priority":0,"when":{"grouped":true}})"),
                         QStringLiteral("2026-10-10T21:05:00Z"))
                .ok);
    QVERIFY(rules.deleteRule(QStringLiteral("d.ok")).ok);
    QCOMPARE(host.rulesSaved, 3);

    const QJsonObject file = QJsonDocument::fromJson(host.rules.json).object();
    QCOMPARE(file["version"].toInt(), 1);
    QCOMPARE(file["disabled"].toArray().size(), 1);
    QCOMPARE(file["rules"].toArray().size(), 2);
    const QJsonObject first = file["rules"].toArray().at(0).toObject();
    QCOMPARE(first["id"].toString(), QStringLiteral("u1"));
    QCOMPARE(first["created"].toString(), QStringLiteral("2026-10-10T21:04:00Z"));
    QCOMPARE(first["note"].toString(), QStringLiteral("kept"));
    // MMapper.Log.Rules names where they are kept, where the host has a file.
    QCOMPARE(rules.toRulesJson()["file"].toString(),
             QStringLiteral("/somewhere/MMapper-log-rules.json"));

    LogRuleSet again;
    QVERIFY(again.loadDefaults(defaults));
    loadUser(again, host);
    QCOMPARE(again.userRules().size(), size_t{2});
    QCOMPARE(again.userRules().at(1).id, QStringLiteral("u2"));
    QCOMPARE(again.disabled(), QStringList{QStringLiteral("d.ok")});
    QCOMPARE(again.toRulesJson()["user"].toArray(), rules.toRulesJson()["user"].toArray());
    QCOMPARE(again.classify(lineOf("Kili pats you on the head."), LogContext{}).priority, 1);
    QCOMPARE(again.classify(lineOf("Ok."), LogContext{}).priority, 2);
    // The next rule is named after the highest.
    QCOMPARE(again.setRule(object(R"({"text":"Ok.","priority":3})"), QStringLiteral("x")).id,
             QStringLiteral("u3"));

    // A host without a file (the core) keeps them in memory: no `file` in Log.Rules, and a
    // layer set without any storage stays in memory too.
    TestHost core;
    LogRuleSet memory;
    QVERIFY(memory.loadDefaults(defaults));
    loadUser(memory, core);
    QVERIFY(memory.setRule(object(R"({"text":"Ok.","priority":3})"), QStringLiteral("x")).ok);
    QVERIFY(!memory.toRulesJson().contains(QStringLiteral("file")));
    LogRuleSet bare;
    QVERIFY(bare.loadDefaults(defaults));
    QVERIFY(bare.setRule(object(R"({"text":"Ok.","priority":3})"), QStringLiteral("x")).ok);
    QCOMPARE(bare.userRules().size(), size_t{1});
    QVERIFY(!bare.toRulesJson().contains(QStringLiteral("file")));
}

void TestLogRules::newerFileTest()
{
    const QByteArray future
        = R"({"version":2,"future":true,"rules":[{"id":"u1","text":"Ok.","priority":5}]})";
    TestHost host;
    host.rules.json = future;
    LogRuleSet rules;
    QVERIFY(rules.loadDefaults(rulesDoc(R"([{"id":"d.ok","text":"Ok.","priority":0}])")));
    loadUser(rules, host);
    QVERIFY(rules.newerFile());
    // Read and used...
    QCOMPARE(rules.classify(lineOf("Ok."), LogContext{}).priority, 5);
    QCOMPARE(rules.toRulesJson()["fileVersion"].toInt(), 2);
    // ...and never written.
    QCOMPARE(rules.setRule(object(R"({"text":"Hi.","priority":1})"), QStringLiteral("x")).error,
             QStringLiteral("newer-file"));
    QCOMPARE(rules.deleteRule(QStringLiteral("d.ok")).error, QStringLiteral("newer-file"));
    QCOMPARE(host.rules.json, future);
    QCOMPARE(host.rulesSaved, 0);
}

void TestLogRules::unreadableTest()
{
    // Kept rules that cannot be read, by the host or as JSON, are left as they are: edits are
    // refused rather than overwrite them.
    for (const bool byHost : {true, false}) {
        TestHost host;
        if (byHost) {
            host.rules.unreadable = QStringLiteral("Permission denied");
        } else {
            host.rules.json = "{not json";
        }
        LogRuleSet rules;
        QVERIFY(rules.loadDefaults(rulesDoc(R"([{"id":"d.ok","text":"Ok.","priority":0}])")));
        loadUser(rules, host);
        QVERIFY(rules.userRules().empty());
        const auto edit = rules.setRule(object(R"({"text":"Hi.","priority":1})"),
                                        QStringLiteral("x"));
        QCOMPARE(edit.error, QStringLiteral("unwritable"));
        QCOMPARE(rules.deleteRule(QStringLiteral("d.ok")).error, QStringLiteral("unwritable"));
        QCOMPARE(host.rulesSaved, 0);
    }
}

void TestLogRules::suggestTest()
{
    const QStringList kili{QStringLiteral("Kili")};
    QCOMPARE(suggestLogTemplate("Kili tells you 'meet me at 5'", kili),
             QStringLiteral("<N> tells you '<Q>'"));
    QCOMPARE(suggestLogTemplate("*an Orc* hits you hard and shatters it.", {}),
             QStringLiteral("<N> hits you hard and shatters it."));
    QCOMPARE(suggestLogTemplate("474/474 hits, 80/80 mana, and 154/154 moves.", {}),
             QStringLiteral("<#>/<#> hits, <#>/<#> mana, and <#>/<#> moves."));
    QCOMPARE(suggestLogTemplate("You have 1,234 gold coins.", {}),
             QStringLiteral("You have <#> gold coins."));
    // A name inside a longer word stays; "you" is never a name.
    QCOMPARE(suggestLogTemplate("Kilian waves at you.",
                                {QStringLiteral("Kili"), QStringLiteral("you")}),
             QStringLiteral("Kilian waves at you."));
    // The longest name first.
    QCOMPARE(suggestLogTemplate("Kili Oakenshield nods.",
                                {QStringLiteral("Kili"), QStringLiteral("Kili Oakenshield")}),
             QStringLiteral("<N> nods."));
    // Template characters in the line are escaped, and the template matches the line.
    const QString odd = QStringLiteral(R"(A * star and a \ and <N>.)");
    const QString escaped = suggestLogTemplate(odd, {});
    QCOMPARE(escaped, QStringLiteral(R"(A \* star and a \\ and \<N>.)"));
    QVERIFY(matches(escaped, odd));
    QVERIFY(matches(suggestLogTemplate("Kili tells you 'x'", kili), "Bob tells you 'y'"));
}

void TestLogRules::performanceTest()
{
    // 2000 rules of the shapes users and the defaults make, ranked against 10,000 lines.
    QJsonArray array;
    for (int i = 0; i < 2000; ++i) {
        QJsonObject rule;
        rule["id"] = QStringLiteral("d.p%1").arg(i);
        rule["priority"] = i % 11;
        switch (i % 5) {
        case 0:
            rule["text"] = QStringLiteral("Word%1 strikes <N> with <O>.").arg(i);
            break;
        case 1:
            rule["text"] = QStringLiteral("<N> looks at you strangely%1.").arg(i);
            break;
        case 2:
            rule["text"] = QStringLiteral("<N> sings%1 <O>").arg(i);
            break;
        case 3:
            rule["text"] = QStringLiteral("<N> tells you 'code %1 <Q>'").arg(i);
            rule["when"] = QJsonObject{{"grouped", true}};
            break;
        default:
            rule["text"] = QStringLiteral("The <O> of %1 falls.").arg(i);
            break;
        }
        array.append(rule);
    }
    for (const char *const tag : {"room", "prompt", "comm.tell", "comm.say", "combat.blow"}) {
        array.append(QJsonObject{{"id", QStringLiteral("d.t.%1").arg(tag)},
                                 {"tags", QJsonArray{tag}},
                                 {"priority", 0}});
    }
    QJsonObject doc;
    doc["version"] = 1;
    doc["rules"] = array;
    LogRuleSet rules;
    QVERIFY(rules.loadDefaults(QJsonDocument{doc}.toJson()));

    std::vector<LogLine> lines;
    for (int i = 0; i < 10000; ++i) {
        switch (i % 6) {
        case 0:
            lines.push_back(
                lineOf(QStringLiteral("Word%1 strikes Kili with a sword.").arg(i % 2000)));
            break;
        case 1:
            lines.push_back(lineOf(QStringLiteral("Kili looks at you strangely%1.").arg(i % 2000)));
            break;
        case 2:
            lines.push_back(lineOf(QStringLiteral("Kili tells you 'code %1 now'").arg(i % 2000),
                                   {QStringLiteral("comm"), QStringLiteral("comm.tell")}));
            break;
        case 3:
            lines.push_back(lineOf(QStringLiteral("The grey wolf of %1 falls.").arg(i % 2000)));
            break;
        case 4:
            lines.push_back(lineOf(QStringLiteral("A dirty uruk barely slashes your body."),
                                   {QStringLiteral("combat"), QStringLiteral("combat.blow")},
                                   QStringLiteral("you")));
            break;
        default:
            lines.push_back(lineOf(QStringLiteral("You see nothing special about line %1.").arg(i),
                                   {QStringLiteral("room")}));
            break;
        }
    }
    LogContext context;
    context.grouped = true;
    QElapsedTimer timer;
    timer.start();
    int64_t sum = 0;
    for (const LogLine &line : lines) {
        sum += rules.classify(line, context).priority;
    }
    const qint64 ms = timer.elapsed();
    qInfo() << "2000 rules x 10000 lines:" << ms << "ms";
    QVERIFY(sum > 0);
    QVERIFY2(ms < 2000, qPrintable(QStringLiteral("%1 ms").arg(ms)));
    // And they matched what they should.
    QCOMPARE(rules.classify(lineOf("Word10 strikes Kili with a sword."), context).rule->id,
             QStringLiteral("d.p10"));
    QCOMPARE(rules.classify(lineOf("Kili sings7 a song"), context).rule->id, QStringLiteral("d.p7"));
}

void TestLogRules::editPerformanceTest()
{
    QFile file{QStringLiteral(MMAPPER_LOG_RULES_JSON)};
    QVERIFY(file.open(QIODevice::ReadOnly));
    LogRuleSet rules;
    QVERIFY(rules.loadDefaults(file.readAll()));
    QElapsedTimer timer;
    timer.start();
    for (int i = 0; i < 40; ++i) {
        QVERIFY(rules
                    .setRule(QJsonObject{{"id", "u1"},
                                         {"priority", i % 11},
                                         {"text", "A grey warbler sings <O>."}},
                             QString{})
                    .ok);
    }
    const qint64 ms = timer.elapsed();
    qInfo() << "40 edited rules:" << ms << "ms";
    QVERIFY2(ms < 1500, qPrintable(QStringLiteral("%1 ms").arg(ms)));
    QCOMPARE(rules.classify(lineOf("A grey warbler sings loudly."), LogContext{}).priority, 39 % 11);
}

void TestLogRules::longLineTest()
{
    const QString text = QStringLiteral("<N> '<Q> a <Q> a <Q> a <Q> a <Q> b");
    const QString first = QStringLiteral("Kili '") + QStringLiteral("a ").repeated(450);
    QVERIFY(matches(text, first + QStringLiteral("' and 'one a two a three a four a five b")));
    QVERIFY(!matches(text, first + QStringLiteral("' and 'one a two a three a four b")));
}

void TestLogRules::priorityRangeTest()
{
    QString error;
    for (const char *const json : {R"({"text":"a","priority":1e300})",
                                   R"({"text":"a","priority":-1e300})",
                                   R"({"text":"a","priority":4294967301})",
                                   R"({"text":"a","priority":2.5})"}) {
        QVERIFY2(!LogRuleSet::parseRule(object(json), true, &error).has_value(), json);
    }
    QVERIFY(
        LogRuleSet::parseRule(object(R"({"text":"a","priority":10})"), true, &error).has_value());
}

void TestLogRules::nextIdTest()
{
    LogRuleSet rules;
    const auto add = [&rules](const QJsonObject &rule) { return rules.setRule(rule, QString{}).id; };
    QCOMPARE(add({{"id", "u2147483647"}, {"text", "a"}, {"priority", 1}}),
             QStringLiteral("u2147483647"));
    QCOMPARE(add({{"text", "b"}, {"priority", 1}}), QStringLiteral("u1"));
    QCOMPARE(add({{"id", "u999999999"}, {"text", "c"}, {"priority", 1}}),
             QStringLiteral("u999999999"));
    QCOMPARE(add({{"text", "d"}, {"priority", 1}}), QStringLiteral("u1000000000"));
    QCOMPARE(add({{"text", "e"}, {"priority", 1}}), QStringLiteral("u1000000001"));
}

void TestLogRules::shippedDefaultsTest()
{
    // The rules MMapper ships (Indemma's tools/research/log_rules_seed.py made them): every one
    // read, the table's priorities as section 37 has them.
    QFile file{QStringLiteral(MMAPPER_LOG_RULES_JSON)};
    QVERIFY(file.open(QIODevice::ReadOnly));
    const QByteArray json = file.readAll();
    const auto written = QJsonDocument::fromJson(json).object()["rules"].toArray().size();
    LogRuleSet rules;
    QVERIFY(rules.loadDefaults(json));
    QCOMPARE(static_cast<qsizetype>(rules.defaultCount()), written);
    for (const QJsonValue &inactive : rules.toRulesJson()["inactive"].toArray()) {
        // Only states MMapper does not know.
        QVERIFY2(inactive.toObject()["reason"].toString().startsWith(QStringLiteral("when.")),
                 qPrintable(inactive.toObject()["id"].toString()));
    }
    const LogContext calm;
    const auto rank = [&rules, &calm](const char *const plain, const QStringList &tags) {
        return rules.classify(lineOf(QString::fromUtf8(plain), tags), calm).priority;
    };
    QCOMPARE(rank("Kili tells you 'hi'", {QStringLiteral("comm"), QStringLiteral("comm.tell")}), 10);
    QCOMPARE(rank("Kili tells the group 'heal'",
                  {QStringLiteral("comm"), QStringLiteral("comm.gtell")}),
             10);
    QCOMPARE(rank("Kili narrates 'hi'", {QStringLiteral("comm"), QStringLiteral("comm.narrate")}),
             8);
    QCOMPARE(rank("Kili says 'hi'", {QStringLiteral("comm"), QStringLiteral("comm.say")}), 6);
    QCOMPARE(rank("Ok.", {QStringLiteral("text")}), 0);
    QCOMPARE(rank("The Prancing Pony", {QStringLiteral("room")}), 0);
    QCOMPARE(rank("o HP:Fine>", {QStringLiteral("prompt")}), 0);
    QCOMPARE(rank("A crow caws somewhere far away.", {QStringLiteral("text")}), 2);

    // Coming and going is not for the Log (the user, 2026-10-11), except a groupmate's own;
    // the player's own flee stays at 4, and a hidden enemy showing itself stays raised.
    const auto rankAbout =
        [&rules, &calm](const char *const plain, const QStringList &tags, const char *const about) {
            return rules
                .classify(lineOf(QString::fromUtf8(plain), tags, QString::fromUtf8(about)), calm)
                .priority;
        };
    QCOMPARE(rankAbout("A hungry warg has arrived from the north.",
                       {QStringLiteral("move")},
                       "other"),
             0);
    QCOMPARE(rankAbout("A hungry warg leaves south.", {QStringLiteral("move")}, "other"), 0);
    QCOMPARE(rankAbout("Kili has arrived from the north.", {QStringLiteral("move")}, "group"), 2);
    const QStringList flee{QStringLiteral("combat"), QStringLiteral("combat.flee")};
    QCOMPARE(rankAbout("A hungry warg panics, and attempts to flee.", flee, "other"), 0);
    QCOMPARE(rankAbout("Kili panics, and attempts to flee.", flee, "group"), 2);
    QCOMPARE(rankAbout("You flee head over heels.", flee, "you"), 4);
    QVERIFY(rankAbout("A hooded man leaves his hiding place.", {QStringLiteral("text")}, "other")
            >= 3);

    // 10,000 lines against them.
    QElapsedTimer timer;
    timer.start();
    for (int i = 0; i < 10000; ++i) {
        std::ignore = rank(i % 2 == 0 ? "A dirty uruk barely slashes your body."
                                      : "Kili tells you 'meet me at the ford'",
                           {QStringLiteral("text")});
    }
    qInfo() << rules.defaultCount() << "shipped rules x 10000 lines:" << timer.elapsed() << "ms";
}

void TestLogRules::reportedCombatLinesTest()
{
    // Lines the user saw in the Log while testing (2026-10-11): routine fighting, kills, an
    // arrival and equipment chatter, none of which belongs there. Each goes through the readers
    // as parse() drives them and is ranked by the shipped rules; only the bleeding stays.
    QFile file{QStringLiteral(MMAPPER_LOG_RULES_JSON)};
    QVERIFY(file.open(QIODevice::ReadOnly));
    LogRuleSet rules;
    QVERIFY(rules.loadDefaults(file.readAll()));
    LogContext fighting;
    fighting.inFight = true;
    const std::vector<std::pair<const char *, int>> lines{
        {"You slash Something's right foot and shatter it.", 0},
        {"You slash Something's right wing hard and shatter it.", 0},
        {"You receive your share of experience.", 0},
        {"Yes! You're beginning to get the idea.", 0},
        {"You hear Something's death cry as he collapses.", 0},
        {"Something is dead! R.I.P.", 0},
        {"You are already holding too much.", 0},
        {"You stop using a small wooden shield.", 0},
        {"You hold a torch.", 0},
        {"You light a torch.", 0},
        {"You strongly slash a rooster's body and shatter it.", 0},
        {"A Dúnadan soldier has arrived from the south.", 0},
        {"You swiftly dodge a rooster's attempt to hit you.", 0},
        {"Your attempt to slash a rooster fails.", 0},
        {"A Dúnadan soldier joins your fight.", 0},
        {"You bleed from open wounds.", 3},
        {"You slash a rooster's body and shatter it.", 0},
        {"A rooster is incapacitated and will slowly die, if not aided.", 0},
        {"You hear a rooster's death cry", 0},
    };
    QStringList wrong;
    for (const auto &[raw, expected] : lines) {
        Tagging tagging;
        const QString text = QString::fromUtf8(raw);
        tagging.line(text);
        QCOMPARE(tagging.records.size(), size_t{1});
        LogLine line;
        line.plain = tagging.records.back().plain;
        line.tags = tagging.records.back().tags;
        line.about = tagging.records.back().about == LineAboutEnum::YOU ? QStringLiteral("you")
                                                                        : QStringLiteral("other");
        const auto result = rules.classify(line, fighting);
        if (result.priority != expected) {
            wrong << text + QStringLiteral(" | tags: ") + tagging.tagsOfLast().join(u',')
                         + QStringLiteral(" | priority ") + QString::number(result.priority)
                         + QStringLiteral(" by ")
                         + (result.rule ? result.rule->id : QStringLiteral("none"));
        }
    }
    QVERIFY2(wrong.isEmpty(), qPrintable(wrong.join(u'\n')));
}

void TestLogRules::unifiedKindsAndNoLeaksTest()
{
    QFile file{QStringLiteral(MMAPPER_LOG_RULES_JSON)};
    QVERIFY(file.open(QIODevice::ReadOnly));
    LogRuleSet rules;
    QVERIFY(rules.loadDefaults(file.readAll()));
    QCOMPARE(rules.toRulesJson()["inactive"].toArray().size(), 0);

    const LogContext calm;
    const auto rankParsed = [&rules, &calm](const QString &raw, const QString &aboutOverride = {}) {
        Tagging tagging;
        tagging.line(raw);
        LogLine line;
        line.plain = tagging.records.back().plain;
        line.tags = tagging.records.back().tags;
        line.kind = tagging.records.back().kind;
        line.about = !aboutOverride.isEmpty()
                         ? aboutOverride
                         : (tagging.records.back().about == LineAboutEnum::YOU
                                ? QStringLiteral("you")
                                : QStringLiteral("other"));
        return rules.classify(line, calm);
    };

    QVERIFY(rankParsed(QStringLiteral("You feel less protected.")).priority >= 3);
    QVERIFY(rankParsed(QStringLiteral("The light of Aman fades away from you.")).priority >= 3);
    QVERIFY(rankParsed(QStringLiteral("You are paralyzed!")).priority >= 3);
    QVERIFY(rankParsed(QStringLiteral("You feel yourself exposed.")).priority >= 3);
    QVERIFY(rankParsed(QStringLiteral("The detect invisible wears off.")).priority >= 3);
    QVERIFY(rankParsed(QStringLiteral("An orc sends you sprawling with a powerful bash.")).priority
            >= 3);
    QVERIFY(rankParsed(QStringLiteral(
                           "An orc's fireball completely envelops you, causing infernal pain."))
                .priority
            >= 3);
    QVERIFY(rankParsed(QStringLiteral("The light of your torch is becoming faint...")).priority
            >= 3);

    const LogResult fled = rankParsed(QStringLiteral("You flee head over heels."));
    QCOMPARE(fled.priority, 4);
    QCOMPARE(fled.route, LogRouteEnum::LOG);

    const LogResult tiredRide = rankParsed(QStringLiteral("You are too exhausted to ride."));
    QVERIFY(tiredRide.rule == nullptr || tiredRide.rule->id != QStringLiteral("d.s.flee_failed"));
    QCOMPARE(rankParsed(QStringLiteral("You are on a 3 day streak!")).priority, 0);
    QCOMPARE(rankParsed(QStringLiteral("You are not thirsty.")).priority, 0);
    QCOMPARE(rankParsed(QStringLiteral("You call for the irongate to be opened.")).priority, 0);
    QCOMPARE(rankParsed(QStringLiteral(
                            "You have the uneasy impression that a pair of unseen eyes are scrutinising you from the closed gate."))
                 .priority,
             0);
    QCOMPARE(rankParsed(QStringLiteral("The sun sets beyond the rooftops of Fornost.")).priority, 0);

    QCOMPARE(eventLineKindOf(QStringLiteral("You feel a hidden presence.")),
             QStringLiteral("room.ambush"));
    QCOMPARE(eventLineKindOf(QStringLiteral(
                 "You shudder while An orc attempts to force his will upon you.")),
             QStringLiteral("combat.charm.attempt"));
    QCOMPARE(eventLineKindOf(QStringLiteral(
                 "Your equipment has been confiscated to cover the cost.")),
             QStringLiteral("session.rent_confiscated"));
    QCOMPARE(eventLineKindOf(QStringLiteral("Unread messages:")),
             QStringLiteral("news.unread"));

    LogLine ambush = lineOf("You feel a hidden presence.", {QStringLiteral("text")});
    ambush.kind = QStringLiteral("room.ambush");
    const LogResult ambushRes = rules.classify(ambush, calm);
    QCOMPARE(ambushRes.priority, 4);
    QCOMPARE(ambushRes.route, LogRouteEnum::SCREEN);

    QCOMPARE(rankParsed(QStringLiteral("Alas, you cannot go that way...")).priority, 0);
    QCOMPARE(rankParsed(QStringLiteral("Wimpy set to: 18")).priority, 0);
    const LogResult hungry = rankParsed(QStringLiteral("You are hungry."));
    QCOMPARE(hungry.priority, 0);
    QVERIFY(hungry.rule != nullptr);
    QCOMPARE(hungry.rule->id, QStringLiteral("d.k.affect.need"));
    QCOMPARE(rankParsed(QStringLiteral("A rooster crows from the west.")).priority, 0);
    QCOMPARE(rankParsed(QStringLiteral("A hungry warg is dead! R.I.P.")).priority, 0);
    QCOMPARE(rankParsed(QStringLiteral("Woden begins some strange incantations..."),
                        QStringLiteral("group"))
                 .priority,
             0);
    QVERIFY(rankParsed(QStringLiteral("An orc begins some strange incantations..."),
                       QStringLiteral("other"))
                .priority
            >= 3);

    LogLine roomWolf = lineOf("A grey wolf is here, snarling aggressively.",
                              {QStringLiteral("room")});
    QCOMPARE(rules.classify(roomWolf, calm).priority, 0);

    LogLine statHp = lineOf("127/430 hits, 21/55 mana, and 157/160 moves.",
                            {QStringLiteral("stat")});
    QCOMPARE(rules.classify(statHp, calm).priority, 0);

    LogLine quietItems = lineOf("<worn on body>       a blue shirt (used)",
                                {QStringLiteral("quiet"), QStringLiteral("items")},
                                "other");
    QCOMPARE(rules.classify(quietItems, calm).priority, 0);

    LogLine weatherLine = lineOf("The moon disappears beyond the western horizon.",
                                 {QStringLiteral("weather")});
    QCOMPARE(rules.classify(weatherLine, calm).priority, 0);

    LogContext trollCtx;
    trollCtx.race = QStringLiteral("troll");
    LogLine trollSun = lineOf("The sun rises in the east.", {QStringLiteral("weather")});
    QCOMPARE(rules.classify(trollSun, trollCtx).priority, 4);

    LogLine keeperTell = lineOf("The innkeeper tells you 'It will cost you 20 copper pennies per day.'",
                                {QStringLiteral("comm"), QStringLiteral("comm.tell"), QStringLiteral("inn")});
    keeperTell.kind = QStringLiteral("inn.keeper_tell");
    QCOMPARE(rules.classify(keeperTell, calm).priority, 0);

    LogLine openIrongate = lineOf("An experienced D\xc3\xbanadan officer opens the irongate.",
                                  {QStringLiteral("door")});
    QCOMPARE(rules.classify(openIrongate, calm).priority, 4);
    LogLine closeIrongate = lineOf("An experienced D\xc3\xbanadan officer closes the irongate.",
                                   {QStringLiteral("door")});
    QCOMPARE(rules.classify(closeIrongate, calm).priority, 4);
    QCOMPARE(rankParsed(QStringLiteral("Unread messages:")).priority, 0);
    QCOMPARE(rankParsed(QStringLiteral("Tundur the Lamplighter lights a street-lamp.")).priority, 0);

    QVERIFY(rules
                .setRule(QJsonObject{{"text", "<worn on body> a blue shirt (used)"},
                                     {"priority", 5}},
                         QString{})
                .ok);
    QCOMPARE(rules.classify(quietItems, calm).priority, 5);

    LogRuleSet regexEdge;
    QVERIFY(regexEdge.loadDefaults(R"({"version":1,"rules":[
      {"id":"r.cls","regex":"foo[]|bar]|baz","priority":5},
      {"id":"r.ci","regex":"alpha|(?i)Beta","priority":6}
    ]})"));
    QCOMPARE(regexEdge.classify(lineOf("foo]"), calm).priority, 5);
    QCOMPARE(regexEdge.classify(lineOf("BETA"), calm).priority, 6);
}

void TestLogRules::proofreadRulesTest()
{
    QFile file{QStringLiteral(MMAPPER_LOG_RULES_JSON)};
    QVERIFY(file.open(QIODevice::ReadOnly));
    LogRuleSet rules;
    QVERIFY(rules.loadDefaults(file.readAll()));
    QCOMPARE(rules.toRulesJson()["inactive"].toArray().size(), 0);

    const LogContext calm;
    LogContext grouped;
    grouped.grouped = true;
    LogContext orc;
    orc.race = QStringLiteral("orc");
    LogContext troll;
    troll.race = QStringLiteral("troll");
    LogContext man;
    man.race = QStringLiteral("man");

    const auto rankParsed = [&rules](const QString &raw,
                                     const LogContext &ctx,
                                     const QString &aboutOverride = {},
                                     const std::initializer_list<LineTagEnum> extraTags = {}) {
        Tagging tagging;
        tagging.line(raw);
        LogLine line;
        line.plain = tagging.records.back().plain;
        line.tags = tagging.records.back().tags;
        for (const LineTagEnum tag : extraTags) {
            line.tags.insert(tag);
        }
        line.kind = tagging.records.back().kind;
        line.about = !aboutOverride.isEmpty()
                         ? aboutOverride
                         : (tagging.records.back().about == LineAboutEnum::YOU
                                ? QStringLiteral("you")
                                : QStringLiteral("other"));
        return rules.classify(line, ctx);
    };

    const auto colourSpray = rankParsed(
        QStringLiteral("An orc sprays you with piercing rays of many-coloured light."), calm);
    QCOMPARE(colourSpray.priority, 4);
    QCOMPARE(colourSpray.rule->id, QStringLiteral("d.s.spell_dmg_you"));

    const auto bolt = rankParsed(
        QStringLiteral("A shaman sends a lightning bolt at you, you stagger from the impact."),
        calm);
    QCOMPARE(bolt.priority, 4);
    QCOMPARE(bolt.rule->id, QStringLiteral("d.s.spell_dmg_you"));

    const auto drain = rankParsed(
        QStringLiteral("A wight drains you of energy, and you feel weaker."), calm);
    QCOMPARE(drain.priority, 3);
    QVERIFY(drain.rule->id == QStringLiteral("d.s.spell_debuff_you")
            || drain.rule->id == QStringLiteral("d.s.legs_heavy"));

    const auto blind = rankParsed(
        QStringLiteral("An orc utters the word 'noselacri'"), calm);
    QCOMPARE(blind.priority, 4);
    QCOMPARE(blind.rule->id, QStringLiteral("d.k.combat.cast.done.other"));

    const auto flash = rankParsed(QStringLiteral("A bright flash of light stuns you!"), calm);
    QCOMPARE(flash.priority, 4);
    QCOMPARE(flash.rule->id, QStringLiteral("d.s.stun_blind"));

    const auto foresterYell = rankParsed(
        QStringLiteral("A tall forester yells loudly from the north 'Grim shash muk!' in Orkish."),
        calm,
        QStringLiteral("other"),
        {LineTagEnum::COMM, LineTagEnum::COMM_YELL});
    QCOMPARE(foresterYell.priority, 8);
    QCOMPARE(foresterYell.rule->id, QStringLiteral("d.tag.comm.yell"));

    const auto aim = rankParsed(
        QStringLiteral("A dark orkish archer is aiming a vicious bow at you."), calm);
    QCOMPARE(aim.priority, 4);
    QCOMPARE(aim.rule->id, QStringLiteral("d.k.combat.blow.aim.you"));

    const auto winch = rankParsed(QStringLiteral("A scout begins to winch his crossbow..."), calm);
    QCOMPARE(winch.priority, 3);
    QCOMPARE(winch.rule->id, QStringLiteral("d.s.ranged_ready"));

    for (const char *const doorLine : {"A brown-skinned orc opens the door.",
                                       "A brown-skinned orc closes the door.",
                                       "A brown-skinned orc locks the door.",
                                       "A brown-skinned orc unlocks the door.",
                                       "The door is opened from the other side."}) {
        const auto res = rankParsed(QString::fromUtf8(doorLine),
                                    calm,
                                    QStringLiteral("other"),
                                    {LineTagEnum::DOOR});
        QCOMPARE(res.priority, 4);
        QCOMPARE(res.rule->id, QStringLiteral("d.tag.door"));
    }

    const auto pick = rankParsed(
        QStringLiteral("Using his lockpicks, Grim tries to pick the lock of the door..."), calm);
    QCOMPARE(pick.priority, 3);
    QCOMPARE(pick.rule->id, QStringLiteral("d.s.door_action"));

    const auto bar = rankParsed(QStringLiteral("An uruk bars the gate."), calm);
    QCOMPARE(bar.priority, 3);
    QCOMPARE(bar.rule->id, QStringLiteral("d.s.door_action"));

    const auto skillfully = rankParsed(
        QStringLiteral("Gimli skillfully picks the lock of the door."), calm);
    QCOMPARE(skillfully.priority, 3);
    QCOMPARE(skillfully.rule->id, QStringLiteral("d.s.door_action"));

    const auto pickSword = rankParsed(QStringLiteral("Gimli tries to pick up a sword."), calm);
    QVERIFY(pickSword.rule == nullptr || pickSword.rule->id != QStringLiteral("d.s.door_action"));

    const auto barsWay = rankParsed(QStringLiteral("A boulder bars the way."), calm);
    QVERIFY(barsWay.rule == nullptr || barsWay.rule->id != QStringLiteral("d.s.door_action"));

    const auto gaveWay = rankParsed(QStringLiteral("The door gave away under the pressure."),
                                    calm,
                                    QStringLiteral("other"),
                                    {LineTagEnum::DOOR});
    QCOMPARE(gaveWay.priority, 4);
    QCOMPARE(gaveWay.rule->id, QStringLiteral("d.tag.door"));

    const auto blurred = rankParsed(QStringLiteral("The exit east seems to blur for a while."),
                                    calm,
                                    QStringLiteral("other"),
                                    {LineTagEnum::DOOR});
    QCOMPARE(blurred.priority, 4);
    QCOMPARE(blurred.rule->id, QStringLiteral("d.s.block_exit_blur"));

    const auto envelops = rankParsed(QStringLiteral("A wraith envelops you in cold flames."), calm);
    QCOMPARE(envelops.priority, 3);
    QCOMPARE(envelops.rule->id, QStringLiteral("d.s.spell_debuff_you"));

    const auto fightingYou = rankParsed(QStringLiteral("An orc is here, FIGHTING YOU."), calm);
    QCOMPARE(fightingYou.priority, 4);
    QCOMPARE(fightingYou.rule->id, QStringLiteral("d.s.approach_attack"));

    const auto fightingInRoom = rankParsed(QStringLiteral("An orc is here, FIGHTING YOU."),
                                           calm,
                                           QStringLiteral("other"),
                                           {LineTagEnum::ROOM});
    QCOMPARE(fightingInRoom.priority, 0);
    QCOMPARE(fightingInRoom.rule->id, QStringLiteral("d.tag.room"));

    Tagging whoisTag;
    whoisTag.line(QStringLiteral("Balin is a male Firebeard."));
    whoisTag.line(QStringLiteral("A brown-skinned orc opens the door."));
    LogLine whoisLine;
    whoisLine.plain = whoisTag.records.at(0).plain;
    whoisLine.tags = whoisTag.records.at(0).tags;
    whoisLine.about = QStringLiteral("other");
    const auto whoisRes = rules.classify(whoisLine, calm);
    QCOMPARE(whoisRes.priority, 0);
    QCOMPARE(whoisRes.rule->id, QStringLiteral("d.tag.info"));
    LogLine afterWhoisDoor;
    afterWhoisDoor.plain = whoisTag.records.at(1).plain;
    afterWhoisDoor.tags = whoisTag.records.at(1).tags;
    afterWhoisDoor.tags.insert(LineTagEnum::DOOR);
    afterWhoisDoor.about = QStringLiteral("other");
    const auto afterWhoisRes = rules.classify(afterWhoisDoor, calm);
    QCOMPARE(afterWhoisRes.priority, 4);
    QCOMPARE(afterWhoisRes.rule->id, QStringLiteral("d.tag.door"));

    LogLine doorAndInfo = afterWhoisDoor;
    doorAndInfo.tags.insert(LineTagEnum::INFO);
    const auto doorInfoRes = rules.classify(doorAndInfo, calm);
    QCOMPARE(doorInfoRes.priority, 4);
    QCOMPARE(doorInfoRes.rule->id, QStringLiteral("d.tag.door"));

    const auto closedDoor = rankParsed(QStringLiteral("The door seems to be closed."),
                                       calm,
                                       QStringLiteral("other"),
                                       {LineTagEnum::DOOR});
    QCOMPARE(closedDoor.priority, 0);
    QCOMPARE(closedDoor.rule->id, QStringLiteral("d.k.combat.refused.door"));

    const auto alreadyOpen = rankParsed(QStringLiteral("It's already open!"), calm);
    QCOMPARE(alreadyOpen.priority, 0);
    QCOMPARE(alreadyOpen.rule->id, QStringLiteral("d.s.door_spam"));

    const auto horseFollow = rankParsed(QStringLiteral("A horse starts following you."), calm);
    QCOMPARE(horseFollow.priority, 0);
    QCOMPARE(horseFollow.rule->id, QStringLiteral("d.s.mount_follow"));

    const auto trainedFollow = rankParsed(
        QStringLiteral("A trained horse (my) starts following you."), calm);
    QCOMPARE(trainedFollow.priority, 0);
    QCOMPARE(trainedFollow.rule->id, QStringLiteral("d.s.mount_follow"));

    const auto eagleFollow = rankParsed(
        QStringLiteral("A mother eagle starts following you."), calm);
    QCOMPARE(eagleFollow.priority, 4);
    QCOMPARE(eagleFollow.rule->id, QStringLiteral("d.tag.followers"));

    const auto playerFollow = rankParsed(QStringLiteral("Gimli starts following you."), calm);
    QCOMPARE(playerFollow.priority, 3);
    QCOMPARE(playerFollow.rule->id, QStringLiteral("d.s.group_change"));

    const auto clearOrc = rankParsed(QStringLiteral("The clouds begin to disappear."), orc);
    QCOMPARE(clearOrc.priority, 3);
    QCOMPARE(clearOrc.rule->id, QStringLiteral("d.s.weather_clear"));

    const auto clearTroll = rankParsed(QStringLiteral("The clouds begin to disappear."), troll);
    QCOMPARE(clearTroll.priority, 3);
    QCOMPARE(clearTroll.rule->id, QStringLiteral("d.s.weather_clear"));

    const auto clearMan = rankParsed(QStringLiteral("The clouds begin to disappear."), man);
    QVERIFY(clearMan.rule == nullptr || clearMan.rule->id != QStringLiteral("d.s.weather_clear"));

    const auto mobStun = rankParsed(
        QStringLiteral("A goblin is stunned and will probably die soon."), calm);
    QVERIFY(mobStun.rule == nullptr || mobStun.rule->id != QStringLiteral("d.t.g0041"));

    const auto bashedGrouped = rankParsed(
        QStringLiteral("An orc sends you sprawling with a powerful bash."), grouped);
    QCOMPARE(bashedGrouped.priority, 4);
    QCOMPARE(bashedGrouped.rule->id, QStringLiteral("d.k.combat.bash.landed.you"));

    LogLine bashUntagged = lineOf("An orc sends you sprawling!", {QStringLiteral("text")}, "you");
    const auto bashedRaw = rules.classify(bashUntagged, grouped);
    QCOMPARE(bashedRaw.priority, 4);
    QCOMPARE(bashedRaw.rule->id, QStringLiteral("d.s.bashed_you"));

    const auto allyBashed = rankParsed(QStringLiteral("An orc sends Gimli sprawling!"), grouped);
    QCOMPARE(allyBashed.priority, 2);
    QCOMPARE(allyBashed.rule->id, QStringLiteral("d.s.bash_ally"));

    const auto mountCry = rankParsed(QStringLiteral("You hear a trained horse's death cry."), calm);
    QCOMPARE(mountCry.priority, 3);
    QCOMPARE(mountCry.rule->id, QStringLiteral("d.s.mount_died"));

    const auto mountCollapse = rankParsed(QStringLiteral("A trained horse collapses!"), calm);
    QCOMPARE(mountCollapse.priority, 3);
    QCOMPARE(mountCollapse.rule->id, QStringLiteral("d.s.mount_died"));

    const auto reboot = rankParsed(
        QStringLiteral("Reboot in 10 minutes called by Manwe (for no apparent reason)"), calm);
    QCOMPARE(reboot.priority, 3);
    QCOMPARE(reboot.rule->id, QStringLiteral("d.s.reboot"));

    const auto rebootOne = rankParsed(QStringLiteral("Reboot in 1 minute called by Manwe"), calm);
    QCOMPARE(rebootOne.priority, 3);
    QCOMPARE(rebootOne.rule->id, QStringLiteral("d.s.reboot"));

    const auto sleepy = rankParsed(QStringLiteral("You feel sleepy."), calm);
    QCOMPARE(sleepy.priority, 4);
    QCOMPARE(sleepy.rule->id, QStringLiteral("d.k.combat.self.sleepy"));

    const auto sleepyRaw = rules.classify(
        lineOf("You feel sleepy.", {QStringLiteral("text")}, "you"), calm);
    QCOMPARE(sleepyRaw.priority, 4);
    QCOMPARE(sleepyRaw.rule->id, QStringLiteral("d.s.asleep_spell"));

    for (const char *const itemLoss : {"Your root ring withers.",
                                       "You feel your stored spells grow weaker.",
                                       "Your familiar goes back from whence it came."}) {
        const auto res = rankParsed(QString::fromUtf8(itemLoss), calm);
        QCOMPARE(res.priority, 3);
        QCOMPARE(res.rule->id, QStringLiteral("d.s.item_loss"));
    }
}

void TestLogRules::roomTagsTest()
{
    Tagging t;
    t.chunk(false, QStringLiteral("The Prancing Pony\n"), true);
    t.chunk(false, QStringLiteral("A warm common room.\n"), true, true);
    QCOMPARE(t.records.size(), size_t{2});
    QCOMPARE(t.records.at(0).tags.names(), QStringList{QStringLiteral("room")});
    QCOMPARE(t.records.at(1).tags.names(),
             (QStringList{QStringLiteral("room"), QStringLiteral("room.desc")}));
    // A blank line makes no record.
    t.line(QString{});
    QCOMPARE(t.records.size(), size_t{2});
}

void TestLogRules::promptTagsTest()
{
    Tagging t;
    t.prompt();
    QCOMPARE(t.tagsOfLast(), QStringList{QStringLiteral("prompt")});
    t.line(QStringLiteral("Something happens."));
    QCOMPARE(t.tagsOfLast(), QStringList{QStringLiteral("text")});
}

void TestLogRules::blowTagsTest()
{
    Tagging t;
    t.line(QStringLiteral("A dirty uruk barely slashes your body."));
    QCOMPARE(t.tagsOfLast(),
             (QStringList{QStringLiteral("combat"),
                          QStringLiteral("combat.blow"),
                          QStringLiteral("combat.hit")}));
    QCOMPARE(t.records.back().about, LineAboutEnum::YOU);
    QCOMPARE(t.records.back().names, QStringList{QStringLiteral("A dirty uruk")});
}

void TestLogRules::shopAcrossPagerTest()
{
    Tagging t;
    t.line(QStringLiteral("You can buy:"));
    t.line(QString{});
    t.line(QStringLiteral(
        " 470. forty-one blood-encrusted helms (flawless, new) up to 4 gold 17 silver."));
    t.chunk(true, QStringLiteral("*** Return: continue, b: back, r: redisplay, q: quit (50%) *** "));
    t.line(QStringLiteral(" 513. fourteen great helms (flawless, new) up to 8 gold 15 silver."));
    t.line(QString{});
    t.prompt();
    QCOMPARE(t.records.size(), size_t{5});
    QCOMPARE(t.records.at(0).tags.names(), QStringList{QStringLiteral("shop")});
    QCOMPARE(t.records.at(1).tags.names(), QStringList{QStringLiteral("shop")});
    QCOMPARE(t.records.at(2).tags.names(), QStringList{QStringLiteral("pager")});
    // The list goes on after the pager.
    QCOMPARE(t.records.at(3).tags.names(), QStringList{QStringLiteral("shop")});
    QCOMPARE(t.records.at(4).tags.names(), QStringList{QStringLiteral("prompt")});
}

void TestLogRules::statBlockTest()
{
    Tagging t;
    t.line(QStringLiteral("OB: 60%, DB: 62%, PB: 60%, Armour: 66%. Wimpy: 120. Mood: wimpy."));
    t.line(QStringLiteral("Needed: 1,136,776 xp, 0 tp. Gold: 103. Alert: normal."));
    t.line(QString{});
    t.prompt();
    QCOMPARE(t.records.size(), size_t{3});
    QCOMPARE(t.records.at(0).tags.names(), QStringList{QStringLiteral("stat")});
    QCOMPARE(t.records.at(1).tags.names(), QStringList{QStringLiteral("stat")});
}

void TestLogRules::narrateJoinedTest()
{
    Tagging t;
    XmlElement narrate;
    narrate.tag = XmlTagEnum::NARRATE;
    narrate.text = QStringLiteral(
        "Kili narrates 'the orcs are at the ford, come quickly\nand bring rope'");
    t.chunk(false,
            QStringLiteral("Kili narrates 'the orcs are at the ford, come quickly\n"),
            false,
            false,
            {},
            true);
    QVERIFY(t.records.empty());
    t.chunk(false, QStringLiteral("and bring rope'\n"), false, false, {narrate}, false);
    QCOMPARE(t.records.size(), size_t{1});
    const LineFacts &record = t.records.front();
    QCOMPARE(record.plain,
             QStringLiteral(
                 "Kili narrates 'the orcs are at the ford, come quickly and bring rope'"));
    QCOMPARE(record.tags.names(),
             (QStringList{QStringLiteral("comm"), QStringLiteral("comm.narrate")}));
    QCOMPARE(record.names, QStringList{QStringLiteral("Kili")});
    QVERIFY(record.text.contains(QLatin1Char('\n')));

    // A group tell.
    XmlElement gtell;
    gtell.tag = XmlTagEnum::TELL;
    gtell.text = QStringLiteral("Kili tells the group 'heal'");
    t.chunk(false, QStringLiteral("Kili tells the group 'heal'\n"), false, false, {gtell});
    QCOMPARE(t.records.back().tags.names(),
             (QStringList{QStringLiteral("comm"), QStringLiteral("comm.gtell")}));
    QCOMPARE(t.records.back().about, LineAboutEnum::GROUP);
}

void TestLogRules::quietHiddenTest()
{
    Tagging t;
    t.prompt();
    const size_t before = t.records.size();
    t.readers.receiveQuietCommand(QuietCommandEnum::BEGIN, QStringLiteral("prac"));
    t.line(QStringLiteral("You have 0 practice sessions left."));
    t.prompt();
    QCOMPARE(t.records.size(), before);
    t.readers.receiveQuietCommand(QuietCommandEnum::END);
    t.line(QStringLiteral("You have 0 practice sessions left."));
    QCOMPARE(t.records.size(), before + 1);
}

void TestLogRules::examineEquipmentTest()
{
    // FIX.189 (Indemma): `exa melrandir` in the 2026-10-14 capture. Someone else's "is using:"
    // block is the reply the player asked for and reaches the Log with the condition line, in
    // order, once; the player's own `equipment` listing stays out (the inventory window has it).
    QFile file{QStringLiteral(MMAPPER_LOG_RULES_JSON)};
    QVERIFY(file.open(QIODevice::ReadOnly));
    const QByteArray defaults = file.readAll();

    const QStringList examined{
        QStringLiteral("Melrandir is in an excellent condition."),
        QStringLiteral("Melrandir is using:"),
        QStringLiteral("<wielded>            an engraved warhammer"),
        QStringLiteral("<used as shield>     a bejewelled oak staff; it has a soft glowing aura"),
        QStringLiteral("<worn on head>       a great helm (flawless)"),
        QStringLiteral("<worn around neck>   a plain scarf (satisfactory)"),
        QStringLiteral("<worn on belt>       a red ruby; it has a soft glowing aura"),
    };
    const QStringList own{
        QStringLiteral("You are using:"),
        QStringLiteral("<wielded>            a long sword"),
        QStringLiteral("<worn on body>       a leather jacket (flawless)"),
    };
    const auto logged = [&defaults](const QStringList &lines, const char *const group) {
        Tagging tagging;
        for (const QString &text : lines) {
            tagging.line(text);
        }
        tagging.line(QString{});
        tagging.prompt();
        std::vector<GmcpMessage> sent;
        TestHost host;
        ImportantLog log{[&sent](const GmcpMessage &msg) { sent.push_back(msg); }, host};
        log.loadDefaults(defaults);
        if (group != nullptr) {
            log.receiveGmcp(gmcp(QStringLiteral(R"(Group.Set [{"id":1,"name":"Ugluk","type":"you"},)"
                                                R"({"id":2,"name":"%1","type":"player"}])")
                                     .arg(QString::fromUtf8(group))
                                     .toUtf8()
                                     .constData()));
        }
        for (const LineFacts &facts : tagging.records) {
            log.receiveFacts(facts);
        }
        log.receivePrompt();
        std::vector<QJsonObject> out;
        for (const GmcpMessage &msg : sent) {
            if (msg.getName().toQString() == QStringLiteral("MMapper.Log.Line")) {
                out.push_back(payloadOf(msg));
            }
        }
        return out;
    };

    const auto other = logged(examined, nullptr);
    QStringList plains;
    for (const QJsonObject &line : other) {
        plains << line["plain"].toString();
    }
    QCOMPARE(plains, QStringList{examined.front()});

    const auto mate = logged(examined, "Melrandir");
    QCOMPARE(mate.size(), size_t{1});
    QCOMPARE(mate.front()["plain"].toString(), examined.front());

    QVERIFY(logged(own, nullptr).empty());

    LogRuleSet rules;
    QVERIFY(rules.loadDefaults(defaults));
    LogLine itemOther;
    itemOther.plain = examined.at(2);
    itemOther.tags.insert(LineTagEnum::ITEMS);
    itemOther.about = QStringLiteral("other");
    const LogResult otherRank = rules.classify(itemOther, LogContext{});
    QVERIFY(otherRank.rule != nullptr);
    QCOMPARE(otherRank.rule->id, QStringLiteral("d.tag.items.other"));
    QCOMPARE(otherRank.priority, 0);

    LogLine itemGroup = itemOther;
    itemGroup.about = QStringLiteral("group");
    const LogResult groupRank = rules.classify(itemGroup, LogContext{});
    QVERIFY(groupRank.rule != nullptr);
    QCOMPARE(groupRank.rule->id, QStringLiteral("d.tag.items.group"));
    QCOMPARE(groupRank.priority, 0);
}

QTEST_MAIN(TestLogRules)
