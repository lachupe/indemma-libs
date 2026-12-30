// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 The MMapper Authors

#include "mumeproto/CommandRunner.h"

#include "mumeproto/FrontendSubscriptions.h"
#include "mumeproto/TradeMessages.h"
#include "mumeproto/gameobserver.h"
#include "mumetext/MarkedInfo.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>

#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>

namespace {

NODISCARD std::optional<bool> boolOption(const QJsonObject &obj, const char *key)
{
    const QJsonValue value = obj.value(QLatin1String{key});
    if (value.isUndefined() || value.isNull()) {
        return false;
    }
    if (!value.isBool()) {
        return std::nullopt;
    }
    return value.toBool();
}

NODISCARD QString chompLine(QString line)
{
    while (!line.isEmpty()
           && (line.back() == QLatin1Char('\n') || line.back() == QLatin1Char('\r'))) {
        line.chop(1);
    }
    return line;
}

NODISCARD std::optional<QString> argumentOf(const QJsonValue &value)
{
    if (!value.isString()) {
        return std::nullopt;
    }
    const QString text = value.toString().trimmed();
    if (text.isEmpty() || text.size() > CommandRunner::MAX_ARGUMENT_CHARS) {
        return std::nullopt;
    }
    for (const QChar c : text) {
        if (c.category() == QChar::Other_Control) {
            return std::nullopt;
        }
    }
    return text;
}

NODISCARD std::optional<int64_t> integerOf(const QJsonValue &value,
                                           const int64_t lo,
                                           const int64_t hi)
{
    if (!value.isDouble()) {
        return std::nullopt;
    }
    const double d = value.toDouble();
    if (!(d >= static_cast<double>(lo) && d <= static_cast<double>(hi)) || d != std::floor(d)) {
        return std::nullopt;
    }
    return static_cast<int64_t>(d);
}

NODISCARD std::optional<int64_t> totalCopperOf(const CharScore &score)
{
    if (score.reply != QStringLiteral("info") || !score.complete
        || (!score.gold.has_value() && !score.silver.has_value() && !score.copper.has_value())) {
        return std::nullopt;
    }
    constexpr int64_t MAX_COINS = 1'000'000'000'000LL;
    const int64_t gold = score.gold.value_or(0);
    const int64_t silver = score.silver.value_or(0);
    const int64_t copper = score.copper.value_or(0);
    if (gold < 0 || silver < 0 || copper < 0 || gold > MAX_COINS || silver > MAX_COINS
        || copper > MAX_COINS) {
        return std::nullopt;
    }
    return gold * 2000 + silver * 100 + copper;
}

NODISCARD std::pair<int, std::map<QString, int>> inventorySnapshotOf(const ItemBlock &block)
{
    int total = 0;
    std::map<QString, int> items;
    for (const ListedItem &item : block.items) {
        const int count = std::max(0, item.count);
        if (total > std::numeric_limits<int>::max() - count) {
            total = std::numeric_limits<int>::max();
        } else {
            total += count;
        }
        if (!item.name.isEmpty()) {
            int &slot = items[item.name.toLower()];
            if (slot > std::numeric_limits<int>::max() - count) {
                slot = std::numeric_limits<int>::max();
            } else {
                slot += count;
            }
        }
    }
    return {total, std::move(items)};
}

NODISCARD bool inventoryGained(const std::map<QString, int> &before,
                               const std::map<QString, int> &after)
{
    for (const auto &[name, count] : after) {
        const auto it = before.find(name);
        if (count > (it == before.end() ? 0 : it->second)) {
            return true;
        }
    }
    return false;
}

NODISCARD bool isCheckableSender(const QString &sender)
{
    return sender == QStringLiteral("button") || sender == QStringLiteral("dialog");
}

NODISCARD bool isCheckableWords(const CommandTraits &traits)
{
    if (!traits.costs) {
        return false;
    }
    switch (traits.words) {
    case CommandWordsEnum::BUY:
    case CommandWordsEnum::SELL:
    case CommandWordsEnum::MEND:
    case CommandWordsEnum::RESIZE:
    case CommandWordsEnum::PRACTISE:
        return true;
    case CommandWordsEnum::ITEM:
        return traits.itemAction == QStringLiteral("give")
               || traits.itemAction == QStringLiteral("drop");
    case CommandWordsEnum::NONE:
    case CommandWordsEnum::LIST:
    case CommandWordsEnum::VALUE:
    case CommandWordsEnum::TEACHER:
    case CommandWordsEnum::OFFER:
    case CommandWordsEnum::RENT:
    case CommandWordsEnum::RETIRE:
    case CommandWordsEnum::QUIT:
    case CommandWordsEnum::TROPHIES:
    case CommandWordsEnum::READ:
    case CommandWordsEnum::ITEM_REFUSAL:
        break;
    }
    return false;
}

NODISCARD bool isActiveUnclearReason(const QString &reason)
{
    return reason == QStringLiteral("no answer") || reason == QStringLiteral("unknown answer")
           || reason == QStringLiteral("passed over")
           || reason == QStringLiteral("fits two commands");
}

NODISCARD bool isMutatingDeal(const ShopDealKindEnum kind)
{
    return kind == ShopDealKindEnum::BUY || kind == ShopDealKindEnum::SELL
           || kind == ShopDealKindEnum::MEND || kind == ShopDealKindEnum::RESIZE;
}

} // namespace

QString tradeStatusName(const TradeStatusEnum status)
{
    switch (status) {
    case TradeStatusEnum::RUNNING:
        return QStringLiteral("running");
    case TradeStatusEnum::DONE:
        return QStringLiteral("done");
    case TradeStatusEnum::REFUSED:
        return QStringLiteral("refused");
    case TradeStatusEnum::STOPPED:
        return QStringLiteral("stopped");
    case TradeStatusEnum::FAILED:
        return QStringLiteral("failed");
    case TradeStatusEnum::CANCELLED:
        return QStringLiteral("cancelled");
    }
    return QStringLiteral("failed");
}

GmcpMessage makeTradeOperation(const TradeOperationState &state)
{
    QJsonObject obj;
    obj["id"] = state.id;
    obj["action"] = state.action;
    obj["status"] = tradeStatusName(state.status);
    obj["step"] = state.step;
    obj["steps"] = state.steps;
    obj["reason"] = state.reason;
    obj["text"] = QJsonArray::fromStringList(state.text);
    obj["unanswered"] = state.unanswered;
    obj["done"] = state.done;
    obj["unclear"] = state.unclear;
    obj["notSent"] = state.notSent;
    if (state.processed) {
        obj["processed"] = true;
        obj["complete"] = state.status == TradeStatusEnum::DONE;
    }
    const QByteArray json = QJsonDocument{obj}.toJson(QJsonDocument::Compact);
    return GmcpMessage{GmcpMessageTypeEnum::MMAPPER_TRADE_OPERATION,
                       GmcpJson{QString::fromUtf8(json)}};
}

GmcpMessage makeQuietReply(const QuietReplyState &state)
{
    QJsonObject obj;
    obj["id"] = state.id;
    obj["text"] = state.text;
    obj["status"] = tradeStatusName(state.status);
    obj["reason"] = state.reason;
    obj["lines"] = QJsonArray::fromStringList(state.lines);
    obj["paged"] = state.paged;
    obj["complete"] = state.complete;
    if (state.processed) {
        obj["processed"] = true;
    }
    if (state.complete && !state.sheet.isEmpty()) {
        obj["sheet"] = state.sheet;
        if (state.status == TradeStatusEnum::DONE && !state.paged && state.checkpoint > 0
            && state.wireThrough >= state.checkpoint) {
            obj["checkpoint"] = static_cast<qint64>(state.checkpoint);
            obj["wireThrough"] = static_cast<qint64>(state.wireThrough);
        }
    }
    const QByteArray json = QJsonDocument{obj}.toJson(QJsonDocument::Compact);
    return GmcpMessage{GmcpMessageTypeEnum::MMAPPER_INPUT_REPLY, GmcpJson{QString::fromUtf8(json)}};
}

GmcpMessage makeQuietHidden(const QuietReplyState &state)
{
    QJsonObject obj;
    obj["kind"] = QStringLiteral("quiet.command");
    obj["id"] = state.id;
    obj["command"] = state.text;
    obj["count"] = static_cast<int>(state.lines.size());
    const QByteArray json = QJsonDocument{obj}.toJson(QJsonDocument::Compact);
    return GmcpMessage{GmcpMessageTypeEnum::MMAPPER_TERMINAL_HIDDEN,
                       GmcpJson{QString::fromUtf8(json)}};
}

CommandRunner::Bracket::Bracket(const int64_t until)
    : deadline{until}
    , marker{marked_info::boundary()}
{}

bool CommandRunner::markerBudget(const size_t reserved) const
{
    const auto recent = std::count_if(m_instantReads.begin(),
                                      m_instantReads.end(),
                                      [this](const int64_t at) {
                                          return m_commands.now() - at < INSTANT_WINDOW_MS;
                                      });
    return static_cast<size_t>(recent) + reserved <= MAX_INSTANT_READS;
}

bool CommandRunner::canBracket() const
{
    return !m_op && !questionHolds() && !m_commands.hasUnanswered()
           && m_commands.canContinueListing();
}

bool CommandRunner::questionHolds() const
{
    return m_questionOpen;
}

void CommandRunner::observeProof(const Proof proof, const bool complete)
{
    if (quiet() && m_op->replying && !m_op->marker() && m_op->proof == proof) {
        m_op->verified = true;
        m_op->incomplete |= !complete;
    }
}

void CommandRunner::observeTrade(const KindEnum kind, const bool complete)
{
    if (m_op && m_op->guardTrade && m_op->kind == kind && m_op->replying && !m_op->marker()) {
        m_op->incomplete |= !complete;
    }
}

CommandRunner::CommandRunner(GameObserver &observer, CommandList &commands, PublishFn publish)
    : m_observer{observer}
    , m_commands{commands}
    , m_publish{std::move(publish)}
{
    m_commands.setListener(this);
    m_observer.sig2_quietLine.connect(m_lifetime, [this](const QString &line) {
        if (capturing() && m_op->replying) {
            onQuietLine(line);
        }
    });
    m_observer.sig2_quietEnded.connect(m_lifetime, [this]() {
        if (capturing() && m_op->replying) {
            m_op->ended = true;
        }
    });
    m_observer.sig2_shopList.connect(m_lifetime, [this](const ShopList &list) {
        if (m_op && m_op->guardTrade && m_op->kind == KindEnum::SHOP_LIST) {
            const QString expected = m_op->commands.front().mid(5);
            const bool pieces = m_op->state.action == QStringLiteral("shop.pieces");
            const bool sameLot = pieces ? list.piecesOf == expected.toLongLong()
                                        : list.piecesOf == 0;
            observeTrade(KindEnum::SHOP_LIST,
                         list.complete && sameLot
                             && (list.query.isEmpty()
                                 || list.query.compare(expected, Qt::CaseInsensitive) == 0));
        }
    });
    m_observer.sig2_charTrophies.connect(m_lifetime, [this](const CharTrophies &list) {
        observeTrade(KindEnum::CHAR_TROPHIES, list.complete);
    });
    m_observer.sig2_charStat.connect(m_lifetime, [this](const CharStat &stat) {
        observeProof(Proof::STAT, stat.complete);
    });
    m_observer.sig2_charScore.connect(m_lifetime, [this](const CharScore &score) {
        if (score.reply == QStringLiteral("score")) {
            observeProof(Proof::SCORE, score.complete);
        }
        if (const auto copper = totalCopperOf(score)) {
            m_lastCopper = copper;
            if (quiet() && m_op->internal && m_op->replying
                && m_op->state.action == QStringLiteral("info")) {
                m_op->checkCopper = copper;
            }
        }
    });
    m_observer.sig2_itemBlock.connect(m_lifetime, [this](const ItemBlock &block) {
        if (block.kind == ItemBlockKindEnum::CONTAINER) {
            if (quiet() && m_op->proof == Proof::CONTAINER) {
                const auto selector = m_op->state.action.section(QLatin1Char(' '), 1).trimmed();
                observeProof(Proof::CONTAINER,
                             block.complete && !block.peek && block.target == selector.toLower());
            }
        } else if (!block.peek && block.owner == QStringLiteral("you")) {
            observeProof(block.kind == ItemBlockKindEnum::INVENTORY ? Proof::INVENTORY
                                                                    : Proof::EQUIPMENT,
                         block.complete);
        }
        if (block.kind == ItemBlockKindEnum::INVENTORY && !block.peek && block.complete) {
            auto [total, items] = inventorySnapshotOf(block);
            m_lastInventoryCount = total;
            m_lastInventory = items;
            if (quiet() && m_op->internal && m_op->replying
                && m_op->state.action == QStringLiteral("inventory")) {
                m_op->checkInventoryCount = total;
                m_op->checkInventory = std::move(items);
            }
        }
    });
    m_observer.sig2_guildTeacher.connect(m_lifetime, [this](const GuildTeacher &teacher) {
        observeProof(Proof::SKILLS, teacher.complete);
        observeTrade(KindEnum::GUILD_LIST, teacher.complete);
        if (teacher.sessionsLeft.has_value()) {
            m_lastSessionsLeft = teacher.sessionsLeft;
            if (quiet() && m_op->internal && m_op->replying
                && m_op->state.action == QStringLiteral("prac")) {
                m_op->checkSessions = teacher.sessionsLeft;
            }
        }
    });
    m_observer.sig2_charSkills.connect(m_lifetime, [this](const CharSkills &skills) {
        observeProof(Proof::SKILLS, skills.complete);
        observeTrade(KindEnum::GUILD_LIST, skills.complete);
        if (skills.sessionsLeft.has_value()) {
            m_lastSessionsLeft = skills.sessionsLeft;
            if (quiet() && m_op->internal && m_op->replying
                && m_op->state.action == QStringLiteral("prac")) {
                m_op->checkSessions = skills.sessionsLeft;
            }
        }
    });
    m_observer.sig2_guildPractised.connect(m_lifetime, [this](const GuildPractised &practised) {
        if (practised.refused.isEmpty()) {
            m_lastSessionsLeft.reset();
        }
    });
    m_observer.sig2_shopDeal.connect(m_lifetime, [this](const ShopDeal &deal) {
        if (isMutatingDeal(deal.kind)) {
            clearPurseAndPackBaselines();
        }
    });
    m_observer.sig2_itemEvent.connect(m_lifetime, [this](const ItemEvent &event) {
        if (event.action != ItemActionEnum::REFUSED) {
            clearPurseAndPackBaselines();
        }
    });
    m_observer.sig2_quietMark.connect(m_lifetime, [this](const QString &token, bool *const sent) {
        for (const SentMark &mark : m_sentMarks) {
            *sent = *sent || (mark.token == token && m_commands.now() - mark.at < SENT_MARK_MS);
        }
    });
    m_observer.sig2_questionState.connect(m_lifetime, [this](const QuestionState &state) {
        m_questionOpen = state.question.has_value();
    });
    const auto resetConnection = [this]() {
        clearBaselines();
        m_capturedBaselines.clear();
        m_pendingChecks.clear();
        m_viewerClaim.reset();
        m_pretypeSent = false;
        m_pretypeSetByPlayer = false;
        m_sentMarks.clear();
    };
    m_observer.sig2_connected.connect(m_lifetime, resetConnection);
    m_observer.sig2_disconnected.connect(m_lifetime, resetConnection);
    m_observer.sig2_gameStateChanged.connect(m_lifetime, [this](const GameStateEnum state) {
        if (!isInGame(state)) {
            clearBaselines();
            m_capturedBaselines.clear();
            m_pendingChecks.clear();
            m_viewerClaim.newLogin();
            m_pretypeSent = false;
        } else if (state != GameStateEnum::PLAYING) {
            abort(QStringLiteral("left the game"));
        }
    });
}

CommandRunner::~CommandRunner()
{
    m_commands.setListener(nullptr);
    if (capturing() && m_op->replying) {
        m_observer.observeQuietCommand(QuietCommandEnum::END);
    }
}

void CommandRunner::setDriving(const bool driving)
{
    if (driving == m_driving) {
        return;
    }
    m_driving = driving;
    if (!driving) {
        m_commands.end(QStringLiteral("session released"));
    }
}

void CommandRunner::refuse(const QString &id, const QString &action, const QString &reason)
{
    TradeOperationState state;
    state.id = id;
    state.action = action;
    state.status = TradeStatusEnum::REFUSED;
    state.reason = reason;
    m_publish(makeTradeOperation(state));
}

void CommandRunner::request(const QJsonObject &payload, const Context &context)
{
    const QString id = payload.value("id").toString();
    const QString action = payload.value("action").toString();
    const QString invalid = QStringLiteral("invalid arguments");

    Operation op;
    op.state.id = id;
    op.state.action = action;
    op.state.steps = 1;

    if (action == QStringLiteral("shop.list")) {
        op.kind = KindEnum::SHOP_LIST;
        const QJsonValue filter = payload.value("filter");
        if (filter.isUndefined() || filter.isNull()
            || (filter.isString() && filter.toString().trimmed().isEmpty())) {
            op.commands << QStringLiteral("list");
        } else if (const auto words = argumentOf(filter)) {
            op.commands << QStringLiteral("list ") + *words;
        } else {
            return refuse(id, action, invalid);
        }
    } else if (action == QStringLiteral("shop.pieces")) {
        op.kind = KindEnum::SHOP_LIST;
        const auto number = integerOf(payload.value("number"), 1, 999999);
        if (!number.has_value()) {
            return refuse(id, action, invalid);
        }
        op.commands << QStringLiteral("list %1").arg(*number);
    } else if (action == QStringLiteral("shop.buy")) {
        op.kind = KindEnum::SHOP_BUY;
        const auto number = integerOf(payload.value("number"), 1, 999999);
        const QJsonValue countValue = payload.value("count");
        const auto count = (countValue.isUndefined() || countValue.isNull())
                               ? std::optional<int64_t>{1}
                               : integerOf(countValue, 1, MAX_BUY);
        if (!number.has_value() || !count.has_value()) {
            return refuse(id, action, invalid);
        }
        op.commands << ((*count == 1) ? QStringLiteral("buy %1").arg(*number)
                                      : QStringLiteral("buy %1 %2").arg(*count).arg(*number));
    } else if (action == QStringLiteral("shop.sell")) {
        op.kind = KindEnum::SHOP_SELL;
        const QJsonValue items = payload.value("items");
        if (!items.isArray() || items.toArray().isEmpty()
            || items.toArray().size() > MAX_SELL_ITEMS) {
            return refuse(id, action, invalid);
        }
        for (const QJsonValue &item : items.toArray()) {
            const auto selector = argumentOf(item);
            if (!selector.has_value()) {
                return refuse(id, action, invalid);
            }
            op.commands << QStringLiteral("sell ") + *selector;
        }
        op.state.steps = static_cast<int>(op.commands.size());
    } else if (action == QStringLiteral("guild.list")) {
        op.kind = KindEnum::GUILD_LIST;
        op.commands << QStringLiteral("prac");
    } else if (action == QStringLiteral("guild.practise")) {
        op.kind = KindEnum::GUILD_PRACTISE;
        const auto name = argumentOf(payload.value("name"));
        const QJsonValue times = payload.value("times");
        if (!name.has_value()) {
            return refuse(id, action, invalid);
        }
        if (times.isString() && times.toString() == QStringLiteral("limit")) {
            op.untilLimit = true;
            op.state.steps = 0;
        } else if (const auto n = integerOf(times, 1, MAX_PRACTISE)) {
            op.state.steps = static_cast<int>(*n);
        } else {
            return refuse(id, action, invalid);
        }
        op.commands << QStringLiteral("prac ") + *name;
        op.sessionsLeft = m_lastSessionsLeft;
    } else if (action == QStringLiteral("inn.offer")) {
        op.kind = KindEnum::INN_OFFER;
        op.commands << QStringLiteral("offer");
    } else if (action == QStringLiteral("inn.rent")) {
        op.kind = KindEnum::INN_RENT;
        op.commands << QStringLiteral("rent");
    } else if (action == QStringLiteral("inn.retire")) {
        op.kind = KindEnum::INN_RETIRE;
        op.commands << QStringLiteral("rent retire") << QStringLiteral("rent retire");
        op.state.steps = 2;
    } else if (action == QStringLiteral("char.trophies")) {
        op.kind = KindEnum::CHAR_TROPHIES;
        op.commands << QStringLiteral("trop");
    } else if (action == QStringLiteral("shop.value") || action == QStringLiteral("shop.mend")
               || action == QStringLiteral("shop.resize")) {
        const auto item = argumentOf(payload.value("item"));
        if (!item.has_value()) {
            return refuse(id, action, invalid);
        }
        const QString verb = action.mid(5);
        op.kind = (verb == QStringLiteral("value"))  ? KindEnum::SHOP_VALUE
                  : (verb == QStringLiteral("mend")) ? KindEnum::SHOP_MEND
                                                     : KindEnum::SHOP_RESIZE;
        op.commands << verb + QLatin1Char(' ') + *item;
        op.item = *item;
    } else {
        return refuse(id, action, QStringLiteral("unsupported"));
    }

    if (!context.connected) {
        return refuse(id, action, QStringLiteral("not connected"));
    }
    if (context.game == GameStateEnum::IN_VOID) {
        return refuse(id, action, QStringLiteral("in the void"));
    }
    if (context.game != GameStateEnum::PLAYING) {
        return refuse(id, action, QStringLiteral("not in the game"));
    }
    if (!context.driving || !m_driving) {
        return refuse(id, action, QStringLiteral("observing"));
    }
    if (!context.echo || !m_commands.echo()) {
        return refuse(id, action, QStringLiteral("echo off"));
    }
    if (m_op.has_value()) {
        return refuse(id, action, QStringLiteral("busy"));
    }
    if (m_commands.pagerOpen()) {
        return refuse(id, action, QStringLiteral("pager open"));
    }
    if (m_commands.fightInRoom()) {
        return refuse(id, action, QStringLiteral("fight"));
    }

    const auto bracket = boolOption(payload, "bracket");
    if (!bracket) {
        return refuse(id, action, invalid);
    }
    if (*bracket) {
        if (op.kind != KindEnum::SHOP_LIST && op.kind != KindEnum::GUILD_LIST
            && op.kind != KindEnum::SHOP_VALUE && op.kind != KindEnum::INN_OFFER
            && op.kind != KindEnum::CHAR_TROPHIES) {
            return refuse(id, action, invalid);
        }
        if (op.commands.front().contains(QLatin1Char(';'))) {
            return refuse(id, action, invalid);
        }
        op.guardTrade = true;
        if (canBracket() && markerBudget(2)) {
            op.bracket.emplace(m_commands.now() + CommandList::STEP_TIMEOUT_MS);
        }
    }

    start(std::move(op));
}

void CommandRunner::requestQuiet(const QJsonObject &payload, const Context &context)
{
    QuietReplyState refused;
    refused.id = payload.value("id").toString();
    refused.status = TradeStatusEnum::REFUSED;
    const auto refuse = [this, &refused](const char *const reason) {
        refused.reason = QString::fromLatin1(reason);
        m_publish(makeQuietReply(refused));
    };

    const QJsonValue textValue = payload.value("text");
    const QString text = textValue.toString().trimmed();
    refused.text = text.left(MAX_ARGUMENT_CHARS);
    if (!textValue.isString() || text.size() > MAX_ARGUMENT_CHARS) {
        return refuse("invalid arguments");
    }
    if (!quietCommandAllowed(text)) {
        return refuse("not allowed");
    }
    if (!context.connected) {
        return refuse("not connected");
    }
    if (context.game == GameStateEnum::IN_VOID) {
        return refuse("in the void");
    }
    if (context.game != GameStateEnum::PLAYING) {
        return refuse("not in the game");
    }
    if (!context.driving || !m_driving) {
        return refuse("observing");
    }
    if (!context.echo || !m_commands.echo()) {
        return refuse("echo off");
    }

    const auto sheet = boolOption(payload, "sheet");
    if (!sheet.has_value() || (*sheet && text != QStringLiteral("info"))
        || !marked_info::tokenOf(text).isEmpty()) {
        return refuse("invalid arguments");
    }
    const auto isAutoOpt = boolOption(payload, "auto");
    const auto holdOpt = boolOption(payload, "hold");
    const QJsonValue sourceValue = payload.value("source");
    if (!isAutoOpt.has_value() || !holdOpt.has_value()
        || (!sourceValue.isUndefined() && !sourceValue.isNull() && !sourceValue.isString())) {
        return refuse("invalid arguments");
    }
    const auto bracket = boolOption(payload, "bracket");
    const auto container = boolOption(payload, "container");
    if (!bracket || !container || (*container && !*bracket)) {
        return refuse("invalid arguments");
    }
    const auto room = boolOption(payload, "room");
    if (!room || (*room && (!*isAutoOpt || *bracket || !quietRoomCommand(text)))) {
        return refuse("invalid arguments");
    }
    Proof proof = Proof::NONE;
    if (*bracket) {
        static const QRegularExpression show{QStringLiteral(R"(^show [1-9][0-9]{0,5}$)")};
        const bool examine = text.startsWith(QStringLiteral("examine "));
        if (*holdOpt || (*container && (!examine || text.count(QLatin1Char(' ')) != 1))) {
            return refuse("invalid arguments");
        }
        if (text == QStringLiteral("inventory") && *isAutoOpt) {
            proof = Proof::INVENTORY;
        } else if (text == QStringLiteral("equipment") && *isAutoOpt) {
            proof = Proof::EQUIPMENT;
        } else if (text == QStringLiteral("stat")) {
            proof = Proof::STAT;
        } else if (text == QStringLiteral("score")) {
            proof = Proof::SCORE;
        } else if (text == QStringLiteral("prac")) {
            proof = Proof::SKILLS;
        } else if (examine || show.match(text).hasMatch()) {
            proof = *container ? Proof::CONTAINER : Proof::TEXT;
        } else {
            return refuse("invalid arguments");
        }
    }
    const bool isAuto = *sheet || *isAutoOpt;
    const bool instant = text == QStringLiteral("info") || text == QStringLiteral("stat")
                         || text == QStringLiteral("info MMXP %l %x %X %t %T");
    const auto policy = !isAuto ? ReadPolicy::MANUAL
                                : instant ? ReadPolicy::INSTANT : ReadPolicy::AUTO;
    const bool hold = *holdOpt;
    const QString source = sourceValue.isString()
                               ? sourceValue.toString().left(CommandList::MAX_ID_CHARS)
                               : QString{};

    if (isAuto && !hold && m_commands.fightInRoom() && !canStartQuiet(policy)) {
        return refuse("fight");
    }

    const auto sameRead = [&](const QString &wire) {
        return *sheet ? !marked_info::tokenOf(wire).isEmpty() : wire == text;
    };
    if (quiet() && !m_op->internal && sameRead(m_op->state.action)) {
        return refuse("already queued");
    }

    const auto existing = std::find_if(m_queuedReads.begin(),
                                       m_queuedReads.end(),
                                       [&sameRead](const QueuedRead &read) {
                                           return !read.internal && sameRead(read.text);
                                       });
    if (existing != m_queuedReads.end()) {
        if (!isAuto) {
            existing->policy = ReadPolicy::MANUAL;
        }
        existing->hold = existing->hold || hold;
        if (canStartQuiet(existing->policy)) {
            tryStartQueuedRead();
        } else {
            m_commands.setWaitingReason(existing->serial, 1, quietWaitReason(existing->policy));
        }
        return refuse("already queued");
    }

    if (!m_op.has_value()) {
        tryStartQueuedRead();
    }

    const bool budget = markerBudget(proof == Proof::STAT ? 3 : 2);
    const bool bounded = *bracket && budget && canBracket() && canStartQuiet(policy);
    if (*bracket && !bounded
        && (proof == Proof::INVENTORY || proof == Proof::EQUIPMENT || proof == Proof::CONTAINER)) {
        return refuse(budget ? "busy" : "marker budget");
    }
    const QString wire = *sheet ? marked_info::command() : text;
    if (canStartQuiet(policy)) {
        Operation op;
        op.kind = KindEnum::QUIET;
        op.instantRead = policy == ReadPolicy::INSTANT;
        op.state.id = refused.id;
        op.state.action = wire;
        op.state.step = 1;
        op.source = source;
        op.proof = proof;
        op.room = *room;
        op.commands << wire;
        if (bounded) {
            op.bracket.emplace(m_commands.now() + CommandList::STEP_TIMEOUT_MS);
        }
        op.serial = ++m_serial;
        m_op.emplace(std::move(op));
        updateQueuedReasons();
        m_op->stepDispatched = true;
        m_commands.submit(stepRequest(1));
        return;
    }

    if (isAuto && !hold && m_commands.fightInRoom()) {
        return refuse("fight");
    }
    const auto userQueued = static_cast<size_t>(
        std::count_if(m_queuedReads.begin(), m_queuedReads.end(), [](const QueuedRead &read) {
            return !read.internal;
        }));
    if (userQueued >= MAX_QUEUED_READS) {
        return refuse("queue full");
    }

    QueuedRead read;
    read.id = refused.id;
    read.text = wire;
    read.source = source;
    read.serial = ++m_serial;
    read.policy = policy;
    read.proof = proof;
    read.hold = hold;
    read.room = *room;
    CommandRequest request;
    request.id = read.id;
    request.text = read.text;
    request.sender = QStringLiteral("read");
    request.source = read.source;
    request.owner = read.serial;
    request.step = 1;
    m_queuedReads.push_back(read);
    m_commands.hold(request, quietWaitReason(policy));
}

bool CommandRunner::canStartQuiet(const ReadPolicy policy) const
{
    if (m_op.has_value()) {
        return false;
    }
    if (policy == ReadPolicy::MANUAL) {
        return m_commands.settled();
    }
    if (questionHolds()) {
        return false;
    }
    const bool instant = policy == ReadPolicy::INSTANT;
    if (instant && m_instantReads.size() >= MAX_INSTANT_READS
        && m_commands.now() - m_instantReads.front() < INSTANT_WINDOW_MS) {
        return false;
    }
    return m_commands.isQuiet(instant);
}

QString CommandRunner::quietWaitReason(const ReadPolicy policy) const
{
    if (policy == ReadPolicy::AUTO && m_commands.fightInRoom()) {
        return QStringLiteral("fight");
    }
    if (policy != ReadPolicy::MANUAL && questionHolds()) {
        return QStringLiteral("question open");
    }
    if (m_op.has_value()) {
        return QStringLiteral("earlier command");
    }
    if (m_commands.pagerOpen()) {
        return QStringLiteral("pager open");
    }
    if (m_commands.hasUnanswered()) {
        return QStringLiteral("earlier command");
    }
    return QStringLiteral("not quiet");
}

void CommandRunner::tryStartQueuedRead()
{
    if (m_op.has_value() || !m_driving || !m_commands.echo()
        || m_observer.getGameState() != GameStateEnum::PLAYING) {
        return;
    }
    const auto it = std::find_if(m_queuedReads.begin(),
                                 m_queuedReads.end(),
                                 [this](const QueuedRead &read) {
                                     return canStartQuiet(read.policy);
                                 });
    if (it == m_queuedReads.end()) {
        updateQueuedReasons();
        return;
    }
    const QueuedRead read = *it;
    m_queuedReads.erase(it);
    Operation op;
    op.kind = KindEnum::QUIET;
    op.state.id = read.id;
    op.state.action = read.text;
    op.state.step = 1;
    op.source = read.source;
    op.commands << read.text;
    op.serial = read.serial;
    op.internal = read.internal;
    op.proof = read.proof;
    op.room = read.room;
    op.instantRead = read.policy == ReadPolicy::INSTANT;
    op.checkFor = read.checkFor;
    m_op.emplace(std::move(op));
    if (read.internal) {
        const auto pendingIt = m_pendingChecks.find(read.checkFor);
        if (pendingIt != m_pendingChecks.end() && !pendingIt->second.confirmed
            && !pendingIt->second.started) {
            pendingIt->second.started = true;
            m_commands.setCheck(read.checkFor, QStringLiteral("running"));
        }
    }
    updateQueuedReasons();
    m_commands.release(read.serial, 1);
}

void CommandRunner::updateQueuedReasons()
{
    const std::deque<QueuedRead> snapshot = m_queuedReads;
    for (const QueuedRead &read : snapshot) {
        m_commands.setWaitingReason(read.serial, 1, quietWaitReason(read.policy));
    }
}

void CommandRunner::start(Operation op)
{
    op.serial = ++m_serial;
    op.tally = std::make_shared<CommandOperation>();
    op.tally->id = op.state.id;
    op.tally->action = op.state.action;
    op.tally->steps = op.state.steps;
    const uint64_t serial = op.serial;
    m_op.emplace(std::move(op));
    updateQueuedReasons();
    for (int step = 2; m_op.has_value() && m_op->serial == serial && step <= m_op->state.steps;
         ++step) {
        m_commands.hold(stepRequest(step));
    }
    if (m_op.has_value() && m_op->serial == serial) {
        startStep();
    }
}

CommandRequest CommandRunner::stepRequest(const int step) const
{
    const Operation &op = *m_op;
    CommandRequest request;
    const auto index = static_cast<qsizetype>(step - 1);
    request.text = index < op.commands.size() ? op.commands.at(index) : op.commands.back();
    request.owner = op.serial;
    request.step = step;
    if (op.marker()) {
        request.text = op.bracket->marker;
        request.step = op.wireStep();
        request.sender = QStringLiteral("read");
        request.source = op.source;
        return request;
    }
    if (op.kind == KindEnum::QUIET) {
        request.id = op.state.id;
        request.sender = QStringLiteral("read");
        request.source = op.source;
        return request;
    }
    request.id = QStringLiteral("%1#%2").arg(op.state.id).arg(step);
    request.sender = QStringLiteral("dialog");
    request.source = op.state.action.section(QLatin1Char('.'), 0, 0);
    request.operation = op.tally;
    return request;
}

void CommandRunner::startStep()
{
    if (m_op->state.step > 0 && questionHolds()) {
        finish(TradeStatusEnum::STOPPED, QStringLiteral("question open"), true);
        return;
    }
    Operation &op = *m_op;
    ++op.state.step;
    op.replying = false;
    op.stepDispatched = false;
    op.stepCounted = false;
    op.waitingNextStep = false;
    op.stepText.clear();
    op.earlierText.clear();
    op.lastPercent = -1;
    op.pages = 0;
    op.linesAtPager = 0;
    op.pageHeight = 0;
    op.state.status = TradeStatusEnum::RUNNING;
    op.state.reason.clear();
    op.state.text.clear();
    publishState();
    op.stepDispatched = true;
    if (op.untilLimit || op.state.step == 1) {
        m_commands.submit(stepRequest(op.state.step));
    } else {
        m_commands.release(op.serial, op.state.step);
    }
}

void CommandRunner::publishState()
{
    if (m_op.has_value()) {
        if (m_op->tally != nullptr) {
            m_op->state.done = m_op->tally->done;
            m_op->state.unclear = m_op->tally->unclear;
        }
        m_publish(makeTradeOperation(m_op->state));
    }
}

void CommandRunner::finish(const TradeStatusEnum status,
                           const QString &reason,
                           const bool withText,
                           const QString &dropReason)
{
    if (!m_op.has_value()) {
        return;
    }
    Operation op = std::move(*m_op);
    m_op.reset();
    if (op.replying && (op.kind == KindEnum::QUIET || op.marker())) {
        m_observer.observeQuietCommand(QuietCommandEnum::END);
    }
    if (op.kind == KindEnum::QUIET) {
        QuietReplyState reply;
        reply.id = op.state.id;
        reply.text = op.commands.front();
        reply.processed = op.state.processed;
        reply.status = status;
        reply.reason = reason;
        reply.lines = op.stepText;
        while (!reply.lines.isEmpty() && reply.lines.back().trimmed().isEmpty()) {
            reply.lines.removeLast();
        }
        reply.paged = op.pages > 0;
        reply.complete = status == TradeStatusEnum::DONE && !op.truncated;
        if (status == TradeStatusEnum::DONE && op.proof != Proof::NONE
            && (op.truncated || op.incomplete
                || (op.proof == Proof::TEXT ? op.replyLines == 0 : !op.verified))) {
            reply.complete = false;
            reply.status = TradeStatusEnum::FAILED;
            reply.reason = QStringLiteral("unrecognised listing");
        }
        const QString token = marked_info::tokenOf(reply.text);
        if (!token.isEmpty()) {
            reply.text = QStringLiteral("info");
            if (reply.complete) {
                reply.sheet = marked_info::parse(token,
                                                 reply.lines.join(QLatin1Char(' ')).trimmed());
                if (reply.sheet.isEmpty()) {
                    reply.complete = false;
                    reply.status = TradeStatusEnum::FAILED;
                    reply.reason = QStringLiteral("invalid marked info");
                } else {
                    reply.checkpoint = op.readSequence;
                    reply.wireThrough = m_commands.wireSequence();
                }
            }
        }
        if (!reply.lines.isEmpty()) {
            m_publish(makeQuietHidden(reply));
        }
        if (!token.isEmpty()) {
            reply.lines.clear();
        }
        if (op.internal) {
            evaluateCheckRead(op, status);
        } else {
            m_publish(makeQuietReply(reply));
        }
        updateQueuedReasons();
        return;
    }
    const int notSent = m_commands.dropHeld(op.serial, dropReason) + op.droppedSteps;
    if (op.tally != nullptr) {
        const bool opening = op.bracket && op.bracket->phase == Phase::OPEN;
        const bool currentUnresolved = !opening && (op.replying || op.stepDispatched)
                                       && !op.stepCounted;
        op.state.done = op.tally->done;
        op.state.unclear = op.tally->unclear + (currentUnresolved ? 1 : 0);
        op.state.notSent = opening ? 1 : notSent;
    }
    if (op.replying && !op.marker()) {
        const QStringList earlier = op.state.unanswered ? op.earlierText : QStringList{};
        op.stepText = (earlier + m_commands.block().allText(MAX_TEXT_LINES, MAX_TEXT_CHARS))
                          .mid(0, MAX_TEXT_LINES);
    }
    const bool reply = op.kind == KindEnum::SHOP_VALUE || op.kind == KindEnum::SHOP_MEND
                       || op.kind == KindEnum::SHOP_RESIZE;
    if (reply && status == TradeStatusEnum::DONE) {
        const auto kind = op.kind == KindEnum::SHOP_VALUE  ? ShopDealKindEnum::VALUE
                          : op.kind == KindEnum::SHOP_MEND ? ShopDealKindEnum::MEND
                                                           : ShopDealKindEnum::RESIZE;
        ShopDeal deal = op.bracket && op.bracket->quote
                            ? *op.bracket->quote
                            : readKeeperReply(kind, m_commands.block().withoutSpeech());
        deal.item = op.item;
        deal.request = op.state.id;
        m_observer.observeShopDeal(deal);
    }
    op.state.status = status;
    op.state.reason = reason;
    if (status == TradeStatusEnum::DONE && op.incomplete) {
        op.state.status = TradeStatusEnum::FAILED;
        op.state.reason = QStringLiteral("incomplete listing");
        op.state.done = 0;
    }
    op.state.text = (withText || reply) ? op.stepText : QStringList{};
    m_publish(makeTradeOperation(op.state));
    updateQueuedReasons();
}

void CommandRunner::abort(const QString &reason)
{
    if (m_op.has_value()) {
        m_op->state.unanswered = true;
    }
    finish(TradeStatusEnum::STOPPED, reason, true);
}

void CommandRunner::cancel(const QString &id)
{
    if (!m_op.has_value() || m_op->state.id != id || m_op->kind == KindEnum::QUIET) {
        return;
    }
    quitPager();
    m_op->state.unanswered = true;
    finish(TradeStatusEnum::CANCELLED, QStringLiteral("cancelled"), false);
}

void CommandRunner::quitPager()
{
    if (m_commands.pagerOwned()) {
        m_commands.answerPager(QStringLiteral("q"));
    }
}

void CommandRunner::beforePlayerLine(const QString &text)
{
    if (!m_op.has_value()) {
        return;
    }
    if (bracketed()) {
        quitPager();
        abort(QStringLiteral("player input"));
        return;
    }
    if (quiet()) {
        if (m_commands.pagerOwned()) {
            quitPager();
            abort(QStringLiteral("player input"));
        }
        return;
    }
    if (letsDialogContinue(text) && !m_commands.pagerOwned()) {
        return;
    }
    quitPager();
    abort(QStringLiteral("player input"));
}

bool CommandRunner::isStep(const ListedCommand &command) const
{
    return m_op.has_value() && command.request.owner == m_op->serial
           && command.request.step == m_op->wireStep();
}

void CommandRunner::noteSettings(const QString &line)
{
    m_viewerClaim.notePlayerLine(line);
    static const QRegularExpression setsPretype{QStringLiteral(
                                                    R"(^\s*cha\w*\s+pr\w*\s+(?:pre\w*|all)\b)"),
                                                QRegularExpression::CaseInsensitiveOption};
    m_pretypeSetByPlayer = m_pretypeSetByPlayer || setsPretype.match(line).hasMatch();
}

void CommandRunner::onCommandLeft(const ListedCommand &command)
{
    const auto &request = command.request;
    const QString token = request.owner != 0 ? marked_info::tokenOf(request.text) : QString{};
    if (!token.isEmpty()) {
        if (m_sentMarks.size() >= MAX_SENT_MARKS) {
            m_sentMarks.pop_front();
        }
        m_sentMarks.push_back({token, m_commands.now()});
    }
    const bool automaticAlias = request.text == QStringLiteral("alias")
                                && (request.sender == QStringLiteral("read")
                                    || request.sender == QStringLiteral("action")
                                    || request.sender == QStringLiteral("script"));
    if ((isStep(command)
         && (m_op->instantRead || m_op->marker() || (m_op->bracket && m_op->proof == Proof::STAT)))
        || automaticAlias) {
        if (m_instantReads.size() >= MAX_INSTANT_READS) {
            m_instantReads.pop_front();
        }
        m_instantReads.push_back(*command.sentAt);
    }
    captureBaseline(command);
    if (isStep(command)) {
        m_op->replying = true;
        if (!capturing()) {
            return;
        }
        if (m_op->raced) {
            m_op->replying = false;
            finish(TradeStatusEnum::FAILED, QStringLiteral("overlapping command"), false);
            return;
        }
        m_op->readSequence = command.wireSequence;
        // A room display owed to somebody else would arrive before this read's.
        const QuietCommandEnum begin = !m_op->room ? QuietCommandEnum::BEGIN
                                       : m_commands.mayBeAnswered(m_op->serial)
                                           ? QuietCommandEnum::BEGIN_SHOWN
                                           : QuietCommandEnum::BEGIN_ROOM;
        m_observer.observeQuietCommand(begin, command.request.text);
        return;
    }
    if (bracketed()) {
        abort(QStringLiteral("overlapping command"));
    }
    if (command.request.owner != 0) {
        return;
    }
    noteSettings(command.request.text);
    onForeignLine(command.request.text);
}

void CommandRunner::onEmptyLineLeft()
{
    if (bracketed()) {
        abort(QStringLiteral("overlapping command"));
        return;
    }
    onForeignLine(QString{});
}

void CommandRunner::onForeignLine(const QString &text)
{
    if (!m_op.has_value()) {
        return;
    }
    if (!quiet()) {
        if (!letsDialogContinue(text) || m_commands.pagerOwned()) {
            quitPager();
            abort(QStringLiteral("overlapping command"));
        }
    } else if (m_op->replying) {
        m_observer.observeQuietCommand(QuietCommandEnum::FOREIGN);
    } else {
        m_op->raced = true;
    }
}

void CommandRunner::onCommandChanged(const ListedCommand &command)
{
    if (command.request.owner == 0 && command.reason == QStringLiteral("answered the pager")) {
        noteSettings(command.request.text);
    }
    if (command.state == CommandStateEnum::DROPPED) {
        const auto queued = std::find_if(m_queuedReads.begin(),
                                         m_queuedReads.end(),
                                         [&command](const QueuedRead &read) {
                                             return read.serial == command.request.owner;
                                         });
        if (queued != m_queuedReads.end()) {
            const QueuedRead dropped = *queued;
            m_queuedReads.erase(queued);
            if (dropped.internal) {
                finishCheckRead(dropped.checkFor, false, true);
                return;
            }
            QuietReplyState reply;
            reply.id = dropped.id;
            reply.text = marked_info::tokenOf(dropped.text).isEmpty() ? dropped.text
                                                                      : QStringLiteral("info");
            reply.status = TradeStatusEnum::STOPPED;
            reply.reason = command.reason;
            m_publish(makeQuietReply(reply));
            return;
        }
    }
    if (command.state == CommandStateEnum::DONE || command.state == CommandStateEnum::REFUSED
        || command.state == CommandStateEnum::DROPPED) {
        m_capturedBaselines.erase(command.request.id);
        const auto pendingIt = m_pendingChecks.find(command.request.id);
        if (pendingIt != m_pendingChecks.end()
            && !(pendingIt->second.confirmed && command.ground == CommandGroundEnum::STATE)) {
            cancelPendingCheck(command.request.id);
        }
    } else if (command.state == CommandStateEnum::UNCLEAR) {
        maybeScheduleCheck(command);
        m_capturedBaselines.erase(command.request.id);
    }
    if (!m_op.has_value() || command.request.owner != m_op->serial) {
        return;
    }
    if (isStep(command) && !m_op->marker()) {
        m_op->stepCounted = true;
    }
    if (command.state == CommandStateEnum::DROPPED && !m_op->marker()) {
        ++m_op->droppedSteps;
    }
    if (command.state == CommandStateEnum::DROPPED) {
        if (isStep(command) && command.reason == QStringLiteral("never left")) {
            finish(TradeStatusEnum::FAILED, QStringLiteral("timeout"), true);
        } else if (isStep(command) && command.reason == QStringLiteral("list full")) {
            finish(TradeStatusEnum::FAILED, command.reason, true);
        } else {
            abort(command.reason);
        }
        return;
    }
    if (capturing() || !isStep(command)) {
        return;
    }
    if (bracketed()) {
        Bracket &bracket = *m_op->bracket;
        if (command.state == CommandStateEnum::DONE) {
            bracket.result = TradeStatusEnum::DONE;
        } else if (command.state == CommandStateEnum::REFUSED) {
            bracket.result = TradeStatusEnum::REFUSED;
            bracket.reason = command.reason;
        } else if (command.state == CommandStateEnum::UNCLEAR) {
            bracket.result = TradeStatusEnum::FAILED;
            bracket.reason = QStringLiteral("no reply");
        }
        return;
    }
    switch (command.state) {
    case CommandStateEnum::DONE:
        if (command.ground == CommandGroundEnum::STATE) {
            finish(TradeStatusEnum::DONE, QString{}, false);
        } else if (m_op->kind == KindEnum::GUILD_PRACTISE) {
            onPractised();
        } else {
            nextStep();
        }
        break;
    case CommandStateEnum::REFUSED:
        if (m_op->kind == KindEnum::INN_RETIRE && m_op->state.step == 1) {
            nextStep();
        } else if (m_op->state.step == 1) {
            finish(TradeStatusEnum::REFUSED, command.reason, true);
        } else if (m_op->untilLimit) {
            finish(TradeStatusEnum::DONE, QStringLiteral("limit reached"), false);
        } else {
            finish(TradeStatusEnum::STOPPED, command.reason, true);
        }
        break;
    case CommandStateEnum::UNCLEAR:
        if (keeperAnswered(command)) {
            finish(TradeStatusEnum::DONE, QString{}, true);
        }
        break;
    case CommandStateEnum::WAITING:
    case CommandStateEnum::SENT:
    case CommandStateEnum::DROPPED:
        break;
    }
}

bool CommandRunner::keeperAnswered(const ListedCommand &command) const
{
    return command.reason == QStringLiteral("unknown answer")
           && (m_op->kind == KindEnum::SHOP_MEND || m_op->kind == KindEnum::SHOP_RESIZE)
           && !readKeeperReply(ShopDealKindEnum::MEND, m_commands.block().withoutSpeech())
                   .keeper.isEmpty();
}

void CommandRunner::finishUnclear(const ListedCommand &command)
{
    quitPager();
    const bool answered = !m_op->earlierText.isEmpty() || m_commands.block().hasText();
    m_op->state.unanswered = true;
    if (command.traits.costs) {
        finish(TradeStatusEnum::STOPPED, QStringLiteral("no clear answer"), true);
    } else {
        finish(TradeStatusEnum::FAILED,
               answered ? QStringLiteral("no reply") : QStringLiteral("timeout"),
               true);
    }
}

void CommandRunner::onPractised()
{
    const GuildPractised practised = m_commands.block().practised.value_or(GuildPractised{});
    const bool most = practised.used.has_value() && practised.most.has_value()
                      && *practised.used >= *practised.most;
    const bool last = m_op->sessionsLeft.has_value() && *m_op->sessionsLeft - 1 <= 0;
    if (most || last) {
        finish(TradeStatusEnum::DONE, QStringLiteral("limit reached"), false);
        return;
    }
    if (m_op->sessionsLeft.has_value()) {
        --*m_op->sessionsLeft;
    }
    nextStep();
}

void CommandRunner::nextStep()
{
    const int steps = m_op->untilLimit ? MAX_PRACTISE : m_op->state.steps;
    if (m_op->state.step < steps) {
        if (m_commands.hasUnanswered()) {
            m_op->replying = false;
            m_op->waitingNextStep = true;
            return;
        }
        startStep();
    } else {
        finish(TradeStatusEnum::DONE, QString{}, false);
    }
}

void CommandRunner::onClockRanOut(const ListedCommand &command)
{
    if (!isStep(command)) {
        return;
    }
    if (quiet() || bracketed()) {
        quitPager();
        finish(TradeStatusEnum::FAILED, QStringLiteral("timeout"), true);
    } else {
        finishUnclear(command);
    }
}

void CommandRunner::onCommandEvicted(const ListedCommand &command)
{
    m_capturedBaselines.erase(command.request.id);
    cancelPendingCheck(command.request.id);
}

void CommandRunner::onBeforeSend(const QString &text)
{
    beforePlayerLine(text);
}

void CommandRunner::onEnding(const QString &reason)
{
    m_pendingChecks.clear();
    m_capturedBaselines.clear();
    clearBaselines();
    const std::deque<QueuedRead> snapshot = m_queuedReads;
    for (const QueuedRead &read : snapshot) {
        if (read.internal) {
            m_commands.dropHeld(read.serial, reason);
        }
    }
    abort(reason);
}

void CommandRunner::clearBaselines()
{
    clearPurseAndPackBaselines();
    m_lastSessionsLeft.reset();
}

void CommandRunner::clearPurseAndPackBaselines()
{
    m_lastCopper.reset();
    m_lastInventoryCount.reset();
    m_lastInventory.clear();
}

void CommandRunner::captureBaseline(const ListedCommand &command)
{
    if (!isCheckableWords(command.traits) || !isCheckableSender(command.request.sender)) {
        return;
    }
    m_capturedBaselines[command.request.id] = CheckBaseline{m_lastCopper,
                                                            m_lastInventoryCount,
                                                            m_lastInventory,
                                                            m_lastSessionsLeft};
}

void CommandRunner::maybeScheduleCheck(const ListedCommand &command)
{
    if (!isCheckableWords(command.traits) || !isCheckableSender(command.request.sender)
        || command.ended || !isActiveUnclearReason(command.reason) || !command.check.isEmpty()
        || m_pendingChecks.find(command.request.id) != m_pendingChecks.end()) {
        return;
    }
    CheckBaseline baseline;
    if (const auto it = m_capturedBaselines.find(command.request.id);
        it != m_capturedBaselines.end()) {
        baseline = std::move(it->second);
        m_capturedBaselines.erase(it);
    }
    QStringList reads;
    switch (command.traits.words) {
    case CommandWordsEnum::BUY:
    case CommandWordsEnum::SELL:
        if (baseline.inventoryCount.has_value()) {
            reads << QStringLiteral("inventory");
        }
        if (baseline.copper.has_value()) {
            reads << QStringLiteral("info");
        }
        break;
    case CommandWordsEnum::MEND:
    case CommandWordsEnum::RESIZE:
        if (baseline.copper.has_value()) {
            reads << QStringLiteral("info");
        }
        break;
    case CommandWordsEnum::PRACTISE:
        if (baseline.sessionsLeft.has_value()) {
            reads << QStringLiteral("prac");
        }
        break;
    case CommandWordsEnum::ITEM:
        if (baseline.inventoryCount.has_value()) {
            reads << QStringLiteral("inventory");
        }
        break;
    case CommandWordsEnum::NONE:
    case CommandWordsEnum::LIST:
    case CommandWordsEnum::VALUE:
    case CommandWordsEnum::TEACHER:
    case CommandWordsEnum::OFFER:
    case CommandWordsEnum::RENT:
    case CommandWordsEnum::RETIRE:
    case CommandWordsEnum::QUIT:
    case CommandWordsEnum::TROPHIES:
    case CommandWordsEnum::READ:
    case CommandWordsEnum::ITEM_REFUSAL:
        break;
    }
    if (reads.isEmpty()) {
        m_commands.setCheck(command.request.id, QStringLiteral("no baseline"));
        return;
    }
    PendingCheck pending;
    pending.words = command.traits.words;
    pending.before = std::move(baseline);
    pending.remaining = static_cast<int>(reads.size());
    m_pendingChecks.emplace(command.request.id, std::move(pending));
    m_commands.setCheck(command.request.id, QStringLiteral("due"));
    for (const QString &read : reads) {
        enqueueCheckRead(command.request.id, read);
    }
}

void CommandRunner::enqueueCheckRead(const QString &commandId, const QString &text)
{
    QueuedRead read;
    read.serial = ++m_serial;
    read.id = QStringLiteral("check-%1").arg(read.serial);
    read.text = text;
    read.source = QStringLiteral("check");
    read.policy = ReadPolicy::AUTO;
    read.hold = true;
    read.internal = true;
    read.checkFor = commandId;
    CommandRequest request;
    request.id = read.id;
    request.text = read.text;
    request.sender = QStringLiteral("read");
    request.source = read.source;
    request.owner = read.serial;
    request.step = 1;
    m_queuedReads.push_back(read);
    m_commands.hold(request, quietWaitReason(read.policy));
}

void CommandRunner::cancelPendingCheck(const QString &commandId)
{
    m_pendingChecks.erase(commandId);
    std::vector<uint64_t> serials;
    for (const QueuedRead &read : m_queuedReads) {
        if (read.internal && read.checkFor == commandId) {
            serials.push_back(read.serial);
        }
    }
    for (const uint64_t serial : serials) {
        m_commands.dropHeld(serial, QStringLiteral("cancelled"));
    }
}

void CommandRunner::finishCheckRead(const QString &commandId,
                                    const bool confirmed,
                                    const bool inconclusive)
{
    const auto it = m_pendingChecks.find(commandId);
    if (it == m_pendingChecks.end()) {
        return;
    }
    it->second.remaining = std::max(0, it->second.remaining - 1);
    const bool resolveNow = confirmed && !it->second.confirmed;
    if (resolveNow) {
        it->second.confirmed = true;
    } else if (inconclusive) {
        it->second.inconclusive = true;
    }
    const int remaining = it->second.remaining;
    const bool wasConfirmed = it->second.confirmed;
    const bool wasInconclusive = it->second.inconclusive;
    if (remaining == 0) {
        m_pendingChecks.erase(it);
    }
    if (resolveNow) {
        std::ignore = m_commands.resolveByState(commandId, QStringLiteral("confirmed"));
    }
    if (remaining == 0 && !wasConfirmed) {
        m_commands.setCheck(commandId,
                            wasInconclusive ? QStringLiteral("inconclusive")
                                            : QStringLiteral("unchanged"));
    }
}

void CommandRunner::evaluateCheckRead(const Operation &op, const TradeStatusEnum status)
{
    const auto it = m_pendingChecks.find(op.checkFor);
    if (it == m_pendingChecks.end()) {
        return;
    }
    const PendingCheck &pending = it->second;
    if (status != TradeStatusEnum::DONE || op.truncated) {
        finishCheckRead(op.checkFor, false, true);
        return;
    }
    const QString &text = op.commands.front();
    bool confirmed = false;
    bool inconclusive = false;
    if (text == QStringLiteral("inventory")) {
        if (!op.checkInventoryCount.has_value() || !pending.before.inventoryCount.has_value()) {
            inconclusive = true;
        } else if (pending.words == CommandWordsEnum::BUY) {
            confirmed = *op.checkInventoryCount > *pending.before.inventoryCount
                        || inventoryGained(pending.before.inventory, op.checkInventory);
        } else if (pending.words == CommandWordsEnum::SELL
                   || pending.words == CommandWordsEnum::ITEM) {
            confirmed = *op.checkInventoryCount < *pending.before.inventoryCount;
        }
    } else if (text == QStringLiteral("info")) {
        if (!op.checkCopper.has_value() || !pending.before.copper.has_value()) {
            inconclusive = true;
        } else if (pending.words == CommandWordsEnum::SELL) {
            confirmed = *op.checkCopper > *pending.before.copper;
        } else if (pending.words == CommandWordsEnum::BUY
                   || pending.words == CommandWordsEnum::MEND
                   || pending.words == CommandWordsEnum::RESIZE) {
            confirmed = *op.checkCopper < *pending.before.copper;
        }
    } else if (text == QStringLiteral("prac")) {
        if (!op.checkSessions.has_value() || !pending.before.sessionsLeft.has_value()) {
            inconclusive = true;
        } else if (pending.words == CommandWordsEnum::PRACTISE) {
            confirmed = *op.checkSessions < *pending.before.sessionsLeft;
        }
    }
    finishCheckRead(op.checkFor, confirmed, inconclusive);
}

void CommandRunner::onQuietLine(const QString &raw)
{
    Operation &op = *m_op;
    if (op.marker()) {
        if (marked_info::matchesBoundary(op.bracket->marker, raw)) {
            op.bracket->matched = true;
        }
        return;
    }
    const QString line = chompLine(raw);
    if (!line.trimmed().isEmpty()) {
        ++op.replyLines;
    } else if (op.replyLines == 0) {
        return;
    }
    if (op.stepText.size() < MAX_QUIET_LINES) {
        op.stepText << line;
    } else {
        op.truncated = true;
    }
}

bool CommandRunner::onPager(const PagerLine &pager)
{
    const ListedCommand *const oldest = m_commands.oldestSent();
    const bool owned = m_op.has_value() && m_op->replying
                       && (quiet() ? pager.hidden : oldest == nullptr || isStep(*oldest));
    if (bracketed() && (!owned || m_op->marker())) {
        abort(QStringLiteral("pager open"));
        return false;
    }
    if (!owned) {
        return false;
    }
    Operation &op = *m_op;
    const size_t lines = m_commands.block().lines.size();
    if (op.pages == 0 && op.lastPercent < 0) {
        op.pageHeight = lines;
    }
    const bool fullPage = op.pageHeight >= 5 && lines - op.linesAtPager >= op.pageHeight - 1;
    if (pager.percent == op.lastPercent && !fullPage) {
        return true;
    }
    if (op.pages >= MAX_PAGES) {
        m_commands.answerPager(QStringLiteral("q"));
        abort(QStringLiteral("too many pages"));
        return true;
    }
    ++op.pages;
    op.lastPercent = pager.percent;
    op.linesAtPager = lines;
    m_commands.restartClock(op.serial, op.state.step);
    m_commands.answerPager(QString{});
    return true;
}

bool CommandRunner::bracketExpired()
{
    if (!bracketed() || m_commands.now() < m_op->bracket->deadline) {
        return false;
    }
    quitPager();
    finish(TradeStatusEnum::FAILED, QStringLiteral("timeout"), true);
    return true;
}

void CommandRunner::onBracketPrompt()
{
    if (bracketExpired() || !m_op->replying) {
        return;
    }
    Operation &op = *m_op;
    Bracket &bracket = *op.bracket;
    if (op.marker() && !bracket.matched) {
        if (op.ended) {
            finish(TradeStatusEnum::FAILED, QStringLiteral("invalid marker"), false);
        }
        return;
    }
    if (bracket.phase == Phase::CLOSE) {
        op.state.processed = true;
        if (quiet()) {
            finish(TradeStatusEnum::DONE, QString{}, false);
        } else {
            op.state.unanswered = bracket.result == TradeStatusEnum::FAILED;
            const auto reason = bracket.reason;
            finish(bracket.result, reason, bracket.result != TradeStatusEnum::DONE);
        }
        return;
    }
    if (bracket.phase == Phase::READ) {
        // A redraw after unrelated XML traffic can precede the listing or its pager.
        if (quiet()) {
            const auto &lines = m_commands.block().lines;
            if (!op.ended && !op.verified
                && std::none_of(lines.begin(), lines.end(), [](const AnswerBlock::Line &line) {
                       return line.mark == MudLineMarkEnum::PLAIN && !line.text.trimmed().isEmpty();
                   })) {
                return;
            }
        } else {
            if (bracket.result == TradeStatusEnum::RUNNING) {
                return;
            }
            op.stepText = m_commands.block().allText(MAX_TEXT_LINES, MAX_TEXT_CHARS);
            if (op.kind == KindEnum::SHOP_VALUE && bracket.result == TradeStatusEnum::DONE) {
                bracket.quote = readKeeperReply(ShopDealKindEnum::VALUE,
                                                m_commands.block().withoutSpeech());
            }
        }
    }
    if (questionHolds()) {
        abort(QStringLiteral("question open"));
        return;
    }
    if (!m_commands.canContinueListing()) {
        abort(QStringLiteral("interrupted"));
        return;
    }
    if (capturing() && !op.ended) {
        m_observer.observeQuietCommand(QuietCommandEnum::END);
    }
    if (bracket.phase == Phase::OPEN) {
        bracket.phase = Phase::READ;
    } else {
        bracket.phase = Phase::CLOSE;
        bracket.marker = marked_info::boundary();
    }
    bracket.matched = false;
    op.replying = false;
    op.ended = false;
    m_commands.submit(stepRequest(op.state.step));
}

void CommandRunner::onPrompt()
{
    if (bracketed()) {
        onBracketPrompt();
    } else if (quiet() && m_op->ended) {
        if (m_op->replyLines > 0) {
            finish(TradeStatusEnum::DONE, QString{}, false);
        } else {
            finish(TradeStatusEnum::FAILED, QStringLiteral("no reply"), true);
        }
    }
    if (m_op.has_value() && !quiet() && !bracketed() && m_op->replying) {
        m_op->earlierText = (m_op->earlierText
                             + m_commands.block().allText(MAX_TEXT_LINES, MAX_TEXT_CHARS))
                                .mid(0, MAX_TEXT_LINES);
        m_op->linesAtPager = 0;
    }
    if (m_op.has_value() && !quiet() && m_op->waitingNextStep && !m_commands.hasUnanswered()) {
        m_op->waitingNextStep = false;
        startStep();
    }
    tryStartQueuedRead();
    maybeSetViewer();
}

void CommandRunner::onFightStarted()
{
    if (bracketed()) {
        quitPager();
        abort(QStringLiteral("fight"));
    }
    if (m_op.has_value() && !quiet()) {
        m_op->state.unanswered = m_op->replying || (m_op->stepDispatched && !m_op->stepCounted);
        finish(TradeStatusEnum::STOPPED,
               QStringLiteral("fight"),
               true,
               QStringLiteral("fight"));
    }
    const std::deque<QueuedRead> snapshot = m_queuedReads;
    for (const QueuedRead &read : snapshot) {
        if (read.policy == ReadPolicy::MANUAL) {
            continue;
        }
        if (!read.hold) {
            m_commands.dropHeld(read.serial, QStringLiteral("fight"));
        } else {
            m_commands.setWaitingReason(read.serial, 1, quietWaitReason(read.policy));
        }
    }
}

void CommandRunner::onTick()
{
    bracketExpired();
    if (m_op.has_value() && !quiet() && m_op->waitingNextStep && !m_commands.hasUnanswered()) {
        m_op->waitingNextStep = false;
        startStep();
    }
    tryStartQueuedRead();
}

void CommandRunner::maybeSetViewer()
{
    if (m_op.has_value() || m_commands.pagerOpen() || questionHolds() || !m_driving
        || !m_commands.echo() || !m_observer.isViewerClaimed()
        || m_observer.getGameState() != GameStateEnum::PLAYING) {
        return;
    }
    const auto submit = [this](const QString &line) {
        CommandRequest request;
        request.text = line;
        request.sender = QStringLiteral("core");
        request.source = QStringLiteral("viewer");
        request.owner = ++m_serial;
        m_commands.submit(request);
    };
    if (!m_pretypeSent && !m_pretypeSetByPlayer) {
        m_pretypeSent = true;
        submit(QStringLiteral("change prompt pretype on"));
    }
    if (m_viewerClaim.due()) {
        submit(QStringLiteral("change viewer external"));
        m_viewerClaim.sentExternal();
    }
}
