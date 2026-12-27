// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 The MMapper Authors

#include "CommandWords.h"

#include "CombatLines.h"
#include "LineReader.h"
#include "LineText.h"
#include "MarkedInfo.h"
#include "QuietCapture.h"

#include <algorithm>
#include <array>

namespace {

using W = CommandWordsEnum;

struct NODISCARD Verb final
{
    const char *word;
    qsizetype shortest;
    W words;
    bool costs = false;
    bool barePrompt = false;
    bool dialogSafe = false;
};

constexpr std::array<Verb, 78> g_verbs{{
    {"affects", 3, W::NONE, false, false, true},
    {"ask", 3, W::NONE, false, false, true},
    {"bash", 3, W::NONE, false, true},
    {"beep", 3, W::NONE, false, false, true},
    {"butcher", 3, W::ITEM},
    {"buy", 2, W::BUY, true},
    {"change", 3, W::NONE, false, true},
    {"close", 2, W::ITEM},
    {"consider", 3, W::ITEM_REFUSAL, false, false, true},
    {"cook", 3, W::ITEM_REFUSAL},
    {"dismount", 4, W::NONE, false, true},
    {"draw", 3, W::ITEM_REFUSAL},
    {"drink", 2, W::ITEM},
    {"drop", 3, W::ITEM, true},
    {"eat", 3, W::ITEM},
    {"emote", 3, W::NONE, false, false, true},
    {"empty", 3, W::ITEM_REFUSAL},
    {"equipment", 2, W::NONE, false, false, true},
    {"examine", 3, W::NONE, false, false, true},
    {"exits", 2, W::NONE, false, false, true},
    {"fill", 2, W::ITEM_REFUSAL},
    {"flee", 1, W::NONE, false, true},
    {"get", 1, W::ITEM},
    {"give", 3, W::ITEM, true},
    {"group", 3, W::NONE, false, false, true},
    {"gsay", 2, W::NONE, false, false, true},
    {"gtell", 2, W::NONE, false, false, true},
    {"help", 3, W::NONE, false, false, true},
    {"hold", 3, W::ITEM},
    {"info", 3, W::NONE, false, false, true},
    {"inventory", 1, W::NONE, false, false, true},
    {"kill", 1, W::NONE, false, true},
    {"light", 3, W::ITEM},
    {"list", 2, W::LIST},
    {"lock", 3, W::ITEM_REFUSAL},
    {"look", 1, W::NONE, false, false, true},
    {"mend", 3, W::MEND, true},
    {"narrate", 2, W::NONE, false, false, true},
    {"news", 3, W::NONE, false, false, true},
    {"offer", 2, W::OFFER},
    {"open", 1, W::ITEM},
    {"pour", 2, W::ITEM_REFUSAL},
    {"practice", 2, W::PRACTISE, true},
    {"practise", 2, W::PRACTISE, true},
    {"put", 1, W::ITEM},
    {"quaff", 3, W::ITEM_REFUSAL},
    {"quit", 4, W::QUIT, true},
    {"read", 3, W::ITEM_REFUSAL, false, false, true},
    {"recite", 3, W::ITEM_REFUSAL},
    {"remove", 3, W::ITEM},
    {"rent", 3, W::RENT, true},
    {"reply", 4, W::NONE, false, false, true},
    {"resize", 4, W::RESIZE, true},
    {"roll", 4, W::NONE, false, true},
    {"say", 3, W::NONE, false, false, true},
    {"scalp", 3, W::ITEM_REFUSAL},
    {"score", 2, W::NONE, false, false, true},
    {"sell", 2, W::SELL, true},
    {"shout", 3, W::NONE, false, false, true},
    {"sip", 3, W::ITEM_REFUSAL},
    {"snuff", 4, W::ITEM_REFUSAL},
    {"stat", 4, W::NONE, false, false, true},
    {"take", 3, W::ITEM},
    {"taste", 2, W::ITEM_REFUSAL},
    {"tell", 2, W::NONE, false, false, true},
    {"time", 2, W::NONE, false, false, true},
    {"trophy", 3, W::TROPHIES},
    {"unlock", 2, W::ITEM_REFUSAL},
    {"use", 2, W::ITEM_REFUSAL},
    {"value", 1, W::VALUE},
    {"wear", 3, W::ITEM},
    {"weather", 4, W::NONE, false, false, true},
    {"where", 3, W::NONE, false, false, true},
    {"whet", 4, W::ITEM_REFUSAL},
    {"whisper", 3, W::NONE, false, false, true},
    {"who", 2, W::NONE, false, false, true},
    {"wield", 2, W::ITEM},
    {"yell", 2, W::NONE, false, false, true},
}};

NODISCARD const Verb *findVerb(const QString &verb)
{
    for (const Verb &known : g_verbs) {
        if (verb.size() >= known.shortest && QLatin1String{known.word}.startsWith(verb)) {
            return &known;
        }
    }
    return nullptr;
}

NODISCARD bool isDirection(const QString &word)
{
    static const std::array<const char *, 6> directions{"north",
                                                        "east",
                                                        "south",
                                                        "west",
                                                        "up",
                                                        "down"};
    const QString lower = word.toLower();
    return !lower.isEmpty()
           && std::any_of(directions.begin(), directions.end(), [&lower](const char *const one) {
                  return QLatin1String{one}.startsWith(lower);
              });
}

NODISCARD bool withKeeper(const W words)
{
    switch (words) {
    case W::LIST:
    case W::BUY:
    case W::SELL:
    case W::VALUE:
    case W::MEND:
    case W::RESIZE:
    case W::TEACHER:
    case W::PRACTISE:
    case W::OFFER:
    case W::RENT:
    case W::RETIRE:
        return true;
    case W::NONE:
    case W::QUIT:
    case W::TROPHIES:
    case W::READ:
    case W::ITEM:
    case W::ITEM_REFUSAL:
        break;
    }
    return false;
}

NODISCARD bool neverSaysOk(const W words)
{
    return withKeeper(words) || words == W::TROPHIES || words == W::READ;
}

NODISCARD bool byOrder(const W words)
{
    return words == W::NONE || words == W::ITEM_REFUSAL;
}

NODISCARD AnswerFit done(const QString &reason = {})
{
    return {AnswerFitEnum::DONE, reason};
}

NODISCARD AnswerFit refused(const QString &reason)
{
    return {AnswerFitEnum::REFUSED, reason};
}

NODISCARD AnswerFit refusalOf(const std::optional<ShopDeal> &deal)
{
    if (!deal.has_value()) {
        return {};
    }
    switch (deal->kind) {
    case ShopDealKindEnum::MISS:
        return refused(QStringLiteral("no such thing"));
    case ShopDealKindEnum::CLOSED:
        return refused(QStringLiteral("closed"));
    case ShopDealKindEnum::REFUSED:
        return refused(QStringLiteral("refused"));
    case ShopDealKindEnum::VALUE:
    case ShopDealKindEnum::BUY:
    case ShopDealKindEnum::SELL:
    case ShopDealKindEnum::MEND:
    case ShopDealKindEnum::RESIZE:
        break;
    }
    return {};
}

NODISCARD AnswerFit fitDeal(const std::optional<ShopDeal> &deal, const ShopDealKindEnum wanted)
{
    return deal.has_value() && deal->kind == wanted ? done() : refusalOf(deal);
}

NODISCARD AnswerFit fitKeeperReply(const AnswerBlock &block, const ShopDealKindEnum kind)
{
    if (const AnswerFit refusal = refusalOf(block.deal); refusal.fit != AnswerFitEnum::NONE) {
        return refusal;
    }
    const ShopDeal reply = readKeeperReply(kind, block.withoutSpeech());
    const bool known = kind == ShopDealKindEnum::VALUE ? !reply.keeper.isEmpty()
                                                       : reply.amountCopper.has_value();
    if (!known) {
        return {};
    }
    return done(kind == ShopDealKindEnum::VALUE ? QStringLiteral("quote") : QString{});
}

NODISCARD AnswerFit fitRead(const QString &command, const AnswerBlock &block)
{
    const QString token = marked_info::tokenOf(command);
    if (!token.isEmpty()) {
        QString answer;
        for (const auto &line : block.lines) {
            if (line.mark != MudLineMarkEnum::PLAIN) {
                answer.clear();
            } else if (marked_info::append(token, answer, line.text)) {
                return done();
            }
        }
        return {};
    }
    QuietAnswerReader reader{command};
    auto pager = block.pagers.begin();
    bool claimed = false;
    for (size_t i = 0; i < block.lines.size(); ++i) {
        for (; pager != block.pagers.end() && pager->line <= i; ++pager) {
            reader.receivePager(pager->pager);
        }
        if (block.lines[i].mark == MudLineMarkEnum::PLAIN) {
            claimed = reader.receiveLine(block.lines[i].text) || claimed;
        }
    }
    return claimed ? done() : AnswerFit{};
}

NODISCARD AnswerFit fitItem(const CommandTraits &traits,
                            const AnswerBlock &block,
                            const bool takesRefusals)
{
    int successes = 0;
    int refusals = 0;
    const auto count = [&successes, &refusals](const std::optional<bool> landed) {
        if (landed.has_value()) {
            ++(landed.value() ? successes : refusals);
        }
    };
    for (const ItemEvent &event : block.itemEvents) {
        count(itemEventReply(traits.itemAction, event));
    }
    for (const AnswerBlock::Line &line : block.lines) {
        if (line.mark == MudLineMarkEnum::PLAIN) {
            const QString text = line_text::cleanedForItems(line.text);
            if (text != QStringLiteral("Ok.") && !parseItemEvent(text).has_value()) {
                count(itemLineReply(traits.itemAction, text));
            }
        }
    }
    if (successes > 0) {
        return done(refusals > 0 ? QStringLiteral("partly refused") : QString{});
    }
    return refusals > 0 && takesRefusals ? refused(QStringLiteral("refused")) : AnswerFit{};
}

NODISCARD bool isAnswerLine(const CommandTraits &traits, const AnswerBlock::Line &line)
{
    if (traits.textOnly) {
        return line.mark == MudLineMarkEnum::PLAIN && !parseCombatLine(line.text).has_value();
    }
    switch (line.mark) {
    case MudLineMarkEnum::PLAIN:
        return true;
    case MudLineMarkEnum::KEEPER:
        return withKeeper(traits.words);
    case MudLineMarkEnum::ROOM:
        return byOrder(traits.words);
    case MudLineMarkEnum::OTHER:
        return byOrder(traits.words) && line.text.startsWith(QStringLiteral("You "));
    }
    return false;
}

} // namespace

CommandTraits commandTraitsOf(const QString &command)
{
    CommandTraits traits;
    const SentCommand sent{command};
    if (sent.verb.isEmpty()) {
        return traits;
    }
    const Verb *const verb = findVerb(sent.verb);
    if (verb == nullptr || (verb->words == W::NONE && !verb->barePrompt)) {
        if (quietAnswerOf(command) != QuietAnswerEnum::TEXT) {
            traits.words = W::READ;
        }
        traits.barePrompt = QLatin1String{"look"}.startsWith(sent.verb) && isDirection(sent.args);
        traits.textOnly = traits.barePrompt;
        return traits;
    }
    traits.words = verb->words;
    traits.costs = verb->costs;
    traits.barePrompt = verb->barePrompt;
    if (verb->words == W::PRACTISE && sent.args.isEmpty()) {
        traits.words = W::TEACHER;
        traits.costs = false;
    } else if (verb->words == W::RENT && sent.args == QStringLiteral("retire")) {
        traits.words = W::RETIRE;
    } else if (verb->words == W::ITEM || verb->words == W::ITEM_REFUSAL) {
        traits.itemAction = QLatin1String{verb->word} == QLatin1String{"take"}
                                ? QStringLiteral("get")
                                : QString::fromLatin1(verb->word);
    } else if (quietAnswerOf(command) == QuietAnswerEnum::INFO) {
        traits.words = W::READ;
    }
    return traits;
}

bool letsDialogContinue(const QString &command)
{
    bool anyLine = false;
    for (const SentCommand &line : splitSentCommands(command, 0)) {
        if (line.verb.isEmpty()) {
            return false;
        }
        anyLine = true;
        if (line.line.contains(QLatin1Char(';'))) {
            return false;
        }
        if (line.verb.startsWith(QLatin1Char('\'')) || line.verb.startsWith(QLatin1Char(':'))) {
            continue;
        }
        const Verb *const verb = findVerb(line.verb);
        if (verb == nullptr || !verb->dialogSafe) {
            return false;
        }
        if (QLatin1String{verb->word} == QLatin1String{"group"} && !line.args.isEmpty()) {
            return false;
        }
    }
    return anyLine;
}

void AnswerBlock::add(const QString &text, const MudLineMarkEnum mark)
{
    if (lines.size() < MAX_LINES) {
        lines.push_back(Line{text, mark});
    }
}

bool AnswerBlock::beginsEmpty() const
{
    const auto first = std::find_if(lines.begin(), lines.end(), [](const Line &line) {
        return line.mark != MudLineMarkEnum::OTHER;
    });
    return first != lines.end() && first->text.trimmed().isEmpty();
}

bool AnswerBlock::hasText() const
{
    return std::any_of(lines.begin(), lines.end(), [](const Line &line) {
        return !line.text.trimmed().isEmpty();
    });
}

QStringList AnswerBlock::allText(const qsizetype maxLines, const qsizetype maxChars) const
{
    QStringList result;
    for (const Line &line : lines) {
        if (result.size() >= maxLines) {
            break;
        }
        result << line.text.left(maxChars);
    }
    return result;
}

QStringList AnswerBlock::withoutSpeech() const
{
    QStringList result;
    for (const Line &line : lines) {
        if (line.mark == MudLineMarkEnum::PLAIN || line.mark == MudLineMarkEnum::KEEPER) {
            result << line.text;
        }
    }
    return result;
}

AnswerFit answerFit(const QString &command,
                    const CommandTraits &traits,
                    const AnswerBlock &block,
                    const bool takesRefusals)
{
    switch (traits.words) {
    case W::LIST:
        if (block.list.has_value()
            || (block.deal.has_value() && block.deal->kind == ShopDealKindEnum::MISS)) {
            return done();
        }
        return refusalOf(block.deal);
    case W::BUY:
        return fitDeal(block.deal, ShopDealKindEnum::BUY);
    case W::SELL:
        return fitDeal(block.deal, ShopDealKindEnum::SELL);
    case W::VALUE:
        return fitKeeperReply(block, ShopDealKindEnum::VALUE);
    case W::MEND:
        return fitKeeperReply(block, ShopDealKindEnum::MEND);
    case W::RESIZE:
        return fitKeeperReply(block, ShopDealKindEnum::RESIZE);
    case W::TEACHER:
        if (block.practised.has_value() && !block.practised->refused.isEmpty()) {
            return refused(QStringLiteral("refused"));
        }
        return block.teacher.has_value() || block.skills ? done() : AnswerFit{};
    case W::PRACTISE:
        if (!block.practised.has_value()) {
            return {};
        }
        return block.practised->refused.isEmpty() ? done() : refused(QStringLiteral("refused"));
    case W::OFFER:
        return block.offer.has_value() && !block.offer->retireAsksRepeat
                   ? done(QStringLiteral("quote"))
                   : AnswerFit{};
    case W::RENT:
        return {block.offer.has_value() && !block.offer->retireAsksRepeat ? AnswerFitEnum::HEARD
                                                                          : AnswerFitEnum::NONE,
                {}};
    case W::RETIRE:
        return block.offer.has_value() && block.offer->retireAsksRepeat
                   ? refused(QStringLiteral("asks to repeat"))
                   : AnswerFit{};
    case W::TROPHIES:
        return block.trophies ? done() : AnswerFit{};
    case W::READ:
        return fitRead(command, block);
    case W::ITEM:
    case W::ITEM_REFUSAL:
        return fitItem(traits, block, takesRefusals);
    case W::NONE:
    case W::QUIT:
        break;
    }
    return {};
}

QStringList answerLines(const CommandTraits &traits, const AnswerBlock &block)
{
    QStringList result;
    for (const AnswerBlock::Line &line : block.lines) {
        if (isAnswerLine(traits, line)) {
            result << line.text;
        }
    }
    while (!result.isEmpty() && result.back().trimmed().isEmpty()) {
        result.removeLast();
    }
    while (!result.isEmpty() && result.front().trimmed().isEmpty()) {
        result.removeFirst();
    }
    return result;
}

bool settledByOrder(const CommandTraits &traits, const AnswerBlock &block)
{
    if (traits.costs) {
        return false;
    }
    if (byOrder(traits.words)) {
        return true;
    }
    const bool opening = traits.itemAction == QStringLiteral("open")
                         || traits.itemAction == QStringLiteral("close");
    const QStringList lines = answerLines(traits, block);
    return opening && lines.size() == 1 && lines.front().trimmed() == QStringLiteral("Ok.");
}

bool takesInTurn(const CommandTraits &traits, const AnswerBlock &block)
{
    const QStringList lines = answerLines(traits, block);
    if (lines.isEmpty()) {
        return traits.barePrompt && !block.hasText();
    }
    return !(neverSaysOk(traits.words) && lines.size() == 1
             && lines.front().trimmed() == QStringLiteral("Ok."));
}
