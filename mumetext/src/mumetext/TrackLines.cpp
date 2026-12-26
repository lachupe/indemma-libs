// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 The MMapper Authors

#include "TrackLines.h"

#include "LineText.h"

#include <utility>

#include <QRegularExpression>

namespace {

constexpr size_t MAX_TRACK_ENTRIES = 128;
constexpr qsizetype MAX_PENDING_BULLET_LEN = 512;

const QRegularExpression g_bulletLine{QStringLiteral(R"(^\s*-\s+(.*)$)")};
const QRegularExpression g_bulletStart{QStringLiteral(R"(^\s+-\s+)")};
const QRegularExpression g_bulletBody{QStringLiteral(
    R"(^(?:(a|an|one|two|three|four|five|six|seven|eight|nine|ten|\d+)\s+)?(?:(apparent|clear|plain|vague|faint)(?:, (bloody))?\s+)?(tracks?) of (.+?) (?:leading (north|east|south|west|up|down)|coming from (?:the (north|east|south|west)|(above|below))) done (less than \d+ hours?) ago$)")};
const QRegularExpression g_trail{QStringLiteral(
    R"(^You see some (?:(apparent|clear|plain|vague|faint)(?:, (bloody))?\s+)?tracks? of (.+?) (?:leading (north|east|south|west|up|down)|coming from (?:the (north|east|south|west)|(above|below))), done (less than \d+ hours?) ago\.$)")};
const QRegularExpression g_follow{
    QStringLiteral(R"(^You (follow|FOLLOW) the tracks (north|east|south|west|up|down)\.$)")};
const QRegularExpression g_foundVictim{
    QStringLiteral(R"(^Aha, you have found (.+?) hiding here!$)")};

bool isEnemyName(const QString &who)
{
    return who.size() >= 3 && who.startsWith(QLatin1Char('*')) && who.endsWith(QLatin1Char('*'));
}

std::optional<int> parseCount(const QString &token, const bool pluralTracks)
{
    if (token.isEmpty()) {
        if (pluralTracks) {
            return 0;
        }
        return std::nullopt;
    }
    if (token == QLatin1String("a") || token == QLatin1String("an")
        || token == QLatin1String("one")) {
        return 1;
    }
    if (token == QLatin1String("two")) {
        return 2;
    }
    if (token == QLatin1String("three")) {
        return 3;
    }
    if (token == QLatin1String("four")) {
        return 4;
    }
    if (token == QLatin1String("five")) {
        return 5;
    }
    if (token == QLatin1String("six")) {
        return 6;
    }
    if (token == QLatin1String("seven")) {
        return 7;
    }
    if (token == QLatin1String("eight")) {
        return 8;
    }
    if (token == QLatin1String("nine")) {
        return 9;
    }
    if (token == QLatin1String("ten")) {
        return 10;
    }
    bool ok = false;
    const int value = token.toInt(&ok);
    if (!ok || value < 0) {
        return std::nullopt;
    }
    return value;
}

void assignDirection(const QRegularExpressionMatch &m,
                     const int leadingGroup,
                     const int fromDirGroup,
                     const int fromVerticalGroup,
                     QString &dir,
                     bool &from)
{
    if (!m.captured(leadingGroup).isEmpty()) {
        dir = m.captured(leadingGroup);
        from = false;
    } else if (!m.captured(fromDirGroup).isEmpty()) {
        dir = m.captured(fromDirGroup);
        from = true;
    } else if (m.captured(fromVerticalGroup) == QLatin1String("above")) {
        dir = QStringLiteral("up");
        from = true;
    } else {
        dir = QStringLiteral("down");
        from = true;
    }
}

bool isStopSearchingLine(const QString &trimmed)
{
    return trimmed == QLatin1String("You stop searching.")
           || trimmed
                  == QLatin1String("You stop searching, you don't seem to find anything else.")
           || trimmed == QLatin1String("You stop searching, you don't recognise any tracks.");
}

}

std::optional<TrackEntry> parseTrackBullet(const QString &line)
{
    const auto outer = g_bulletLine.match(line.trimmed());
    if (!outer.hasMatch()) {
        return std::nullopt;
    }
    const auto m = g_bulletBody.match(outer.captured(1));
    if (!m.hasMatch()) {
        return std::nullopt;
    }
    const bool plural = m.captured(4) == QLatin1String("tracks");
    const auto count = parseCount(m.captured(1), plural);
    if (!count.has_value()) {
        return std::nullopt;
    }
    TrackEntry entry;
    entry.who = m.captured(5);
    entry.enemy = isEnemyName(entry.who);
    entry.count = *count;
    entry.quality = m.captured(2);
    entry.bloody = !m.captured(3).isEmpty();
    assignDirection(m, 6, 7, 8, entry.dir, entry.from);
    entry.age = m.captured(9);
    return entry;
}

std::optional<TrackEvent> parseTrackTrail(const QString &line)
{
    const auto m = g_trail.match(line.trimmed());
    if (!m.hasMatch()) {
        return std::nullopt;
    }
    TrackEvent event;
    event.kind = TrackKindEnum::TRAIL;
    event.quality = m.captured(1);
    event.bloody = !m.captured(2).isEmpty();
    event.who = m.captured(3);
    event.enemy = isEnemyName(event.who);
    assignDirection(m, 4, 5, 6, event.dir, event.from);
    event.age = m.captured(7);
    return event;
}

std::optional<TrackEvent> parseTrackFollow(const QString &line)
{
    const auto m = g_follow.match(line.trimmed());
    if (!m.hasMatch()) {
        return std::nullopt;
    }
    TrackEvent event;
    event.kind = TrackKindEnum::FOLLOW;
    event.pursued = m.captured(1) == QLatin1String("FOLLOW");
    event.dir = m.captured(2);
    return event;
}

std::optional<TrackEvent> parseTrackEnd(const QString &line)
{
    const QString trimmed = line.trimmed();
    TrackEvent event;
    event.kind = TrackKindEnum::END;
    if (trimmed == QLatin1String("Aha, you have found your victim!")) {
        event.why = QStringLiteral("found");
        return event;
    }
    if (const auto m = g_foundVictim.match(trimmed); m.hasMatch()) {
        event.why = QStringLiteral("found");
        event.who = m.captured(1);
        event.enemy = isEnemyName(event.who);
        return event;
    }
    if (trimmed == QLatin1String("Hmm... you have lost the track.")) {
        event.why = QStringLiteral("lost");
        return event;
    }
    if (trimmed == QLatin1String("You cannot track here and stop tracking your prey.")) {
        event.why = QStringLiteral("cannot");
        return event;
    }
    if (trimmed == QLatin1String("You stop tracking your victim.")
        || trimmed == QLatin1String("You stop tracking.")) {
        event.why = QStringLiteral("stopped");
        return event;
    }
    if (trimmed == QLatin1String("Which tracks?")) {
        event.why = QStringLiteral("no-trail");
        return event;
    }
    return std::nullopt;
}

void TrackReader::clearSearch()
{
    m_searching = false;
    m_readingList = false;
    m_tracks.clear();
    m_pendingBullet.clear();
}

void TrackReader::flushPendingBullet()
{
    if (m_pendingBullet.isEmpty()) {
        return;
    }
    if (auto entry = parseTrackBullet(m_pendingBullet)) {
        if (m_tracks.size() < MAX_TRACK_ENTRIES) {
            m_tracks.push_back(std::move(*entry));
        }
    }
    m_pendingBullet.clear();
}

void TrackReader::reset()
{
    clearSearch();
    m_pendingTrail.clear();
}

void TrackReader::receiveRoom()
{
    reset();
}

std::optional<TrackEvent> TrackReader::receiveLine(const QString &raw)
{
    const QString trimmed = line_text::trimmedWithoutTwiddlers(raw);
    if (!m_pendingTrail.isEmpty()) {
        const QString joined = m_pendingTrail + QLatin1Char(' ') + trimmed;
        m_pendingTrail.clear();
        if (auto trail = parseTrackTrail(joined)) {
            clearSearch();
            return trail;
        }
    }
    if (trimmed == QLatin1String("You carefully examine the ground around you, looking for tracks...")) {
        clearSearch();
        m_searching = true;
        return std::nullopt;
    }
    if (trimmed == QLatin1String("You fail to find tracks on the stone floor.")) {
        clearSearch();
        TrackEvent event;
        event.kind = TrackKindEnum::NONE;
        return event;
    }
    if (m_searching) {
        if (trimmed == QLatin1String("You see:")) {
            m_readingList = true;
            return std::nullopt;
        }
        if (isStopSearchingLine(trimmed)) {
            flushPendingBullet();
            TrackEvent event;
            if (!m_tracks.empty()) {
                event.kind = TrackKindEnum::ROOM;
                event.tracks = std::move(m_tracks);
            }
            clearSearch();
            return event;
        }
        if (g_bulletStart.match(raw).hasMatch()) {
            flushPendingBullet();
            if (auto entry = parseTrackBullet(raw)) {
                if (m_tracks.size() < MAX_TRACK_ENTRIES) {
                    m_tracks.push_back(std::move(*entry));
                }
            } else {
                m_pendingBullet = trimmed;
            }
            return std::nullopt;
        }
        if (!m_pendingBullet.isEmpty()) {
            if (raw.startsWith(QStringLiteral("  ")) && !trimmed.isEmpty()
                && !trimmed.startsWith(QLatin1Char('-'))
                && !trimmed.startsWith(QLatin1String("You "))) {
                const QString joined = m_pendingBullet + QLatin1Char(' ') + trimmed;
                if (auto entry = parseTrackBullet(joined)) {
                    if (m_tracks.size() < MAX_TRACK_ENTRIES) {
                        m_tracks.push_back(std::move(*entry));
                    }
                    m_pendingBullet.clear();
                } else if (joined.size() < MAX_PENDING_BULLET_LEN) {
                    m_pendingBullet = joined;
                } else {
                    m_pendingBullet.clear();
                }
                return std::nullopt;
            }
            flushPendingBullet();
        }
    }
    if (auto trail = parseTrackTrail(trimmed)) {
        clearSearch();
        return trail;
    }
    if (trimmed.startsWith(QLatin1String("You see some "))
        && trimmed.contains(QLatin1String(" track")) && !trimmed.endsWith(QLatin1Char('.'))) {
        m_pendingTrail = trimmed;
        return std::nullopt;
    }
    if (auto follow = parseTrackFollow(trimmed)) {
        clearSearch();
        return follow;
    }
    if (auto end = parseTrackEnd(trimmed)) {
        clearSearch();
        return end;
    }
    return std::nullopt;
}

std::optional<TrackEvent> TrackReader::receivePrompt()
{
    m_pendingTrail.clear();
    if (m_searching && !m_readingList && m_tracks.empty() && m_pendingBullet.isEmpty()) {
        return std::nullopt;
    }
    if (m_readingList || !m_tracks.empty() || !m_pendingBullet.isEmpty()) {
        flushPendingBullet();
        std::optional<TrackEvent> result;
        if (!m_tracks.empty()) {
            TrackEvent event;
            event.kind = TrackKindEnum::ROOM;
            event.tracks = std::move(m_tracks);
            result = std::move(event);
        }
        clearSearch();
        return result;
    }
    return std::nullopt;
}
