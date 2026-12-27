// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 The MMapper Authors

#include "Sync.h"

#include <algorithm>
#include <unordered_set>

namespace mumesync {

namespace {

constexpr int CONFIRMED_SCORE = 100;
/// What one contradiction costs a followed room kept for want of a better one.
constexpr int DOUBT_SCORE = 4;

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
        if (!m_descriptions[r].empty()) {
            m_byDescription[m_descriptions[r]].push_back(r);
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

void Sync::reset()
{
    m_possible.clear();
    m_doubt = Doubt::None;
    m_result = Result{};
}

bool Sync::sameTerrain(const RoomIndex room, const Observation &seen) const
{
    return seen.terrain && !seen.terrain->empty()
           && text::normalize(m_map.terrain(room)) == text::normalize(*seen.terrain);
}

Sync::Fit Sync::fit(const RoomIndex room, const Observation &seen, const int allowed) const
{
    Fit out;
    const auto against = [&out](const bool contradicts) { out.against += contradicts ? 1 : 0; };
    const auto texts = [&](const std::string &shown, const std::string &mapped, const int percent) {
        switch (text::compare(shown, mapped, percent)) {
        case text::Closeness::Equal:
            out.score += 3;
            out.proof = true;
            break;
        case text::Closeness::Near:
            out.score += 2;
            out.proof = true;
            break;
        case text::Closeness::Different:
            against(true);
            break;
        }
    };
    const auto id = m_map.serverId(room);
    against(id && (seen.serverId ? *seen.serverId != *id : seen.description.has_value()));
    out.score += sameTerrain(room, seen) ? 1 : 0;
    if (const auto name = visibleName(seen)) {
        texts(*name, m_names[room], m_params.namePercent);
    }
    if (seen.exitsKnown) {
        bool differ = false;
        for (const Dir d : ALL_DIRS) {
            const SeenExit &shown = seen.exits[static_cast<size_t>(d)];
            const ExitInfo mapped = m_map.exit(room, d);
            // A hidden exit or a door may be missing from the list.
            differ = differ || (shown.shown && !exists(mapped))
                     || (!shown.shown && exists(mapped) && !mapped.hidden && !mapped.door);
            if (shown.shown && shown.to && !mapped.to.empty()) {
                bool allNumbered = true;
                bool same = false;
                for (const RoomIndex to : mapped.to) {
                    const auto toId = m_map.serverId(to);
                    allNumbered = allNumbered && toId;
                    same = same || (toId && *toId == *shown.to);
                }
                differ = differ || (allNumbered && !same);
                out.score += same ? 2 : 0;
                out.proof = out.proof || same;
                out.exitId = out.exitId || same;
            }
        }
        against(differ);
        out.score += differ ? 0 : 2;
    }
    // Last, as the dearest to compare.
    if (out.against <= allowed && seen.description && !m_descriptions[room].empty()) {
        if (const std::string d = text::normalize(*seen.description); !d.empty()) {
            const int before = out.against;
            texts(d, m_descriptions[room], m_params.descriptionPercent);
            out.description = out.against == before;
        }
    }
    return out;
}

std::vector<Candidate> Sync::next(const Observation &seen, const bool doubtful) const
{
    std::vector<Candidate> out;
    std::unordered_map<RoomIndex, size_t> at;
    const auto offer = [&](const RoomIndex room, const int carried) {
        if (room >= m_map.roomCount()) {
            return;
        }
        const int allowed = doubtful ? 1 : 0;
        const Fit f = fit(room, seen, allowed);
        if (f.against > allowed || (doubtful && !f.proof)) {
            return;
        }
        const int score = carried + f.score - f.against * DOUBT_SCORE;
        const auto it = at.find(room);
        if (it == at.end()) {
            at.emplace(room, out.size());
            out.push_back(Candidate{room, score});
        } else {
            out[it->second].score = std::max(out[it->second].score, score);
        }
    };
    for (const Candidate &c : m_possible) {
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
    std::vector<Candidate> out;
    std::unordered_set<RoomIndex> tried;
    const auto offer = [&](const std::vector<RoomIndex> &rooms) {
        for (const RoomIndex r : rooms) {
            if (!tried.insert(r).second) {
                continue;
            }
            const Fit f = fit(r, seen, 0);
            if (f.against == 0 && f.proof) {
                out.push_back(Candidate{r, f.score});
            }
        }
    };
    if (seen.exitsKnown) {
        for (const Dir d : ALL_DIRS) {
            const auto i = static_cast<size_t>(d);
            if (!seen.exits[i].shown || !seen.exits[i].to) {
                continue;
            }
            if (const auto it = m_byServerId.find(*seen.exits[i].to); it != m_byServerId.end()) {
                offer(m_incoming[it->second][i]);
            }
        }
    }
    if (seen.description) {
        if (const auto it = m_byDescription.find(text::normalize(*seen.description));
            it != m_byDescription.end()) {
            offer(it->second);
        }
    }
    const auto name = visibleName(seen);
    if (!name) {
        return out;
    }
    if (const auto it = m_byName.find(*name); it != m_byName.end()) {
        offer(it->second);
    }
    if (out.empty()) {
        offer(m_nameTrigrams.candidates(*name));
    }
    return out;
}

void Sync::decide(std::vector<Candidate> found, const Observation &seen)
{
    if (found.size() > m_params.maxCandidates) {
        // Too many to tell apart: only here may the terrain take rooms out.
        const auto other = std::stable_partition(found.begin(), found.end(), [&](const Candidate &c) {
            return sameTerrain(c.room, seen);
        });
        if (other != found.begin()) {
            found.erase(other, found.end());
        }
    }
    std::stable_sort(found.begin(), found.end(), [](const Candidate &a, const Candidate &b) {
        return a.score > b.score;
    });
    m_possible = std::move(found);
    if (m_possible.empty() || m_possible.size() > m_params.maxCandidates) {
        m_result.room = NO_ROOM;
        m_result.how = How::Searching;
        m_result.candidates.clear();
        return;
    }
    m_result.room = m_possible.front().room;
    m_result.how = m_possible.size() == 1 && m_doubt == Doubt::None ? How::Tracked : How::Guess;
    m_result.candidates = m_possible;
}

void Sync::settle(const std::vector<Candidate> &found, const Observation &seen)
{
    if (m_doubt == Doubt::None) {
        return;
    }
    const bool looked = seen.move == Move::None;
    if (looked && m_doubt == Doubt::FarOff) {
        // A look at a room found far off only repeats the words that found it.
        return;
    }
    const bool named = visibleName(seen).has_value();
    // Any of `found` may be the one left later, and any room before may be where it came from.
    const bool settled = std::all_of(found.begin(), found.end(), [&](const Candidate &c) {
        const Fit f = fit(c.room, seen, 0);
        if (looked || f.exitId) {
            return f.proof;
        }
        return std::all_of(m_possible.begin(), m_possible.end(), [&](const Candidate &before) {
            return (f.description && m_descriptions[c.room] != m_descriptions[before.room])
                   || (named && m_names[c.room] != m_names[before.room]);
        });
    });
    if (settled) {
        m_doubt = Doubt::None;
    }
}

std::vector<Candidate> Sync::unnumbered(std::vector<Candidate> found, const Observation &seen) const
{
    found.erase(std::remove_if(found.begin(),
                               found.end(),
                               [&](const Candidate &c) { return !fit(c.room, seen, 0).description; }),
                found.end());
    return found;
}

const Result &Sync::onRoom(const Observation &seen)
{
    if (seen.serverId) {
        m_result.stepsSinceConfirmed = 0;
        if (const auto it = m_byServerId.find(*seen.serverId); it != m_byServerId.end()) {
            m_doubt = Doubt::None;
            m_result.room = it->second;
            m_result.how = How::Confirmed;
            m_possible.assign(1, Candidate{it->second, CONFIRMED_SCORE});
            m_result.candidates = m_possible;
            return m_result;
        }
        // An id the map lacks: only a room without a number whose description agrees may be it.
        std::vector<Candidate> found;
        if (seen.move != Move::Unknown) {
            found = unnumbered(next(seen, false), seen);
        }
        if (!found.empty()) {
            settle(found, seen);
        } else {
            // Not where the step led: a guess. At a login or after a teleport no step speaks against it.
            if (seen.move == Move::Unknown) {
                m_doubt = Doubt::None;
            } else if (seen.move != Move::None || !m_possible.empty()) {
                m_doubt = Doubt::FarOff;
            }
            found = unnumbered(search(seen), seen);
        }
        decide(std::move(found), seen);
        return m_result;
    }

    ++m_result.stepsSinceConfirmed;
    std::vector<Candidate> found;
    // A move with no direction (teleport, summon, portal) may end anywhere: nothing follows from
    // where we were.
    if (seen.move != Move::Unknown) {
        found = next(seen, false);
    }
    if (!found.empty()) {
        settle(found, seen);
        decide(std::move(found), seen);
        return m_result;
    }
    found = search(seen);
    m_doubt = Doubt::None;
    if (found.size() != 1 && seen.move != Move::Unknown) {
        // No room fits alone: the step itself outweighs one contradiction.
        std::vector<Candidate> followed = next(seen, true);
        if (!followed.empty()) {
            m_doubt = Doubt::Contradicted;
            if (followed.size() + found.size() <= m_params.maxCandidates) {
                for (const Candidate &c : found) {
                    if (std::none_of(followed.begin(), followed.end(), [&c](const Candidate &f) {
                            return f.room == c.room;
                        })) {
                        followed.push_back(c);
                    }
                }
            }
            found = std::move(followed);
        }
    }
    decide(std::move(found), seen);
    return m_result;
}

} // namespace mumesync
