#pragma once
// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 The MMapper Authors

#include "mumetext/support/macros.h"

#include <QObject>

class NODISCARD_QOBJECT TestCombatLines final : public QObject
{
    Q_OBJECT

public:
    TestCombatLines() = default;
    ~TestCombatLines() override = default;

private Q_SLOTS:
    static void hitTest();
    static void hitOnYouTest();
    static void hitWithoutSeverityTest();
    static void possessiveWithoutSTest();
    static void groupLabelTest();
    static void parryTest();
    static void dodgeTest();
    static void missTest();
    static void fleeTest();
    static void refusedTest();
    static void bashTest();
    static void backstabTest();
    static void deathAndConditionTest();
    static void castTest();
    static void twiddlersTest();
    static void selfTest();
    static void notCombatTest();
    static void ownCastTest();
    static void ownCastTrackerTest();
    static void bashVariantsTest();
    static void specialLinesTest();
    static void kickLinesTest();
    static void specialLinesSpokenTest();
    static void rideLinesTest();
    static void rideLinesSpokenTest();
    static void ownDeathAndConditionTest();
    static void refusedMovesTest();
    static void animalPartsTest();
    static void damageAnnotationTest();
    static void defendedTest();
    static void interceptTest();
    static void approachTest();
    static void triesTailsTest();
    static void spellHitTest();
    static void notBlowTest();
    static void tunicTest();
    static void openingsTest();
    static void blowVariantsTest();
    static void fleeVariantsTest();
    static void bashRecoveredTest();
    static void castVariantsTest();
    static void attackSpellTest();
    static void unnamedCasterTest();
    static void fellTest();
    static void affectTest();
    static void affectLibraryTest();
    static void affectCommunityTest();
    static void harmfulConditionTest();
    static void woundTendedTest();
    static void notFix16Test();
    static void killRefusedTest();
    static void rescueTest();
    static void assistTest();
    static void backstabSetTest();
    static void spellWordsTest();
    static void fightRefusedTest();
    static void rangedTest();
    static void afterEffectTest();
    static void healStrengthTest();
    static void smotheredTest();
    static void spellOfCastCommandTest();
    static void ownSpellNameTest();
    static void itemCastTest();
    static void castingHereTest();
    static void skillTest();
    static void skillStagesTest();
    static void unknownActionTest();
};
