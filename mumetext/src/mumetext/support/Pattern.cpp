// SPDX-License-Identifier: GPL-2.0-or-later

#include "Pattern.h"

#include <atomic>

#include <QDebug>
#include <QList>

namespace mumetext {

namespace {

struct NODISCARD Listed final
{
    QList<QRegularExpression> patterns;
    qsizetype prepared = 0;
    std::atomic<bool> started{false};
    std::atomic<qsizetype> late{0};
};

NODISCARD Listed &listed()
{
    static Listed all;
    return all;
}

void prepare(const QRegularExpression &pattern)
{
    pattern.optimize();
    if (!pattern.isValid()) {
        qWarning().noquote() << "mumetext::Pattern: invalid pattern" << pattern.pattern() << ":"
                             << pattern.errorString();
    }
}

} // namespace

Pattern::Pattern(const QString &pattern, const PatternOptions options)
    : QRegularExpression(pattern, options)
{
    Listed &all = listed();
    if (all.started.load(std::memory_order_acquire)) {
        all.late.fetch_add(1, std::memory_order_relaxed);
        prepare(*this);
        return;
    }
    all.patterns.append(*this);
}

Pattern::Pattern(Unlisted, const QString &pattern, const PatternOptions options)
    : QRegularExpression(pattern, options)
{
    prepare(*this);
}

Pattern Pattern::fromData(const QString &pattern, const PatternOptions options)
{
    return Pattern{Unlisted{}, pattern, options};
}

qsizetype Pattern::prepareAll()
{
    Listed &all = listed();
    all.started.store(true, std::memory_order_release);
    for (; all.prepared < all.patterns.size(); ++all.prepared) {
        prepare(all.patterns.at(all.prepared));
    }
    return all.prepared;
}

qsizetype Pattern::listedCount()
{
    return listed().patterns.size();
}

qsizetype Pattern::preparedCount()
{
    return listed().prepared;
}

qsizetype Pattern::lateCount()
{
    return listed().late.load(std::memory_order_relaxed);
}

} // namespace mumetext
