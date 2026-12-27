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

enum class NODISCARD QuietCommandEnum : uint8_t { BEGIN, FOREIGN, END };

enum class NODISCARD QuietTrafficEnum : uint8_t { REPLY, OTHER, UNSURE };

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

    struct NODISCARD Verdict final
    {
        bool hidden = false;
        bool ended = false;
    };

private:
    enum class NODISCARD HeldEnum : uint8_t { NOTHING, BLANK, TEXT, UNSURE, OTHER };

    struct NODISCARD Held final
    {
        HeldEnum kind = HeldEnum::NOTHING;
        bool answer = false;
        Release release;
    };

    bool m_open = false;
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

public:
    void receiveCommand(QuietCommandEnum what, const QString &line);
    NODISCARD bool isOpen() const { return m_open; }

    void hold(const QString &plain, QuietTrafficEnum traffic, Release release);
    NODISCARD Verdict receivePager(const PagerLine &pager);
    NODISCARD Verdict receivePrompt();
    void reset();

private:
    void readMarkedLine(const QString &plain, Held &held);
    void judgeText(bool repeatedPager);
    void judgeBlanks();
    NODISCARD bool hasAnswer() const;
    NODISCARD bool inTurn() const;
    void startBlock();
    void releaseHeld();
};
