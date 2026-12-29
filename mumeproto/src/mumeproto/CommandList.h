#pragma once
// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 The MMapper Authors

#include "global/RuleOf5.h"
#include "global/Signal2.h"
#include "global/macros.h"
#include "mumeproto/GmcpMessage.h"
#include "mumeproto/HostTimer.h"
#include "mumeproto/RoomPosition.h"
#include "mumetext/CommandWords.h"
#include "mumetext/GameStateLines.h"
#include "mumetext/LineReader.h"

#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <optional>
#include <unordered_set>
#include <vector>

#include <QString>
#include <QStringList>

class GameObserver;

enum class NODISCARD CommandStateEnum : uint8_t { WAITING, SENT, DONE, REFUSED, DROPPED, UNCLEAR };
enum class NODISCARD CommandGroundEnum : uint8_t { NONE, WORDS, STATE, ORDER };

struct NODISCARD CommandOperation final
{
    QString id;
    QString action;
    int steps = 0;
    int done = 0;
    int refused = 0;
    int unclear = 0;
};

struct NODISCARD CommandRequest final
{
    QString text;
    QString id;
    QString sender;
    QString source;
    std::shared_ptr<CommandOperation> operation;
    uint64_t owner = 0;
    int step = 0;
};

struct NODISCARD ListedCommand final
{
    CommandRequest request;
    CommandTraits traits;
    CommandStateEnum state = CommandStateEnum::WAITING;
    QString reason;
    CommandGroundEnum ground = CommandGroundEnum::NONE;
    QStringList answer;
    bool answerCut = false;
    int64_t askedAt = 0;
    std::optional<int64_t> sentAt;
    int64_t wireSequence = 0;
    std::optional<int64_t> answeredAt;
    int64_t changedAt = 0;
    int64_t clockFrom = 0;
    bool clockOver = false;
    bool ended = false;
    QString check;

    NODISCARD bool isOpen() const { return state == CommandStateEnum::SENT || isListening(); }
    NODISCARD bool isListening() const { return state == CommandStateEnum::UNCLEAR && !ended; }
    NODISCARD bool isOwedAnAnswer() const;
};

NODISCARD GmcpMessage makeCommandState(const ListedCommand &command, int64_t nowMs);

class NODISCARD CommandListener
{
public:
    virtual ~CommandListener();
    virtual void onCommandLeft(const ListedCommand &command) = 0;
    virtual void onEmptyLineLeft() = 0;
    virtual void onCommandChanged(const ListedCommand &command) = 0;
    virtual void onClockRanOut(const ListedCommand &command) = 0;
    virtual void onEnding(const QString &reason) = 0;
    virtual void onPrompt() = 0;
    virtual void onFightStarted() {}
    virtual void onTick() {}
    virtual void onCommandEvicted(const ListedCommand &) {}
    virtual void onBeforeSend(const QString &) {}
    NODISCARD virtual bool onPager(const PagerLine &pager) = 0;
};

class NODISCARD CommandList final
{
public:
    using SendFn = std::function<void(const QString &)>;
    using PublishFn = std::function<void(const GmcpMessage &)>;
    using NowFn = std::function<int64_t()>;
    using SendingFn = std::function<bool()>;
    enum class NODISCARD DropEnum : uint8_t { TAKEN_BACK, STANDS, UNKNOWN };

    static constexpr int64_t STEP_TIMEOUT_MS = 5000;
    static constexpr int64_t SETTLE_MS = 500;
    static constexpr int64_t QUIET_MS = 5000;
    static constexpr int PACING_MS = 250;
    static constexpr int64_t LATE_ANSWER_MS = 60000;
    static constexpr int64_t RETIRE_REPEAT_MS = 60000;
    static constexpr int MAX_ANSWER_LINES = 32;
    static constexpr int MAX_ANSWER_CHARS = 1024;
    static constexpr int MAX_ID_CHARS = 128;
    static constexpr size_t MAX_COMMANDS = 512;
    static constexpr size_t MAX_SCRIPT_UNANSWERED = 2;
    static constexpr size_t MAX_SCRIPT_WAITING = 10;

private:
    using Entry = std::shared_ptr<ListedCommand>;
    struct NODISCARD Leaving final
    {
        QString text;
        Entry command;
        int64_t since = 0;
        bool mayHaveLeft = false;
    };

    GameObserver &m_observer;
    SendFn m_send;
    PublishFn m_publish;
    NowFn m_now;
    SendingFn m_sending;
    CommandListener *m_listener = nullptr;
    Signal2Lifetime m_lifetime;

    std::vector<Entry> m_commands;
    std::deque<Leaving> m_leaving;
    AnswerBlock m_block;
    bool m_judging = false;
    bool m_dispatchingScripts = false;

    bool m_loginPrompt = false;
    std::optional<int64_t> m_retireAskedAt;
    ServerRoomId m_room = INVALID_SERVER_ROOMID;
    bool m_pagerOpen = false;
    bool m_pagerOwned = false;
    bool m_atPrompt = false;
    bool m_seenActivity = false;
    bool m_selfFighting = false;
    bool m_waitingFlag = false;
    bool m_bashedFlag = false;
    bool m_quietBlocked = false;
    std::unordered_set<int64_t> m_roomFighting;
    int64_t m_lastSentAt = 0;
    int64_t m_wireSequence = 0;
    int64_t m_lastActivityAt = 0;
    std::optional<int64_t> m_quietFrom;
    std::optional<int64_t> m_unansweredAt;
    std::optional<int64_t> m_pagerSince;
    std::optional<int64_t> m_spinnerTurnedAt;
    QString m_endReason;

    std::unique_ptr<mumeproto::HostTimer> m_pacing;
    bool m_pacingActive = false;

public:
    explicit CommandList(GameObserver &observer,
                         SendFn send,
                         PublishFn publish,
                         NowFn now = {},
                         const mumeproto::HostTimerFactory &pacing = {},
                         SendingFn sending = {});
    ~CommandList();
    DELETE_CTORS_AND_ASSIGN_OPS(CommandList);

public:
    void setListener(CommandListener *listener) { m_listener = listener; }

    void submit(const CommandRequest &request);
    void hold(const CommandRequest &request,
              const QString &reason = QStringLiteral("earlier command"));
    void release(uint64_t owner, int step);
    int dropHeld(uint64_t owner, const QString &reason);
    void setWaitingReason(uint64_t owner, int step, const QString &reason);
    void answerPager(const QString &text);
    void restartClock(uint64_t owner, int step);
    void setCheck(const QString &id, const QString &check);
    NODISCARD bool resolveByState(const QString &id, const QString &check);
    NODISCARD DropEnum drop(const QString &id);
    void end(const QString &reason);
    void expire();

public:
    NODISCARD const AnswerBlock &block() const { return m_block; }
    NODISCARD const ListedCommand *oldestSent() const;
    NODISCARD std::optional<SentCommand> findCommand(const CommandMatchFn &accepts,
                                                     CommandMatchEnum match) const;
    NODISCARD CommandPendingEnum commandPending(const QString &id) const;
    NODISCARD std::vector<GmcpMessage> states() const;
    NODISCARD std::optional<GmcpMessage> stateOf(const QString &id) const;
    NODISCARD int64_t wireSequence() const { return m_wireSequence; }
    NODISCARD bool settled() const;
    NODISCARD bool canContinueListing() const;
    NODISCARD bool fightInRoom() const;
    NODISCARD int64_t now() const;
    NODISCARD bool isQuiet(bool allowFight = false) const;
    NODISCARD bool hasUnanswered() const;
    /// Whether a command of another owner may still be answered: it waits for one, or gave up
    /// waiting less than LATE_ANSWER_MS ago.
    NODISCARD bool mayBeAnswered(uint64_t exceptOwner) const;
    NODISCARD bool echo() const;
    NODISCARD bool pagerOpen() const { return m_pagerOpen; }
    NODISCARD bool pagerOwned() const { return m_pagerOpen && m_pagerOwned; }

private:
    NODISCARD bool listing() const;
    NODISCARD bool isSending() const { return m_sending && m_sending(); }
    NODISCARD bool hasLeaving() const;
    NODISCARD size_t inFlightScriptCount() const;
    NODISCARD size_t waitingScriptCount() const;
    NODISCARD bool hasHeldScript() const;
    NODISCARD bool quietBlocked() const;
    NODISCARD bool leftBy(const ListedCommand &command, GameStateEnum state) const;
    NODISCARD Entry find(const QString &id) const;
    NODISCARD Entry firstSent() const;
    NODISCARD QString freeId(const QString &wanted) const;
    NODISCARD Entry makeEntry(const CommandRequest &request) const;
    NODISCARD Entry add(const CommandRequest &request, const QString &reason);
    void turnAway(const CommandRequest &request, CommandStateEnum state, const QString &reason);
    void submitScript(const CommandRequest &request);
    void dispatchHeldScripts();
    void change(const Entry &entry,
                CommandStateEnum state,
                const QString &reason,
                CommandGroundEnum ground = CommandGroundEnum::NONE);
    void addWords(ListedCommand &command) const;
    void takeAnswer(ListedCommand &command) const;
    void onLeaving(const QString &text);
    NODISCARD QString leave(const QString &line);
    void onMudLine(const MudLine &line);
    void onPager(const PagerLine &pager);
    void onPrompt();
    void onGmcp(const GmcpMessage &msg);
    void syncQuiet();
    void clearRoomState();
    void judge();
    NODISCARD bool hasWordsMatch() const;
    NODISCARD bool judgeWords(const std::vector<Entry> &open);
    void judgeInTurn(const std::vector<Entry> &open);
    void passOver(const Entry &answered, const std::vector<Entry> &heard);
    void moveClocks(int64_t byMs);
    void closePager();
    void onGameState(GameStateEnum state);
    NODISCARD bool makeRoom();
    void pace();
    void resetConnection();
};
