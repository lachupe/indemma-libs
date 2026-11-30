// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 The MMapper Authors

#include "Sync.h"

#include <algorithm>

namespace mumesync {

namespace {

constexpr int CONFIRMED_SCORE = 100;

/// The name line MUME shows when the player cannot see the room: not a name.
bool isBlindLine(const std::string &normalized)
{
    return normalized.rfind("it is pitch black", 0) == 0
           || normalized.rfind("you just see a dense fog", 0) == 0;
}

std::optional<std::string> visibleName(const Observation &seen)
{
    if (!seen.name || seen.name->empty()) {
        return std::nullopt;
    }
    std::string n = text::normalize(*seen.name);
    if (n.empty() || isBlindLine(n)) {
        return std::nullopt;
    }
    return n;
}

bool isDir(const Move m)
{
    return m != Move::None && m != Move::Unknown;
}

Dir dirOf(const Move m)
{
    return static_cast<Dir>(m);
}

bool exists(const ExitInfo &e)
{
    return e.exists || !e.to.empty();
}

} // namespace

const char *toString(const How how)
{
    switch (how) {
    case How::Confirmed:
        return "confirmed";
    case How::Tracked:
        return "tracked";
    case How::Guess:
        return "guess";
    case How::Searching:
        return "searching";
    }
    return "searching";
}

Sync::Sync(const MapView &map, const Params params)
    : m_map{map}
    , m_params{params}
{
    const size_t n = m_map.roomCount();
    m_names.resize(n);
    m_descriptions.resize(n);
    m_incoming.resize(n);
    for (RoomIndex r = 0; r < n; ++r) {
        if (const auto id = m_map.serverId(r)) {
            m_byServerId.emplace(*id, r);
        }
        m_names[r] = text::normalize(m_map.name(r));
        m_descriptions[r] = text::normalize(m_map.description(r));
        if (!m_names[r].empty()) {
            m_byName[m_names[r]].push_back(r);
            m_nameTrigrams.add(r, m_names[r]);
        }
        for (const Dir d : ALL_DIRS) {
            for (const RoomIndex to : m_map.exit(r, d).to) {
                if (to < n) {
                    m_incoming[to][static_cast<size_t>(d)].push_back(r);
                }
            }
        }
    }
}

void Sync::onStepSent(const Dir dir)
{
    m_sent.push_back(dir);
}

void Sync::onRefused()
{
    if (!m_sent.empty()) {
        m_sent.pop_front();
    }
}

void Sync::reset()
{
    m_sent.clear();
    m_result = Result{};
}

std::optional<int> Sync::fit(const RoomIndex room, const Observation &seen) const
{
    int score = 0;
    const auto id = m_map.serverId(room);
    // Seeing, MUME gives an id wherever the room has a number: no id means a room without one.
    if (!seen.serverId && seen.canSee && id) {
        return std::nullopt;
    }
    if (seen.terrain && !seen.terrain->empty()) {
        const std::string_view mapped = m_map.terrain(room);
        if (!mapped.empty()) {
            if (text::normalize(mapped) != text::normalize(*seen.terrain)) {
                return std::nullopt;
            }
            score += 1;
        }
    }
    if (const auto name = visibleName(seen)) {
        switch (text::compare(*name, m_names[room], m_params.namePercent)) {
        case text::Closeness::Equal:
            score += 3;
            break;
        case text::Closeness::Near:
            score += 2;
            break;
        case text::Closeness::Different:
            return std::nullopt;
        }
    }
    if (seen.description && !m_descriptions[room].empty()) {
        const std::string d = text::normalize(*seen.description);
        if (!d.empty()) {
            switch (text::compare(d, m_descriptions[room], m_params.descriptionPercent)) {
            case text::Closeness::Equal:
                score += 3;
                break;
            case text::Closeness::Near:
                score += 2;
                break;
            case text::Closeness::Different:
                return std::nullopt;
            }
        }
    }
    if (seen.exitsKnown) {
        for (const Dir d : ALL_DIRS) {
            const SeenExit &shown = seen.exits[static_cast<size_t>(d)];
            const ExitInfo mapped = m_map.exit(room, d);
            if (shown.shown && !exists(mapped)) {
                return std::nullopt;
            }
            // Explained: a hidden exit or secret door not on the list, a closed door hiding it.
            if (!shown.shown && exists(mapped) && !mapped.hidden && !mapped.door) {
                return std::nullopt;
            }
            if (shown.shown && shown.to && !mapped.to.empty()) {
                bool anyNumbered = false;
                bool same = false;
                for (const RoomIndex to : mapped.to) {
                    if (const auto toId = m_map.serverId(to)) {
                        anyNumbered = true;
                        same = same || *toId == *shown.to;
                    }
                }
                if (anyNumbered && !same) {
                    return std::nullopt;
                }
                score += same ? 1 : 0;
            }
        }
        score += 2;
    }
    return score;
}

std::vector<Candidate> Sync::next(const Observation &seen) const
{
    std::vector<Candidate> out;
    std::unordered_map<RoomIndex, size_t> at;
    const auto offer = [&](const RoomIndex room, const int carried) {
        if (room >= m_map.roomCount()) {
            return;
        }
        const auto f = fit(room, seen);
        if (!f) {
            return;
        }
        const int score = carried + *f;
        const auto it = at.find(room);
        if (it == at.end()) {
            at.emplace(room, out.size());
            out.push_back(Candidate{room, score});
        } else {
            out[it->second].score = std::max(out[it->second].score, score);
        }
    };
    for (const Candidate &c : m_result.candidates) {
        if (seen.move == Move::None) {
            offer(c.room, c.score);
        } else {
            const Dir d = dirOf(seen.move);
            const ExitInfo e = m_map.exit(c.room, d);
            if (e.random) {
                continue;
            }
            if (!e.to.empty()) {
                for (const RoomIndex to : e.to) {
                    offer(to, c.score);
                }
            } else {
                // MMapper's reverse offer: a one-way mapped only from the other side.
                for (const RoomIndex from : m_incoming[c.room][static_cast<size_t>(opposite(d))]) {
                    offer(from, c.score);
                }
            }
        }
    }
    return out;
}

std::vector<Candidate> Sync::search(const Observation &seen) const
{
    const auto name = visibleName(seen);
    if (!name) {
        // Nothing to look up in the dark: only an id or a lit room starts a round.
        return {};
    }
    std::vector<RoomIndex> rooms;
    if (const auto it = m_byName.find(*name); it != m_byName.end()) {
        rooms = it->second;
    } else {
        rooms = m_nameTrigrams.candidates(*name);
    }
    std::vector<Candidate> out;
    for (const RoomIndex r : rooms) {
        if (const auto f = fit(r, seen)) {
            out.push_back(Candidate{r, *f});
        }
    }
    return out;
}

void Sync::decide(std::vector<Candidate> found)
{
    std::stable_sort(found.begin(), found.end(), [](const Candidate &a, const Candidate &b) {
        return a.score > b.score;
    });
    if (found.empty() || found.size() > m_params.maxCandidates) {
        m_result.room = NO_ROOM;
        m_result.how = How::Searching;
        m_result.candidates.clear();
        return;
    }
    m_result.room = found.front().room;
    m_result.how = found.size() == 1 ? How::Tracked : How::Guess;
    m_result.candidates = std::move(found);
}

const Result &Sync::onRoom(const Observation &seen)
{
    if (isDir(seen.move)) {
        if (!m_sent.empty()) {
            if (m_sent.front() == dirOf(seen.move)) {
                m_sent.pop_front();
            } else {
                m_sent.clear();
            }
        }
    } else if (seen.move == Move::Unknown) {
        m_sent.clear();
    }

    if (seen.serverId) {
        m_result.candidates.clear();
        m_result.stepsSinceConfirmed = 0;
        if (const auto it = m_byServerId.find(*seen.serverId); it != m_byServerId.end()) {
            m_result.room = it->second;
            m_result.how = How::Confirmed;
            m_result.candidates.push_back(Candidate{it->second, CONFIRMED_SCORE});
        } else {
            // A room MUME numbers but the map lacks: never a guess near by.
            m_result.room = NO_ROOM;
            m_result.how = How::Searching;
        }
        return m_result;
    }

    ++m_result.stepsSinceConfirmed;
    if (seen.move == Move::Unknown) {
        // A move with no direction (teleport, summon, portal) may end anywhere: nothing follows
        // from where we were. Seeing, a new round from the index; in the dark, nothing to go on.
        decide(search(seen));
        return m_result;
    }
    std::vector<Candidate> found = m_result.candidates.empty() ? search(seen) : next(seen);
    if (found.empty() && !m_result.candidates.empty()) {
        // Nothing followed from what we had (portal, summon, an unknown move): a new round.
        found = search(seen);
    }
    decide(std::move(found));
    return m_result;
}

} // namespace mumesync
