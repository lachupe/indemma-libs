#pragma once
// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 The MMapper Authors

// mumesync's text comparison: normalization, Pandora's percent edit distance, and a trigram index
// for approximate lookups (Pandora's ATree, "replaced by a hashmap of sort").

#include "MapView.h"

#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace mumesync::text {

/// Lowercase ASCII, runs of whitespace as one space, trimmed; other bytes (UTF-8) kept.
std::string normalize(std::string_view s);

/// Levenshtein distance over bytes, giving up (returning limit + 1) once it exceeds `limit`.
size_t editDistance(std::string_view a, std::string_view b, size_t limit);

/// How two normalized texts compare: equal, within `percent` edit distance of the longer, or not.
enum class Closeness { Equal, Near, Different };
Closeness compare(std::string_view a, std::string_view b, int percent);

/// Rooms by trigrams of a normalized text; candidates() returns the rooms sharing at least half of
/// the query's trigrams, for compare() to judge.
class TrigramIndex final
{
private:
    std::unordered_map<uint32_t, std::vector<RoomIndex>> m_rooms;

public:
    void add(RoomIndex room, std::string_view normalized);
    std::vector<RoomIndex> candidates(std::string_view normalized) const;
};

} // namespace mumesync::text
