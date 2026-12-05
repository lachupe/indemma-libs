#pragma once
// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 The MMapper Authors

#include "LineReader.h"
#include "support/macros.h"

#include <optional>

#include <QString>
#include <QStringList>

struct NODISCARD RemoteLine final
{
    QString label;
    QString text;
};

class NODISCARD WatchRoomLines final : public LineReader
{
private:
    QStringList m_labels;
    bool m_aware = false;

public:
    NODISCARD std::optional<RemoteLine> receiveLine(const QString &plain);
    void receiveCommand(const SentCommand &command) override;
    NODISCARD bool watching() const { return m_aware || !m_labels.isEmpty(); }
    NODISCARD ResetSet resetsOn() const override
    {
        return {ResetReason::DISCONNECTED, ResetReason::LEFT_GAME};
    }
    void reset() override
    {
        m_labels.clear();
        m_aware = false;
    }
};

struct LineFacts;

NODISCARD LineFacts remoteLineFacts(const RemoteLine &remote, const QString &text);
