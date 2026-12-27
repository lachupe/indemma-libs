#pragma once
// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 The MMapper Authors

#include "MapView.h"

#include <memory>
#include <string>

namespace mumesync {

class PackedMap final : public MapView
{
private:
    std::string m_bytes;
    uint32_t m_rooms = 0;
    size_t m_textStarts = 0;
    size_t m_texts = 0;
    size_t m_serverIds = 0;
    size_t m_exitFlags = 0;
    size_t m_exitStarts = 0;
    size_t m_targets = 0;
    size_t m_text = 0;

public:
    static constexpr std::string_view MAGIC = "MUMESYNC";
    static constexpr uint32_t VERSION = 1;
    static constexpr uint8_t EXISTS = 1;
    static constexpr uint8_t HIDDEN = 2;
    static constexpr uint8_t DOOR = 4;
    static constexpr uint8_t RANDOM = 8;

    /// Null with `error` set for anything but a whole file of this version.
    static std::unique_ptr<PackedMap> read(std::string bytes, std::string &error);

    std::string_view key(RoomIndex room) const { return text(room, 0); }

    size_t roomCount() const override { return m_rooms; }
    std::string_view name(const RoomIndex room) const override { return text(room, 1); }
    std::string_view description(const RoomIndex room) const override { return text(room, 2); }
    std::string_view terrain(const RoomIndex room) const override { return text(room, 3); }
    std::optional<ServerId> serverId(RoomIndex room) const override;
    ExitInfo exit(RoomIndex room, Dir dir) const override;

private:
    PackedMap() = default;
    uint32_t number(size_t start, size_t index) const;
    std::string_view text(RoomIndex room, size_t column) const;
    bool startsAreWhole(size_t start, size_t count, uint32_t end) const;
    bool numbersAreBelow(size_t start, size_t count, uint32_t limit) const;
};

} // namespace mumesync
