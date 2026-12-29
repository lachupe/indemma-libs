#pragma once
// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 The MMapper Authors

#include "CharLines.h"
#include "ItemLines.h"
#include "TradeLines.h"
#include "XmlElement.h"
#include "support/macros.h"

#include <cstdint>
#include <functional>
#include <optional>
#include <vector>

#include <QString>

NODISCARD bool quietCommandAllowed(const QString &line);

/// `look` or `examine` with no argument, whose answer is the room's own display.
NODISCARD bool quietRoomCommand(const QString &line);

/// BEGIN_ROOM: a read of the room's own display, the next one owed to us. BEGIN_SHOWN: the same
/// read while a display may be owed to somebody else, so nothing of it is hidden.
enum class NODISCARD QuietCommandEnum : uint8_t { BEGIN, FOREIGN, END, BEGIN_ROOM, BEGIN_SHOWN };

/// ROOM is a line of a room display, which only a read of the room takes for its answer.
enum class NODISCARD QuietTrafficEnum : uint8_t { REPLY, OTHER, UNSURE, ROOM };

NODISCARD QuietTrafficEnum quietTrafficOf(bool inRoom,
                                          bool combatProse,
                                          const QString &line,
                                          const std::vector<XmlElement> &closed,
                                          const std::vector<XmlTagEnum> &open);

enum class NODISCARD QuietAnswerEnum : uint8_t {
    TEXT,
    FORMAT,
    STAT,
    SCORE,
    INFO,
    GUILD,
    SHOP,
    TROPHIES,
    ITEMS
};

NODISCARD QuietAnswerEnum quietAnswerOf(const QString &line);

class NODISCARD QuietAnswerReader final
{
private:
    struct NODISCARD Readers final
    {
        CharLinesTracker chars;
        TradeLinesTracker trade;
        ItemBlockTracker items;
    };

    QuietAnswerEnum m_answer = QuietAnswerEnum::TEXT;
    Readers m_readers;
    int m_blanks = 0;

public:
    QuietAnswerReader() = default;
    explicit QuietAnswerReader(const QString &command);

    NODISCARD bool hasWords() const { return m_answer != QuietAnswerEnum::TEXT; }
    NODISCARD bool receiveLine(const QString &plain);
    void receivePager(const PagerLine &pager);

private:
    NODISCARD static bool claims(QuietAnswerEnum answer, Readers &readers, const QString &plain);
};

class NODISCARD QuietCapture final
{
public:
    using Release = std::function<void(bool answer)>;
    using SentMarks = std::function<bool(const QString &token)>;

    struct NODISCARD Verdict final
    {
        bool hidden = false;
        bool ended = false;
    };

private:
    enum class NODISCARD HeldEnum : uint8_t { NOTHING, BLANK, TEXT, UNSURE, OTHER, ROOM };
    enum class NODISCARD ModeEnum : uint8_t { TEXT, ROOM, SHOWN };

    struct NODISCARD Held final
    {
        HeldEnum kind = HeldEnum::NOTHING;
        bool answer = false;
        /// Of an answer to a command we sent: shown to nobody, whether or not it was read.
        bool ours = false;
        // A line that says why a look shows no room.
        bool dark = false;
        // A line that answers a look of the room with no display at all.
        bool noDisplay = false;
        Release release;
    };

    bool m_open = false;
    ModeEnum m_mode = ModeEnum::TEXT;
    // Of the block being gathered: whether the player was moved, and its room displays.
    bool m_moved = false;
    int m_rooms = 0;
    bool m_replied = false;
    bool m_shown = false;
    bool m_foreign = false;
    std::optional<bool> m_leadingBlank;
    std::optional<int> m_pagerPercent;
    QString m_command;
    QuietAnswerReader m_reader;
    QString m_sheetToken;
    QString m_sheetAnswer;
    std::optional<size_t> m_sheetStart;
    bool m_sheetSeen = false;
    std::vector<Held> m_held;
    SentMarks m_sentMarks;
    // The marked answer being followed by its token, which outlives the read it belongs to.
    QString m_run;
    QString m_runAnswer;
    int m_runLines = 0;

public:
    void receiveCommand(QuietCommandEnum what, const QString &line);
    NODISCARD bool isOpen() const { return m_open; }
    void setSentMarks(SentMarks fn) { m_sentMarks = std::move(fn); }
    /// Whether the line may be of an answer to a command we sent, and so has to be held.
    NODISCARD bool claims(const QString &plain) const;
    void forgetRun();

    void hold(const QString &plain, QuietTrafficEnum traffic, Release release);
    /// The exits of a room display, which the parser prints apart from its lines.
    void holdExits(Release release);
    void noteMoved() { m_moved = m_open; }
    void noteRoom() { m_rooms += m_open ? 1 : 0; }
    NODISCARD Verdict receivePager(const PagerLine &pager);
    NODISCARD Verdict receivePrompt();
    void reset();

private:
    NODISCARD bool wasSent(const QString &token) const;
    NODISCARD QString takeMark(const QString &plain);
    void readMarkedLine(const QString &plain, Held &held);
    void judge(bool repeatedPager);
    void judgeText(bool repeatedPager);
    void judgeBlanks();
    NODISCARD bool hasAnswer() const;
    NODISCARD bool inTurn() const;
    void startBlock();
    void releaseHeld();
};
