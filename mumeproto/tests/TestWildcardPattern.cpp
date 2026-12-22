// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 The MMapper Authors

#include "TestWildcardPattern.h"

#include "mumeproto/WildcardPattern.h"

#include <array>
#include <random>

#include <QElapsedTimer>
#include <QRegularExpression>
#include <QtTest/QtTest>

using mumeproto::WildcardPattern;
using PieceEnum = WildcardPattern::PieceEnum;

namespace {

NODISCARD QString expressionOf(const PieceEnum kind)
{
    switch (kind) {
    case PieceEnum::SPACES:
        return QStringLiteral(R"((\s+))");
    case PieceEnum::SHORTEST:
        return QStringLiteral("(.*?)");
    case PieceEnum::SHORTEST_SOME:
        return QStringLiteral("(.+?)");
    case PieceEnum::LONGEST:
        return QStringLiteral("(.*)");
    case PieceEnum::NOT_QUOTE:
        return QStringLiteral("([^']*)");
    case PieceEnum::NUMBER:
        return QStringLiteral(R"((-?\d+(?:[.,]\d+)*))");
    case PieceEnum::WORD:
        return QStringLiteral(R"((\S+))");
    case PieceEnum::LITERAL:
        break;
    }
    return QString{};
}

} // namespace

void TestWildcardPattern::sameAsRegularExpressionTest()
{
    const std::array<QString, 14> letters{QStringLiteral("a"),
                                          QStringLiteral("a"),
                                          QStringLiteral("b"),
                                          QStringLiteral(" "),
                                          QStringLiteral(" "),
                                          QStringLiteral("\t"),
                                          QStringLiteral("'"),
                                          QStringLiteral("1"),
                                          QStringLiteral("2"),
                                          QStringLiteral(","),
                                          QStringLiteral("-"),
                                          QString{QChar{0x00A0}},
                                          QStringLiteral("\U0001F600"),
                                          QStringLiteral("\n")};
    const std::array<PieceEnum, 7> kinds{PieceEnum::SPACES,
                                         PieceEnum::SHORTEST,
                                         PieceEnum::SHORTEST_SOME,
                                         PieceEnum::LONGEST,
                                         PieceEnum::NOT_QUOTE,
                                         PieceEnum::NUMBER,
                                         PieceEnum::WORD};
    std::mt19937 random{163u};
    const auto below = [&random](const size_t n) { return static_cast<size_t>(random()) % n; };
    int matched = 0;
    for (int round = 0; round < 3000; ++round) {
        WildcardPattern pattern;
        QString expression;
        std::vector<size_t> pieces;
        const bool fromStart = below(2) == 0;
        const bool toEnd = below(2) == 0;
        if (fromStart) {
            pattern.setFromStart();
            expression += QStringLiteral("^");
        }
        const size_t length = 1 + below(5);
        std::optional<PieceEnum> last;
        for (size_t i = 0; i < length; ++i) {
            const PieceEnum kind = kinds[below(kinds.size())];
            if (below(2) == 0) {
                const QString literal = letters[below(letters.size())];
                pattern.addLiteral(literal);
                expression += QRegularExpression::escape(literal);
                last.reset();
            } else if (kind != PieceEnum::LONGEST || last != kind) {
                pieces.push_back(pattern.addWildcard(kind));
                expression += expressionOf(kind);
                last = kind;
            }
        }
        if (toEnd) {
            pattern.setToEnd();
            expression += QStringLiteral(R"(\z)");
        }
        const QRegularExpression regex{expression};
        QVERIFY2(regex.isValid(), qPrintable(expression));
        for (int trial = 0; trial < 20; ++trial) {
            QString line;
            const size_t size = below(12);
            for (size_t i = 0; i < size; ++i) {
                line += letters[below(letters.size())];
            }
            const QRegularExpressionMatch expected = regex.match(line);
            const auto found = pattern.match(line);
            const QString what = expression + QStringLiteral(" on ") + line;
            QVERIFY2(found.has_value() == expected.hasMatch(), qPrintable(what));
            if (!found.has_value()) {
                continue;
            }
            ++matched;
            for (size_t i = 0; i < pieces.size(); ++i) {
                const int group = static_cast<int>(i) + 1;
                QVERIFY2((*found)[pieces[i]].start == expected.capturedStart(group),
                         qPrintable(what));
                QVERIFY2((*found)[pieces[i]].end == expected.capturedEnd(group), qPrintable(what));
            }
        }
    }
    QVERIFY2(matched > 5000, qPrintable(QString::number(matched)));
}

void TestWildcardPattern::manyWildcardsTest()
{
    WildcardPattern pattern;
    pattern.setFromStart();
    pattern.setToEnd();
    for (int i = 0; i < 12; ++i) {
        std::ignore = pattern.addWildcard(PieceEnum::SHORTEST_SOME);
        pattern.addLiteral(QStringLiteral("a"));
    }
    pattern.addLiteral(QStringLiteral("!"));
    const QString line = QString{4000, QLatin1Char('a')} + QStringLiteral("?!");
    QElapsedTimer timer;
    timer.start();
    QVERIFY(!pattern.match(line).has_value());
    QVERIFY(timer.elapsed() < 2000);
}

QTEST_MAIN(TestWildcardPattern)
