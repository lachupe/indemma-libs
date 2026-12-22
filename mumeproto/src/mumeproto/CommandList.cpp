// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 The MMapper Authors

#include "mumeproto/CommandList.h"

#include "global/parserutils.h"
#include "mumeproto/gameobserver.h"
#include "mumetext/LineReader.h"

#include <algorithm>
#include <chrono>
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

NODISCARD int64_t steadyNowMs()
{
    using namespace std::chrono;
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

} // namespace

GmcpMessage makeCommandState(const ListedCommand &command, const int64_t nowMs)
{
    const CommandRequest &request = command.request;
    QJsonObject obj;
    obj["id"] = request.id;
    obj["text"] = request.text;
    obj["sender"] = request.sender;
    obj["source"] = request.source;
    obj["costs"] = command.traits.costs;
    obj["state"] = stateName(command.state);
    obj["reason"] = command.reason;
    obj["mayHaveHappened"] = command.state == S::SENT || command.state == S::DONE
                             || command.state == S::UNCLEAR;
    obj["ground"] = groundName(command.ground);
    obj["answer"] = QJsonArray::fromStringList(command.answer);
    if (command.answerCut) {
        obj["answerCut"] = true;
    }
    obj["ageMs"] = static_cast<qint64>(nowMs - command.askedAt);
    if (command.sentAt.has_value()) {
        obj["sentMs"] = static_cast<qint64>(*command.sentAt - command.askedAt);
    }
    if (command.answeredAt.has_value()) {
        obj["answeredMs"] = static_cast<qint64>(*command.answeredAt - command.askedAt);
    }
    if (request.operation != nullptr) {
        QJsonObject operation;
        operation["id"] = request.operation->id;
        operation["action"] = request.operation->action;
        operation["step"] = request.step;
        operation["steps"] = request.operation->steps;
        operation["done"] = request.operation->done;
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
                         const mumeproto::HostTimerFactory &pacing)
    : m_observer{observer}
    , m_send{std::move(send)}
    , m_publish{std::move(publish)}
    , m_now{std::move(now)}
{
    if (pacing) {
        m_pacing = pacing([this]() {
            expire();
            if (m_commands.empty()) {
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
    m_observer.sig2_toggledEchoMode.connect(m_lifetime, [this](const bool echo) {
        m_echo = echo;
        end(QStringLiteral("echo changed"));
    });
    m_observer.sig2_loginPrompt.connect(m_lifetime, [this](const LoginPrompt &prompt) {
        m_loginPrompt = prompt.kind != LoginPromptKindEnum::NONE;
    });
    m_observer.sig2_gameStateChanged.connect(m_lifetime, [this](const GameStateEnum state) {
        onGameState(state);
    });
}

CommandList::~CommandList() = default;

int64_t CommandList::now() const
{
    return m_now ? m_now() : steadyNowMs();
}

bool CommandList::listing() const
{
    return m_echo && !m_loginPrompt && isInGame(m_observer.getGameState());
}

bool CommandList::endsTheGame(const ListedCommand &command) const
{
    const CommandWordsEnum words = command.traits.words;
    return command.isOwedAnAnswer()
           && (words == CommandWordsEnum::RENT || words == CommandWordsEnum::QUIT
               || (words == CommandWordsEnum::RETIRE && m_retireAsked));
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

CommandList::Entry CommandList::add(const CommandRequest &request, const QString &reason)
{
    makeRoom();
    auto entry = std::make_shared<ListedCommand>();
    entry->request = request;
    entry->request.id = freeId(request.id);
    entry->traits = commandTraitsOf(request.text);
    entry->askedAt = now();
    entry->clockFrom = entry->askedAt;
    m_commands.push_back(entry);
    change(entry, S::WAITING, reason);
    pace();
    return entry;
}

void CommandList::makeRoom()
{
    if (m_commands.size() < MAX_COMMANDS) {
        return;
    }
    auto it = std::find_if(m_commands.begin(), m_commands.end(), [](const Entry &entry) {
        return entry->state != S::WAITING && entry->state != S::SENT;
    });
    if (it == m_commands.end()) {
        it = std::find_if(m_commands.begin(), m_commands.end(), [](const Entry &entry) {
            return entry->state == S::SENT;
        });
    }
    if (it == m_commands.end()) {
        return;
    }
    const Entry entry = *it;
    m_commands.erase(it);
    if (entry->state == S::SENT) {
        change(entry, S::UNCLEAR, QStringLiteral("list full"));
    }
    if (m_listener != nullptr && !entry->clockOver) {
        m_listener->onClockRanOut(*entry);
    }
}

void CommandList::submit(const CommandRequest &request)
{
    if (!listing()) {
        m_send(request.text);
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
        m_leaving.push_back(Leaving{asItLeaves(line.line), add(one, g_leaving), now()});
    }
    m_send(request.text);
}

void CommandList::hold(const CommandRequest &request)
{
    std::ignore = add(request, g_earlier);
}

void CommandList::release(const uint64_t owner, const int step)
{
    for (const Entry &entry : m_commands) {
        if (entry->request.owner != owner || entry->request.step != step
            || entry->state != S::WAITING || entry->reason != g_earlier) {
            continue;
        }
        const Entry released = entry;
        m_leaving.push_back(Leaving{asItLeaves(released->request.text), released, now()});
        change(released, S::WAITING, g_leaving);
        m_send(released->request.text);
        return;
    }
}

void CommandList::dropHeld(const uint64_t owner, const QString &reason)
{
    const std::vector<Entry> all = m_commands;
    for (const Entry &entry : all) {
        if (entry->request.owner == owner && entry->state == S::WAITING
            && entry->reason == g_earlier) {
            change(entry, S::DROPPED, m_endReason.isEmpty() ? reason : m_endReason);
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

CommandList::DropEnum CommandList::drop(const QString &id)
{
    const Entry entry = find(id);
    if (entry == nullptr) {
        return DropEnum::UNKNOWN;
    }
    if (entry->state != S::WAITING || entry->reason != g_earlier) {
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

bool CommandList::settled() const
{
    if (m_pagerOpen || !m_leaving.empty()) {
        return false;
    }
    const int64_t at = now();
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
    }
    command.state = state;
    command.reason = reason;
    command.ground = ground;
    command.changedAt = now();
    m_publish(makeCommandState(command, command.changedAt));
    if (m_listener != nullptr && state != S::WAITING && state != S::SENT) {
        m_listener->onCommandChanged(command);
    }
}

void CommandList::takeAnswer(ListedCommand &command) const
{
    command.answer.clear();
    const QStringList lines = answerLines(command.traits, m_block);
    command.answerCut = lines.size() > MAX_ANSWER_LINES;
    for (const QString &line : lines.mid(0, MAX_ANSWER_LINES)) {
        command.answer << line.left(MAX_ANSWER_CHARS);
    }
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
                change(one.command, S::DROPPED, g_neverLeft);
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
    if (pagerAnswer || line.trimmed().isEmpty() || !listing()) {
        return {};
    }
    const bool nobodyListens = std::none_of(m_commands.begin(),
                                            m_commands.end(),
                                            [](const Entry &one) { return one->isOpen(); });
    if (nobodyListens && !m_judging) {
        m_block = AnswerBlock{};
    }
    if (entry == nullptr) {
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
    entry->sentAt = now();
    entry->clockFrom = now();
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
    m_judging = false;
    m_block = AnswerBlock{};
    for (const Entry &entry : std::vector<Entry>{m_commands}) {
        if (entry->state == S::SENT && entry->reason == g_busy) {
            change(entry, S::SENT, {});
        }
    }
    if (m_listener != nullptr) {
        m_listener->onPrompt();
    }
}

void CommandList::judge()
{
    const ListedCommand *const oldest = oldestSent();
    std::vector<Entry> open;
    std::copy_if(m_commands.begin(),
                 m_commands.end(),
                 std::back_inserter(open),
                 [](const Entry &entry) { return entry->isOpen(); });
    std::stable_partition(open.begin(), open.end(), [](const Entry &entry) {
        return entry->isOwedAnAnswer();
    });

    for (const Entry &entry : open) {
        const AnswerFit fit = answerFit(entry->request.text,
                                        entry->traits,
                                        m_block,
                                        entry.get() == oldest);
        if (fit.fit == AnswerFitEnum::NONE) {
            continue;
        }
        if (fit.fit == AnswerFitEnum::HEARD) {
            return;
        }
        if (entry->traits.words == CommandWordsEnum::RETIRE) {
            m_retireAsked = true;
        }
        passOver(entry);
        takeAnswer(*entry);
        change(entry, fit.fit == AnswerFitEnum::DONE ? S::DONE : S::REFUSED, fit.reason, G::WORDS);
        return;
    }

    if (m_block.beginsEmpty()) {
        return;
    }
    for (const Entry &entry : open) {
        if (entry->state != S::SENT) {
            continue;
        }
        if (takesInTurn(entry->traits, m_block)) {
            takeAnswer(*entry);
            if (settledByOrder(entry->traits, m_block)) {
                change(entry, S::DONE, {}, G::ORDER);
            } else {
                change(entry, S::UNCLEAR, QStringLiteral("unknown answer"));
            }
            return;
        }
        if (!m_block.hasText()) {
            return;
        }
    }
}

void CommandList::passOver(const Entry &answered)
{
    for (const Entry &entry : std::vector<Entry>{m_commands}) {
        if (entry == answered) {
            return;
        }
        if (entry->state == S::SENT) {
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
    m_leaving.clear();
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
    const auto left = [this](const bool sent) {
        return std::find_if(m_commands.begin(), m_commands.end(), [this, sent](const Entry &entry) {
            return endsTheGame(*entry) && (entry->state == S::SENT) == sent;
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
    m_retireAsked = false;
    end(QStringLiteral("left the game"));
}

void CommandList::resetConnection()
{
    end(QStringLiteral("disconnected"));
    m_block = AnswerBlock{};
    m_echo = true;
    m_loginPrompt = false;
    m_retireAsked = false;
    m_pagerOpen = false;
    m_pagerOwned = false;
    m_pagerSince.reset();
    m_spinnerTurnedAt.reset();
    m_atPrompt = false;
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
    while (!m_leaving.empty() && at - m_leaving.front().since >= STEP_TIMEOUT_MS) {
        const Entry entry = m_leaving.front().command;
        m_leaving.pop_front();
        if (entry != nullptr) {
            change(entry, S::DROPPED, g_neverLeft);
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
        }
        if (m_listener != nullptr) {
            m_listener->onClockRanOut(*entry);
        }
    }
    std::erase_if(m_commands, [at](const Entry &entry) {
        return entry->state != S::WAITING && entry->state != S::SENT
               && at - entry->changedAt >= STEP_TIMEOUT_MS && (entry->clockOver || entry->ended);
    });
}
