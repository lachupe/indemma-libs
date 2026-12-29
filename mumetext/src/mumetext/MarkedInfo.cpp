#include "MarkedInfo.h"

#include <algorithm>
#include <array>

#include <QRandomGenerator>
#include <QRegularExpression>

namespace {
struct Field final
{
    const char *name;
    char code;
};
constexpr std::array<Field, 14> fields{{{"citizen", 'c'},
                                        {"warFame", 'K'},
                                        {"playedHours", 'P'},
                                        {"ob", 'O'},
                                        {"db", 'D'},
                                        {"pb", 'k'},
                                        {"armour", 'A'},
                                        {"wimpy", 'y'},
                                        {"hp", 'z'},
                                        {"maxhp", 'Z'},
                                        {"mana", 'e'},
                                        {"maxmana", 'E'},
                                        {"mp", 'j'},
                                        {"maxmp", 'J'}}};

QString format(const QString &token)
{
    QStringList codes;
    for (const Field &field : fields) {
        codes << (QLatin1Char('%') + QString(QLatin1Char(field.code)));
    }
    return QStringLiteral("info ") + token + QStringLiteral("[ ")
           + codes.mid(0, 2).join(QStringLiteral("| ")) + QStringLiteral("| ")
           + codes.mid(2).join(QStringLiteral(" | ")) + QStringLiteral(" ]") + token;
}
}

QString marked_info::command()
{
    const auto id = QRandomGenerator::system()->generate64() & 0xffffffffffULL;
    return format(QStringLiteral("I%1").arg(id, 10, 16, QLatin1Char('0')));
}

QString marked_info::boundary()
{
    const auto id = QRandomGenerator::system()->generate64();
    return QStringLiteral("info B%1[%l]").arg(id, 16, 16, QLatin1Char('0'));
}

QString marked_info::tokenOf(const QString &command)
{
    if (command.size() == 26 && command.startsWith(QStringLiteral("info B"))
        && command.endsWith(QStringLiteral("[%l]"))) {
        return command.mid(5, 17);
    }
    if (!command.startsWith(QStringLiteral("info I"))) {
        return {};
    }
    const QString token = command.mid(5, 11);
    return command == format(token) ? token : QString{};
}

QString marked_info::leadingToken(const QString &line)
{
    static const QRegularExpression start{QStringLiteral(R"(^(I[0-9a-f]{10}|B[0-9a-f]{16})\[)")};
    return start.match(line.trimmed()).captured(1);
}

bool marked_info::matchesBoundary(const QString &command, const QString &answer)
{
    const QString token = tokenOf(command);
    if (!token.startsWith(QLatin1Char('B'))) {
        return false;
    }
    const QString line = answer.trimmed();
    const QString value = line.mid(token.size() + 1, line.size() - token.size() - 2);
    return line.startsWith(token + QLatin1Char('[')) && line.endsWith(QLatin1Char(']'))
           && !value.isEmpty() && value.size() <= 3
           && std::all_of(value.cbegin(), value.cend(), [](QChar c) { return c.isDigit(); });
}

bool marked_info::foreign(const QString &token, const QString &answer, const QString &plain)
{
    QString line = plain.trimmed();
    // Past the two fields of words there are only numbers, and a fight line is not one.
    if (token.startsWith(QLatin1Char('B')) || answer.count(QLatin1Char('|')) < 2
        || line.startsWith(token + QLatin1Char('['))) {
        return false;
    }
    if (line.endsWith(QLatin1Char(']') + token)) {
        line.chop(token.size() + 1);
    }
    static const QRegularExpression numbers{QStringLiteral(R"(^[0-9x?, |-]*$)")};
    return !numbers.match(line).hasMatch();
}

bool marked_info::append(const QString &token, QString &answer, const QString &plain)
{
    const QString line = plain.trimmed();
    if (token.startsWith(QLatin1Char('B'))) {
        return matchesBoundary(QStringLiteral("info ") + token + QStringLiteral("[%l]"), line);
    }
    if (answer.isEmpty() && !line.startsWith(token + QLatin1Char('['))) {
        return false;
    }
    const bool closing = line.endsWith(QLatin1Char(']') + token);
    if (line.isEmpty() || answer.size() + line.size() + (answer.isEmpty() ? 0 : 1) > 1024) {
        answer.clear();
        return false;
    }
    if (!answer.isEmpty()) {
        const auto separators = answer.count(QLatin1Char('|'));
        const bool atField = answer.endsWith(QLatin1Char('|')) || answer.endsWith(QLatin1Char('['));
        const bool atSeparator = line.startsWith(QLatin1Char('|'))
                                 || line.startsWith(QLatin1Char(']'));
        const bool points = separators == 1 && line.startsWith(QLatin1Char('('));
        const bool wrapped = closing || points || line.contains(QLatin1Char('|'));
        const bool overfull = separators + line.count(QLatin1Char('|'))
                              >= static_cast<qsizetype>(fields.size());
        if (overfull || (!wrapped && !((atField || atSeparator) && separators >= 2))) {
            answer.clear();
            return false;
        }
        answer += QLatin1Char(' ');
    }
    answer += line;
    return closing;
}

QJsonObject marked_info::parse(const QString &token, const QString &answer)
{
    const QString start = token + QLatin1Char('[');
    const QString end = QLatin1Char(']') + token;
    if (token.isEmpty() || !answer.startsWith(start) || !answer.endsWith(end)) {
        return {};
    }
    const auto parts = answer.mid(start.size(), answer.size() - start.size() - end.size())
                           .split(QLatin1Char('|'));
    if (parts.size() != static_cast<qsizetype>(fields.size())) {
        return {};
    }
    QJsonObject obj;
    for (size_t i = 0; i < fields.size(); ++i) {
        const auto &field = fields[i];
        QString value = parts.at(static_cast<qsizetype>(i)).trimmed();
        if (value.isEmpty() || value == QStringLiteral("xxx") || value == QStringLiteral("?")) {
            continue;
        }
        const QString key = QString::fromLatin1(field.name);
        if (field.code == 'c' || field.code == 'K') {
            static const QRegularExpression citizen{QStringLiteral(R"(^[\p{L}][\p{L} ,'-]*$)")};
            static const QRegularExpression fame{
                QStringLiteral(R"(^[\p{L}][\p{L} '-]*(?<! )(?: \(-?\d[\d,]*\))?$)")};
            if ((field.code == 'c' ? citizen : fame).match(value).hasMatch()) {
                obj.insert(key, value);
            }
            continue;
        }
        if (field.code == 'P') {
            static const QRegularExpression hours{QStringLiteral(R"(^(?:\d{1,3}(?:,\d{3})+|\d+)$)")};
            if (!hours.match(value).hasMatch()) {
                continue;
            }
            value.remove(QLatin1Char(','));
        }
        bool ok = false;
        const int number = value.toInt(&ok);
        if (!ok) {
            continue;
        }
        obj.insert(key, number);
    }
    return obj;
}
