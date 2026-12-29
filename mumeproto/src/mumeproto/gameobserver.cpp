// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2023 The MMapper Authors
// Author: Mike Repass <mike.repass@gmail.com> (Taryn)

#include "mumeproto/gameobserver.h"

#include "global/parserutils.h"

#include <utility>

void GameObserver::observeConnected()
{
    m_gameState = GameStateEnum::UNKNOWN;
    m_echo = true;
    observeQuestionOver();
    sig2_connected.invoke();
}

void GameObserver::observeDisconnected()
{
    m_gameState = GameStateEnum::UNKNOWN;
    m_echo = true;
    observeQuestionOver();
    sig2_disconnected.invoke();
}

void GameObserver::observeGameState(const GameStateEnum seen)
{
    const GameStateEnum next = nextGameState(m_gameState, seen);
    if (next == m_gameState) {
        return;
    }
    m_gameState = next;
    sig2_gameStateChanged.invoke(next);
}

void GameObserver::observeQuestion(const Question &question)
{
    ++m_question.id;
    m_question.question = question;
    sig2_questionState.invoke(m_question);
}

void GameObserver::observeQuestionOver()
{
    if (!m_question.question.has_value()) {
        return;
    }
    m_question.question.reset();
    sig2_questionState.invoke(m_question);
}

void GameObserver::observeSentToMud(const QString &input)
{
    auto str = input;
    ParserUtils::removeAnsiMarksInPlace(str);
    if (m_gameState == GameStateEnum::IN_VOID) {
        observeGameState(GameStateEnum::PLAYING);
    }
    m_leavingIds.clear();
    sig2_leavingToMud.invoke(str);
    sig2_sentToMudString.invoke(str);
}

void GameObserver::observeSentToUser(const QString &input)
{
    auto str = input;
    ParserUtils::removeAnsiMarksInPlace(str);
    sig2_sentToUserString.invoke(str);
}

void GameObserver::observeSentToUserTerminal(const SendToUserSourceEnum source,
                                             const QString &text,
                                             const bool goAhead)
{
    TerminalOutput out;
    out.source = source;
    out.text = text;
    out.goAhead = goAhead;
    // MMapper's own chunks (the newline it adds after a prompt) come between and take nothing.
    if (source == SendToUserSourceEnum::FromMud && m_pendingSpans.has_value()) {
        if (m_pendingSpans->text == text) {
            out.roomDescription = std::move(m_pendingSpans->roomDescription);
            out.stat = m_pendingSpans->stat;
            out.xml = std::move(m_pendingSpans->xml);
        }
        m_pendingSpans.reset();
    }
    sig2_sentToUserTerminal.invoke(out);
}

void GameObserver::observeTerminalSpans(const QString &text,
                                        std::vector<TerminalSpan> roomDescription,
                                        const bool stat,
                                        std::vector<XmlSpan> xml)
{
    m_pendingSpans = PendingSpans{text, std::move(roomDescription), stat, std::move(xml)};
}

void GameObserver::observeSentToUserGmcp(const GmcpMessage &m)
{
    sig2_sentToUserGmcp.invoke(m);
}

void GameObserver::observeSentToUserXml(const XmlElement &element)
{
    sig2_sentToUserXml.invoke(element);
}

void GameObserver::observeSentToUserCombat(const CombatEvent &event)
{
    sig2_sentToUserCombat.invoke(event);
    if (const std::optional<CombatEvent> after = afterEffectOf(event)) {
        sig2_sentToUserCombat.invoke(*after);
    }
}

void GameObserver::observeWeatherLine(const WeatherLine &line)
{
    sig2_weatherLine.invoke(line);
}

void GameObserver::observeGround(const GroundState &state)
{
    sig2_groundChanged.invoke(state);
}

void GameObserver::observeRoomContents(const RoomContentsSnapshot &contents)
{
    sig2_roomContents.invoke(contents);
}

void GameObserver::observeContainerEvent(const ContainerEvent &event)
{
    sig2_containerEvent.invoke(event);
}

void GameObserver::observeItemBlock(const ItemBlock &block)
{
    sig2_itemBlock.invoke(block);
}

void GameObserver::observeItemEvent(const ItemEvent &event)
{
    sig2_itemEvent.invoke(event);
}

void GameObserver::observeToggledEchoMode(const bool echo)
{
    m_echo = echo;
    sig2_toggledEchoMode.invoke(echo);
}

void GameObserver::observeWeather(const PromptWeatherEnum weather)
{
    if (m_weather != weather) {
        m_weather = weather;
        sig2_weatherChanged.invoke(weather);
    }
}

void GameObserver::observeFog(const PromptFogEnum fog)
{
    if (m_fog != fog) {
        m_fog = fog;
        sig2_fogChanged.invoke(fog);
    }
}

void GameObserver::observeTimeOfDay(MumeTimeEnum timeOfDay)
{
    if (m_timeOfDay != timeOfDay) {
        m_timeOfDay = timeOfDay;
        sig2_timeOfDayChanged.invoke(m_timeOfDay);
    }
}

void GameObserver::observeMoonPhase(MumeMoonPhaseEnum moonPhase)
{
    if (m_moonPhase != moonPhase) {
        m_moonPhase = moonPhase;
        sig2_moonPhaseChanged.invoke(m_moonPhase);
    }
}

void GameObserver::observeMoonVisibility(MumeMoonVisibilityEnum moonVisibility)
{
    if (m_moonVisibility != moonVisibility) {
        m_moonVisibility = moonVisibility;
        sig2_moonVisibilityChanged.invoke(m_moonVisibility);
    }
}

void GameObserver::observeSeason(MumeSeasonEnum season)
{
    if (m_season != season) {
        m_season = season;
        sig2_seasonChanged.invoke(m_season);
    }
}
