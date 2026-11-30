// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2021 The MMapper Authors

#include "mmapper2room.h"

#include "../global/Charset.h"
#include "../global/LineUtils.h"
#include "sanitizer.h"

#include <optional>
#include <sstream>

std::string_view to_string_view(const RoomTerrainEnum e)
{
#define X_CASE(X) \
    case RoomTerrainEnum::X: \
        return #X;
    switch (e) {
        XFOREACH_RoomTerrainEnum(X_CASE)
    }
#undef X_CASE
    std::abort();
}

///

NODISCARD static bool isSanitizeRoomName(const std::string_view name)
{
    if (!isValidUtf8(name)) {
        return false;
    }
    return sanitizer::isSanitizedOneLine(name);
}

void sanitizeRoomName(std::string &name)
{
    if (isSanitizeRoomName(name)) {
        return;
    }
    name = sanitizer::sanitizeOneLine(name).getStdStringUtf8();
    assert(isSanitizeRoomName(name));
}

///

NODISCARD static bool isSanitizeRoomArea(const std::string_view area)
{
    if (!isValidUtf8(area)) {
        return false;
    }
    return sanitizer::isSanitizedOneLine(area);
}

void sanitizeRoomArea(std::string &area)
{
    if (isSanitizeRoomName(area)) {
        return;
    }
    area = sanitizer::sanitizeOneLine(area).getStdStringUtf8();
    assert(isSanitizeRoomArea(area));
}

///

static constexpr size_t max_desc_width = 80;

NODISCARD static bool isSanitizedRoomDesc(const std::string_view desc)
{
    if (!isValidUtf8(desc)) {
        return false;
    }
    return sanitizer::isSanitizedWordWraped(desc, max_desc_width);
}

void sanitizeRoomDesc(std::string &desc)
{
    if (isSanitizedRoomDesc(desc)) {
        return;
    }

    desc = sanitizer::sanitizeWordWrapped(std::move(desc), max_desc_width).getStdStringUtf8();
    assert(isSanitizedRoomDesc(desc));
}

///

NODISCARD static bool isSanitizedRoomContents(const std::string_view contents)
{
    if (!isValidUtf8(contents)) {
        return false;
    }
    return sanitizer::isSanitizedMultiline(contents);
}

void sanitizeRoomContents(std::string &contents)
{
    if (isSanitizedRoomContents(contents)) {
        return;
    }
    contents = sanitizer::sanitizeMultiline(contents).getStdStringUtf8();
    assert(isSanitizedRoomContents(contents));
}

///

///

RoomArea makeRoomArea(std::string area)
{
    sanitizeRoomArea(area);
    return RoomArea{std::move(area)};
}

RoomName makeRoomName(std::string name)
{
    sanitizeRoomName(name);
    return RoomName{std::move(name)};
}

RoomDesc makeRoomDesc(std::string desc)
{
    sanitizeRoomDesc(desc);
    return RoomDesc{std::move(desc)};
}
RoomContents makeRoomContents(std::string desc)
{
    sanitizeRoomContents(desc);
    return RoomContents{std::move(desc)};
}

namespace mmqt {
RoomArea makeRoomArea(const QString &area)
{
    return ::makeRoomArea(toStdStringUtf8(area));
}
RoomName makeRoomName(const QString &name)
{
    return ::makeRoomName(toStdStringUtf8(name));
}
RoomDesc makeRoomDesc(const QString &desc)
{
    return ::makeRoomDesc(toStdStringUtf8(desc));
}
RoomContents makeRoomContents(const QString &desc)
{
    return ::makeRoomContents(toStdStringUtf8(desc));
}
} // namespace mmqt

namespace tags {
bool RoomAreaTag::isValid(const std::string_view sv)
{
    return isSanitizeRoomArea(sv);
}
bool RoomNameTag::isValid(const std::string_view sv)
{
    return isSanitizeRoomName(sv);
}
bool RoomDescTag::isValid(const std::string_view sv)
{
    return isSanitizedRoomDesc(sv);
}
bool RoomContentsTag::isValid(const std::string_view sv)
{
    return isSanitizedRoomContents(sv);
}
} // namespace tags
