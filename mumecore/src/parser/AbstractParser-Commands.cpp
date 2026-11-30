// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2019 The MMapper Authors
// Author: Nils Schimmelmann <nschimme@gmail.com> (Jahara)

#include "../global/CaseUtils.h"
#include "../global/Consts.h"
#include "../global/LineUtils.h"
#include "../global/StringView.h"
#include "../global/TextUtils.h"
#include "../global/View.h"
#include "../map/CommandId.h"
#include "Abbrev.h"
#include "abstractparser.h"

#include <algorithm>
#include <functional>
#include <ostream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>

NODISCARD static bool isCommand(const std::string &str, Abbrev abbrev)
{
    if (!abbrev) {
        return false;
    }

    auto view = StringView{str}.trim();
    if (view.isEmpty()) {
        return false;
    }

    const auto word = view.takeFirstWord();
    return abbrev.matches(word);
}

NODISCARD static bool isCommand(const std::string &str, const CommandEnum cmd)
{
    switch (cmd) {
    case CommandEnum::NORTH:
    case CommandEnum::SOUTH:
    case CommandEnum::EAST:
    case CommandEnum::WEST:
    case CommandEnum::UP:
    case CommandEnum::DOWN:
    case CommandEnum::FLEE:
        // REVISIT: Add support for 'charge' and 'escape' commands
        return isCommand(str, Abbrev{getLowercase(cmd), 1});

    case CommandEnum::SCOUT:
        return isCommand(str, Abbrev{getLowercase(cmd), 2});

    case CommandEnum::LOOK:
        return isCommand(str, Abbrev{getLowercase(cmd), 1}) || isCommand(str, Abbrev{"examine", 3});

    case CommandEnum::UNKNOWN:
    case CommandEnum::NONE:
        return false;
    }

    return false;
}

bool AbstractParser::parseSimpleCommand(const QString &qstr)
{
    // Every line goes to MUME; the movement commands and a bare look are also counted, so
    // that the parser can tell which move a refusal or a room display answers.
    const std::string str = mmqt::toStdStringUtf8(qstr);
    for (const CommandEnum cmd : ALL_COMMANDS) {
        if (cmd == CommandEnum::NONE || cmd == CommandEnum::UNKNOWN || !isCommand(str, cmd)) {
            continue;
        }

        switch (cmd) {
        case CommandEnum::NORTH:
        case CommandEnum::SOUTH:
        case CommandEnum::EAST:
        case CommandEnum::WEST:
        case CommandEnum::UP:
        case CommandEnum::DOWN:
            doMove(cmd);
            break;

        case CommandEnum::LOOK:
            // if 'look' has arguments then it isn't valid for prespam
            if (StringView{str}.trim().countWords() == 1) {
                doMove(cmd);
            }
            break;

        case CommandEnum::FLEE:
        case CommandEnum::SCOUT:
        case CommandEnum::UNKNOWN:
        case CommandEnum::NONE:
            break;
        }
        break;
    }
    return true;
}
