#pragma once
// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 The MMapper Authors

#include "global/macros.h"
#include "mumeproto/LogRules.h"
#include "mumeproto/PowwowPattern.h"
#include "mumetext/LineTags.h"

#include <optional>
#include <unordered_map>
#include <vector>

#include <QString>
#include <QStringList>

namespace mumeproto {

enum class NODISCARD FateRuleKindEnum : uint8_t { LEVEL, MARK, REACTION, ACTION };

enum class NODISCARD FateLayerEnum : uint8_t { SYSTEM = 0, CORE = 1, CHARACTER = 2 };

struct NODISCARD FateRuleSpec final
{
    FateRuleKindEnum kind = FateRuleKindEnum::LEVEL;
    FateLayerEnum layer = FateLayerEnum::CORE;
    QString id;
    QString source;
    QString pattern;
    QString kindId;
    std::optional<int> level;
    std::optional<QString> zone;
    std::optional<QString> colour;
    std::optional<QString> sound;
    bool off = false;
    bool bold = false;
    int attention = 1;
    int partSlot = 0;
    QString partText;
    bool enabled = true;
};

struct NODISCARD LineGiven final
{
    int level = LogRuleSet::UNKNOWN_PRIORITY;
    LogRouteEnum route = LogRouteEnum::LOG;
    QString kindId;
    QString ruleId;
};

struct NODISCARD LineInput final
{
    QString plain;
    QString ansi;
    LineTagSet tags;
    QString kind;
    QString about = QStringLiteral("other");
    LogContext context;
    bool own = false;
    std::optional<LineGiven> given;
    bool wantFate = true;
    bool wantActions = true;
};

struct NODISCARD LineMark final
{
    QString colour;
    bool bold = false;
    int attention = 1;
    int start = -1;
    int end = -1;
};

struct NODISCARD FateDecision final
{
    QString field;
    FateLayerEnum layer = FateLayerEnum::SYSTEM;
    QString ruleId;
    QString source;
    bool shipped = false;
    bool reaction = false;
};

struct NODISCARD FiredAction final
{
    QString id;
    PowwowCaptures captures;
};

struct NODISCARD LineFate final
{
    QString cleaned;
    QString kindId;
    QString classId;
    int level = LogRuleSet::UNKNOWN_PRIORITY;
    LogRouteEnum route = LogRouteEnum::LOG;
    QString zone;
    QString sound;
    std::optional<LineMark> mark;
    std::vector<FiredAction> actions;
    std::vector<FateDecision> decisions;
    std::vector<FateDecision> matched;

    NODISCARD bool gagged() const { return level == 0; }
    NODISCARD const FateDecision *decisionOf(const QString &field) const;
    NODISCARD bool isOfKind(const QString &id) const
    {
        return !id.isEmpty() && (id == kindId || id == classId);
    }
};

class NODISCARD LineEngine final
{
public:
    static constexpr const int MAX_LEVEL = 10;

    struct NODISCARD RuleStatus final
    {
        QString id;
        QString error;
    };

private:
    struct NODISCARD Compiled final
    {
        FateRuleSpec spec;
        PowwowPattern pattern;
        bool hasPattern = false;
        QString error;
    };

    LogRuleSet m_shipped;
    std::vector<Compiled> m_rules;
    bool m_hasReactionOff = false;
    mutable std::unordered_map<QString, int> m_hits;

public:
    NODISCARD bool loadShipped(const QByteArray &json, QString *error = nullptr);
    NODISCARD std::vector<RuleStatus> setRules(const std::vector<FateRuleSpec> &rules);

    NODISCARD LineFate evaluate(const LineInput &input) const;
    NODISCARD LineFate evaluate(const QString &plain, const QString &ansi) const;
    NODISCARD LineFate explain(const LineInput &input) const;

    NODISCARD int hits(const QString &ruleId) const;
    void clearHits() { m_hits.clear(); }
    NODISCARD size_t ruleCount() const { return m_rules.size(); }
    NODISCARD size_t shippedCount() const { return m_shipped.defaultCount(); }

    NODISCARD static QString kindIdOf(const LogRule &rule);
    NODISCARD static QString kindIdOfRuleId(const QString &ruleId);
    NODISCARD static bool isKindId(const QString &text);

private:
    NODISCARD LineFate run(const LineInput &input, bool count) const;
    NODISCARD QString classIdOf(const LineInput &input) const;
};

} // namespace mumeproto
