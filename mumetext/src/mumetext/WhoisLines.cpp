// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 The MMapper Authors

#include "WhoisLines.h"

#include "CharLines.h"
#include "LineText.h"

#include <algorithm>
#include <utility>

#include <QRegularExpression>

namespace {

constexpr qsizetype MAX_REPLY_LINES = 400;
constexpr qsizetype MAX_WRAPPED_LINES = 4;

NODISCARD QRegularExpression unicode(const QString &pattern)
{
    return QRegularExpression{pattern, QRegularExpression::UseUnicodePropertiesOption};
}

const QRegularExpression g_command{QStringLiteral(R"(^\s*whois?\s+(\S+))"),
                                   QRegularExpression::CaseInsensitiveOption};
const QRegularExpression g_firstWord = unicode(QStringLiteral(R"(^[\p{L}'-]+)"));
const QRegularExpression g_isA{QStringLiteral(R"(\bis an?\b)")};
const QRegularExpression g_sentenceEnd{QStringLiteral(R"([.!?]['")]?$)")};
const QRegularExpression g_levelHead = unicode(QStringLiteral(
    R"(^([\p{L}'-]+)(.*) is an? level (\S+(?: \p{Ll}\S*)*) (\p{Lu}.*?)( \[Retired\])?\.$)"));
const QRegularExpression g_plainHead = unicode(QStringLiteral(
    R"(^([\p{L}'-]+)(.*) is an? (?:(male|female|neuter) )?(\p{Lu}[\p{L}'-]*(?: \p{Lu}[\p{L}'-]*){0,3}(?: \(\p{Lu}[^()]*\))?)( \[Retired\])?\.$)"));
const QRegularExpression g_titleStart{QStringLiteral(R"(^[\s,]+)")};
const QRegularExpression g_seen{
    QStringLiteral(R"(^(?:Is (?:maybe |not )?playing\b|Is disconnected\b|Last login ))")};

const QRegularExpression g_sheetSeen{QStringLiteral(R"(^\S+ last logged in .+\.$)")};
const QRegularExpression g_sheetAge{QStringLiteral(R"(^\S+ is (.+) old\.$)")};
const QRegularExpression g_agePart{QStringLiteral(R"(^(.+) (year|month|day)s?$)")};
const QRegularExpression g_ageSeparator{QStringLiteral(R"(,? and |, )")};
const QRegularExpression g_sheetRank{
    QStringLiteral(R"(^This ranks (?:him|her|it) as (.+) \(level (.+)\)\.$)")};
const QRegularExpression g_sheetBuild{
    QStringLiteral(R"(^\S+ is (\S+ (?:feet|foot)\b.*?)(?: tall)?,? and weighs (.+)\.$)")};
const QRegularExpression g_sheetFellowship{QStringLiteral(R"(\bfellowship\b.*[.!]$)")};
const QRegularExpression g_sheetReset{
    QStringLiteral(R"(^\S+ (?:can|will be able to) get an? (.+? (?:reroll|reset))\s*(.*)\.$)")};

NODISCARD QString folded(const QString &word)
{
    QString out;
    for (const QChar c : word.normalized(QString::NormalizationForm_D)) {
        if (c.category() != QChar::Mark_NonSpacing) {
            out.append(c.toLower());
        }
    }
    return out;
}

NODISCARD bool startsWithName(const QString &line, const QString &asked)
{
    const auto word = g_firstWord.match(line);
    return word.hasMatch() && folded(word.captured()) == folded(asked);
}

NODISCARD std::optional<int64_t> numberOf(const QString &words)
{
    if (const auto digits = line_text::toNumber(words)) {
        return digits;
    }
    QString spelled = words.toLower();
    spelled.replace(QStringLiteral("eleventy"), QStringLiteral("one hundred ten"));
    return parseNumberWords(spelled);
}

NODISCARD QString joined(const QStringList &lines, const qsizetype from, const qsizetype count)
{
    return QStringList{lines.mid(from, count)}.join(QLatin1Char(' ')).simplified();
}

NODISCARD QString titleOf(QString rest)
{
    rest.remove(g_titleStart);
    return rest.trimmed();
}

NODISCARD bool readHead(CharWhois &whois, const QString &text)
{
    if (const auto m = g_levelHead.match(text); m.hasMatch()) {
        whois.name = m.captured(1);
        whois.fullName = (m.captured(1) + m.captured(2)).trimmed();
        whois.title = titleOf(m.captured(2));
        whois.level = numberOf(m.captured(3));
        whois.about = whois.level.has_value()
                          ? m.captured(4)
                          : QStringLiteral("level %1 %2").arg(m.captured(3), m.captured(4));
        whois.retired = m.capturedLength(5) > 0;
        return true;
    }
    if (const auto m = g_plainHead.match(text); m.hasMatch()) {
        whois.name = m.captured(1);
        whois.fullName = (m.captured(1) + m.captured(2)).trimmed();
        whois.title = titleOf(m.captured(2));
        whois.sex = m.captured(3);
        whois.about = m.captured(4);
        whois.retired = m.capturedLength(5) > 0;
        return true;
    }
    return false;
}

NODISCARD qsizetype readHeadOf(CharWhois &whois, const QStringList &lines)
{
    for (qsizetype count = 1; count <= MAX_WRAPPED_LINES && count <= lines.size(); ++count) {
        if (lines.at(count - 1).trimmed().isEmpty()) {
            return 0;
        }
        if (readHead(whois, joined(lines, 0, count))) {
            return count;
        }
    }
    return 0;
}

NODISCARD bool readAge(CharWhois &whois, const QString &words)
{
    CharWhois read;
    for (const QString &piece : words.split(g_ageSeparator, Qt::SkipEmptyParts)) {
        const auto part = g_agePart.match(piece);
        const std::optional<int64_t> number = part.hasMatch() ? numberOf(part.captured(1))
                                                              : std::nullopt;
        if (!number.has_value()) {
            return false;
        }
        const QString unit = part.captured(2);
        (unit == QStringLiteral("year")    ? read.ageYears
         : unit == QStringLiteral("month") ? read.ageMonths
                                           : read.ageDays) = number;
    }
    whois.ageYears = read.ageYears;
    whois.ageMonths = read.ageMonths;
    whois.ageDays = read.ageDays;
    return true;
}

NODISCARD bool readSheetSentence(CharWhois &whois, const QString &text)
{
    if (whois.seen.isEmpty() && g_sheetSeen.match(text).hasMatch()) {
        whois.seen = text;
        return true;
    }
    if (const auto m = g_sheetAge.match(text); m.hasMatch() && !whois.ageYears.has_value()) {
        return readAge(whois, m.captured(1));
    }
    if (const auto m = g_sheetRank.match(text); m.hasMatch() && !whois.level.has_value()) {
        const std::optional<int64_t> level = numberOf(m.captured(2));
        if (!level.has_value() || !startsWithName(m.captured(1), whois.name)) {
            return false;
        }
        whois.level = level;
        whois.fullName = m.captured(1);
        whois.title = titleOf(m.captured(1).mid(whois.name.size()));
        return true;
    }
    if (const auto m = g_sheetBuild.match(text); m.hasMatch() && whois.height.isEmpty()) {
        whois.height = m.captured(1);
        whois.weight = m.captured(2);
        return true;
    }
    if (const auto m = g_sheetReset.match(text); m.hasMatch()) {
        whois.resets.push_back(WhoisReset{m.captured(1), m.captured(2)});
        return true;
    }
    if (whois.fellowship.isEmpty() && g_sheetFellowship.match(text).hasMatch()) {
        whois.fellowship = text;
        return true;
    }
    return false;
}

NODISCARD qsizetype readSheetAt(CharWhois &whois, const QStringList &lines, const qsizetype at)
{
    for (qsizetype count = 1; count <= MAX_WRAPPED_LINES && at + count <= lines.size(); ++count) {
        const QString last = lines.at(at + count - 1).trimmed();
        if (last.isEmpty()) {
            return 0;
        }
        if (readSheetSentence(whois, joined(lines, at, count))) {
            return count;
        }
        if (g_sentenceEnd.match(last).hasMatch()) {
            return 0;
        }
    }
    return 0;
}

} // namespace

QString whoisTarget(const QString &sentLine)
{
    const auto m = g_command.match(sentLine);
    return m.hasMatch() ? m.captured(1) : QString{};
}

std::optional<CharWhois> parseWhois(const QStringList &lines)
{
    CharWhois whois;
    qsizetype at = readHeadOf(whois, lines);
    if (at == 0) {
        return std::nullopt;
    }
    if (at < lines.size() && g_seen.match(lines.at(at)).hasMatch()) {
        whois.seen = lines.at(at++).trimmed();
    }
    const bool sheet = !whois.sex.isEmpty();
    while (at < lines.size()) {
        if (const qsizetype read = sheet ? readSheetAt(whois, lines, at) : 0; read > 0) {
            at += read;
            continue;
        }
        QString line = lines.at(at++);
        while (!line.isEmpty() && line.back().isSpace()) {
            line.chop(1);
        }
        if (!line.isEmpty() || !whois.text.isEmpty()) {
            whois.text.append(line);
        }
    }
    while (!whois.text.isEmpty() && whois.text.constLast().isEmpty()) {
        whois.text.removeLast();
    }
    return whois;
}

void WhoisReader::reset()
{
    m_asked.clear();
    m_lines.clear();
    m_paging = PagedListing{};
    m_overflowed = false;
    m_headRead = false;
}

bool WhoisReader::begins(const QString &plain)
{
    if (!g_isA.match(plain).hasMatch() && g_sentenceEnd.match(plain).hasMatch()) {
        return false;
    }
    const auto command = queryCommand(
        [&plain](const SentCommand &sent) {
            const QString asked = whoisTarget(sent.line);
            return !asked.isEmpty() && startsWithName(plain, asked);
        },
        CommandMatchEnum::BY_WORDS);
    if (!command.has_value()) {
        return false;
    }
    reset();
    m_asked = whoisTarget(command->line);
    return true;
}

WhoisLineEnum WhoisReader::judgeHead()
{
    CharWhois head;
    m_headRead = readHeadOf(head, m_lines) > 0;
    if (m_headRead) {
        return WhoisLineEnum::REPLY;
    }
    const QString last = m_lines.constLast().trimmed();
    if (last.isEmpty() || m_lines.size() >= MAX_WRAPPED_LINES
        || g_sentenceEnd.match(last).hasMatch()) {
        reset();
        return WhoisLineEnum::NONE;
    }
    return WhoisLineEnum::HEAD;
}

void WhoisReader::giveUpHead()
{
    if (!m_headRead) {
        reset();
    }
}

WhoisLineEnum WhoisReader::receiveLine(const QString &plain, const bool aside)
{
    if (m_headRead) {
        if (aside) {
            return WhoisLineEnum::NONE;
        }
        if (m_paging.waiting() && plain.trimmed() == m_lines.constFirst()) {
            m_lines = QStringList{m_lines.constFirst()};
            m_paging = PagedListing{};
            m_overflowed = false;
        } else if (m_lines.size() < MAX_REPLY_LINES) {
            m_lines.append(plain);
        } else {
            m_overflowed = true;
        }
        m_paging.receiveRow();
        return WhoisLineEnum::REPLY;
    }
    if (aside) {
        reset();
        return WhoisLineEnum::NONE;
    }
    if (startsWithName(plain, m_asked)) {
        reset();
    }
    if (!m_lines.isEmpty()) {
        m_lines.append(plain);
        if (const WhoisLineEnum judged = judgeHead(); judged != WhoisLineEnum::NONE) {
            return judged;
        }
    }
    const QString head = line_text::trimmedWithoutTwiddlers(plain);
    if (head.isEmpty() || !begins(head)) {
        return WhoisLineEnum::NONE;
    }
    m_lines.append(head);
    m_paging.receiveRow();
    return judgeHead();
}

void WhoisReader::receivePager(const int percent)
{
    if (!m_lines.isEmpty()) {
        m_paging.receivePager(percent);
    }
}

std::optional<CharWhois> WhoisReader::receivePrompt()
{
    if (!m_headRead) {
        reset();
        return std::nullopt;
    }
    std::optional<CharWhois> whois = parseWhois(m_lines);
    if (whois.has_value()) {
        whois->asked = m_asked;
        whois->complete = m_paging.complete() && !m_overflowed;
    }
    reset();
    return whois;
}
