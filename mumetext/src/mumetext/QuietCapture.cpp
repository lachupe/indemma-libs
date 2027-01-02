// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 The MMapper Authors

#include "QuietCapture.h"

#include "CharFollowers.h"
#include "CharRefused.h"
#include "CombatLines.h"
#include "ExitLooks.h"
#include "MarkedInfo.h"
#include "RoomDoors.h"
#include "RoomEvents.h"
#include "RoomSocial.h"
#include "support/Pattern.h"

#include <algorithm>
#include <array>
#include <tuple>
#include <utility>

namespace {

struct NODISCARD QuietWord final
{
    const char *word;
    qsizetype shortest;
    bool arguments;
    QuietAnswerEnum answer;
    QuietAnswerEnum answerWithArguments;
};

using A = QuietAnswerEnum;

constexpr std::array<QuietWord, 14> g_quietWords{{
    {"equipment", 2, true, A::ITEMS, A::TEXT},
    {"examine", 3, true, A::TEXT, A::TEXT},
    {"exits", 2, false, A::TEXT, A::TEXT},
    {"info", 3, true, A::INFO, A::TEXT},
    {"inventory", 1, false, A::ITEMS, A::ITEMS},
    {"list", 2, true, A::SHOP, A::SHOP},
    {"look", 1, true, A::TEXT, A::TEXT},
    {"practice", 2, false, A::GUILD, A::GUILD},
    {"score", 2, false, A::SCORE, A::SCORE},
    {"show", 4, true, A::TEXT, A::TEXT},
    {"stat", 4, false, A::STAT, A::STAT},
    {"time", 2, false, A::TEXT, A::TEXT},
    {"trophy", 3, true, A::TROPHIES, A::TROPHIES},
    {"who", 2, true, A::TEXT, A::TEXT},
}};

struct NODISCARD KnownCommand final
{
    bool allowed = false;
    QuietAnswerEnum answer = A::TEXT;
};

const mumetext::Pattern g_listLanguages{QStringLiteral(
                                            R"(^cha(?:n(?:ge?)?)?\s+lang(?:u(?:a(?:ge?)?)?)?$)"),
                                        mumetext::Pattern::CaseInsensitiveOption};

NODISCARD KnownCommand knownCommand(const QString &line)
{
    const QString text = line.trimmed();
    if (text.isEmpty()) {
        return {};
    }
    for (const QChar c : text) {
        if (c.category() == QChar::Other_Control || c == QLatin1Char(';')) {
            return {};
        }
    }
    if (g_listLanguages.match(text).hasMatch()) {
        return {true, A::INFO};
    }
    const SentCommand command{text};
    const bool hasArguments = !command.args.isEmpty();
    for (const QuietWord &known : g_quietWords) {
        if (command.verb.size() < known.shortest
            || !QLatin1String{known.word}.startsWith(command.verb)) {
            continue;
        }
        if (hasArguments && !known.arguments) {
            return {};
        }
        if (hasArguments && known.answer == A::INFO
            && (!marked_info::tokenOf(text).isEmpty()
                || command.args.startsWith(QStringLiteral("MMXP "))
                || command.args.startsWith(QStringLiteral("MMAB ")))) {
            return {true, A::FORMAT};
        }
        return {true, hasArguments ? known.answerWithArguments : known.answer};
    }
    return {};
}

NODISCARD bool marksOther(const XmlTagEnum tag)
{
    switch (toXmlCategory(tag)) {
    case XmlCategoryEnum::ROOM:
    case XmlCategoryEnum::COMBAT:
    case XmlCategoryEnum::MAGIC:
    case XmlCategoryEnum::MOVEMENT:
    case XmlCategoryEnum::COMMUNICATION:
    case XmlCategoryEnum::PROGRESS:
        return tag != XmlTagEnum::HEADER;
    case XmlCategoryEnum::STATUS:
        return tag == XmlTagEnum::WEATHER;
    case XmlCategoryEnum::FORMATTING:
    case XmlCategoryEnum::ENTITY:
    case XmlCategoryEnum::UNKNOWN:
        break;
    }
    return false;
}

NODISCARD bool tellsOfDoorDeed(const QString &line)
{
    const auto door = parseDoorLine(line);
    if (!door) {
        return false;
    }
    switch (door->kind) {
    case DoorLineEnum::SEEMS_CLOSED:
    case DoorLineEnum::LOOKED_CLOSED:
    case DoorLineEnum::LOOKED_OPEN:
    case DoorLineEnum::ICE_THICK:
    case DoorLineEnum::ICE_AIMED:
        return false;
    case DoorLineEnum::OPENED:
    case DoorLineEnum::CLOSED:
    case DoorLineEnum::UNLOCKED:
    case DoorLineEnum::LOCKED:
    case DoorLineEnum::GAVE_WAY:
    case DoorLineEnum::LIT:
    case DoorLineEnum::BLURRED:
    case DoorLineEnum::EXPLOSION:
    case DoorLineEnum::RESISTED:
    case DoorLineEnum::ICED:
    case DoorLineEnum::ICE_MELTS:
    case DoorLineEnum::ICE_MOLTEN:
        break;
    }
    return true;
}

NODISCARD bool tellsOfRoomEvent(const QString &line)
{
    const auto event = parseRoomEventLine(line);
    return event && event->phase != RoomEventPhaseEnum::PORTAL
           && event->phase != RoomEventPhaseEnum::PORTAL_SENSE;
}

NODISCARD bool tellsOfItemDeed(const QString &line)
{
    const auto event = parseItemEvent(line);
    return event && event->reason.isEmpty();
}

} // namespace

bool tellsOfWorld(const QString &line)
{
    return parseCombatLine(line).has_value() || tellsOfDoorDeed(line) || tellsOfRoomEvent(line)
           || tellsOfItemDeed(line) || parseSocialLine(line).has_value()
           || parseHandRaised(line).has_value();
}

bool quietCommandAllowed(const QString &line)
{
    return knownCommand(line).allowed;
}

bool quietRoomCommand(const QString &line)
{
    if (!knownCommand(line).allowed) {
        return false;
    }
    const SentCommand command{line.trimmed()};
    return command.args.isEmpty()
           && ((command.verb.size() >= 3 && QStringLiteral("examine").startsWith(command.verb))
               || (!command.verb.isEmpty() && QStringLiteral("look").startsWith(command.verb)));
}

QuietAnswerEnum quietAnswerOf(const QString &line)
{
    return knownCommand(line).answer;
}

QuietTrafficEnum quietTrafficOf(const bool inRoom,
                                const QString &line,
                                const std::vector<XmlElement> &closed,
                                const std::vector<XmlTagEnum> &open)
{
    bool room = inRoom;
    for (const XmlTagEnum tag : open) {
        if (marksOther(tag)) {
            if (toXmlCategory(tag) != XmlCategoryEnum::ROOM) {
                return QuietTrafficEnum::OTHER;
            }
            room = true;
        }
    }
    bool unsure = tellsOfWorld(line);
    bool closedRoom = false;
    bool covered = false;
    for (const XmlElement &xml : closed) {
        if (!marksOther(xml.tag)) {
            continue;
        }
        const QString text = plainTextOf(xml);
        if (toXmlCategory(xml.tag) == XmlCategoryEnum::ROOM) {
            closedRoom = true;
            covered = covered || line.isEmpty() || text.contains(line);
            continue;
        }
        if (!text.isEmpty() && !line.isEmpty() && text.contains(line)) {
            return QuietTrafficEnum::OTHER;
        }
        unsure = true;
    }
    // A line behind the display's closing tag that no element of it holds is not the room's.
    if (closedRoom && !room && !covered) {
        return QuietTrafficEnum::OTHER;
    }
    if (room || closedRoom) {
        // Only the fight reader here: the others know lines that a room's own display holds.
        return parseCombatLine(line).has_value() ? QuietTrafficEnum::OTHER : QuietTrafficEnum::ROOM;
    }
    return unsure ? QuietTrafficEnum::UNSURE : QuietTrafficEnum::REPLY;
}

QuietAnswerReader::QuietAnswerReader(const QString &command)
    : m_answer{quietAnswerOf(command)}
{}

bool QuietAnswerReader::claims(const QuietAnswerEnum answer, Readers &readers, const QString &plain)
{
    switch (answer) {
    case QuietAnswerEnum::TEXT:
        return false;
    case QuietAnswerEnum::FORMAT:
        return parseCharLevelLine(plain).has_value() || parseCharAbilitiesLine(plain).has_value();
    case QuietAnswerEnum::STAT:
        std::ignore = readers.chars.receiveLine(plain);
        return readers.chars.lastLineKind() == CharLineKindEnum::STAT;
    case QuietAnswerEnum::SCORE:
        std::ignore = readers.chars.receiveLine(plain);
        return readers.chars.lastLineKind() == CharLineKindEnum::SCORE;
    case QuietAnswerEnum::INFO:
        std::ignore = readers.chars.receiveLine(plain);
        return readers.chars.lastLineKind() == CharLineKindEnum::INFO;
    case QuietAnswerEnum::GUILD:
        std::ignore = readers.trade.receiveLine(plain);
        return readers.trade.lastLineKind() == TradeLineKindEnum::GUILD;
    case QuietAnswerEnum::SHOP:
        std::ignore = readers.trade.receiveLine(plain);
        return readers.trade.lastLineKind() == TradeLineKindEnum::SHOP;
    case QuietAnswerEnum::TROPHIES:
        std::ignore = readers.trade.receiveLine(plain);
        return readers.trade.lastLineKind() == TradeLineKindEnum::TROPHIES;
    case QuietAnswerEnum::ITEMS:
        std::ignore = readers.items.receiveLine(plain);
        return readers.items.lastLineClaimed()
               && readers.items.lastLineOwner() == QStringLiteral("you");
    }
    return false;
}

bool QuietAnswerReader::receiveLine(const QString &plain)
{
    if (!hasWords()) {
        return false;
    }
    if (plain.trimmed().isEmpty()) {
        ++m_blanks;
        return false;
    }
    Readers tried = m_readers;
    for (int i = std::exchange(m_blanks, 0); i > 0; --i) {
        std::ignore = claims(m_answer, tried, QStringLiteral("\n"));
    }
    if (!claims(m_answer, tried, plain)) {
        return false;
    }
    m_readers = std::move(tried);
    return true;
}

void QuietAnswerReader::receivePager(const PagerLine &pager)
{
    m_blanks = 0;
    m_readers.trade.receivePager(pager);
    m_readers.items.receivePager(pager.percent);
    m_readers.chars.receivePager(pager.percent);
}

void QuietCapture::receiveCommand(const QuietCommandEnum what, const QString &line)
{
    switch (what) {
    case QuietCommandEnum::BEGIN:
    case QuietCommandEnum::BEGIN_ROOM:
    case QuietCommandEnum::BEGIN_SHOWN:
        reset();
        m_open = true;
        m_mode = what == QuietCommandEnum::BEGIN_ROOM    ? ModeEnum::ROOM
                 : what == QuietCommandEnum::BEGIN_SHOWN ? ModeEnum::SHOWN
                                                         : ModeEnum::TEXT;
        m_command = line;
        m_sheetToken = marked_info::tokenOf(line);
        m_reader = QuietAnswerReader{line};
        break;
    case QuietCommandEnum::FOREIGN:
        m_foreign = m_open;
        break;
    case QuietCommandEnum::END:
        reset();
        break;
    }
}

void QuietCapture::reset()
{
    m_open = false;
    m_mode = ModeEnum::TEXT;
    m_replied = false;
    m_shown = false;
    m_foreign = false;
    m_pagerPercent.reset();
    m_command.clear();
    m_sheetToken.clear();
    m_reader = QuietAnswerReader{};
    startBlock();
    for (Held &held : m_held) {
        held.answer = false;
    }
    releaseHeld();
}

bool QuietCapture::wasSent(const QString &token) const
{
    return !token.isEmpty() && m_sentMarks && m_sentMarks(token);
}

bool QuietCapture::claims(const QString &plain) const
{
    return !m_run.isEmpty() || wasSent(marked_info::leadingToken(plain));
}

void QuietCapture::forgetRun()
{
    m_run.clear();
    m_runAnswer.clear();
    m_runLines = 0;
}

QString QuietCapture::takeMark(const QString &plain)
{
    const QString line = plain.trimmed();
    const QString token = marked_info::leadingToken(line);
    const bool first = wasSent(token);
    if (first) {
        forgetRun();
        m_run = token;
    }
    const QString current = m_run;
    if (current.isEmpty() || marked_info::foreign(current, m_runAnswer, line)) {
        return {};
    }
    if (current.startsWith(QLatin1Char('B')) || marked_info::append(current, m_runAnswer, line)) {
        forgetRun();
    } else if (m_runAnswer.isEmpty()) {
        forgetRun();
        return first && line.size() <= 1024 ? current : QString{};
    } else if (++m_runLines >= 32) {
        forgetRun();
    }
    return current;
}

void QuietCapture::hold(const QString &plain, const QuietTrafficEnum traffic, Release release)
{
    const bool room = traffic == QuietTrafficEnum::ROOM;
    const QString mark = plain.isEmpty() || room || traffic == QuietTrafficEnum::OTHER
                             ? QString{}
                             : takeMark(plain);
    // An answer that is not of the open read came late: it is only hidden.
    if (!mark.isEmpty() && mark != m_sheetToken) {
        return;
    }
    if (!m_open) {
        release(false);
        return;
    }
    Held held;
    held.release = std::move(release);
    held.ours = !mark.isEmpty();
    if (plain.isEmpty()) {
        held.kind = HeldEnum::NOTHING;
    } else if (room && m_mode == ModeEnum::ROOM) {
        held.kind = HeldEnum::ROOM;
    } else if (room || traffic == QuietTrafficEnum::OTHER) {
        held.kind = HeldEnum::OTHER;
    } else {
        const bool blank = plain.trimmed().isEmpty();
        held.kind = blank                                 ? HeldEnum::BLANK
                    : traffic == QuietTrafficEnum::UNSURE ? HeldEnum::UNSURE
                                                          : HeldEnum::TEXT;
        if (m_sheetToken.isEmpty() && m_mode == ModeEnum::TEXT) {
            held.answer = m_reader.receiveLine(plain);
        }
        if (m_mode == ModeEnum::ROOM) {
            const auto refused = parseRefusedLine(plain);
            held.dark = refused && refused->action == QStringLiteral("look")
                        && refused->reason == QStringLiteral("dark");
            const QString said = plain.trimmed();
            held.noDisplay = sightlessLine(said)
                             || said == QStringLiteral("In your dreams, or what?");
        }
        if (!m_leadingBlank.has_value()) {
            m_leadingBlank = blank;
        }
    }
    if (!m_sheetToken.isEmpty()) {
        readMarkedLine(plain, held);
    }
    const HeldEnum kind = held.kind;
    m_held.push_back(std::move(held));

    if (kind != HeldEnum::OTHER && kind != HeldEnum::NOTHING) {
        return;
    }
    const bool nothingToJudge = std::none_of(m_held.begin(), m_held.end(), [kind](const Held &one) {
        return one.kind == HeldEnum::TEXT || one.kind == HeldEnum::UNSURE
               || one.kind == HeldEnum::ROOM
               || (kind == HeldEnum::NOTHING && one.kind == HeldEnum::BLANK);
    });
    if (nothingToJudge) {
        releaseHeld();
    }
}

void QuietCapture::holdExits(Release release)
{
    if (!m_open) {
        release(false);
        return;
    }
    Held held;
    held.kind = m_mode == ModeEnum::ROOM ? HeldEnum::ROOM : HeldEnum::NOTHING;
    held.release = std::move(release);
    m_held.push_back(std::move(held));
    if (m_mode != ModeEnum::ROOM && std::none_of(m_held.begin(), m_held.end(), [](const Held &one) {
            return one.kind == HeldEnum::TEXT || one.kind == HeldEnum::UNSURE
                   || one.kind == HeldEnum::BLANK;
        })) {
        releaseHeld();
    }
}

void QuietCapture::readMarkedLine(const QString &plain, Held &held)
{
    if (held.kind != HeldEnum::TEXT) {
        return;
    }
    const QString line = plain.trimmed();
    if (!m_sheetSeen && line.startsWith(m_sheetToken + QLatin1Char('['))) {
        m_sheetStart = m_held.size();
        m_sheetSeen = true;
    }
    if (!m_sheetStart.has_value()) {
        return;
    }
    if (m_held.size() - *m_sheetStart >= 32) {
        m_sheetStart.reset();
        return;
    }
    if (marked_info::foreign(m_sheetToken, m_sheetAnswer, line)) {
        held.kind = HeldEnum::OTHER;
        return;
    }
    if (marked_info::append(m_sheetToken, m_sheetAnswer, line)) {
        for (size_t i = *m_sheetStart; i < m_held.size(); ++i) {
            m_held[i].answer = m_held[i].kind == HeldEnum::TEXT;
        }
        held.answer = true;
        m_sheetStart.reset();
    } else if (m_sheetAnswer.isEmpty()) {
        m_sheetStart.reset();
    }
}

bool QuietCapture::hasAnswer() const
{
    return std::any_of(m_held.begin(), m_held.end(), [](const Held &held) { return held.answer; });
}

bool QuietCapture::inTurn() const
{
    return !m_leadingBlank.value_or(true)
           && std::any_of(m_held.begin(), m_held.end(), [](const Held &held) {
                  return held.kind == HeldEnum::TEXT;
              });
}

void QuietCapture::judge(const bool repeatedPager)
{
    if (m_mode == ModeEnum::SHOWN) {
        return;
    }
    if (m_mode == ModeEnum::ROOM) {
        // A display the player was moved into, or a second one, is not surely ours.
        if (m_moved || m_rooms > 1) {
            return;
        }
        const bool display = std::any_of(m_held.begin(), m_held.end(), [](const Held &held) {
            return held.kind == HeldEnum::ROOM;
        });
        for (Held &held : m_held) {
            held.answer = display ? held.kind == HeldEnum::ROOM : held.dark;
        }
        return;
    }
    judgeText(repeatedPager);
}

void QuietCapture::judgeText(const bool repeatedPager)
{
    if (m_reader.hasWords()) {
        return;
    }
    const bool unasked = m_leadingBlank.value_or(false) && (!m_replied || repeatedPager);
    if (unasked) {
        return;
    }
    for (Held &held : m_held) {
        held.answer = held.kind == HeldEnum::TEXT;
    }
}

void QuietCapture::judgeBlanks()
{
    std::optional<bool> before;
    for (size_t i = 0; i < m_held.size(); ++i) {
        Held &held = m_held[i];
        if (held.kind == HeldEnum::NOTHING) {
            continue;
        }
        if (held.kind != HeldEnum::BLANK) {
            before = held.answer;
            continue;
        }
        const auto next = std::find_if(m_held.begin() + static_cast<std::ptrdiff_t>(i),
                                       m_held.end(),
                                       [](const Held &one) {
                                           return one.kind != HeldEnum::BLANK
                                                  && one.kind != HeldEnum::NOTHING;
                                       });
        const bool after = next == m_held.end() ? before.value_or(m_replied) : next->answer;
        held.answer = before.value_or(after) && after;
    }
}

void QuietCapture::startBlock()
{
    m_leadingBlank.reset();
    m_sheetAnswer.clear();
    m_sheetStart.reset();
    m_sheetSeen = false;
    m_moved = false;
    m_rooms = 0;
}

void QuietCapture::releaseHeld()
{
    std::vector<Held> all;
    all.swap(m_held);
    for (const Held &held : all) {
        m_shown = m_shown
                  || (m_open && !held.answer && !held.ours && held.kind != HeldEnum::NOTHING);
    }
    for (const Held &held : all) {
        if (held.answer || !held.ours) {
            held.release(held.answer);
        }
    }
}

QuietCapture::Verdict QuietCapture::receivePager(const PagerLine &pager)
{
    Verdict verdict;
    if (!m_open) {
        return verdict;
    }
    judge(m_replied && m_pagerPercent == pager.percent);
    judgeBlanks();
    m_replied = m_replied || hasAnswer();
    verdict.hidden = m_replied;
    m_shown = m_shown || !m_replied;
    if (m_replied) {
        m_pagerPercent = pager.percent;
        m_reader.receivePager(pager);
    } else {
        m_reader = QuietAnswerReader{m_command};
    }
    startBlock();
    releaseHeld();
    return verdict;
}

QuietCapture::Verdict QuietCapture::receivePrompt()
{
    Verdict verdict;
    forgetRun();
    if (!m_open) {
        return verdict;
    }
    judge(false);
    judgeBlanks();
    m_replied = m_replied || hasAnswer();
    // A look that was told why it shows no room is answered, whatever came before in its block.
    const bool noDisplay = !m_moved && std::any_of(m_held.begin(), m_held.end(), [](const Held &one) {
                               return one.noDisplay;
                           });
    verdict.ended = m_replied || m_sheetSeen || noDisplay || (m_foreign && inTurn())
                    || m_mode == ModeEnum::SHOWN
                    || (m_mode == ModeEnum::ROOM && (m_rooms > 1 || (!m_moved && inTurn())));
    const bool replied = m_replied;
    bool shown = m_shown;
    for (const Held &held : m_held) {
        shown = shown || (!held.answer && !held.ours && held.kind != HeldEnum::NOTHING);
    }
    verdict.hidden = replied && !shown;
    std::vector<Held> all;
    all.swap(m_held);
    if (verdict.ended) {
        reset();
    } else {
        m_shown = false;
        m_reader = QuietAnswerReader{m_command};
        startBlock();
    }
    for (const Held &held : all) {
        if (held.answer || !held.ours) {
            held.release(held.answer);
        }
    }
    return verdict;
}
