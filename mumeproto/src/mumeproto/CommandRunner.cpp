// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 The MMapper Authors

#include "mumeproto/CommandRunner.h"

#include "global/parserutils.h"
#include "mumeproto/FrontendSubscriptions.h"
#include "mumeproto/TradeMessages.h"
#include "mumeproto/gameobserver.h"

#include <algorithm>
#include <cassert>
#include <chrono>
#include <utility>

#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>

namespace {

NODISCARD int64_t steadyNowMs()
{
    using namespace std::chrono;
    return duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
}

/// A line as it went to MUME, without the newline the input path adds.
NODISCARD QString chompLine(QString line)
{
    while (!line.isEmpty()
           && (line.back() == QLatin1Char('\n') || line.back() == QLatin1Char('\r'))) {
        line.chop(1);
    }
    return line;
}

/// A frontend's argument that can go into one command line: not empty, short, and without a
/// newline or another control character that would end the line or start another.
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

/// A whole number in [lo, hi], whether the JSON has it as an integer or a double.
NODISCARD std::optional<int64_t> integerOf(const QJsonValue &value,
                                           const int64_t lo,
                                           const int64_t hi)
{
    if (!value.isDouble()) {
        return std::nullopt;
    }
    const double d = value.toDouble();
    const auto n = static_cast<int64_t>(d);
    if (static_cast<double>(n) != d || n < lo || n > hi) {
        return std::nullopt;
    }
    return n;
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

CommandRunner::CommandRunner(GameObserver &observer,
                             SendFn send,
                             PublishFn publish,
                             NowFn now,
                             const mumeproto::HostTimerFactory &pacing)
    : m_observer{observer}
    , m_send{std::move(send)}
    , m_publish{std::move(publish)}
    , m_now{std::move(now)}
{
    if (pacing) {
        m_pacing = pacing([this]() {
            expire();
            if (!busy()) {
                m_pacingActive = false;
                m_pacing->stop();
            }
        });
    }
    // Every line on its way to MUME, whoever sent it: the runner's own are matched against what
    // it submitted, and anything else is foreign.
    m_observer.sig2_sentToMudString.connect(m_lifetime,
                                            [this](const QString &line) { onSentToMud(line); });
    m_observer.sig2_sentToUserTerminal.connect(m_lifetime, [this](const TerminalOutput &out) {
        if (out.source != SendToUserSourceEnum::FromMud) {
            return;
        }
        // MUME is saying something; a real prompt is reported after its chunk (onPrompt).
        m_atPrompt = false;
        m_lastActivityAt = this->now(); // `now` here is the constructor's argument
        m_seenActivity = true;
        const bool playerSpeech = std::exchange(m_playerSpeech, false);
        if (!out.goAhead && !quiet()) {
            onLine(out.text, playerSpeech);
        }
    });
    m_observer.sig2_playerSpeech.connect(m_lifetime, [this]() { m_playerSpeech = true; });
    // The quiet command's reply, from the parser, which kept it from the terminal.
    m_observer.sig2_quietLine.connect(m_lifetime, [this](const QString &line) {
        if (quiet() && m_op->replying) {
            onQuietLine(line);
        }
    });
    m_observer.sig2_quietEnded.connect(m_lifetime, [this]() {
        if (quiet() && m_op->replying) {
            m_op->ended = true;
        }
    });
    m_observer.sig2_pager.connect(m_lifetime, [this](const PagerLine &pager) { onPager(pager); });
    m_observer.sig2_realPrompt.connect(m_lifetime, [this]() { onPrompt(); });

    // The readers' packages, kept for the step whose reply is being read.
    m_observer.sig2_shopList.connect(m_lifetime, [this](const ShopList &list) {
        if (reading()) {
            m_op->list = list;
        }
    });
    m_observer.sig2_shopDeal.connect(m_lifetime, [this](const ShopDeal &deal) {
        if (reading()) {
            m_op->deal = deal;
        }
    });
    m_observer.sig2_guildTeacher.connect(m_lifetime, [this](const GuildTeacher &teacher) {
        if (teacher.sessionsLeft.has_value()) {
            m_lastSessionsLeft = teacher.sessionsLeft;
        }
        if (reading()) {
            m_op->teacher = teacher;
        }
    });
    m_observer.sig2_guildPractised.connect(m_lifetime, [this](const GuildPractised &practised) {
        if (reading()) {
            m_op->practised = practised;
        }
    });
    m_observer.sig2_charSkills.connect(m_lifetime, [this](const CharSkills &skills) {
        if (skills.sessionsLeft.has_value()) {
            m_lastSessionsLeft = skills.sessionsLeft;
        }
        if (reading()) {
            m_op->skills = true;
        }
    });
    m_observer.sig2_innOffer.connect(m_lifetime, [this](const InnOffer &offer) {
        if (reading()) {
            m_op->offer = offer;
        }
    });
    m_observer.sig2_charTrophies.connect(m_lifetime, [this](const CharTrophies &) {
        if (reading()) {
            m_op->trophies = true;
        }
    });

    m_observer.sig2_connected.connect(m_lifetime, [this]() {
        abort(QStringLiteral("disconnected"));
        resetConnection();
    });
    m_observer.sig2_disconnected.connect(m_lifetime, [this]() {
        abort(QStringLiteral("disconnected"));
        resetConnection();
    });
    m_observer.sig2_toggledEchoMode.connect(m_lifetime, [this](const bool echo) {
        m_echo = echo;
        // Lines sent while MUME echoes nothing are not reported, so what was in flight can no
        // longer be matched.
        m_sent.clear();
        abort(QStringLiteral("echo changed"));
    });
    m_observer.sig2_gameStateChanged.connect(m_lifetime, [this](const GameStateEnum state) {
        if (!isInGame(state)) {
            m_viewerClaim.newLogin();
            m_pretypeSent = false;
        }
        if (!m_op.has_value()) {
            return;
        }
        // The rent that inn.rent, and the second step of inn.retire, are for.
        const bool wanted = m_op->replying && state != GameStateEnum::PLAYING
                            && (m_op->kind == KindEnum::INN_RENT
                                || (m_op->kind == KindEnum::INN_RETIRE && m_op->state.step == 2));
        if (wanted) {
            finish(TradeStatusEnum::DONE, QString{}, false);
        } else {
            abort(QStringLiteral("left the game"));
        }
    });
}

CommandRunner::~CommandRunner()
{
    if (quiet() && m_op->replying) {
        // Nobody is left to answer a pager the parser would hide.
        m_observer.observeQuietCommand(QuietCommandEnum::END);
    }
}

int64_t CommandRunner::now() const
{
    return m_now ? m_now() : steadyNowMs();
}

void CommandRunner::setDriving(const bool driving)
{
    if (driving == m_driving) {
        return;
    }
    m_driving = driving;
    if (!driving) {
        abort(QStringLiteral("session released"));
        // Whatever was submitted through the old session will never be reported.
        m_sent.clear();
    }
}

void CommandRunner::resetConnection()
{
    m_sent.clear();
    m_pagerOpen = false;
    m_pagerOwned = false;
    m_atPrompt = false;
    m_owed = 0;
    m_lastSessionsLeft.reset();
    m_viewerClaim.reset();
    m_pretypeSent = false;
    m_pretypeSetByPlayer = false;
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

void CommandRunner::pace()
{
    if (m_pacing != nullptr && busy() && !m_pacingActive) {
        m_pacingActive = true;
        m_pacing->start(PACING_MS);
    }
}

void CommandRunner::request(const QJsonObject &payload, const Context &context)
{
    requestOperation(payload, context);
    pace();
}

void CommandRunner::requestQuiet(const QJsonObject &payload, const Context &context)
{
    requestQuietCommand(payload, context);
    pace();
}

void CommandRunner::requestOperation(const QJsonObject &payload, const Context &context)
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
        // The pieces of a stack: `list <number>` (a reply of the list's kind, with `pieces`).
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
        // Indemma FIX.351, FEAT.188: one item, its reply matched to this request.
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
        // shop.show waits for a live session to show its reply; anything else is not an
        // action at all.
        return refuse(id, action, QStringLiteral("unsupported"));
    }

    if (!context.connected) {
        return refuse(id, action, QStringLiteral("not connected"));
    }
    // In the void a command would bring the character back: only the player's own may.
    if (context.game == GameStateEnum::IN_VOID) {
        return refuse(id, action, QStringLiteral("in the void"));
    }
    if (context.game != GameStateEnum::PLAYING) {
        return refuse(id, action, QStringLiteral("not in the game"));
    }
    if (!context.driving || !m_driving) {
        return refuse(id, action, QStringLiteral("observing"));
    }
    if (!context.echo || !m_echo) {
        return refuse(id, action, QStringLiteral("echo off"));
    }
    if (m_op.has_value()) {
        return refuse(id, action, QStringLiteral("busy"));
    }
    if (m_pagerOpen) {
        // The player's own reply is at a pager: whatever the runner sent would answer it.
        return refuse(id, action, QStringLiteral("pager open"));
    }

    op.serial = ++m_serial;
    m_op.emplace(std::move(op));
    startStep();
}

void CommandRunner::requestQuietCommand(const QJsonObject &payload, const Context &context)
{
    QuietReplyState refused;
    refused.id = payload.value("id").toString();
    refused.status = TradeStatusEnum::REFUSED;
    const auto refuse = [this, &refused](const char *const reason) {
        refused.reason = QString::fromLatin1(reason);
        m_publish(makeQuietReply(refused));
    };

    // A string no longer than a trade request's argument; and then one of the commands that
    // only read, alone on its line. A command the player never sees must not act, whatever a
    // frontend asks: anything else is refused whole, and nothing of it is sent.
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
    if (!context.echo || !m_echo) {
        return refuse("echo off");
    }
    if (m_op.has_value()) {
        return refuse("busy");
    }
    if (m_pagerOpen) {
        // The player's own reply is at a pager: the command would answer it.
        return refuse("pager open");
    }
    // Never waits: a fight may start meanwhile, and the line would go out between its rounds.
    // The frontend asks again when it is quiet.
    if (!idle()) {
        return refuse("not idle");
    }

    Operation op;
    op.kind = KindEnum::QUIET;
    op.state.id = refused.id;
    op.state.action = text;
    op.commands << text;
    op.deadline = now() + QUIET_TIMEOUT_MS;
    op.serial = ++m_serial;
    m_op.emplace(std::move(op));
    submit(m_op->commands.front(), SentEnum::STEP);
}

bool CommandRunner::idle() const
{
    if (m_pagerOpen) {
        return false;
    }
    const int64_t at = now();
    // Nothing sent and nothing said for a while: whatever was owed is not coming.
    if (!m_seenActivity || at - m_lastActivityAt >= QUIET_IDLE_MS) {
        return true;
    }
    // Every line sent has had its prompt, and the last thing MUME sent was one.
    return m_atPrompt && m_owed == 0 && at - m_lastSentAt >= QUIET_SETTLE_MS;
}

void CommandRunner::submit(const QString &line, const SentEnum kind)
{
    m_sent.push_back(Sent{line, kind, m_op.has_value() ? m_op->serial : 0});
    m_send(line);
}

void CommandRunner::startStep()
{
    assert(m_op.has_value());
    Operation &op = *m_op;
    ++op.state.step;
    op.replying = false;
    op.ahead = 0;
    op.deadline = now() + STEP_TIMEOUT_MS;
    op.unclearText.clear();
    op.stepText.clear();
    op.keeperText.clear();
    op.stepLines = 0;
    op.lastPercent = -1;
    op.pages = 0;
    op.linesSincePager = 0;
    op.pageHeight = 0;
    op.list.reset();
    op.deal.reset();
    op.teacher.reset();
    op.practised.reset();
    op.skills = false;
    op.offer.reset();
    op.trophies = false;

    const auto index = static_cast<qsizetype>(op.state.step - 1);
    const QString command = (index < op.commands.size()) ? op.commands.at(index)
                                                         : op.commands.back();
    op.state.status = TradeStatusEnum::RUNNING;
    op.state.reason.clear();
    op.state.text.clear();
    publishState();
    submit(command, SentEnum::STEP);
}

void CommandRunner::publishState()
{
    if (m_op.has_value()) {
        m_publish(makeTradeOperation(m_op->state));
    }
}

void CommandRunner::finish(const TradeStatusEnum status, const QString &reason, const bool withText)
{
    if (!m_op.has_value()) {
        return;
    }
    Operation op = std::move(*m_op);
    m_op.reset();
    if (op.kind == KindEnum::QUIET) {
        // Over: the parser hides nothing more. Told before the reply goes out, so that whoever
        // hears the reply finds the terminal as it will stay.
        if (op.replying) {
            m_observer.observeQuietCommand(QuietCommandEnum::END);
        } else {
            // Submitted and never seen going to MUME (a mapper command, a line MMapper
            // rewrote): it must not stand in the way of matching what is sent later.
            std::erase_if(m_sent, [&op](const Sent &sent) {
                return sent.kind == SentEnum::STEP && sent.serial == op.serial;
            });
        }
        QuietReplyState reply;
        reply.id = op.state.id;
        reply.text = op.commands.front();
        reply.status = status;
        reply.reason = reason;
        reply.lines = op.stepText;
        while (!reply.lines.isEmpty() && reply.lines.back().trimmed().isEmpty()) {
            reply.lines.removeLast();
        }
        reply.paged = op.pages > 0;
        reply.complete = status == TradeStatusEnum::DONE && !op.truncated;
        // What was kept from the terminal is said once, for whoever lists such things, before
        // the reply that carries it.
        if (!reply.lines.isEmpty()) {
            m_publish(makeQuietHidden(reply));
        }
        m_publish(makeQuietReply(reply));
        return;
    }
    const bool reply = op.kind == KindEnum::SHOP_VALUE || op.kind == KindEnum::SHOP_MEND
                       || op.kind == KindEnum::SHOP_RESIZE;
    if (reply && status == TradeStatusEnum::DONE) {
        ShopDeal deal = keeperReply(op);
        deal.item = op.item;
        deal.request = op.state.id;
        m_publish(frontend_messages::makeShopDeal(deal));
    }
    op.state.status = status;
    op.state.reason = reason;
    op.state.text = (withText || reply) ? op.stepText : QStringList{};
    m_publish(makeTradeOperation(op.state));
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
        return; // Not running: its last status has already gone out.
    }
    if (m_pagerOpen && m_pagerOwned) {
        submit(QStringLiteral("q"), SentEnum::QUIT);
    }
    m_op->state.unanswered = true;
    finish(TradeStatusEnum::CANCELLED, QStringLiteral("cancelled"), false);
}

void CommandRunner::beforePlayerLine(const QString & /*line*/)
{
    if (!m_op.has_value()) {
        return;
    }
    // The player's line always goes, and at once; a pager the runner holds would take it as its
    // answer, so it is quit first.
    if (m_pagerOpen && m_pagerOwned) {
        submit(QStringLiteral("q"), SentEnum::QUIT);
    } else if (m_op->kind == KindEnum::QUIET) {
        // MUME answers in order: the player's reply comes after the quiet command's prompt,
        // It goes on.
        return;
    }
    abort(QStringLiteral("player input"));
}

void CommandRunner::expire()
{
    if (!m_op.has_value() || now() < m_op->deadline) {
        return;
    }
    if (m_pagerOpen && m_pagerOwned) {
        submit(QStringLiteral("q"), SentEnum::QUIT);
    }
    Operation &op = *m_op;
    if (op.kind == KindEnum::QUIET || !op.replying) {
        finish(TradeStatusEnum::FAILED, QStringLiteral("timeout"), true);
        return;
    }
    op.state.unanswered = true;
    op.stepText = (op.unclearText + op.stepText).mid(0, MAX_TEXT_LINES);
    if (changesPossessions(op.kind)) {
        finish(TradeStatusEnum::STOPPED, QStringLiteral("no clear answer"), true);
    } else {
        finish(TradeStatusEnum::FAILED,
               op.unclearText.isEmpty() ? QStringLiteral("timeout") : QStringLiteral("no reply"),
               true);
    }
}

bool CommandRunner::changesPossessions(const KindEnum kind)
{
    switch (kind) {
    case KindEnum::SHOP_BUY:
    case KindEnum::SHOP_SELL:
    case KindEnum::SHOP_MEND:
    case KindEnum::SHOP_RESIZE:
    case KindEnum::GUILD_PRACTISE:
    case KindEnum::INN_RENT:
    case KindEnum::INN_RETIRE:
        return true;
    case KindEnum::SHOP_LIST:
    case KindEnum::SHOP_VALUE:
    case KindEnum::GUILD_LIST:
    case KindEnum::INN_OFFER:
    case KindEnum::CHAR_TROPHIES:
    case KindEnum::QUIET:
        break;
    }
    return false;
}

ShopDeal CommandRunner::keeperReply(const Operation &op)
{
    return readKeeperReply(op.kind == KindEnum::SHOP_VALUE  ? ShopDealKindEnum::VALUE
                           : op.kind == KindEnum::SHOP_MEND ? ShopDealKindEnum::MEND
                                                            : ShopDealKindEnum::RESIZE,
                           op.keeperText);
}

void CommandRunner::onSentToMud(const QString &raw)
{
    const QString line = chompLine(raw);
    if (now() - m_lastActivityAt >= QUIET_IDLE_MS) {
        m_owed = 0;
    }
    const int ahead = m_owed;
    if (!m_pagerOpen) {
        ++m_owed;
    }
    m_pagerOpen = false;
    m_pagerOwned = false;
    m_atPrompt = false;
    m_lastSentAt = now();
    m_lastActivityAt = m_lastSentAt;
    m_seenActivity = true;

    if (!m_sent.empty() && m_sent.front().line == line) {
        const Sent sent = m_sent.front();
        m_sent.pop_front();
        if (sent.kind == SentEnum::STEP && m_op.has_value() && m_op->serial == sent.serial) {
            m_op->replying = true;
            m_op->deadline = now() + STEP_TIMEOUT_MS;
            if (m_op->kind == KindEnum::QUIET) {
                m_op->deadline = now() + QUIET_TIMEOUT_MS;
                if (m_op->raced) {
                    // Another reply comes first, and it is not this command's: nothing is
                    // hidden, and MUME's answer to the command is shown like any other.
                    m_op->replying = false;
                    finish(TradeStatusEnum::FAILED, QStringLiteral("overlapping command"), false);
                    return;
                }
                m_observer.observeQuietCommand(QuietCommandEnum::BEGIN, line);
            } else {
                m_op->ahead = ahead;
            }
        }
        return;
    }

    m_viewerClaim.notePlayerLine(line);
    static const QRegularExpression setsPretype{QStringLiteral(
                                                    R"(^\s*cha\w*\s+pr\w*\s+(?:pre\w*|all)\b)"),
                                                QRegularExpression::CaseInsensitiveOption};
    m_pretypeSetByPlayer = m_pretypeSetByPlayer || setsPretype.match(line).hasMatch();
    if (!m_op.has_value()) {
        return;
    }
    if (m_op->kind != KindEnum::QUIET) {
        abort(QStringLiteral("overlapping command"));
    } else if (m_op->replying) {
        m_observer.observeQuietCommand(QuietCommandEnum::FOREIGN);
    } else {
        m_op->raced = true;
    }
}

void CommandRunner::onLine(const QString &chunk, const bool playerSpeech)
{
    if (!reading()) {
        return;
    }
    QString plain = chunk;
    ParserUtils::removeAnsiMarksInPlace(plain);
    QStringList lines = plain.split(QLatin1Char('\n'));
    // A chunk ends in its newline, which leaves an empty piece after it.
    if (lines.size() > 1 && lines.back().isEmpty()) {
        lines.removeLast();
    }
    for (const QString &line : lines) {
        ++m_op->stepLines;
        ++m_op->linesSincePager;
        if (m_op->stepText.size() < MAX_TEXT_LINES) {
            m_op->stepText << chompLine(line).left(MAX_TEXT_CHARS);
            if (!playerSpeech) {
                m_op->keeperText << m_op->stepText.back();
            }
        }
    }
}

void CommandRunner::onQuietLine(const QString &raw)
{
    Operation &op = *m_op;
    const QString line = chompLine(raw);
    ++op.stepLines;
    ++op.linesSincePager;
    if (!line.trimmed().isEmpty()) {
        ++op.replyLines;
    } else if (op.replyLines == 0) {
        return; // The spacing before the reply, or before whatever else MUME said.
    }
    if (op.stepText.size() < MAX_QUIET_LINES) {
        op.stepText << line;
    } else {
        op.truncated = true;
    }
}

void CommandRunner::onPager(const PagerLine &pager)
{
    m_pagerOpen = true;
    m_atPrompt = false;
    // A quiet command owns the pager the parser hid and no other: one the player sees is in a
    // reply of the player's.
    m_pagerOwned = reading() && (m_op->kind != KindEnum::QUIET || pager.hidden);
    if (!m_pagerOwned) {
        return; // The player's reply: the player's pager.
    }
    Operation &op = *m_op;
    if (op.pages == 0 && op.lastPercent < 0) {
        op.pageHeight = op.stepLines;
    }
    // MUME shows the pager again, with the same percentage, after other output: that one was
    // answered already. A new percentage, or a whole page of lines since, is a new page.
    const bool fullPage = op.pageHeight >= 5 && op.linesSincePager >= op.pageHeight - 1;
    const bool newPage = pager.percent != op.lastPercent || fullPage;
    if (!newPage) {
        return;
    }
    if (op.pages >= MAX_PAGES) {
        submit(QStringLiteral("q"), SentEnum::QUIT);
        abort(QStringLiteral("too many pages"));
        return;
    }
    ++op.pages;
    op.lastPercent = pager.percent;
    op.linesSincePager = 0;
    op.deadline = now() + (op.kind == KindEnum::QUIET ? QUIET_TIMEOUT_MS : STEP_TIMEOUT_MS);
    submit(QString{}, SentEnum::PAGER);
}

CommandRunner::Outcome CommandRunner::judge() const
{
    const Operation &op = *m_op;
    const auto dealRefusal = [](const ShopDeal &deal) -> QString {
        switch (deal.kind) {
        case ShopDealKindEnum::MISS:
            return QStringLiteral("no such thing");
        case ShopDealKindEnum::CLOSED:
            return QStringLiteral("closed");
        case ShopDealKindEnum::REFUSED:
        case ShopDealKindEnum::VALUE:
        case ShopDealKindEnum::BUY:
        case ShopDealKindEnum::SELL:
        case ShopDealKindEnum::MEND:
        case ShopDealKindEnum::RESIZE:
            break;
        }
        return QStringLiteral("refused");
    };

    switch (op.kind) {
    case KindEnum::SHOP_LIST:
        if (op.list.has_value()) {
            return {OutcomeEnum::DONE, {}};
        }
        if (op.deal.has_value()) {
            // "There is no such thing for sale." answers a list as well: nothing matched.
            if (op.deal->kind == ShopDealKindEnum::MISS) {
                return {OutcomeEnum::DONE, {}};
            }
            return {OutcomeEnum::REFUSED, dealRefusal(*op.deal)};
        }
        break;
    case KindEnum::SHOP_BUY:
    case KindEnum::SHOP_SELL:
        if (op.deal.has_value()) {
            const auto wanted = (op.kind == KindEnum::SHOP_BUY) ? ShopDealKindEnum::BUY
                                                                : ShopDealKindEnum::SELL;
            if (op.deal->kind == wanted) {
                return {OutcomeEnum::NEXT, {}};
            }
            return {OutcomeEnum::REFUSED, dealRefusal(*op.deal)};
        }
        break;
    case KindEnum::GUILD_LIST:
        if (op.practised.has_value() && !op.practised->refused.isEmpty()) {
            return {OutcomeEnum::REFUSED, QStringLiteral("refused")};
        }
        if (op.teacher.has_value() || op.skills) {
            return {OutcomeEnum::DONE, {}};
        }
        break;
    case KindEnum::GUILD_PRACTISE:
        if (op.practised.has_value()) {
            if (!op.practised->refused.isEmpty()) {
                return {OutcomeEnum::REFUSED, QStringLiteral("refused")};
            }
            const auto &p = *op.practised;
            if (p.used.has_value() && p.most.has_value() && *p.used >= *p.most) {
                return {OutcomeEnum::DONE, QStringLiteral("limit reached")};
            }
            if (op.sessionsLeft.has_value() && *op.sessionsLeft - 1 <= 0) {
                return {OutcomeEnum::DONE, QStringLiteral("limit reached")};
            }
            return {OutcomeEnum::NEXT, {}};
        }
        break;
    case KindEnum::INN_OFFER:
        if (op.offer.has_value()) {
            return {OutcomeEnum::DONE, {}};
        }
        break;
    case KindEnum::INN_RENT:
        break;
    case KindEnum::INN_RETIRE:
        if (op.state.step == 1 && op.offer.has_value()) {
            if (op.offer->retireAsksRepeat) {
                return {OutcomeEnum::NEXT, {}};
            }
            return {OutcomeEnum::FAILED, QStringLiteral("no reply")};
        }
        break;
    case KindEnum::CHAR_TROPHIES:
        if (op.trophies) {
            return {OutcomeEnum::DONE, {}};
        }
        break;
    case KindEnum::SHOP_VALUE:
    case KindEnum::SHOP_MEND:
    case KindEnum::SHOP_RESIZE:
        if (op.deal.has_value()
            && (op.deal->kind == ShopDealKindEnum::CLOSED
                || op.deal->kind == ShopDealKindEnum::MISS)) {
            return {OutcomeEnum::REFUSED, dealRefusal(*op.deal)};
        }
        if (!keeperReply(op).keeper.isEmpty()) {
            return {OutcomeEnum::DONE, {}};
        }
        break;
    case KindEnum::QUIET:
        // Judged by the parser's window alone: the prompt that closed it ends the reply, and
        // every prompt before that is of something else.
        if (!op.ended) {
            return {OutcomeEnum::WAIT, {}};
        }
        if (op.replyLines > 0) {
            return {OutcomeEnum::DONE, {}};
        }
        return {OutcomeEnum::FAILED, QStringLiteral("no reply")};
    }

    return {OutcomeEnum::WAIT, {}};
}

void CommandRunner::onPrompt()
{
    m_pagerOpen = false;
    m_pagerOwned = false;
    m_atPrompt = true;
    if (m_owed > 0) {
        --m_owed;
    }

    if (m_op.has_value() && m_op->replying && m_op->ahead > 0) {
        --m_op->ahead;
    } else if (reading()) {
        const Outcome outcome = judge();
        Operation &op = *m_op;
        switch (outcome.kind) {
        case OutcomeEnum::WAIT:
            if (op.kind != KindEnum::QUIET) {
                op.unclearText = (op.unclearText + op.stepText).mid(0, MAX_TEXT_LINES);
                op.stepText.clear();
                op.keeperText.clear();
                op.stepLines = 0;
                op.linesSincePager = 0;
            }
            break;
        case OutcomeEnum::NEXT: {
            if (op.sessionsLeft.has_value()) {
                --*op.sessionsLeft;
            }
            const bool more = op.untilLimit ? op.state.step < MAX_PRACTISE
                                            : op.state.step < op.state.steps;
            if (more) {
                startStep();
            } else {
                finish(TradeStatusEnum::DONE, QString{}, false);
            }
            break;
        }
        case OutcomeEnum::DONE:
            finish(TradeStatusEnum::DONE, outcome.reason, false);
            break;
        case OutcomeEnum::REFUSED:
            if (op.state.step == 1) {
                finish(TradeStatusEnum::REFUSED, outcome.reason, true);
            } else if (op.kind == KindEnum::GUILD_PRACTISE && op.untilLimit) {
                // Practising as far as the teacher goes ends at the teacher's refusal.
                finish(TradeStatusEnum::DONE, QStringLiteral("limit reached"), false);
            } else {
                finish(TradeStatusEnum::STOPPED, outcome.reason, true);
            }
            break;
        case OutcomeEnum::FAILED:
            finish(TradeStatusEnum::FAILED, outcome.reason, true);
            break;
        }
    }

    maybeSetViewer();
}

void CommandRunner::maybeSetViewer()
{
    if (m_op.has_value() || m_pagerOpen || !m_driving || !m_echo || !m_observer.isViewerClaimed()
        || m_observer.getGameState() != GameStateEnum::PLAYING) {
        return;
    }
    if (!m_pretypeSent && !m_pretypeSetByPlayer) {
        submit(QStringLiteral("change prompt pretype on"), SentEnum::VIEWER);
        m_pretypeSent = true;
    }
    if (m_viewerClaim.due()) {
        submit(QStringLiteral("change viewer external"), SentEnum::VIEWER);
        m_viewerClaim.sentExternal();
    }
}
