// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 The MMapper Authors

#include "KeeperTell.h"

#include "LineText.h"

#include <algorithm>

#include <QRegularExpression>

namespace {

const QRegularExpression g_teller{QStringLiteral(R"(^([^'"]+?) tells you ')")};

NODISCARD bool namesPlayer(const XmlElement &element)
{
    return std::any_of(element.children.begin(),
                       element.children.end(),
                       [](const XmlElement &child) {
                           return child.tag == XmlTagEnum::PLAYER || child.tag == XmlTagEnum::ENEMY
                                  || namesPlayer(child);
                       });
}

NODISCARD bool saidByKeeper(const XmlElement &element, const RoomContentsTracker &room)
{
    if (element.tag != XmlTagEnum::TELL || namesPlayer(element)) {
        return false;
    }
    const QRegularExpressionMatch teller = g_teller.match(line_text::cleaned(element.text));
    return teller.hasMatch() && room.isNpcHere(teller.captured(1));
}

} // namespace

bool isKeeperTell(const QString &line,
                  const std::vector<XmlElement> &closed,
                  const std::vector<XmlElement> &open,
                  const RoomContentsTracker &room)
{
    const QString said = line_text::plainOf(line).trimmed();
    if (said.isEmpty()) {
        return false;
    }
    if (!open.empty() && line_text::plainOf(open.front().text).trimmed().endsWith(said)) {
        return saidByKeeper(open.front(), room);
    }
    bool keeper = false;
    for (const XmlElement &element : closed) {
        if (!line_text::plainOf(element.text).trimmed().endsWith(said)) {
            continue;
        }
        if (!saidByKeeper(element, room)) {
            return false;
        }
        keeper = true;
    }
    return keeper;
}
