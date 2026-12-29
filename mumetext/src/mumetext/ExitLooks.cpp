// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 The MMapper Authors

#include "ExitLooks.h"

#include "RoomDoors.h"

#include <QRegularExpression>

// The answers are MUME's own, from the powwow logs under <powwow>/logs/archives (2005
// and 2006): 251 looks at a side. "You see nothing special there..." 82 times; a door's state
// alone, "The giant, thick wooden is open." (log-2005.09.03-02.28.34.txt:11403-11406) or "A broken
// gate." (log-2005.09.05-19.23.16.txt:29369); a description, with a door's line after it when
// there is one ("A really ugly wall of thorns. ..." then "The thorns is open.",
// log-2005.09.05-19.23.16.txt:108228-108230); and a say inside an answer
// (log-2005.09.03-02.28.34.txt:11384-11388).

namespace {

const QRegularExpression g_doorState{QStringLiteral(R"(^The (.+) (?:is|are) (open|closed)\.$)")};
const QRegularExpression g_broken{QStringLiteral(R"(^A broken (.+)\.$)")};

NODISCARD QString wordOf(const QString &letter)
{
    if (letter == QStringLiteral("n")) {
        return QStringLiteral("north");
    } else if (letter == QStringLiteral("e")) {
        return QStringLiteral("east");
    } else if (letter == QStringLiteral("s")) {
        return QStringLiteral("south");
    } else if (letter == QStringLiteral("w")) {
        return QStringLiteral("west");
    } else if (letter == QStringLiteral("u")) {
        return QStringLiteral("up");
    } else if (letter == QStringLiteral("d")) {
        return QStringLiteral("down");
    }
    return QString{};
}

NODISCARD bool startsWithAny(const QString &line, std::initializer_list<const char *> starts)
{
    for (const char *start : starts) {
        if (line.startsWith(QLatin1String(start))) {
            return true;
        }
    }
    return false;
}

void addReason(QStringList &reasons, const char *reason)
{
    const QString text = QString::fromLatin1(reason);
    if (!reasons.contains(text)) {
        reasons.append(text);
    }
}

} // namespace

bool sightlessLine(const QString &line)
{
    return startsWithAny(line,
                         {"It is pitch black",
                          "It's too dark",
                          "It is too dark",
                          "You can't see",
                          "You cannot see",
                          "You are blind"});
}

std::string_view to_string_view(const ExitLookKindEnum kind)
{
    switch (kind) {
    case ExitLookKindEnum::DESCRIPTION:
        return "description";
    case ExitLookKindEnum::NOTHING:
        return "nothing";
    case ExitLookKindEnum::DOOR:
        return "door";
    case ExitLookKindEnum::DARK:
        return "dark";
    case ExitLookKindEnum::NO_EXIT:
        return "no-exit";
    case ExitLookKindEnum::EMPTY:
        return "empty";
    case ExitLookKindEnum::OTHER:
        return "other";
    }
    return "other";
}

QString lookedDirection(const QString &input)
{
    const auto aim = parseDoorAim(input);
    if (!aim.has_value() || aim->verb != QStringLiteral("look")) {
        return QString{};
    }
    return wordOf(aim->dir);
}

void ExitLookTracker::pruneMeta()
{
    if (!hasCommandPending()) {
        return;
    }
    std::erase_if(m_meta, [this](const auto &entry) {
        return commandPending(entry.first) != CommandPendingEnum::PENDING;
    });
}

void ExitLookTracker::receiveRoom(const std::optional<int64_t> room)
{
    if (room != m_room) {
        for (auto &[id, state] : m_meta) {
            if (state.room != room) {
                addReason(state.reasons, "moved");
            }
        }
    }
    m_room = room;
}

void ExitLookTracker::receiveCommand(const SentCommand &sent)
{
    pruneMeta();
    if (sent.id.isEmpty() || lookedDirection(sent.line).isEmpty()) {
        return;
    }
    if (!m_meta.contains(sent.id) && m_meta.size() >= MAX_PENDING) {
        return;
    }
    m_meta[sent.id].room = m_room;
}

void ExitLookTracker::receiveLine(const QString &line, const LineKindEnum kind)
{
    const QString text = line.trimmed();
    if (text.isEmpty()) {
        return;
    }
    m_window.emplace_back(text, kind);
}

std::vector<ExitLook> ExitLookTracker::receivePrompt()
{
    std::vector<ExitLook> done;
    auto window = std::move(m_window);
    m_window.clear();
    pruneMeta();
    const auto cmd = queryCommand({}, CommandMatchEnum::IN_TURN);
    if (!cmd.has_value()) {
        return done;
    }
    const QString command = cmd->line.trimmed();
    const QString dir = lookedDirection(command);
    if (dir.isEmpty()) {
        return done;
    }
    LookState state;
    if (const auto it = m_meta.find(cmd->id); it != m_meta.end()) {
        state = std::move(it->second);
    } else {
        state.room = m_room;
    }
    const bool anyText = std::any_of(window.begin(), window.end(), [](const auto &entry) {
        return entry.second == LineKindEnum::TEXT;
    });
    QStringList kept;
    for (const auto &[text, kind] : window) {
        state.raw.append(text);
        switch (kind) {
        case LineKindEnum::TEXT:
            kept.append(text);
            break;
        case LineKindEnum::ASYNC:
            state.dropped.append(text);
            break;
        case LineKindEnum::COMBAT:
            state.dropped.append(text);
            addReason(state.reasons, "fight");
            break;
        case LineKindEnum::ROOM:
            state.dropped.append(text);
            addReason(state.reasons, "room-display");
            break;
        }
    }
    if (!window.empty() && !anyText) {
        addReason(state.reasons, "extra-prompt");
        if (!cmd->id.isEmpty() && (m_meta.contains(cmd->id) || m_meta.size() < MAX_PENDING)) {
            m_meta[cmd->id] = std::move(state);
        }
        return done;
    }
    m_meta.erase(cmd->id);
    done.push_back(finish(command, dir, state, kept));
    return done;
}

bool ExitLookTracker::waiting() const
{
    return !m_meta.empty();
}

void ExitLookTracker::reset()
{
    m_meta.clear();
    m_window.clear();
    m_room.reset();
}

ExitLook ExitLookTracker::finish(const QString &command,
                                 const QString &dir,
                                 const LookState &state,
                                 const QStringList &kept)
{
    ExitLook look;
    look.room = state.room;
    look.dir = dir;
    look.command = command;
    look.lines = kept;
    look.text = kept.join(QLatin1Char('\n'));
    look.dropped = state.dropped;
    look.raw = state.raw;
    look.reasons = state.reasons;

    const QStringList &lines = kept;
    // The door's line, wherever it stands in the answer: "The gate is closed." or "A broken gate."
    for (const QString &line : lines) {
        if (const auto m = g_doorState.match(line); m.hasMatch()) {
            look.door = m.captured(1).toLower();
            look.doorState = m.captured(2);
        } else if (const auto b = g_broken.match(line); b.hasMatch() && lines.size() == 1) {
            look.door = b.captured(1).toLower();
            look.doorState = QStringLiteral("broken");
        }
    }
    if (lines.isEmpty()) {
        look.kind = ExitLookKindEnum::EMPTY;
        addReason(look.reasons, "empty");
    } else if (lines.front().startsWith(QStringLiteral("You see nothing special"))) {
        look.kind = ExitLookKindEnum::NOTHING;
    } else if (sightlessLine(lines.front())) {
        look.kind = ExitLookKindEnum::DARK;
    } else if (startsWithAny(lines.front(), {"Alas, you cannot go that way"})) {
        look.kind = ExitLookKindEnum::NO_EXIT;
    } else if (startsWithAny(lines.front(),
                             {"Arglebargle", "Huh?!", "Sorry, but you cannot do that"})) {
        look.kind = ExitLookKindEnum::OTHER;
        addReason(look.reasons, "other");
    } else if (lines.size() == 1 && !look.door.isEmpty()) {
        look.kind = ExitLookKindEnum::DOOR;
    } else {
        look.kind = ExitLookKindEnum::DESCRIPTION;
    }
    look.uncertain = !look.reasons.isEmpty();
    return look;
}
