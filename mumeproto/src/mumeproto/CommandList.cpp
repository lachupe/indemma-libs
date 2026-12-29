// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 The MMapper Authors

#include "mumeproto/CommandList.h"

#include "global/parserutils.h"
#include "mumeproto/CommandClock.h"
#include "mumeproto/gameobserver.h"
#include "mumetext/LineReader.h"
#include "mumetext/MarkedInfo.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <utility>

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QUuid>

namespace {

using S = CommandStateEnum;
using G = CommandGroundEnum;

const QString g_leaving = QStringLiteral("leaving");
const QString g_earlier = QStringLiteral("earlier command");
const QString g_busy = QStringLiteral("busy");
const QString g_noAnswer = QStringLiteral("no answer");
const QString g_passedOver = QStringLiteral("passed over");
const QString g_neverLeft = QStringLiteral("never left");
const QString g_unknownAnswer = QStringLiteral("unknown answer");
const QString g_fitsTwo = QStringLiteral("fits two commands");
const QString g_listFull = QStringLiteral("list full");
const QString g_scriptLimit = QStringLiteral("script limit");
const QString g_checkDue = QStringLiteral("due");
const QString g_checkRunning = QStringLiteral("running");

NODISCARD bool isScriptSender(const QString &sender)
{
    return sender == QStringLiteral("script") || sender == QStringLiteral("action");
}

NODISCARD int64_t steadyNowMs()
{
    using namespace std::chrono;
    if (command_clock::g_forTests != nullptr) {
        return command_clock::g_forTests();
    }
    return duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
}

NODISCARD QString chompLine(QString line)
{
    while (line.endsWith(QLatin1Char('\n')) || line.endsWith(QLatin1Char('\r'))) {
        line.chop(1);
    }
    return line;
}

NODISCARD QString asItLeaves(QString line)
{
    ParserUtils::removeAnsiMarksInPlace(line);
    return line;
}

NODISCARD QString stateName(const S state)
{
    switch (state) {
    case S::WAITING:
        return QStringLiteral("waiting");
    case S::SENT:
        return QStringLiteral("sent");
    case S::DONE:
        return QStringLiteral("done");
    case S::REFUSED:
        return QStringLiteral("refused");
    case S::DROPPED:
        return QStringLiteral("dropped");
    case S::UNCLEAR:
        break;
    }
    return QStringLiteral("unclear");
}

NODISCARD QString groundName(const G ground)
{
    switch (ground) {
    case G::WORDS:
        return QStringLiteral("words");
    case G::STATE:
        return QStringLiteral("state");
    case G::ORDER:
        return QStringLiteral("order");
    case G::NONE:
        break;
    }
    return {};
}

NODISCARD bool flagOf(const QJsonValue &value)
{
    if (value.isBool()) {
        return value.toBool();
    }
    if (value.isDouble()) {
        return value.toDouble() != 0.0;
    }
    return false;
}

NODISCARD bool fightingOf(const QJsonValue &value)
{
    if (value.isBool()) {
        return value.toBool();
    }
    if (value.isString()) {
        return !value.toString().trimmed().isEmpty();
    }
    if (value.isDouble()) {
        return value.toDouble() > 0.0;
    }
    return false;
}

NODISCARD std::optional<int64_t> charIdOf(const QJsonValue &value)
{
    if (!value.isDouble()) {
        return std::nullopt;
    }
    const double d = value.toDouble();
    if (!(d >= 0.0 && d <= 9007199254740991.0) || d != std::floor(d)) {
        return std::nullopt;
    }
    return static_cast<int64_t>(d);
}

NODISCARD bool isHeldEntry(const std::shared_ptr<ListedCommand> &entry)
{
    return entry->state == S::WAITING && entry->reason != g_leaving;
}

NODISCARD bool isCheckActive(const std::shared_ptr<ListedCommand> &entry)
{
    return !entry->ended && entry->state == S::UNCLEAR
           && (entry->check == g_checkDue || entry->check == g_checkRunning);
}

} // namespace

GmcpMessage makeCommandState(const ListedCommand &command, const int64_t nowMs)
{
    const CommandRequest &request = command.request;
    QJsonObject obj;
    obj["id"] = request.id;
    const bool marked = request.sender == QStringLiteral("read")
                        && !marked_info::tokenOf(request.text).isEmpty();
    obj["text"] = marked ? QStringLiteral("info") : request.text;
    obj["sender"] = request.sender;
    obj["source"] = request.source;
    obj["costs"] = command.traits.costs;
    obj["state"] = stateName(command.state);
    obj["reason"] = command.reason;
    obj["mayHaveHappened"] = command.state == S::SENT || command.state == S::DONE
                             || command.state == S::UNCLEAR;
    obj["ground"] = groundName(command.ground);
    obj["answer"] = marked ? QJsonArray{} : QJsonArray::fromStringList(command.answer);
    if (command.answerCut) {
        obj["answerCut"] = true;
    }
    obj["ageMs"] = static_cast<qint64>(nowMs - command.askedAt);
    if (command.sentAt.has_value()) {
        obj["wireSequence"] = static_cast<qint64>(command.wireSequence);
        obj["sentMs"] = static_cast<qint64>(*command.sentAt - command.askedAt);
    }
    if (command.answeredAt.has_value()) {
        obj["answeredMs"] = static_cast<qint64>(*command.answeredAt - command.askedAt);
    }
    if (!command.check.isEmpty()) {
        obj["check"] = command.check;
    }
    if (request.operation != nullptr) {
        QJsonObject operation;
        operation["id"] = request.operation->id;
        operation["action"] = request.operation->action;
        operation["step"] = request.step;
        operation["steps"] = request.operation->steps;
        operation["done"] = request.operation->done;
        operation["refused"] = request.operation->refused;
        operation["unclear"] = request.operation->unclear;
        obj["operation"] = operation;
    }
    const QByteArray json = QJsonDocument{obj}.toJson(QJsonDocument::Compact);
    return GmcpMessage{GmcpMessageTypeEnum::MMAPPER_COMMAND_STATE,
                       GmcpJson{QString::fromUtf8(json)}};
}

bool ListedCommand::isOwedAnAnswer() const
{
    return state == S::SENT || (isListening() && (reason == g_noAnswer || reason == g_passedOver));
}

CommandListener::~CommandListener() = default;

CommandList::CommandList(GameObserver &observer,
                         SendFn send,
                         PublishFn publish,
                         NowFn now,
                         const mumeproto::HostTimerFactory &pacing,
                         SendingFn sending)
    : m_observer{observer}
    , m_send{std::move(send)}
    , m_publish{std::move(publish)}
    , m_now{std::move(now)}
    , m_sending{std::move(sending)}
{
    if (pacing) {
        m_pacing = pacing([this]() {
            expire();
            if (m_commands.empty() && m_leaving.empty()) {
                m_pacingActive = false;
                m_pacing->stop();
            }
        });
    }
    m_observer.sig2_leavingToMud.connect(m_lifetime,
                                         [this](const QString &text) { onLeaving(text); });
    m_observer.sig2_mudLine.connect(m_lifetime, [this](const MudLine &line) { onMudLine(line); });
    m_observer.sig2_pager.connect(m_lifetime, [this](const PagerLine &pager) { onPager(pager); });
    m_observer.sig2_realPrompt.connect(m_lifetime, [this]() { onPrompt(); });

    m_observer.sig2_shopList.connect(m_lifetime,
                                     [this](const ShopList &list) { m_block.list = list; });
    m_observer.sig2_shopDeal.connect(m_lifetime,
                                     [this](const ShopDeal &deal) { m_block.deal = deal; });
    m_observer.sig2_guildTeacher.connect(m_lifetime, [this](const GuildTeacher &teacher) {
        m_block.teacher = teacher;
    });
    m_observer.sig2_guildPractised.connect(m_lifetime, [this](const GuildPractised &practised) {
        m_block.practised = practised;
    });
    m_observer.sig2_charSkills.connect(m_lifetime,
                                       [this](const CharSkills &) { m_block.skills = true; });
    m_observer.sig2_innOffer.connect(m_lifetime,
                                     [this](const InnOffer &offer) { m_block.offer = offer; });
    m_observer.sig2_charTrophies.connect(m_lifetime,
                                         [this](const CharTrophies &) { m_block.trophies = true; });
    m_observer.sig2_itemEvent.connect(m_lifetime, [this](const ItemEvent &event) {
        if (m_block.itemEvents.size() < AnswerBlock::MAX_LINES) {
            m_block.itemEvents.push_back(event);
        }
    });

    m_observer.sig2_connected.connect(m_lifetime, [this]() { resetConnection(); });
    m_observer.sig2_disconnected.connect(m_lifetime, [this]() { resetConnection(); });
    m_observer.sig2_toggledEchoMode.connect(m_lifetime,
                                            [this](bool) { end(QStringLiteral("echo changed")); });
    m_observer.sig2_loginPrompt.connect(m_lifetime, [this](const LoginPrompt &prompt) {
        m_loginPrompt = prompt.kind != LoginPromptKindEnum::NONE;
    });
    m_observer.sig2_gameStateChanged.connect(m_lifetime, [this](const GameStateEnum state) {
        onGameState(state);
    });
    m_observer.sig2_sentToUserGmcp.connect(m_lifetime,
                                           [this](const GmcpMessage &msg) { onGmcp(msg); });
    m_observer.sig2_roomPosition.connect(m_lifetime, [this](const RoomPosition &position) {
        if (position.serverId != m_room || position.moved != CommandEnum::LOOK) {
            m_retireAskedAt.reset();
            m_quietFrom = this->now();
        }
        m_room = position.serverId;
    });
    m_observer.setCommandLookup(
        [this](const CommandMatchFn &accepts, const CommandMatchEnum match) {
            return findCommand(accepts, match);
        },
        [this](const QString &id) { return commandPending(id); });
}

CommandList::~CommandList()
{
    m_observer.setCommandLookup({}, {});
}

int64_t CommandList::now() const
{
    return m_now ? m_now() : steadyNowMs();
}

bool CommandList::echo() const
{
    return m_observer.isEchoOn();
}

bool CommandList::listing() const
{
    return echo() && !m_loginPrompt && isInGame(m_observer.getGameState());
}

bool CommandList::leftBy(const ListedCommand &command, const GameStateEnum state) const
{
    const CommandWordsEnum words = command.traits.words;
    if (words == CommandWordsEnum::QUIT) {
        return state == GameStateEnum::QUIT;
    }
    if (words == CommandWordsEnum::RETIRE) {
        return state == GameStateEnum::RENTED && m_retireAskedAt.has_value()
               && command.sentAt.value_or(command.askedAt) - *m_retireAskedAt < RETIRE_REPEAT_MS;
    }
    return words == CommandWordsEnum::RENT && state == GameStateEnum::RENTED;
}

CommandList::Entry CommandList::find(const QString &id) const
{
    const auto it = std::find_if(m_commands.begin(), m_commands.end(), [&id](const Entry &entry) {
        return entry->request.id == id;
    });
    return it == m_commands.end() ? nullptr : *it;
}

QString CommandList::freeId(const QString &wanted) const
{
    if (!wanted.isEmpty() && find(wanted) == nullptr) {
        return wanted;
    }
    return QUuid::createUuid().toString(QUuid::WithoutBraces);
}

CommandList::Entry CommandList::makeEntry(const CommandRequest &request) const
{
    auto entry = std::make_shared<ListedCommand>();
    entry->request = request;
    entry->request.id = freeId(request.id);
    entry->traits = commandTraitsOf(request.text);
    entry->askedAt = now();
    entry->clockFrom = entry->askedAt;
    return entry;
}

CommandList::Entry CommandList::add(const CommandRequest &request, const QString &reason)
{
    const Entry entry = makeEntry(request);
    m_commands.push_back(entry);
    change(entry, S::WAITING, reason);
    pace();
    return entry;
}

void CommandList::turnAway(const CommandRequest &request,
                           const CommandStateEnum state,
                           const QString &reason)
{
    change(makeEntry(request), state, reason);
}

bool CommandList::makeRoom()
{
    if (m_commands.size() < MAX_COMMANDS) {
        return true;
    }
    auto it = std::find_if(m_commands.begin(), m_commands.end(), [](const Entry &entry) {
        return entry->state != S::WAITING && entry->state != S::SENT && !isCheckActive(entry);
    });
    if (it == m_commands.end()) {
        it = std::find_if(m_commands.begin(), m_commands.end(), [](const Entry &entry) {
            return entry->state == S::SENT;
        });
    }
    if (it == m_commands.end()) {
        it = std::find_if(m_commands.begin(), m_commands.end(), [](const Entry &entry) {
            return isHeldEntry(entry)
                   && ((entry->request.owner != 0 && !entry->traits.costs)
                       || isScriptSender(entry->request.sender));
        });
    }
    if (it == m_commands.end()) {
        it = std::find_if(m_commands.begin(), m_commands.end(), [](const Entry &entry) {
            return entry->state != S::WAITING && entry->state != S::SENT;
        });
    }
    if (it == m_commands.end()) {
        return false;
    }
    const Entry entry = *it;
    m_commands.erase(it);
    if (m_listener != nullptr) {
        m_listener->onCommandEvicted(*entry);
    }
    if (entry->state == S::WAITING) {
        change(entry, S::DROPPED, g_listFull);
        return true;
    }
    if (entry->state == S::SENT) {
        change(entry, S::UNCLEAR, g_listFull);
    }
    if (m_listener != nullptr && !entry->clockOver) {
        m_listener->onClockRanOut(*entry);
    }
    return true;
}

void CommandList::submit(const CommandRequest &request)
{
    if (!listing()) {
        m_send(request.text);
        return;
    }
    if (!isSending()) {
        std::erase_if(m_leaving, [](const Leaving &one) { return one.command == nullptr; });
    }
    if (isScriptSender(request.sender)) {
        submitScript(request);
        return;
    }
    int number = 0;
    for (const SentCommand &line : splitSentCommands(request.text, 0)) {
        if (line.verb.isEmpty()) {
            continue;
        }
        ++number;
        CommandRequest one = request;
        one.text = line.line;
        if (number > 1 && !request.id.isEmpty()) {
            one.id = QStringLiteral("%1#%2").arg(request.id).arg(number);
        }
        const bool room = makeRoom();
        if (!room && request.owner != 0) {
            turnAway(one, S::DROPPED, g_listFull);
            return;
        }
        m_leaving.push_back(
            Leaving{asItLeaves(line.line), room ? add(one, g_leaving) : nullptr, now()});
        if (!room) {
            turnAway(one, S::UNCLEAR, g_listFull);
        }
    }
    m_send(request.text);
}

void CommandList::submitScript(const CommandRequest &request)
{
    dispatchHeldScripts();
    int number = 0;
    for (const SentCommand &line : splitSentCommands(request.text, 0)) {
        if (line.verb.isEmpty()) {
            continue;
        }
        if (!listing() || !m_endReason.isEmpty()) {
            return;
        }
        ++number;
        CommandRequest one = request;
        one.text = line.line;
        if (number > 1 && !request.id.isEmpty()) {
            one.id = QStringLiteral("%1#%2").arg(request.id).arg(number);
        }
        if (waitingScriptCount() == 0 && inFlightScriptCount() < MAX_SCRIPT_UNANSWERED) {
            if (m_listener != nullptr) {
                m_listener->onBeforeSend(one.text);
            }
            if (!listing() || !m_endReason.isEmpty()) {
                turnAway(one, S::DROPPED, m_endReason.isEmpty() ? g_neverLeft : m_endReason);
                return;
            }
            if (waitingScriptCount() == 0 && inFlightScriptCount() < MAX_SCRIPT_UNANSWERED) {
                if (!makeRoom()) {
                    turnAway(one, S::DROPPED, g_listFull);
                    continue;
                }
                const Entry entry = add(one, g_leaving);
                m_leaving.push_back(Leaving{asItLeaves(line.line), entry, now()});
                m_send(line.line);
                continue;
            }
        }
        if (waitingScriptCount() >= MAX_SCRIPT_WAITING) {
            turnAway(one, S::DROPPED, g_scriptLimit);
            continue;
        }
        if (!makeRoom()) {
            turnAway(one, S::DROPPED, g_listFull);
            continue;
        }
        std::ignore = add(one, g_scriptLimit);
    }
    if (number == 0 && listing() && m_endReason.isEmpty() && waitingScriptCount() == 0
        && inFlightScriptCount() < MAX_SCRIPT_UNANSWERED) {
        if (m_listener != nullptr) {
            m_listener->onBeforeSend(request.text);
        }
        if (listing() && m_endReason.isEmpty() && waitingScriptCount() == 0
            && inFlightScriptCount() < MAX_SCRIPT_UNANSWERED) {
            m_send(request.text);
        }
    }
}

void CommandList::dispatchHeldScripts()
{
    if (m_dispatchingScripts || m_judging || !listing() || !m_endReason.isEmpty()) {
        return;
    }
    struct NODISCARD Guard final
    {
        bool &flag;
        explicit Guard(bool &f)
            : flag{f}
        {
            flag = true;
        }
        ~Guard() { flag = false; }
        DELETE_CTORS_AND_ASSIGN_OPS(Guard);
    } guard{m_dispatchingScripts};

    while (listing() && m_endReason.isEmpty() && inFlightScriptCount() < MAX_SCRIPT_UNANSWERED) {
        const auto it = std::find_if(m_commands.begin(), m_commands.end(), [](const Entry &entry) {
            return isScriptSender(entry->request.sender) && entry->state == S::WAITING
                   && entry->reason == g_scriptLimit;
        });
        if (it == m_commands.end()) {
            break;
        }
        const Entry entry = *it;
        if (m_listener != nullptr) {
            m_listener->onBeforeSend(entry->request.text);
        }
        if (!listing() || !m_endReason.isEmpty()) {
            break;
        }
        if (entry->state != S::WAITING || entry->reason != g_scriptLimit) {
            continue;
        }
        m_leaving.push_back(Leaving{asItLeaves(entry->request.text), entry, now()});
        change(entry, S::WAITING, g_leaving);
        m_send(entry->request.text);
    }
}

void CommandList::hold(const CommandRequest &request, const QString &reason)
{
    if (makeRoom()) {
        std::ignore = add(request, reason);
    } else {
        turnAway(request, S::DROPPED, g_listFull);
    }
}

void CommandList::release(const uint64_t owner, const int step)
{
    for (const Entry &entry : m_commands) {
        if (entry->request.owner != owner || entry->request.step != step || !isHeldEntry(entry)) {
            continue;
        }
        const Entry released = entry;
        m_leaving.push_back(Leaving{asItLeaves(released->request.text), released, now()});
        change(released, S::WAITING, g_leaving);
        m_send(released->request.text);
        return;
    }
}

int CommandList::dropHeld(const uint64_t owner, const QString &reason)
{
    int dropped = 0;
    const std::vector<Entry> all = m_commands;
    for (const Entry &entry : all) {
        if (entry->request.owner == owner && isHeldEntry(entry)) {
            change(entry, S::DROPPED, m_endReason.isEmpty() ? reason : m_endReason);
            ++dropped;
        }
    }
    return dropped;
}

void CommandList::setWaitingReason(const uint64_t owner, const int step, const QString &reason)
{
    for (const Entry &entry : m_commands) {
        if (entry->request.owner == owner && entry->request.step == step && isHeldEntry(entry)) {
            if (entry->reason != reason) {
                change(entry, S::WAITING, reason);
            }
            return;
        }
    }
}

void CommandList::answerPager(const QString &text)
{
    m_leaving.push_back(Leaving{text, nullptr, now()});
    m_send(text);
}

void CommandList::restartClock(const uint64_t owner, const int step)
{
    for (const Entry &entry : m_commands) {
        if (entry->request.owner == owner && entry->request.step == step) {
            entry->clockFrom = now();
        }
    }
}

void CommandList::setCheck(const QString &id, const QString &check)
{
    const Entry entry = find(id);
    if (entry == nullptr || entry->check == check) {
        return;
    }
    const int64_t at = now();
    const bool wasActive = entry->check == g_checkDue || entry->check == g_checkRunning;
    const bool isActive = check == g_checkDue || check == g_checkRunning;
    entry->check = check;
    if (wasActive && !isActive) {
        entry->changedAt = at;
    }
    m_publish(makeCommandState(*entry, at));
}

bool CommandList::resolveByState(const QString &id, const QString &check)
{
    const Entry entry = find(id);
    if (entry == nullptr || entry->state != S::UNCLEAR || entry->ended) {
        return false;
    }
    entry->check = check;
    change(entry, S::DONE, {}, G::STATE);
    return true;
}

CommandList::DropEnum CommandList::drop(const QString &id)
{
    const Entry entry = find(id);
    if (entry == nullptr) {
        return DropEnum::UNKNOWN;
    }
    if (entry->state != S::WAITING || !isHeldEntry(entry)) {
        return DropEnum::STANDS;
    }
    change(entry, S::DROPPED, QStringLiteral("taken back"));
    return DropEnum::TAKEN_BACK;
}

CommandList::Entry CommandList::firstSent() const
{
    const auto it = std::find_if(m_commands.begin(), m_commands.end(), [](const Entry &entry) {
        return entry->state == S::SENT;
    });
    return it == m_commands.end() ? nullptr : *it;
}

const ListedCommand *CommandList::oldestSent() const
{
    return firstSent().get();
}

std::optional<SentCommand> CommandList::findCommand(const CommandMatchFn &accepts,
                                                    const CommandMatchEnum match) const
{
    const auto matched = [&accepts](const Entry &entry) -> std::optional<SentCommand> {
        SentCommand sent{entry->request.text, entry->sentAt.value_or(entry->askedAt)};
        sent.id = entry->request.id;
        return (!accepts || accepts(sent)) ? std::optional<SentCommand>{std::move(sent)}
                                           : std::nullopt;
    };
    if (match == CommandMatchEnum::IN_TURN || match == CommandMatchEnum::ANSWERED) {
        if (m_block.beginsEmpty()) {
            return std::nullopt;
        }
        const Entry entry = firstSent();
        if (entry == nullptr) {
            return std::nullopt;
        }
        if (match == CommandMatchEnum::ANSWERED
            && (hasWordsMatch() || !takesInTurn(entry->traits, m_block))) {
            return std::nullopt;
        }
        return matched(entry);
    }
    const auto sent = [](const Entry &entry) { return entry->state == S::SENT; };
    const auto owed = [](const Entry &entry) {
        return entry->state != S::SENT && entry->isOwedAnAnswer();
    };
    const auto listening = [](const Entry &entry) {
        return entry->isListening() && !entry->isOwedAnAnswer();
    };
    for (const auto pred : {+sent, +owed, +listening}) {
        for (const Entry &entry : m_commands) {
            if (!pred(entry)) {
                continue;
            }
            if (auto found = matched(entry)) {
                return found;
            }
        }
    }
    return std::nullopt;
}

CommandPendingEnum CommandList::commandPending(const QString &id) const
{
    const Entry entry = find(id);
    if (entry == nullptr) {
        return CommandPendingEnum::CLOSED;
    }
    if (entry->state == S::WAITING || entry->state == S::SENT) {
        return CommandPendingEnum::PENDING;
    }
    if (entry->isOwedAnAnswer()) {
        return entry->clockOver ? CommandPendingEnum::TIMED_OUT : CommandPendingEnum::PENDING;
    }
    return CommandPendingEnum::CLOSED;
}

std::vector<GmcpMessage> CommandList::states() const
{
    std::vector<GmcpMessage> result;
    for (const Entry &entry : m_commands) {
        result.push_back(makeCommandState(*entry, now()));
    }
    return result;
}

std::optional<GmcpMessage> CommandList::stateOf(const QString &id) const
{
    const Entry entry = find(id);
    return entry == nullptr ? std::nullopt : std::optional{makeCommandState(*entry, now())};
}

bool CommandList::hasLeaving() const
{
    const int64_t at = now();
    return isSending()
           || std::any_of(m_leaving.begin(), m_leaving.end(), [at](const Leaving &one) {
                  return at - one.since < STEP_TIMEOUT_MS;
              });
}

size_t CommandList::inFlightScriptCount() const
{
    return static_cast<size_t>(std::count_if(m_commands.begin(),
                                             m_commands.end(),
                                             [](const Entry &entry) {
                                                 return isScriptSender(entry->request.sender)
                                                        && (entry->state == S::SENT
                                                            || (entry->state == S::WAITING
                                                                && entry->reason == g_leaving));
                                             }));
}

size_t CommandList::waitingScriptCount() const
{
    return static_cast<size_t>(std::count_if(m_commands.begin(),
                                             m_commands.end(),
                                             [](const Entry &entry) {
                                                 return isScriptSender(entry->request.sender)
                                                        && entry->state == S::WAITING
                                                        && entry->reason == g_scriptLimit;
                                             }));
}

bool CommandList::hasHeldScript() const
{
    return waitingScriptCount() > 0;
}

bool CommandList::quietBlocked() const
{
    return m_waitingFlag || m_bashedFlag || hasHeldScript()
           || std::any_of(m_commands.begin(), m_commands.end(), [](const Entry &entry) {
                  return entry->state == S::SENT
                         && entry->request.sender != QStringLiteral("read")
                         && entry->request.sender != QStringLiteral("core");
              });
}

void CommandList::syncQuiet()
{
    const bool blocked = quietBlocked();
    if (blocked || m_quietBlocked) {
        m_quietFrom = now();
    }
    m_quietBlocked = blocked;
}

void CommandList::clearRoomState()
{
    m_selfFighting = false;
    m_waitingFlag = false;
    m_bashedFlag = false;
    m_roomFighting.clear();
    m_quietFrom.reset();
    m_quietBlocked = false;
}

bool CommandList::fightInRoom() const
{
    return m_selfFighting || !m_roomFighting.empty();
}

bool CommandList::mayBeAnswered(const uint64_t exceptOwner) const
{
    return (m_unansweredAt && now() - *m_unansweredAt < LATE_ANSWER_MS)
           || std::any_of(m_commands.begin(), m_commands.end(), [exceptOwner](const Entry &entry) {
                  return entry->request.owner != exceptOwner && entry->isOwedAnAnswer();
              });
}

bool CommandList::hasUnanswered() const
{
    return oldestSent() != nullptr || hasLeaving() || hasHeldScript();
}

bool CommandList::isQuiet(const bool allowFight) const
{
    if (fightInRoom()
        && (!allowFight || !listing() || hasUnanswered() || m_spinnerTurnedAt.has_value())) {
        return false;
    }
    return !m_waitingFlag && !m_bashedFlag && settled()
           && (!m_quietFrom.has_value() || now() - *m_quietFrom >= QUIET_MS);
}

bool CommandList::canContinueListing() const
{
    return listing() && !fightInRoom() && !quietBlocked() && !hasLeaving() && !m_pagerOpen
           && !m_spinnerTurnedAt.has_value();
}

bool CommandList::settled() const
{
    const int64_t at = now();
    if (m_pagerOpen || hasLeaving() || hasHeldScript()) {
        return false;
    }
    if (!m_seenActivity || at - m_lastActivityAt >= STEP_TIMEOUT_MS) {
        return true;
    }
    return m_atPrompt && oldestSent() == nullptr && at - m_lastSentAt >= SETTLE_MS;
}

void CommandList::change(const Entry &entry,
                         const CommandStateEnum state,
                         const QString &reason,
                         const CommandGroundEnum ground)
{
    ListedCommand &command = *entry;
    if (CommandOperation *const operation = command.request.operation.get()) {
        operation->unclear += (state == S::UNCLEAR ? 1 : 0) - (command.state == S::UNCLEAR ? 1 : 0);
        operation->done += state == S::DONE ? 1 : 0;
        operation->refused += state == S::REFUSED ? 1 : 0;
    }
    command.state = state;
    command.reason = reason;
    command.ground = ground;
    command.changedAt = now();
    syncQuiet();
    m_publish(makeCommandState(command, command.changedAt));
    if (m_listener != nullptr && state != S::WAITING && state != S::SENT) {
        m_listener->onCommandChanged(command);
    }
}

void CommandList::addWords(ListedCommand &command) const
{
    const QStringList lines = answerLines(command.traits, m_block);
    command.answerCut = command.answerCut || lines.size() > MAX_ANSWER_LINES;
    for (const QString &line : lines.mid(0, MAX_ANSWER_LINES)) {
        command.answer << line.left(MAX_ANSWER_CHARS);
    }
    while (command.answer.size() > MAX_ANSWER_LINES) {
        command.answer.removeFirst();
        command.answerCut = true;
    }
}

void CommandList::takeAnswer(ListedCommand &command) const
{
    addWords(command);
    command.answeredAt = now();
}

void CommandList::onLeaving(const QString &text)
{
    QStringList ids;
    for (const SentCommand &line : splitSentCommands(text, 0)) {
        ids << leave(line.line);
    }
    m_observer.setLeavingIds(ids);
}

QString CommandList::leave(const QString &line)
{
    m_atPrompt = false;
    m_lastSentAt = now();
    m_lastActivityAt = m_lastSentAt;
    m_seenActivity = true;

    Entry entry;
    bool pagerAnswer = false;
    const auto matched = std::find_if(m_leaving.begin(),
                                      m_leaving.end(),
                                      [&line](const Leaving &one) { return one.text == line; });
    if (matched != m_leaving.end()) {
        entry = matched->command;
        pagerAnswer = entry == nullptr;
        const std::vector<Leaving> overtaken{m_leaving.begin(), matched};
        m_leaving.erase(m_leaving.begin(), matched + 1);
        for (const Leaving &one : overtaken) {
            if (one.command != nullptr) {
                change(one.command,
                       one.mayHaveLeft ? S::UNCLEAR : S::DROPPED,
                       one.mayHaveLeft ? g_noAnswer : g_neverLeft);
            }
        }
    }
    if (m_pagerOpen) {
        closePager();
        if (entry != nullptr) {
            change(entry, S::DROPPED, QStringLiteral("answered the pager"));
        }
        return {};
    }
    if (pagerAnswer || !listing()) {
        return {};
    }
    if (line.trimmed().isEmpty()) {
        if (m_listener != nullptr) {
            m_listener->onEmptyLineLeft();
        }
        return {};
    }
    const bool nobodyListens = std::none_of(m_commands.begin(),
                                            m_commands.end(),
                                            [](const Entry &one) { return one->isOpen(); });
    if (nobodyListens && !m_judging) {
        m_block = AnswerBlock{};
    }
    if (entry == nullptr) {
        const auto unmatched = std::find_if(m_leaving.begin(),
                                            m_leaving.end(),
                                            [](const Leaving &one) {
                                                return one.command != nullptr && !one.mayHaveLeft;
                                            });
        if (unmatched != m_leaving.end()) {
            unmatched->mayHaveLeft = true;
        }
        if (!makeRoom()) {
            return {};
        }
        CommandRequest request;
        request.text = line;
        request.sender = QStringLiteral("other");
        entry = add(request, g_leaving);
    }
    std::erase(m_commands, entry);
    m_commands.insert(std::find_if(m_commands.begin(),
                                   m_commands.end(),
                                   [](const Entry &one) { return one->state == S::WAITING; }),
                      entry);
    entry->wireSequence = ++m_wireSequence;
    entry->sentAt = now();
    entry->clockFrom = now();
    if (entry->request.sender != QStringLiteral("read")
        && entry->request.sender != QStringLiteral("core")) {
        m_quietFrom = entry->sentAt;
    }
    change(entry, S::SENT, {});
    if (m_listener != nullptr) {
        m_listener->onCommandLeft(*entry);
    }
    return entry->request.id;
}

void CommandList::moveClocks(const int64_t byMs)
{
    for (const Entry &entry : m_commands) {
        if (!entry->clockOver) {
            entry->clockFrom += byMs;
        }
    }
}

void CommandList::closePager()
{
    if (m_pagerSince.has_value()) {
        moveClocks(now() - *m_pagerSince);
    }
    m_pagerSince.reset();
    m_pagerOpen = false;
    m_pagerOwned = false;
}

void CommandList::onMudLine(const MudLine &line)
{
    m_atPrompt = false;
    m_lastActivityAt = now();
    m_seenActivity = true;
    if (!line.spinner) {
        m_spinnerTurnedAt.reset();
        m_block.add(chompLine(line.text), line.mark);
        return;
    }
    if (m_spinnerTurnedAt.has_value()) {
        moveClocks(now() - *m_spinnerTurnedAt);
    }
    m_spinnerTurnedAt = now();
    for (const Entry &entry : std::vector<Entry>{m_commands}) {
        if (entry->state == S::SENT && entry->reason != g_busy) {
            change(entry, S::SENT, g_busy);
        }
    }
}

void CommandList::onPager(const PagerLine &pager)
{
    m_atPrompt = false;
    m_lastActivityAt = now();
    m_seenActivity = true;
    m_block.pagers.push_back(AnswerBlock::Pager{m_block.lines.size(), pager});
    if (!m_pagerOpen) {
        m_pagerSince = now();
    }
    m_pagerOpen = true;
    m_pagerOwned = m_listener != nullptr && m_listener->onPager(pager);
}

void CommandList::onPrompt()
{
    closePager();
    m_spinnerTurnedAt.reset();
    m_atPrompt = true;
    m_judging = true;
    judge();
    for (const Entry &entry : std::vector<Entry>{m_commands}) {
        if (entry->state == S::SENT && entry->reason == g_busy) {
            change(entry, S::SENT, {});
        }
    }
    if (m_listener != nullptr) {
        m_listener->onPrompt();
    }
    syncQuiet();
    m_judging = false;
    m_block = AnswerBlock{};
    dispatchHeldScripts();
    syncQuiet();
}

void CommandList::onGmcp(const GmcpMessage &msg)
{
    if (!msg.isCharVitals() && !msg.isRoomCharsSet() && !msg.isRoomCharsAdd()
        && !msg.isRoomCharsUpdate() && !msg.isRoomCharsRemove()) {
        return;
    }
    if (!msg.getJson().has_value()) {
        return;
    }
    QJsonParseError error{};
    const QJsonDocument doc = QJsonDocument::fromJson("[" + msg.getJson()->toQByteArray() + "]",
                                                      &error);
    if (error.error != QJsonParseError::NoError || !doc.isArray() || doc.array().size() != 1) {
        return;
    }
    const QJsonValue payload = doc.array().first();
    const bool wasFighting = fightInRoom();
    const bool wasWaiting = m_waitingFlag;
    const bool wasBashed = m_bashedFlag;

    if (msg.isCharVitals() && payload.isObject()) {
        const QJsonObject obj = payload.toObject();
        if (obj.contains(QStringLiteral("opponent"))) {
            const QJsonValue opponent = obj.value(QStringLiteral("opponent"));
            m_selfFighting = opponent.isString() && !opponent.toString().trimmed().isEmpty();
        }
        if (obj.contains(QStringLiteral("waiting"))) {
            m_waitingFlag = flagOf(obj.value(QStringLiteral("waiting")));
        }
        if (obj.contains(QStringLiteral("bashed"))) {
            m_bashedFlag = flagOf(obj.value(QStringLiteral("bashed")));
        }
    } else if (msg.isRoomCharsSet() && payload.isArray()) {
        m_roomFighting.clear();
        for (const QJsonValue &entry : payload.toArray()) {
            if (!entry.isObject()) {
                continue;
            }
            const QJsonObject obj = entry.toObject();
            if (const auto charId = charIdOf(obj.value(QStringLiteral("id")));
                charId.has_value() && fightingOf(obj.value(QStringLiteral("fighting")))) {
                m_roomFighting.insert(*charId);
            }
        }
    } else if ((msg.isRoomCharsAdd() || msg.isRoomCharsUpdate()) && payload.isObject()) {
        const QJsonObject obj = payload.toObject();
        if (const auto charId = charIdOf(obj.value(QStringLiteral("id")))) {
            if (obj.contains(QStringLiteral("fighting"))) {
                if (fightingOf(obj.value(QStringLiteral("fighting")))) {
                    m_roomFighting.insert(*charId);
                } else {
                    m_roomFighting.erase(*charId);
                }
            } else if (msg.isRoomCharsAdd()) {
                m_roomFighting.erase(*charId);
            }
        }
    } else if (msg.isRoomCharsRemove()) {
        if (const auto charId = charIdOf(payload)) {
            m_roomFighting.erase(*charId);
        }
    }

    const bool fightEnded = wasFighting && !fightInRoom();
    if (fightEnded) {
        m_quietFrom = now();
    }
    syncQuiet();
    const bool clearedFlag = fightEnded || (wasWaiting && !m_waitingFlag)
                             || (wasBashed && !m_bashedFlag);
    if (!wasFighting && fightInRoom() && m_listener != nullptr) {
        m_listener->onFightStarted();
    } else if (clearedFlag && m_listener != nullptr) {
        m_listener->onTick();
    }
}

void CommandList::judge()
{
    std::vector<Entry> open;
    std::copy_if(m_commands.begin(),
                 m_commands.end(),
                 std::back_inserter(open),
                 [](const Entry &entry) { return entry->isOpen(); });
    if (!judgeWords(open) && !m_block.beginsEmpty()) {
        judgeInTurn(open);
    }
}

bool CommandList::hasWordsMatch() const
{
    const ListedCommand *const oldest = oldestSent();
    const auto waitsAndCosts = [](const Entry &entry) {
        return entry->isListening() && entry->traits.costs;
    };
    return std::any_of(m_commands.begin(),
                       m_commands.end(),
                       [this, oldest, &waitsAndCosts](const Entry &entry) {
                           return entry->isOpen()
                                  && answerFit(entry->request.text,
                                               entry->traits,
                                               m_block,
                                               entry.get() == oldest || waitsAndCosts(entry))
                                             .fit
                                         != AnswerFitEnum::NONE;
                       });
}

bool CommandList::judgeWords(const std::vector<Entry> &open)
{
    struct NODISCARD Fitting final
    {
        Entry entry;
        AnswerFit fit;
    };
    const ListedCommand *const oldest = oldestSent();
    const auto waitsAndCosts = [](const Entry &entry) {
        return entry->isListening() && entry->traits.costs;
    };
    std::vector<Fitting> fitting;
    std::vector<Entry> heard;
    for (const Entry &entry : open) {
        const AnswerFit fit = answerFit(entry->request.text,
                                        entry->traits,
                                        m_block,
                                        entry.get() == oldest || waitsAndCosts(entry));
        if (fit.fit == AnswerFitEnum::HEARD) {
            addWords(*entry);
            heard.push_back(entry);
        } else if (fit.fit != AnswerFitEnum::NONE) {
            fitting.push_back(Fitting{entry, fit});
        }
    }
    if (fitting.empty()) {
        return !heard.empty();
    }
    if (std::any_of(fitting.begin(), fitting.end(), [](const Fitting &one) {
            return one.entry->traits.words == CommandWordsEnum::RETIRE;
        })) {
        m_retireAskedAt = now();
    }

    const auto first = std::find_if(fitting.begin(),
                                    fitting.end(),
                                    [&waitsAndCosts](const Fitting &one) {
                                        return one.entry->isOwedAnAnswer()
                                               || waitsAndCosts(one.entry);
                                    });
    Fitting taker = first == fitting.end() ? fitting.front() : *first;
    if (first != fitting.end() && waitsAndCosts(taker.entry) && first + 1 != fitting.end()) {
        auto newer = std::find_if(first + 1, fitting.end(), [](const Fitting &one) {
            return one.entry->state == S::SENT;
        });
        if (newer == fitting.end()) {
            newer = std::find_if(first + 1, fitting.end(), [](const Fitting &one) {
                return one.entry->reason != g_fitsTwo;
            });
        }
        if (newer == fitting.end()) {
            return true;
        }
        taker = *newer;
        if (taker.entry->traits.costs) {
            takeAnswer(*taker.entry);
            change(taker.entry, S::UNCLEAR, g_fitsTwo);
            return true;
        }
    }
    passOver(taker.entry, heard);
    takeAnswer(*taker.entry);
    change(taker.entry,
           taker.fit.fit == AnswerFitEnum::DONE ? S::DONE : S::REFUSED,
           taker.fit.reason,
           G::WORDS);
    return true;
}

void CommandList::judgeInTurn(const std::vector<Entry> &open)
{
    for (const Entry &entry : open) {
        if (entry->state != S::SENT) {
            continue;
        }
        if (takesInTurn(entry->traits, m_block)) {
            takeAnswer(*entry);
            if (settledByOrder(entry->traits, m_block)) {
                change(entry, S::DONE, {}, G::ORDER);
            } else {
                change(entry, S::UNCLEAR, g_unknownAnswer);
            }
            return;
        }
        if (!m_block.hasText()) {
            return;
        }
    }
    const auto last = std::find_if(open.rbegin(), open.rend(), [](const Entry &entry) {
        return entry->isListening() && entry->reason == g_unknownAnswer && !entry->clockOver;
    });
    if (last != open.rend() && m_block.hasText() && takesInTurn((*last)->traits, m_block)) {
        takeAnswer(**last);
        change(*last, S::UNCLEAR, g_unknownAnswer);
    }
}

void CommandList::passOver(const Entry &answered, const std::vector<Entry> &heard)
{
    for (const Entry &entry : std::vector<Entry>{m_commands}) {
        if (entry == answered) {
            return;
        }
        if (entry->state == S::SENT && std::find(heard.begin(), heard.end(), entry) == heard.end()) {
            change(entry, S::UNCLEAR, g_passedOver);
        }
    }
}

void CommandList::end(const QString &reason)
{
    m_endReason = reason;
    if (m_listener != nullptr) {
        m_listener->onEnding(reason);
    }
    const bool sending = isSending();
    for (Leaving &one : m_leaving) {
        if (const Entry entry = std::exchange(one.command, nullptr);
            entry != nullptr && (sending || one.mayHaveLeft)) {
            change(entry, S::UNCLEAR, reason);
        }
    }
    if (!sending) {
        m_leaving.clear();
    }
    for (const Entry &entry : std::vector<Entry>{m_commands}) {
        entry->ended = true;
        if (entry->state == S::WAITING) {
            change(entry, S::DROPPED, reason);
        } else if (entry->state == S::SENT) {
            change(entry, S::UNCLEAR, reason);
        }
    }
    m_endReason.clear();
}

void CommandList::onGameState(const GameStateEnum state)
{
    if (isInGame(state)) {
        m_loginPrompt = false;
        return;
    }
    const auto left = [this, state](const bool sent) {
        return std::find_if(m_commands.begin(),
                            m_commands.end(),
                            [this, state, sent](const Entry &entry) {
                                return entry->isOpen() && (entry->state == S::SENT) == sent
                                       && leftBy(*entry, state);
                            });
    };
    auto it = left(true);
    if (it == m_commands.end()) {
        it = left(false);
    }
    if (it != m_commands.end()) {
        const Entry entry = *it;
        takeAnswer(*entry);
        change(entry, S::DONE, {}, G::STATE);
    }
    m_retireAskedAt.reset();
    clearRoomState();
    end(QStringLiteral("left the game"));
}

void CommandList::resetConnection()
{
    end(QStringLiteral("disconnected"));
    m_block = AnswerBlock{};
    m_loginPrompt = false;
    m_retireAskedAt.reset();
    m_room = INVALID_SERVER_ROOMID;
    m_pagerOpen = false;
    m_pagerOwned = false;
    m_pagerSince.reset();
    m_spinnerTurnedAt.reset();
    m_atPrompt = false;
    clearRoomState();
}

void CommandList::pace()
{
    if (m_pacing != nullptr && !m_pacingActive) {
        m_pacingActive = true;
        m_pacing->start(PACING_MS);
    }
}

void CommandList::expire()
{
    const int64_t at = now();
    while (!m_leaving.empty() && at - m_leaving.front().since >= STEP_TIMEOUT_MS && !isSending()) {
        const Leaving one = m_leaving.front();
        m_leaving.pop_front();
        if (one.command != nullptr) {
            change(one.command,
                   one.mayHaveLeft ? S::UNCLEAR : S::DROPPED,
                   one.mayHaveLeft ? g_noAnswer : g_neverLeft);
        }
    }
    const bool playerReads = m_pagerOpen && !m_pagerOwned;
    for (const Entry &entry : std::vector<Entry>{m_commands}) {
        if (playerReads || entry->state == S::WAITING || entry->ended || entry->clockOver
            || at - entry->clockFrom < STEP_TIMEOUT_MS) {
            continue;
        }
        entry->clockOver = true;
        if (entry->state == S::SENT) {
            change(entry, S::UNCLEAR, g_noAnswer);
        } else if (entry->isOwedAnAnswer()) {
            entry->changedAt = at;
        }
        if (m_listener != nullptr) {
            m_listener->onClockRanOut(*entry);
        }
    }
    dispatchHeldScripts();
    std::erase_if(m_commands, [this, at](const Entry &entry) {
        const bool gone = !isCheckActive(entry) && entry->state != S::WAITING
                          && entry->state != S::SENT && at - entry->changedAt >= STEP_TIMEOUT_MS
                          && (entry->clockOver || entry->ended);
        if (gone && entry->request.owner == 0 && entry->isOwedAnAnswer()) {
            m_unansweredAt = at;
        }
        return gone;
    });
    syncQuiet();
    if (m_listener != nullptr) {
        m_listener->onTick();
    }
}
