#pragma once

#include "support/macros.h"

#include <QJsonObject>
#include <QString>

namespace marked_info {
NODISCARD QString command();
NODISCARD QString boundary();
NODISCARD bool matchesBoundary(const QString &command, const QString &answer);
NODISCARD QString tokenOf(const QString &command);
/// The token a line starts with, if it looks like the answer to a marked command.
NODISCARD QString leadingToken(const QString &line);
/// A line between the lines of an answer that cannot be one of them.
NODISCARD bool foreign(const QString &token, const QString &answer, const QString &plain);
NODISCARD bool append(const QString &token, QString &answer, const QString &plain);
NODISCARD QJsonObject parse(const QString &token, const QString &answer);
}
