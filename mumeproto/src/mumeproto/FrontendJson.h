// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 The MMapper Authors
#pragma once

// The JSON helpers every frontend message builder shares (ARCH.29): one place for how a package's payload is
// written, so that the FrontendMessages*.cpp, TradeMessages.cpp and FrontendReplayCache.cpp carry no copies.
// How a package names a room (roomRef(), putRoomRef()) is each build's own, in its frontend/FrontendJson.h.

#include "global/TextUtils.h"
#include "global/macros.h"
#include "mumeproto/GmcpMessage.h"

#include <cstdint>
#include <optional>

#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonValue>
#include <QString>

namespace frontend_json {

/// A payload as the compact JSON text MMapper writes on the wire.
NODISCARD inline GmcpJson toGmcpJson(const QJsonDocument &doc)
{
    return GmcpJson{mmqt::toStdStringUtf8(doc.toJson(QJsonDocument::Compact))};
}

NODISCARD inline GmcpJson toGmcpJson(const QJsonObject &obj)
{
    return toGmcpJson(QJsonDocument{obj});
}

/// `key` is written only when the value is there ("quiet on the wire").
inline void putNumber(QJsonObject &obj, const char *const key, const std::optional<int64_t> &value)
{
    if (value.has_value()) {
        obj[key] = static_cast<qint64>(*value);
    }
}

/// `key` is written only when the text is not empty.
inline void putText(QJsonObject &obj, const char *const key, const QString &value)
{
    if (!value.isEmpty()) {
        obj[key] = value;
    }
}

/// The text, or JSON null where it is empty: a key that is always there, with nothing known of it.
NODISCARD inline QJsonValue orNull(const QString &text)
{
    return text.isEmpty() ? QJsonValue{QJsonValue::Null} : QJsonValue{text};
}

/// The flag, or JSON null where it is not known.
NODISCARD inline QJsonValue maybeBool(const std::optional<bool> &value)
{
    return value.has_value() ? QJsonValue{*value} : QJsonValue{QJsonValue::Null};
}

} // namespace frontend_json
