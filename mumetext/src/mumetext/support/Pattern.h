#pragma once
// SPDX-License-Identifier: GPL-2.0-or-later

#include "macros.h"

#include <QRegularExpression>
#include <QString>

namespace mumetext {

class NODISCARD Pattern final : public QRegularExpression
{
public:
    Pattern() = default;
    IMPLICIT Pattern(const QString &pattern, PatternOptions options = NoPatternOption);
    NODISCARD static Pattern fromData(const QString &pattern,
                                      PatternOptions options = NoPatternOption);
    static qsizetype prepareAll();
    NODISCARD static qsizetype listedCount();
    NODISCARD static qsizetype preparedCount();
    NODISCARD static qsizetype lateCount();

private:
    struct Unlisted final
    {};
    Pattern(Unlisted, const QString &pattern, PatternOptions options);
};

} // namespace mumetext
