// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 The MMapper Authors

#include "PackedMap.h"

#include <utility>

namespace mumesync {

namespace {

constexpr size_t NUMBER = 4;
constexpr size_t SERVER_ID = 8;
constexpr size_t TEXT_COLUMNS = 4;
constexpr size_t COUNTS = 5;

uint64_t littleEndian(const std::string &bytes, const size_t at, const size_t width)
{
    uint64_t value = 0;
    for (size_t i = 0; i < width; ++i) {
        value |= static_cast<uint64_t>(static_cast<unsigned char>(bytes[at + i])) << (8 * i);
    }
    return value;
}

} // namespace

std::unique_ptr<PackedMap> PackedMap::read(std::string bytes, std::string &error)
{
    const size_t header = MAGIC.size() + COUNTS * NUMBER;
    if (bytes.compare(0, MAGIC.size(), MAGIC) != 0) {
        error = "not a sync map";
        return nullptr;
    }
    if (bytes.size() < header) {
        error = "damaged sync map: no whole header";
        return nullptr;
    }
    std::unique_ptr<PackedMap> map{new PackedMap};
    map->m_bytes = std::move(bytes);
    const uint32_t version = map->number(MAGIC.size(), 0);
    if (version != VERSION) {
        error = "sync map version " + std::to_string(version) + ", this core reads "
                + std::to_string(VERSION);
        return nullptr;
    }
    const uint32_t rooms = map->number(MAGIC.size(), 1);
    const uint32_t texts = map->number(MAGIC.size(), 2);
    const uint32_t targets = map->number(MAGIC.size(), 3);
    const uint32_t textBytes = map->number(MAGIC.size(), 4);

    uint64_t end = header;
    const auto section = [&end](const uint64_t count, const uint64_t width) {
        const uint64_t start = end;
        end += count * width;
        return static_cast<size_t>(start);
    };
    const uint64_t exits = uint64_t{rooms} * NUM_DIRS;
    map->m_rooms = rooms;
    map->m_textStarts = section(uint64_t{texts} + 1, NUMBER);
    map->m_texts = section(uint64_t{rooms} * TEXT_COLUMNS, NUMBER);
    map->m_serverIds = section(rooms, SERVER_ID);
    map->m_exitFlags = section(exits, 1);
    map->m_exitStarts = section(exits + 1, NUMBER);
    map->m_targets = section(targets, NUMBER);
    map->m_text = section(textBytes, 1);
    if (end != map->m_bytes.size()) {
        error = "damaged sync map: " + std::to_string(map->m_bytes.size()) + " bytes, not "
                + std::to_string(end);
        return nullptr;
    }
    if (!map->startsAreWhole(map->m_textStarts, texts, textBytes)
        || !map->numbersAreBelow(map->m_texts, size_t{rooms} * TEXT_COLUMNS, texts)) {
        error = "damaged sync map: a text out of range";
        return nullptr;
    }
    if (!map->startsAreWhole(map->m_exitStarts, static_cast<size_t>(exits), targets)
        || !map->numbersAreBelow(map->m_targets, targets, rooms)) {
        error = "damaged sync map: an exit out of range";
        return nullptr;
    }
    return map;
}

std::optional<ServerId> PackedMap::serverId(const RoomIndex room) const
{
    const uint64_t id = littleEndian(m_bytes, m_serverIds + size_t{room} * SERVER_ID, SERVER_ID);
    return id == 0 ? std::nullopt : std::optional<ServerId>{static_cast<ServerId>(id)};
}

ExitInfo PackedMap::exit(const RoomIndex room, const Dir dir) const
{
    const size_t at = size_t{room} * NUM_DIRS + static_cast<size_t>(dir);
    const auto flags = static_cast<uint8_t>(m_bytes[m_exitFlags + at]);
    ExitInfo out;
    out.exists = (flags & EXISTS) != 0;
    out.hidden = (flags & HIDDEN) != 0;
    out.door = (flags & DOOR) != 0;
    out.random = (flags & RANDOM) != 0;
    const uint32_t from = number(m_exitStarts, at);
    const uint32_t end = number(m_exitStarts, at + 1);
    out.to.reserve(end - from);
    for (uint32_t i = from; i < end; ++i) {
        out.to.push_back(number(m_targets, i));
    }
    return out;
}

uint32_t PackedMap::number(const size_t start, const size_t index) const
{
    return static_cast<uint32_t>(littleEndian(m_bytes, start + index * NUMBER, NUMBER));
}

std::string_view PackedMap::text(const RoomIndex room, const size_t column) const
{
    const size_t index = number(m_texts, size_t{room} * TEXT_COLUMNS + column);
    const uint32_t from = number(m_textStarts, index);
    const uint32_t end = number(m_textStarts, index + 1);
    return std::string_view{m_bytes}.substr(m_text + from, end - from);
}

bool PackedMap::startsAreWhole(const size_t start, const size_t count, const uint32_t end) const
{
    uint32_t last = 0;
    if (number(start, 0) != 0) {
        return false;
    }
    for (size_t i = 1; i <= count; ++i) {
        const uint32_t next = number(start, i);
        if (next < last) {
            return false;
        }
        last = next;
    }
    return last == end;
}

bool PackedMap::numbersAreBelow(const size_t start, const size_t count, const uint32_t limit) const
{
    for (size_t i = 0; i < count; ++i) {
        if (number(start, i) >= limit) {
            return false;
        }
    }
    return true;
}

} // namespace mumesync
