// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 The MMapper Authors

#include "WatchRoom.h"

#include "CombatLines.h"
#include "LineTags.h"
#include "LineText.h"

#include <QRegularExpression>

namespace {
const QRegularExpression g_remote{QStringLiteral(R"(^\[(?<l>[^\[\]\s]+)\] (?<t>.+)$)")};
const QRegularExpression g_aware{QStringLiteral(R"(^You feel aware of this (?:place|room)\.$)")};
const QRegularExpression g_ended{QStringLiteral(R"(^Your awareness decreases\.$)")};
} // namespace

std::optional<RemoteLine> WatchRoomLines::receiveLine(const QString &plain)
{
    const QString line = line_text::trimmedWithoutTwiddlers(plain);
    if (g_aware.match(line).hasMatch()) {
        m_aware = true;
        return std::nullopt;
    }
    if (!watching()) {
        return std::nullopt;
    }
    const QRegularExpressionMatch m = g_remote.match(line);
    if (!m.hasMatch()) {
        return std::nullopt;
    }
    const QString label = m.captured(u"l");
    const bool known = m_labels.contains(label, Qt::CaseInsensitive);
    if (!known && !m_aware) {
        return std::nullopt;
    }
    const QString text = m.captured(u"t");
    if (g_ended.match(text).hasMatch()) {
        m_labels.removeIf([&label](const QString &watched) {
            return watched.compare(label, Qt::CaseInsensitive) == 0;
        });
        m_aware = false;
        return std::nullopt;
    }
    return RemoteLine{label, text};
}

void WatchRoomLines::receiveCommand(const SentCommand &command)
{
    if (spellOfCastCommand(command.verb, command.args) != QStringLiteral("watch room")) {
        return;
    }
    const qsizetype close = command.args.indexOf(QLatin1Char('\''),
                                                 command.args.indexOf(QLatin1Char('\'')) + 1);
    if (close < 0) {
        return;
    }
    const QStringList words = command.args.mid(close + 1).split(QLatin1Char(' '),
                                                                Qt::SkipEmptyParts);
    if (words.isEmpty()) {
        return;
    }
    const QString label = words.size() > 1 ? words.at(1) : words.at(0);
    if (!m_labels.contains(label, Qt::CaseInsensitive)) {
        m_labels.append(label);
    }
}

LineFacts remoteLineFacts(const RemoteLine &remote, const QString &text)
{
    LineFacts facts;
    facts.text = text;
    facts.plain = remote.text;
    facts.tags.insert(LineTagEnum::WATCH);
    facts.watch = remote.label;
    return facts;
}
