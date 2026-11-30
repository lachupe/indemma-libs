// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 The MMapper Authors

#include "TextMatch.h"

#include <algorithm>
#include <cctype>
#include <unordered_set>

namespace mumesync::text {

std::string normalize(const std::string_view s)
{
    std::string out;
    out.reserve(s.size());
    bool space = false;
    for (const char raw : s) {
        const auto c = static_cast<unsigned char>(raw);
        if (c == ' ' || c == '\t' || c == '\n' || c == '\r') {
            space = !out.empty();
            continue;
        }
        if (space) {
            out.push_back(' ');
            space = false;
        }
        out.push_back(c < 0x80 ? static_cast<char>(std::tolower(c)) : raw);
    }
    return out;
}

size_t editDistance(const std::string_view a, const std::string_view b, const size_t limit)
{
    const size_t n = a.size();
    const size_t m = b.size();
    if ((n > m ? n - m : m - n) > limit) {
        return limit + 1;
    }
    std::vector<size_t> prev(m + 1);
    std::vector<size_t> cur(m + 1);
    for (size_t j = 0; j <= m; ++j) {
        prev[j] = j;
    }
    for (size_t i = 1; i <= n; ++i) {
        cur[0] = i;
        size_t rowMin = cur[0];
        for (size_t j = 1; j <= m; ++j) {
            const size_t cost = (a[i - 1] == b[j - 1]) ? 0 : 1;
            cur[j] = std::min({prev[j] + 1, cur[j - 1] + 1, prev[j - 1] + cost});
            rowMin = std::min(rowMin, cur[j]);
        }
        if (rowMin > limit) {
            return limit + 1;
        }
        std::swap(prev, cur);
    }
    return prev[m];
}

Closeness compare(const std::string_view a, const std::string_view b, const int percent)
{
    if (a == b) {
        return Closeness::Equal;
    }
    const size_t longer = std::max(a.size(), b.size());
    const size_t limit = longer * static_cast<size_t>(std::max(percent, 0)) / 100;
    return editDistance(a, b, limit) <= limit ? Closeness::Near : Closeness::Different;
}

namespace {
std::vector<uint32_t> trigrams(const std::string_view s)
{
    std::vector<uint32_t> out;
    if (s.size() < 3) {
        if (!s.empty()) {
            uint32_t t = 0;
            for (const char c : s) {
                t = (t << 8) | static_cast<unsigned char>(c);
            }
            out.push_back(t);
        }
        return out;
    }
    out.reserve(s.size() - 2);
    for (size_t i = 0; i + 3 <= s.size(); ++i) {
        out.push_back((static_cast<uint32_t>(static_cast<unsigned char>(s[i])) << 16)
                      | (static_cast<uint32_t>(static_cast<unsigned char>(s[i + 1])) << 8)
                      | static_cast<unsigned char>(s[i + 2]));
    }
    std::sort(out.begin(), out.end());
    out.erase(std::unique(out.begin(), out.end()), out.end());
    return out;
}
} // namespace

void TrigramIndex::add(const RoomIndex room, const std::string_view normalized)
{
    for (const uint32_t t : trigrams(normalized)) {
        m_rooms[t].push_back(room);
    }
}

std::vector<RoomIndex> TrigramIndex::candidates(const std::string_view normalized) const
{
    const std::vector<uint32_t> query = trigrams(normalized);
    if (query.empty()) {
        return {};
    }
    std::unordered_map<RoomIndex, size_t> hits;
    for (const uint32_t t : query) {
        const auto it = m_rooms.find(t);
        if (it == m_rooms.end()) {
            continue;
        }
        for (const RoomIndex r : it->second) {
            ++hits[r];
        }
    }
    const size_t need = (query.size() + 1) / 2;
    std::vector<RoomIndex> out;
    for (const auto &[room, count] : hits) {
        if (count >= need) {
            out.push_back(room);
        }
    }
    std::sort(out.begin(), out.end());
    return out;
}

} // namespace mumesync::text
