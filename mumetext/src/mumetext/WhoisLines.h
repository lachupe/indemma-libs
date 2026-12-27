#pragma once
// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 The MMapper Authors

#include "LineReader.h"
#include "PagedListing.h"
#include "support/macros.h"

#include <cstdint>
#include <optional>
#include <vector>

#include <QString>
#include <QStringList>

struct NODISCARD WhoisReset final
{
    QString what;
    QString when;
};

struct NODISCARD CharWhois final
{
    QString asked;
    QString name;
    QString fullName;
    QString title;
    QString sex;
    QString about;
    std::optional<int64_t> level;
    bool retired = false;
    QString seen;
    std::optional<int64_t> ageYears;
    std::optional<int64_t> ageMonths;
    std::optional<int64_t> ageDays;
    QString height;
    QString weight;
    QString fellowship;
    std::vector<WhoisReset> resets;
    QStringList text;
    bool complete = true;
};

NODISCARD QString whoisTarget(const QString &sentLine);

NODISCARD std::optional<CharWhois> parseWhois(const QStringList &lines);

enum class NODISCARD WhoisLineEnum : uint8_t { NONE, HEAD, REPLY };

class NODISCARD WhoisReader final : public LineReader
{
private:
    QString m_asked;
    QStringList m_lines;
    PagedListing m_paging;
    bool m_overflowed = false;
    bool m_headRead = false;

public:
    NODISCARD ResetSet resetsOn() const override
    {
        return {ResetReason::DISCONNECTED,
                ResetReason::CONNECTED,
                ResetReason::LEFT_GAME,
                ResetReason::ENTERED_GAME,
                ResetReason::ECHO_OFF};
    }
    void reset() override;
    NODISCARD WhoisLineEnum receiveLine(const QString &plain, bool aside);
    void giveUpHead();
    NODISCARD bool atFirstLine() const { return m_lines.size() == 1; }
    NODISCARD bool headRead() const { return m_headRead; }
    NODISCARD bool waiting() const { return m_headRead && m_paging.waiting(); }
    void receivePager(int percent);
    NODISCARD std::optional<CharWhois> receivePrompt();

private:
    NODISCARD bool begins(const QString &plain);
    NODISCARD WhoisLineEnum judgeHead();
};
