#pragma once
// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 The MMapper Authors

// mumesync::Sync: where the player is when MUME gives no room id (dark, blind, fog, rooms without
// a number) or one the map lacks, and recovery after a portal, teleport, summon or unknown move (FEAT.414).
//
// From Pandora: a set of candidate rooms; each room display is evidence that filters it (present
// evidence filters, missing evidence does not); a move advances every candidate through its exit
// the way MUME moved; an empty set starts a new round from the index (approximate name and
// description, exact description, MUME's ids of the rooms behind the exits). From MMapper: a server
// id decides alone; empty name or description is not compared; exits compared with the explained
// differences (hidden exits, doors); reverse exits as a second offer.
//
// Terrain ranks rooms and never takes one of a few out (the user, 2026-12-26); it filters only when
// more than Params::maxCandidates are left. A followed room with one contradiction is a guess when
// no single room fits better.
//
// A server id the map lacks (FIX.2063): the map holds rooms without a number, so the room is looked
// for among those alone, and only by a description both sides have. Where the step did not lead to
// it, it is a guess, which a look does not settle.
//
// Showing it (the user, 2026-11-29): one candidate is tracked; several are a guess, the one that
// matched the most evidence shown first; more than Params::maxCandidates is searching.

#include "MapView.h"
#include "TextMatch.h"

#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace mumesync {

/// How the player came into the room shown.
enum class Move : uint8_t {
    North = 0,
    East,
    South,
    West,
    Up,
    Down,
    /// No movement: a look, or the room restated.
    None,
    /// Moved, direction not given (teleport, recall, summon, portal, unknown): may be anywhere,
    /// so only an id or a lit room's search places it.
    Unknown
};

constexpr Move moveOf(const Dir d)
{
    return static_cast<Move>(d);
}

/// One exit as the room display listed it.
struct SeenExit final
{
    bool shown = false;
    /// MUME flags it hidden (found, but not an obvious exit).
    bool hidden = false;
    /// MUME's id of the room behind it, where given.
    std::optional<ServerId> to;
};

/// One room display: what MUME showed, and what is missing (nullopt: not seen).
struct Observation final
{
    std::optional<ServerId> serverId;
    std::optional<std::string> name;
    std::optional<std::string> description;
    std::optional<std::string> terrain;
    /// Whether the exits were listed at all (none in the dark).
    bool exitsKnown = false;
    std::array<SeenExit, NUM_DIRS> exits{};
    /// The player can see: not blind, no dense fog, not dark. A dim room still shows its name and
    /// exits but no id and no description; a room shown with its description and no id has no number.
    bool canSee = true;
    Move move = Move::None;
};

enum class How : uint8_t {
    /// MUME named the room (its id).
    Confirmed,
    /// One room fits the evidence since MUME last named a room.
    Tracked,
    /// Several fit, or the one that does is in doubt; `room` matched the most evidence.
    Guess,
    /// None, or too many to tell: waiting for evidence.
    Searching
};

const char *toString(How how);

struct Candidate final
{
    RoomIndex room = NO_ROOM;
    /// Evidence matched in this round (higher is better).
    int score = 0;
};

struct Result final
{
    RoomIndex room = NO_ROOM;
    How how = How::Searching;
    /// Best first; at most Params::maxCandidates.
    std::vector<Candidate> candidates;
    /// Room displays since MUME last named the room.
    int stepsSinceConfirmed = 0;
};

struct Params final
{
    /// More candidates than this is Searching (the user, 2026-11-29: 50).
    size_t maxCandidates = 50;
    /// Pandora's tolerances: edit distance in percent of the longer text.
    int namePercent = 10;
    int descriptionPercent = 10;
};

class Sync final
{
private:
    const MapView &m_map;
    Params m_params;
    std::unordered_map<ServerId, RoomIndex> m_byServerId;
    std::unordered_map<std::string, std::vector<RoomIndex>> m_byName;
    std::unordered_map<std::string, std::vector<RoomIndex>> m_byDescription;
    std::vector<std::string> m_names;
    std::vector<std::string> m_descriptions;
    text::TrigramIndex m_nameTrigrams;
    /// For each room and direction, the rooms whose exit that way leads into it.
    std::vector<std::array<std::vector<RoomIndex>, NUM_DIRS>> m_incoming;
    std::vector<Candidate> m_possible;
    /// Why the room is in doubt, until evidence settles it.
    enum class Doubt : uint8_t {
        None,
        /// Followed over a contradiction.
        Contradicted,
        /// An id the map lacks, found away from where the step led.
        FarOff
    };
    Doubt m_doubt = Doubt::None;
    Result m_result;

public:
    /// Builds the indexes from `map`, which must outlive the Sync and not change under it (make a
    /// new Sync after a map reload).
    explicit Sync(const MapView &map, Params params = {});

    /// A room display.
    const Result &onRoom(const Observation &seen);
    /// Death, the void, rent, reconnect: nothing is known any more.
    void reset();

    const Result &result() const { return m_result; }

private:
    struct Fit final
    {
        /// Evidence matched.
        int score = 0;
        /// Kinds of evidence contradicted; terrain is never one.
        int against = 0;
        /// The name, the description or an exit's id agrees.
        bool proof = false;
        bool description = false;
        bool exitId = false;
    };

    /// Stops comparing once more than `allowed` kinds of evidence contradict.
    Fit fit(RoomIndex room, const Observation &seen, int allowed) const;
    bool sameTerrain(RoomIndex room, const Observation &seen) const;
    std::vector<Candidate> next(const Observation &seen, bool doubtful) const;
    std::vector<Candidate> search(const Observation &seen) const;
    /// Ends the doubt if `seen` has evidence that tells every room `found` from every room before it.
    void settle(const std::vector<Candidate> &found, const Observation &seen);
    /// Of `found`, the rooms that may bear an id the map lacks.
    std::vector<Candidate> unnumbered(std::vector<Candidate> found, const Observation &seen) const;
    void decide(std::vector<Candidate> found, const Observation &seen);
};

} // namespace mumesync
