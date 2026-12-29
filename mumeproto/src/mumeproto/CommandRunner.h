#pragma once
// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 The MMapper Authors

#include "global/RuleOf5.h"
#include "global/Signal2.h"
#include "global/macros.h"
#include "mumeproto/CommandList.h"
#include "mumeproto/GmcpMessage.h"
#include "mumeproto/ViewerClaim.h"
#include "mumetext/GameStateLines.h"
#include "mumetext/TradeLines.h"

#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <optional>

#include <QJsonObject>
#include <QString>
#include <QStringList>

class FrontendSubscriptions;
class GameObserver;

enum class NODISCARD TradeStatusEnum : uint8_t {
    RUNNING,
    DONE,
    REFUSED,
    STOPPED,
    FAILED,
    CANCELLED
};

NODISCARD QString tradeStatusName(TradeStatusEnum status);

struct NODISCARD TradeOperationState final
{
    QString id;
    QString action;
    TradeStatusEnum status = TradeStatusEnum::RUNNING;
    int step = 0;
    int steps = 0;
    QString reason;
    QStringList text;
    bool unanswered = false;
    int done = 0;
    int unclear = 0;
    int notSent = 0;
    bool processed = false;
};

NODISCARD GmcpMessage makeTradeOperation(const TradeOperationState &state);

struct NODISCARD QuietReplyState final
{
    QString id;
    QString text;
    TradeStatusEnum status = TradeStatusEnum::DONE;
    QString reason;
    QStringList lines;
    bool paged = false;
    bool complete = false;
    QJsonObject sheet;
    bool processed = false;
    int64_t checkpoint = 0;
    int64_t wireThrough = 0;
};

NODISCARD GmcpMessage makeQuietReply(const QuietReplyState &state);

NODISCARD GmcpMessage makeQuietHidden(const QuietReplyState &state);

class NODISCARD CommandRunner final : private CommandListener
{
public:
    using PublishFn = std::function<void(const GmcpMessage &)>;
    using ChangedFn = std::function<void()>;

    static constexpr int MAX_QUIET_LINES = 2000;
    static constexpr int MAX_PAGES = 20;
    static constexpr int MAX_BUY = 20;
    static constexpr int MAX_SELL_ITEMS = 50;
    static constexpr int MAX_PRACTISE = 100;
    static constexpr int MAX_TEXT_LINES = 32;
    static constexpr int MAX_TEXT_CHARS = 1024;
    static constexpr int MAX_ARGUMENT_CHARS = 100;
    static constexpr size_t MAX_QUEUED_READS = 8;
    static constexpr size_t MAX_INSTANT_READS = 3;
    static constexpr size_t MAX_SENT_MARKS = 16;
    static constexpr int64_t SENT_MARK_MS = 60000;
    static constexpr int64_t INSTANT_WINDOW_MS = 5000;
    /// MUME does not say when it drops a question by itself: past this the reads go on.
    static constexpr int64_t QUESTION_HOLD_MS = 300000;

    struct NODISCARD Context final
    {
        bool driving = false;
        bool connected = false;
        bool echo = true;
        GameStateEnum game = GameStateEnum::UNKNOWN;
    };

private:
    enum class NODISCARD KindEnum : uint8_t {
        SHOP_LIST,
        SHOP_BUY,
        SHOP_SELL,
        GUILD_LIST,
        GUILD_PRACTISE,
        INN_OFFER,
        INN_RENT,
        INN_RETIRE,
        CHAR_TROPHIES,
        SHOP_VALUE,
        SHOP_MEND,
        SHOP_RESIZE,
        QUIET
    };
    enum class NODISCARD ReadPolicy : uint8_t { MANUAL, AUTO, INSTANT };
    enum class NODISCARD Phase : int { OPEN = -1, READ = 0, CLOSE = -2 };
    enum class NODISCARD Proof : uint8_t {
        NONE,
        INVENTORY,
        EQUIPMENT,
        CONTAINER,
        STAT,
        SCORE,
        SKILLS,
        TEXT
    };
    struct NODISCARD Bracket final
    {
        explicit Bracket(int64_t deadline);
        int64_t deadline;
        Phase phase = Phase::OPEN;
        QString marker;
        bool matched = false;
        TradeStatusEnum result = TradeStatusEnum::RUNNING;
        QString reason;
        std::optional<ShopDeal> quote;
    };
    struct NODISCARD Operation final
    {
        TradeOperationState state;
        KindEnum kind = KindEnum::SHOP_LIST;
        uint64_t serial = 0;
        std::shared_ptr<CommandOperation> tally;
        QStringList commands;
        QString source;
        bool untilLimit = false;
        std::optional<int64_t> sessionsLeft;
        QString item;

        std::optional<Bracket> bracket;
        Proof proof = Proof::NONE;
        bool verified = false;
        bool incomplete = false;
        bool guardTrade = false;
        NODISCARD bool marker() const { return bracket && bracket->phase != Phase::READ; }
        NODISCARD int wireStep() const
        {
            return marker() ? static_cast<int>(bracket->phase) : state.step;
        }
        int64_t readSequence = 0;
        bool instantRead = false;
        bool replying = false;
        bool stepDispatched = false;
        bool stepCounted = false;
        int droppedSteps = 0;
        bool waitingNextStep = false;
        bool raced = false;
        bool ended = false;
        bool truncated = false;
        int replyLines = 0;
        QStringList stepText;
        QStringList earlierText;

        int lastPercent = -1;
        int pages = 0;
        size_t linesAtPager = 0;
        size_t pageHeight = 0;

        bool internal = false;
        QString checkFor;
        std::optional<int64_t> checkCopper;
        std::optional<int> checkInventoryCount;
        std::map<QString, int> checkInventory;
        std::optional<int64_t> checkSessions;
    };
    struct NODISCARD QueuedRead final
    {
        QString id;
        QString text;
        QString source;
        uint64_t serial = 0;
        ReadPolicy policy = ReadPolicy::MANUAL;
        Proof proof = Proof::NONE;
        bool hold = false;
        bool internal = false;
        QString checkFor;
    };
    struct NODISCARD CheckBaseline final
    {
        std::optional<int64_t> copper;
        std::optional<int> inventoryCount;
        std::map<QString, int> inventory;
        std::optional<int64_t> sessionsLeft;
    };
    struct NODISCARD PendingCheck final
    {
        CommandWordsEnum words = CommandWordsEnum::NONE;
        CheckBaseline before;
        int remaining = 0;
        bool confirmed = false;
        bool inconclusive = false;
        bool started = false;
    };

private:
    GameObserver &m_observer;
    CommandList &m_commands;
    PublishFn m_publish;
    Signal2Lifetime m_lifetime;

    std::optional<Operation> m_op;
    std::deque<QueuedRead> m_queuedReads;
    std::deque<int64_t> m_instantReads;
    /// The tokens of the marked commands we sent lately: their answers are never shown.
    struct NODISCARD SentMark final
    {
        QString token;
        int64_t at = 0;
    };
    std::deque<SentMark> m_sentMarks;
    uint64_t m_serial = 0;
    bool m_driving = false;
    std::optional<int64_t> m_questionSince;
    std::optional<int64_t> m_lastCopper;
    std::optional<int> m_lastInventoryCount;
    std::map<QString, int> m_lastInventory;
    std::optional<int64_t> m_lastSessionsLeft;
    std::map<QString, CheckBaseline> m_capturedBaselines;
    std::map<QString, PendingCheck> m_pendingChecks;

    ViewerClaim m_viewerClaim;
    bool m_pretypeSent = false;
    bool m_pretypeSetByPlayer = false;

public:
    explicit CommandRunner(GameObserver &observer, CommandList &commands, PublishFn publish);
    ~CommandRunner() final;
    DELETE_CTORS_AND_ASSIGN_OPS(CommandRunner);

public:
    void setViewerChanged(ChangedFn fn) { m_viewerClaim.setChanged(std::move(fn)); }

    void request(const QJsonObject &payload, const Context &context);
    void requestQuiet(const QJsonObject &payload, const Context &context);
    void cancel(const QString &id);
    void beforePlayerLine(const QString &text = {});
    void abort(const QString &reason);
    void setDriving(bool driving);

public:
    NODISCARD QString viewerState() const { return m_viewerClaim.state(); }
    NODISCARD bool busy() const { return m_op.has_value(); }

private:
    void onCommandLeft(const ListedCommand &command) final;
    void onEmptyLineLeft() final;
    void onCommandChanged(const ListedCommand &command) final;
    void onClockRanOut(const ListedCommand &command) final;
    void onEnding(const QString &reason) final;
    void onPrompt() final;
    void onFightStarted() final;
    void onTick() final;
    void onCommandEvicted(const ListedCommand &command) final;
    void onBeforeSend(const QString &text) final;
    NODISCARD bool onPager(const PagerLine &pager) final;

private:
    NODISCARD CommandRequest stepRequest(int step) const;
    NODISCARD bool isStep(const ListedCommand &command) const;
    /// MUME would take a line the core sends by itself as the answer to its question.
    NODISCARD bool questionHolds() const;
    NODISCARD bool canStartQuiet(ReadPolicy policy) const;
    NODISCARD QString quietWaitReason(ReadPolicy policy) const;
    void start(Operation op);
    void startStep();
    void nextStep();
    void quitPager();
    void finish(TradeStatusEnum status,
                const QString &reason,
                bool withText,
                const QString &dropReason = QStringLiteral("cancelled"));
    void finishUnclear(const ListedCommand &command);
    NODISCARD bool keeperAnswered(const ListedCommand &command) const;
    void onForeignLine(const QString &text);
    void tryStartQueuedRead();
    void updateQueuedReasons();
    void publishState();
    void refuse(const QString &id, const QString &action, const QString &reason);
    void onPractised();
    void onQuietLine(const QString &line);
    void onBracketPrompt();
    bool bracketExpired();
    NODISCARD bool bracketed() const { return m_op && m_op->bracket; }
    NODISCARD bool capturing() const { return m_op && (quiet() || m_op->marker()); }
    NODISCARD bool markerBudget(size_t reserved) const;
    NODISCARD bool canBracket() const;
    void observeProof(Proof proof, bool complete);
    void observeTrade(KindEnum kind, bool complete);
    void noteSettings(const QString &line);
    void clearBaselines();
    void clearPurseAndPackBaselines();
    void captureBaseline(const ListedCommand &command);
    void maybeScheduleCheck(const ListedCommand &command);
    void enqueueCheckRead(const QString &commandId, const QString &text);
    void cancelPendingCheck(const QString &commandId);
    void evaluateCheckRead(const Operation &op, TradeStatusEnum status);
    void finishCheckRead(const QString &commandId, bool confirmed, bool inconclusive);
    NODISCARD bool quiet() const { return m_op.has_value() && m_op->kind == KindEnum::QUIET; }
    void maybeSetViewer();
};
