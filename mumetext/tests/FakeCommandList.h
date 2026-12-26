#pragma once
// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 The MMapper Authors

#include "mumetext/LineReader.h"

#include <algorithm>
#include <deque>
#include <optional>
#include <utility>

#include <QString>

class NODISCARD FakeCommandList final
{
private:
    std::deque<SentCommand> m_commands;
    int m_nextId = 1;
    bool m_unasked = false;

public:
    SentCommand add(const QString &line, const EpochMs now = 0)
    {
        SentCommand cmd{line, now};
        cmd.id = QStringLiteral("f-%1").arg(m_nextId++);
        m_commands.push_back(cmd);
        return cmd;
    }

    SentCommand add(const char *const line, const EpochMs now = 0)
    {
        return add(QString::fromUtf8(line), now);
    }

    SentCommand add(const SentCommand &sent)
    {
        SentCommand cmd = sent;
        if (cmd.id.isEmpty()) {
            cmd.id = QStringLiteral("f-%1").arg(m_nextId++);
        }
        m_commands.push_back(cmd);
        return cmd;
    }

    void pop()
    {
        if (!m_commands.empty()) {
            m_commands.pop_front();
        }
    }

    void remove(const QString &id)
    {
        std::erase_if(m_commands, [&id](const SentCommand &cmd) { return cmd.id == id; });
    }

    void clear() { m_commands.clear(); }

    void setUnasked(const bool unasked) { m_unasked = unasked; }

    NODISCARD bool empty() const { return m_commands.empty(); }

    NODISCARD CommandQueryFn query()
    {
        return [this](const CommandMatchFn &accepts,
                      const CommandMatchEnum match) -> std::optional<SentCommand> {
            if (match == CommandMatchEnum::IN_TURN || match == CommandMatchEnum::ANSWERED) {
                if (m_unasked || m_commands.empty()) {
                    return std::nullopt;
                }
                const SentCommand &front = m_commands.front();
                return (!accepts || accepts(front)) ? std::optional<SentCommand>{front}
                                                    : std::nullopt;
            }
            for (const SentCommand &cmd : m_commands) {
                if (!accepts || accepts(cmd)) {
                    return cmd;
                }
            }
            return std::nullopt;
        };
    }

    NODISCARD CommandOpenFn pending()
    {
        return [this](const QString &id) {
            return std::any_of(m_commands.begin(), m_commands.end(), [&id](const SentCommand &cmd) {
                return cmd.id == id;
            });
        };
    }

    void attach(LineReader &reader)
    {
        reader.setCommandQuery(query());
        reader.setCommandPending(pending());
    }

    void attach(LineReaders &readers)
    {
        readers.setCommandQuery(query());
        readers.setCommandPending(pending());
    }
};
