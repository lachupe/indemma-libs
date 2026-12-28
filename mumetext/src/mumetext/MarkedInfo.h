#pragma once

#include "support/macros.h"

#include <QJsonObject>
#include <QString>

namespace marked_info {
NODISCARD QString command();
NODISCARD QString boundary();
NODISCARD bool matchesBoundary(const QString &command, const QString &answer);
NODISCARD QString tokenOf(const QString &command);
NODISCARD bool append(const QString &token, QString &answer, const QString &plain);
NODISCARD QJsonObject parse(const QString &token, const QString &answer);
}
