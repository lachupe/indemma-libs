#pragma once
// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 The MMapper Authors

#include "ItemLines.h"
#include "TradeLines.h"
#include "support/macros.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

#include <QString>
#include <QStringList>

enum class NODISCARD MudLineMarkEnum : uint8_t { PLAIN, KEEPER, ROOM, OTHER };

struct NODISCARD MudLine final
{
    QString text;
    MudLineMarkEnum mark = MudLineMarkEnum::PLAIN;
    bool spinner = false;
};

enum class NODISCARD CommandWordsEnum : uint8_t {
    NONE,
    LIST,
    BUY,
    SELL,
    VALUE,
    MEND,
    RESIZE,
    TEACHER,
    PRACTISE,
    OFFER,
    RENT,
    RETIRE,
    QUIT,
    TROPHIES,
    READ,
    ITEM,
    ITEM_REFUSAL
};

struct NODISCARD CommandTraits final
{
    CommandWordsEnum words = CommandWordsEnum::NONE;
    bool costs = false;
    bool barePrompt = false;
    bool textOnly = false;
    QString itemAction;
};

NODISCARD CommandTraits commandTraitsOf(const QString &command);

NODISCARD bool letsDialogContinue(const QString &command);

struct NODISCARD AnswerBlock final
{
    static constexpr size_t MAX_LINES = 2000;

    struct NODISCARD Line final
    {
        QString text;
        MudLineMarkEnum mark = MudLineMarkEnum::PLAIN;
    };
    struct NODISCARD Pager final
    {
        size_t line = 0;
        PagerLine pager;
    };

    std::vector<Line> lines;
    std::vector<Pager> pagers;
    std::optional<ShopList> list;
    std::optional<ShopDeal> deal;
    std::optional<GuildTeacher> teacher;
    std::optional<GuildPractised> practised;
    std::optional<InnOffer> offer;
    std::vector<ItemEvent> itemEvents;
    bool skills = false;
    bool trophies = false;

    void add(const QString &text, MudLineMarkEnum mark);
    NODISCARD bool beginsEmpty() const;
    NODISCARD bool hasText() const;
    NODISCARD QStringList allText(qsizetype maxLines, qsizetype maxChars) const;
    NODISCARD QStringList withoutSpeech() const;
};

enum class NODISCARD AnswerFitEnum : uint8_t { NONE, HEARD, DONE, REFUSED };

struct NODISCARD AnswerFit final
{
    AnswerFitEnum fit = AnswerFitEnum::NONE;
    QString reason;
};

NODISCARD AnswerFit answerFit(const QString &command,
                              const CommandTraits &traits,
                              const AnswerBlock &block,
                              bool takesRefusals);

NODISCARD QStringList answerLines(const CommandTraits &traits, const AnswerBlock &block);

NODISCARD bool takesInTurn(const CommandTraits &traits, const AnswerBlock &block);
NODISCARD bool settledByOrder(const CommandTraits &traits, const AnswerBlock &block);
