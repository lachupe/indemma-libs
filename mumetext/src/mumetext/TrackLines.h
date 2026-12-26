#pragma once
// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 The MMapper Authors

#include "LineReader.h"
#include "support/macros.h"

#include <cstdint>
#include <optional>
#include <vector>

#include <QString>

enum class NODISCARD TrackKindEnum : uint8_t { ROOM, NONE, TRAIL, FOLLOW, END };

struct NODISCARD TrackEntry final
{
    QString who;
    bool enemy = false;
    int count = 1;
    QString quality;
    bool bloody = false;
    QString dir;
    bool from = false;
    QString age;
};

struct NODISCARD TrackEvent final
{
    TrackKindEnum kind = TrackKindEnum::NONE;
    std::vector<TrackEntry> tracks;
    QString who;
    bool enemy = false;
    QString quality;
    bool bloody = false;
    QString dir;
    bool from = false;
    QString age;
    bool pursued = false;
    QString why;
};

NODISCARD std::optional<TrackEntry> parseTrackBullet(const QString &line);
NODISCARD std::optional<TrackEvent> parseTrackTrail(const QString &line);
NODISCARD std::optional<TrackEvent> parseTrackFollow(const QString &line);
NODISCARD std::optional<TrackEvent> parseTrackEnd(const QString &line);

class NODISCARD TrackReader final : public LineReader
{
private:
    bool m_searching = false;
    bool m_readingList = false;
    std::vector<TrackEntry> m_tracks;
    QString m_pendingBullet;
    QString m_pendingTrail;

    void clearSearch();
    void flushPendingBullet();

public:
    NODISCARD ResetSet resetsOn() const override
    {
        return {ResetReason::DISCONNECTED,
                ResetReason::CONNECTED,
                ResetReason::LEFT_GAME,
                ResetReason::ENTERED_GAME,
                ResetReason::XML_LOST};
    }
    void reset() override;
    void receiveRoom();
    NODISCARD std::optional<TrackEvent> receiveLine(const QString &raw);
    NODISCARD std::optional<TrackEvent> receivePrompt();
};
