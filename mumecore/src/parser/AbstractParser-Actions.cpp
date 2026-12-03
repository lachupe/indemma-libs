// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2019 The MMapper Authors
// Author: Nils Schimmelmann <nschimme@gmail.com> (Jahara)

#include "../global/Consts.h"
#include "Action.h"
#include "abstractparser.h"
#include "mumeproto/mumeclock.h"

#include <cassert>
#include <memory>

// candidate for moving to utils?
template<typename Queue>
static void maybePop(Queue &queue)
{
    if (!queue.empty()) {
        queue.pop_front();
    }
}

void MumeXmlParserBase::initActionMap()
{
    auto &map = m_actionMap;
    map.clear();

    auto addStartsWith = [&map](const std::string &match, const ActionCallback &callback) {
        assert(!match.empty());
        const char hint = match[0];
        map.emplace(hint, std::make_unique<StartsWithAction>(match, callback));
    };

    auto addEndsWith = [&map](const std::string &match, const ActionCallback &callback) {
        assert(!match.empty());
        const char hint = 0;
        map.emplace(hint, std::make_unique<EndsWithAction>(match, callback));
    };

    auto addPrefixSuffix = [&map](const std::string &prefix,
                                  std::vector<std::string> suffixes,
                                  const ActionCallback &callback) {
        assert(!prefix.empty());
        const char hint = prefix[0];
        map.emplace(hint,
                    std::make_unique<PrefixSuffixAction>(prefix, std::move(suffixes), callback));
    };

    /// Positions
    auto dead = [this](StringView /*view*/) {
        // REVISIT: send an event that the player died,
        // instead of trying to dig into details that are likely to get out of date?
        m_commonData.queue.clear();
    };
    addStartsWith("You are dead!", dead);

    /// The movement commands MUME has not answered yet
    // CombatLines (parseCombatLine) reads each of these as well and publishes it as an
    // MMapper.Combat.Event "refused" with the reason; a line added here belongs there too.
    auto failedMovement = [this](StringView /*view*/) { maybePop(getQueue()); };
    addStartsWith("You failed to climb", failedMovement);
    addStartsWith("You need to swim to go there.", failedMovement);
    addStartsWith("You cannot ride there.", failedMovement);
    addStartsWith("You are too exhausted.", failedMovement);
    addStartsWith("You are too exhausted to ride.", failedMovement);
    addStartsWith("Your mount refuses to follow your orders!", failedMovement);
    addStartsWith("You failed swimming there.", failedMovement);
    addStartsWith("You can't go into deep water!", failedMovement);
    addStartsWith("You cannot ride into deep water!", failedMovement);
    addStartsWith("You unsuccessfully try to break through the ice.", failedMovement);
    addStartsWith("Your boat cannot enter this place.", failedMovement);
    addStartsWith("Alas, you cannot go that way...", failedMovement);
    addStartsWith("No way! You are fighting for your life!", failedMovement);
    addStartsWith("Nah... You feel too relaxed to do that.", failedMovement);
    addStartsWith("Maybe you should get on your feet first?", failedMovement);
    addStartsWith("In your dreams, or what?", failedMovement);
    addStartsWith("If you still want to try, you must", failedMovement); // climb there.
    // The door
    addEndsWith("seem to be closed.", failedMovement);
    addEndsWith("seems to be closed.", failedMovement);
    // The (a|de)scent
    addEndsWith("is too steep, you need to climb to go there.", failedMovement);
    // A pack horse
    addEndsWith("is too exhausted.", failedMovement);
    // "ZBLAM! <someone> doesn't want you riding him|her|it anymore." (no std::regex: FIX.823)
    addPrefixSuffix("ZBLAM! ",
                    {" doesn't want you riding him anymore.",
                     " doesn't want you riding her anymore.",
                     " doesn't want you riding it anymore."},
                    failedMovement);

    /// Time
    addStartsWith("The current time is",
                  [this](StringView view) { m_mumeClock.parseClockTime(view.toQString()); });
    addEndsWith("of the Third Age.",
                [this](StringView view) { m_mumeClock.parseMumeTime(view.toQString()); });
}

// FIXME: always returns false, so just remove the return value,
//  or fix this to return true sometimes.
bool MumeXmlParserBase::evalActionMap(StringView line)
{
    if (line.empty()) {
        return false;
    }

    auto &map = m_actionMap;

    auto range = map.equal_range(line.firstChar());
    for (auto it = range.first; it != range.second; ++it) {
        const ActionHolder &action = it->second;
        action.match(line);
    }

    range = map.equal_range(0);
    for (auto it = range.first; it != range.second; ++it) {
        const ActionHolder &action = it->second;
        action.match(line);
    }

    return false;
}
