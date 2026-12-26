// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 The MMapper Authors

#include "LineEngine.h"

#include "mumetext/support/Text.h"

#include <algorithm>

#include <QDebug>
#include <QFile>

static void initLineEngineResources()
{
    Q_INIT_RESOURCE(mumeproto);
}

namespace mumeproto {

namespace {

const QString FIELD_LEVEL = QStringLiteral("level");
const QString FIELD_MARK = QStringLiteral("mark");
const QString FIELD_ZONE = QStringLiteral("zone");
const QString FIELD_SOUND = QStringLiteral("sound");
const QString ZONE_LOG = QStringLiteral("log");

NODISCARD QString trimmedPrefix(const QString &id, const QString &prefix)
{
    return id.startsWith(prefix) ? id.mid(prefix.size()) : id;
}

NODISCARD int clampLevel(const int level)
{
    return std::clamp(level, 0, LineEngine::MAX_LEVEL);
}

NODISCARD LogRuleSet loadClassRules()
{
    initLineEngineResources();
    LogRuleSet rules;
    QFile file{QStringLiteral(":/log/rules.json")};
    QString error;
    if (!file.open(QIODevice::ReadOnly) || !rules.loadDefaults(file.readAll(), &error)) {
        qWarning() << "[log] no class rules in the resources" << error;
    }
    return rules;
}

NODISCARD const LogRuleSet &classRules()
{
    static const LogRuleSet rules = loadClassRules();
    return rules;
}

} // namespace

const FateDecision *LineFate::decisionOf(const QString &field) const
{
    for (const FateDecision &decision : decisions) {
        if (decision.field == field) {
            return &decision;
        }
    }
    return nullptr;
}

QString LineEngine::kindIdOf(const LogRule &rule)
{
    return kindIdOfRuleId(rule.id);
}

bool LineEngine::isKindId(const QString &text)
{
    static const QRegularExpression pattern(QStringLiteral("^[a-z][a-z0-9_]*(\\.[a-z0-9_]+)+$"));
    return pattern.match(text).hasMatch();
}

QString LineEngine::kindIdOfRuleId(const QString &ruleId)
{
    return trimmedPrefix(trimmedPrefix(ruleId, QStringLiteral("d.tag.")), QStringLiteral("d."));
}

QString LineEngine::classIdOf(const LineInput &input) const
{
    LogLine tagsAlone;
    tagsAlone.tags = input.tags;
    tagsAlone.about = input.about;
    const LogResult ranked = classRules().classify(tagsAlone, input.context);
    if (ranked.rule == nullptr || !ranked.rule->id.startsWith(QStringLiteral("d.tag."))) {
        return QString{};
    }
    return kindIdOf(*ranked.rule);
}

bool LineEngine::loadShipped(const QByteArray &json, QString *const error)
{
    LogRuleSet fresh;
    if (!fresh.loadDefaults(json, error)) {
        return false;
    }
    m_shipped = std::move(fresh);
    return true;
}

std::vector<LineEngine::RuleStatus> LineEngine::setRules(const std::vector<FateRuleSpec> &rules)
{
    std::vector<RuleStatus> status;
    status.reserve(rules.size());
    std::vector<Compiled> compiled;
    compiled.reserve(rules.size());
    for (const FateRuleSpec &spec : rules) {
        Compiled one;
        one.spec = spec;
        if (!spec.pattern.isEmpty()) {
            one.pattern = PowwowPattern::compile(spec.pattern);
            one.hasPattern = true;
            one.error = one.pattern.error();
        } else if (spec.kind == FateRuleKindEnum::ACTION || spec.kind == FateRuleKindEnum::MARK) {
            one.error = QStringLiteral("an empty pattern");
        } else if (spec.kindId.isEmpty()) {
            one.error = QStringLiteral("neither a pattern nor a kind id");
        }
        if (spec.level.has_value() && (*spec.level < 0 || *spec.level > MAX_LEVEL)) {
            one.error = QStringLiteral("a level from 0 to 10");
        }
        if (spec.kind == FateRuleKindEnum::LEVEL && !spec.level.has_value()) {
            one.error = QStringLiteral("a level rule needs a level");
        }
        status.push_back(RuleStatus{spec.id, one.error});
        compiled.push_back(std::move(one));
    }
    std::stable_sort(compiled.begin(), compiled.end(), [](const Compiled &a, const Compiled &b) {
        return a.spec.layer < b.spec.layer;
    });
    m_hasReactionOff = false;
    for (const Compiled &one : compiled) {
        if (one.spec.kind == FateRuleKindEnum::REACTION && one.spec.off && one.spec.enabled
            && one.error.isEmpty()) {
            m_hasReactionOff = true;
            break;
        }
    }
    m_rules = std::move(compiled);
    m_hits.clear();
    return status;
}

int LineEngine::hits(const QString &ruleId) const
{
    const auto it = m_hits.find(ruleId);
    return it == m_hits.end() ? 0 : it->second;
}

LineFate LineEngine::evaluate(const LineInput &input) const
{
    return run(input, true);
}

LineFate LineEngine::explain(const LineInput &input) const
{
    return run(input, false);
}

LineFate LineEngine::evaluate(const QString &plain, const QString &ansi) const
{
    LineInput input;
    input.plain = plain;
    input.ansi = ansi;
    return run(input, true);
}

LineFate LineEngine::run(const LineInput &input, const bool count) const
{
    LineFate fate;
    fate.cleaned = cleanLine(input.plain);

    FateDecision shippedDecision;
    shippedDecision.field = FIELD_LEVEL;
    shippedDecision.layer = FateLayerEnum::SYSTEM;
    shippedDecision.shipped = true;
    if (input.given.has_value()) {
        fate.level = clampLevel(input.given->level);
        fate.route = input.given->route;
        fate.kindId = input.given->kindId;
        shippedDecision.ruleId = input.given->ruleId.isEmpty() ? QStringLiteral("default")
                                                               : input.given->ruleId;
        shippedDecision.source = shippedDecision.ruleId;
    } else {
        LogLine logLine;
        logLine.plain = input.plain;
        mumetext::text::foldTypographyInPlace(logLine.plain);
        logLine.tags = input.tags;
        logLine.kind = input.kind;
        logLine.about = input.about;
        const LogResult ranked = m_shipped.classify(logLine, input.context);
        fate.level = ranked.priority;
        fate.route = ranked.route;
        if (!input.kind.isEmpty()) {
            fate.kindId = input.kind;
        } else if (ranked.rule != nullptr) {
            fate.kindId = kindIdOf(*ranked.rule);
        }
        if (ranked.rule != nullptr) {
            shippedDecision.ruleId = ranked.rule->id;
            shippedDecision.source = ranked.rule->text.isEmpty() ? ranked.rule->id
                                                                 : ranked.rule->text;
        } else {
            shippedDecision.ruleId = QStringLiteral("default");
        }
    }
    fate.decisions.push_back(shippedDecision);
    const bool refined = fate.kindId.startsWith(QStringLiteral("combat."))
                         || fate.kindId.startsWith(QStringLiteral("affect."));
    if (const QString classId = refined ? classIdOf(input) : QString{}; classId != fate.kindId) {
        fate.classId = classId;
    }

    const auto setDecision = [&fate](const QString &field, const Compiled &rule) {
        FateDecision decision;
        decision.field = field;
        decision.layer = rule.spec.layer;
        decision.ruleId = rule.spec.id;
        decision.source = rule.spec.source;
        decision.reaction = rule.spec.kind == FateRuleKindEnum::REACTION;
        for (FateDecision &old : fate.decisions) {
            if (old.field == field) {
                old = decision;
                return;
            }
        }
        fate.decisions.push_back(decision);
    };
    const auto hit = [this, count](const Compiled &rule) {
        if (count) {
            ++m_hits[rule.spec.id];
        }
    };

    std::array<PowwowSpan, 10> spans;

    size_t reactionsFrom = 0;
    if (m_hasReactionOff) {
        for (size_t i = 0; i < m_rules.size(); ++i) {
            const FateRuleSpec &candidate = m_rules[i].spec;
            if (candidate.kind == FateRuleKindEnum::REACTION && candidate.off && candidate.enabled
                && fate.isOfKind(candidate.kindId)
                && m_rules[i].error.isEmpty()
                && (candidate.pattern.isEmpty()
                    || m_rules[i].pattern.captures(fate.cleaned, &spans).has_value())) {
                reactionsFrom = i;
            }
        }
    }

    for (size_t index = 0; index < m_rules.size(); ++index) {
        const Compiled &rule = m_rules[index];
        if (!rule.spec.enabled || !rule.error.isEmpty()) {
            continue;
        }
        const FateRuleSpec &spec = rule.spec;
        const bool isAction = spec.kind == FateRuleKindEnum::ACTION;
        if (isAction ? !input.wantActions : !input.wantFate) {
            continue;
        }
        const bool byKind = !spec.kindId.isEmpty() && spec.pattern.isEmpty();
        std::optional<PowwowCaptures> found;
        if (byKind) {
            if (!fate.isOfKind(spec.kindId)) {
                continue;
            }
        } else {
            found = rule.pattern.captures(fate.cleaned, &spans);
            if (!found.has_value()) {
                continue;
            }
        }
        FateDecision matchedRow;
        matchedRow.field = spec.kind == FateRuleKindEnum::LEVEL      ? FIELD_LEVEL
                           : spec.kind == FateRuleKindEnum::MARK     ? FIELD_MARK
                           : spec.kind == FateRuleKindEnum::REACTION ? QStringLiteral("reaction")
                                                                     : QStringLiteral("action");
        matchedRow.layer = spec.layer;
        matchedRow.ruleId = spec.id;
        matchedRow.source = spec.source;

        switch (spec.kind) {
        case FateRuleKindEnum::ACTION: {
            if (input.own) {
                continue;
            }
            fate.matched.push_back(matchedRow);
            hit(rule);
            fate.actions.push_back(FiredAction{spec.id, *found});
            break;
        }
        case FateRuleKindEnum::LEVEL: {
            if (input.own) {
                continue;
            }
            fate.matched.push_back(matchedRow);
            hit(rule);
            fate.level = clampLevel(*spec.level);
            setDecision(FIELD_LEVEL, rule);
            break;
        }
        case FateRuleKindEnum::MARK: {
            fate.matched.push_back(matchedRow);
            hit(rule);
            LineMark mark;
            mark.colour = spec.colour.value_or(QString());
            mark.bold = spec.bold;
            mark.attention = spec.attention;
            if (spec.partSlot > 0 && spec.partSlot <= 9) {
                const PowwowSpan span = spans[static_cast<size_t>(spec.partSlot)];
                if (span.valid()) {
                    mark.start = span.start;
                    mark.end = span.end;
                }
            } else if (!spec.partText.isEmpty()) {
                const int at = static_cast<int>(fate.cleaned.indexOf(spec.partText));
                if (at >= 0) {
                    mark.start = at;
                    mark.end = at + static_cast<int>(spec.partText.size());
                }
            }
            fate.mark = mark;
            setDecision(FIELD_MARK, rule);
            break;
        }
        case FateRuleKindEnum::REACTION: {
            if (!fate.isOfKind(spec.kindId) || index < reactionsFrom) {
                continue;
            }
            fate.matched.push_back(matchedRow);
            hit(rule);
            if (spec.off) {
                break;
            }
            if (spec.level.has_value() && !input.own) {
                fate.level = clampLevel(*spec.level);
                setDecision(FIELD_LEVEL, rule);
            }
            if (spec.zone.has_value()) {
                fate.zone = *spec.zone;
                setDecision(FIELD_ZONE, rule);
            }
            if (spec.sound.has_value()) {
                fate.sound = *spec.sound;
                setDecision(FIELD_SOUND, rule);
            }
            if (spec.colour.has_value()) {
                LineMark mark;
                mark.colour = *spec.colour;
                mark.bold = spec.bold;
                mark.attention = spec.attention;
                fate.mark = mark;
                setDecision(FIELD_MARK, rule);
            }
            break;
        }
        }
    }
    if (fate.zone.isEmpty() && fate.level > 0) {
        fate.zone = ZONE_LOG;
    }
    return fate;
}

} // namespace mumeproto
