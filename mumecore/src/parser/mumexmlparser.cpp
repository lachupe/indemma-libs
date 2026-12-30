// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2019 The MMapper Authors
// Author: Ulf Hermann <ulfonk_mennhar@gmx.de> (Alve)
// Author: Marek Krejza <krejza@gmail.com> (Caligor)

#include "mumexmlparser.h"

#include "../configuration/configuration.h"
#include "../global/AnsiOstream.h"
#include "../global/Consts.h"
#include "../global/CoreTimer.h"
#include "../global/MudOrigin.h"
#include "../global/PrintUtils.h"
#include "../global/TextUtils.h"
#include "../global/entities.h"
#include "../global/logging.h"
#include "../global/parserutils.h"
#include "../map/ExitDirection.h"
#include "../map/PromptFlags.h"
#include "../proxy/telnetfilter.h"
#include "abstractparser.h"
#include "mumeproto/GmcpMessage.h"
#include "mumetext/CombatLines.h"
#include "mumetext/GameStateLines.h"
#include "mumetext/KeeperTell.h"
#include "mumetext/LineTags.h"
#include "mumetext/LineText.h"
#include "mumetext/SpeechParts.h"

#include <algorithm>
#include <cctype>
#include <iterator>
#include <list>
#include <memory>
#include <optional>
#include <sstream>
#include <tuple>
#include <utility>
#include <vector>

#include <QByteArray>
#include <QDateTime>
#include <QString>

using namespace char_consts;

namespace { // anonymous

// These are garbage.
const QString nullString{};
const QByteArray emptyByteArray{""};

// A room display's lines and another source's are alike to everything but a quiet read of a room.
NODISCARD bool isAside(const QuietTrafficEnum traffic)
{
    return traffic == QuietTrafficEnum::OTHER || traffic == QuietTrafficEnum::ROOM;
}

void decodeXmlEntities(QString &s)
{
    s = entities::decode(entities::EncodedString{s});
}

void appendCodepoint(QString &qs, char32_t c)
{
    if ((false)) {
        qs += QString::fromStdU32String(std::u32string{c, 1});
    } else {
        charset::conversion::Utf16StringBuilder builder;
        builder += c;
        auto sv = builder.get_string_view();
        qs += QStringView{sv.data(), static_cast<int>(sv.size())};
    }
}

NODISCARD XmlElement watchedTree(const QString &label, XmlElement element)
{
    XmlElement tree;
    tree.name = "watch";
    tree.attributes.emplace_back("label", mmqt::toStdStringUtf8(label));
    tree.text = element.text;
    tree.truncated = element.truncated;
    tree.children.emplace_back(std::move(element));
    return tree;
}

NODISCARD LineFacts placedFacts(LineFacts facts)
{
    facts.from = mud_origin::current().from;
    facts.to = mud_origin::current().to;
    return facts;
}

NODISCARD bool isSpeech(const XmlElement &element)
{
    return toXmlCategory(element.tag) == XmlCategoryEnum::COMMUNICATION;
}

NODISCARD std::vector<XmlElement> withoutSpeech(const std::vector<XmlElement> &elements)
{
    std::vector<XmlElement> others;
    std::copy_if(elements.begin(),
                 elements.end(),
                 std::back_inserter(others),
                 [](const XmlElement &element) { return !isSpeech(element); });
    return others;
}

} // namespace

MumeXmlParser::MumeXmlParser(MumeClock &mc,
                             GameObserver &observer,
                             QObject *parent,
                             AbstractParserOutputs &outputs,
                             ParserCommonData &parserCommonData)
    : MumeXmlParserBase{parent, mc, outputs, parserCommonData}
    , m_chunkListener{observer}
    , m_chunkFrame{m_chunkListener}
    , m_observer{observer}
{
    // Every line on its way to MUME, from MMapper's own client and from a frontend's
    // MMapper.Input.Command alike, so that MUME's replies to container commands can be paired
    // with the command that caused them. Lines typed while MUME has echo off, such as a
    // password, are not reported here.
    m_observer.sig2_sentToMudString.connect(m_lifetime,
                                            [this](const QString &line) { receiveSent(line); });
    auto *timer = new CoreTimer(this);
    timer->setInterval(1000);
    connect(timer, &CoreTimer::timeout, this, [this]() {
        for (const auto &command : m_itemCommands.expire(QDateTime::currentMSecsSinceEpoch())) {
            m_observer.observeItemCommand(command);
        }
    });
    timer->start();
    m_observer.sig2_toggledEchoMode.connect(m_lifetime, [this](const bool echo) {
        // A line typed with echo off is not reported, but MUME answers it: what was waiting for
        // an answer is let go, and the count of prompts to come starts again.
        if (!echo) {
            resetReaders(ResetReason::ECHO_OFF);
        }
    });
    m_observer.sig2_disconnected.connect(m_lifetime,
                                         [this]() { resetReaders(ResetReason::DISCONNECTED); });
    // The followers were this character's and this session's: forgotten, with nothing sent,
    // when MMapper connects again and when the character leaves the game (a rent, a quit,
    // MUME's menu). The frontend server drops what it would replay at the same signals.
    // The doors likewise: they are of the room the character stood in.
    m_observer.sig2_connected.connect(m_lifetime,
                                      [this]() { resetReaders(ResetReason::CONNECTED); });
    m_observer.sig2_gameStateChanged.connect(m_lifetime, [this](const GameStateEnum state) {
        // In the game no login prompt stands. The frontend server drops its own copy at the
        // same signal. The void does not leave the game (what the readers hold stays); the way
        // back is an entry, which forgets only what entering forgets (the login prompt).
        if (state == GameStateEnum::IN_VOID) {
            return;
        }
        if (!isInGame(state)) {
            forgetRoom();
        }
        resetReaders(!isInGame(state) ? ResetReason::LEFT_GAME : ResetReason::ENTERED_GAME);
    });
    m_observer.sig2_quietCommand.connect(m_lifetime,
                                         [this](const QuietCommandEnum what, const QString &line) {
                                             m_chunkFrame.receiveQuietCommand(what, line);
                                         });
    m_chunkFrame.setSentMarks(
        [this](const QString &token) { return m_observer.sentQuietMark(token); });
    // "X opens the chest." is told in a door's words: a word that names a container is no door.
    m_doorTracker.setNotDoor([](const QString &word) { return namesContainer(word); });
    // Every line reader, in one list: the commands go to each, and a reason resets each that
    // declares it. The XmlElementTracker is no reader of lines and is reset by hand.
    m_readers.add(m_chunkFrame);
    m_readers.add(m_tradeLines);
    m_readers.add(m_considerReader);
    m_readers.add(m_trackReader);
    m_readers.add(m_whoisReader);
    m_readers.add(m_containerTracker);
    m_readers.add(m_doorTracker);
    m_readers.add(m_exitLooks);
    m_readers.add(m_followersTracker);
    m_readers.add(m_itemTracker);
    m_readers.add(m_itemCommands);
    m_readers.add(m_charTracker);
    m_readers.add(m_accountTracker);
    m_readers.add(m_loginTracker);
    m_readers.add(m_questionTracker);
    m_readers.add(m_groundTracker);
    m_readers.add(m_roomContentsTracker);
    m_readers.add(m_ownCastTracker);
    m_readers.add(m_watchRoom);
    m_readers.add(m_lineTagger);
    m_readers.setCommandQuery([this](const CommandMatchFn &accepts, const CommandMatchEnum match) {
        return m_observer.findCommand(accepts, match);
    });
    m_readers.setCommandPending([this](const QString &id) { return m_observer.commandPending(id); });
}

void MumeXmlParser::receiveSent(const QString &text)
{
    const QStringList ids = m_observer.leavingIds();
    qsizetype index = 0;
    for (SentCommand &command : splitSentCommands(text, QDateTime::currentMSecsSinceEpoch())) {
        command.id = ids.value(index++);
        if (m_chunkFrame.takesPagerAnswer()) {
            m_questionTracker.receiveCommand(command);
            continue;
        }
        m_readers.receiveCommand(command);
    }
    for (const CombatEvent &event : m_ownCastTracker.takeCommandEvents()) {
        m_observer.observeSentToUserCombat(event);
    }
    publishItemCommands();
    publishQuestionOver();
}

void MumeXmlParser::resetReaders(const ResetReason reason)
{
    if (reason == ResetReason::XML_LOST) {
        m_xmlTracker.discardOpen();
    } else if (reason == ResetReason::CONNECTED || reason == ResetReason::DISCONNECTED) {
        forgetMarkup();
        forgetRoom();
    }
    if (m_whoisReader.resetsOn().has(reason)) {
        releaseWhoisHead();
    }
    m_readers.reset(reason);
    // The commands that were waiting ended without a prompt.
    publishItemCommands();
    publishQuestionOver();
}

void MumeXmlParser::publishQuestionOver()
{
    if (!m_questionTracker.isOpen()) {
        m_observer.observeQuestionOver();
    }
}

void MumeXmlParser::forgetMarkup()
{
    m_xmlTracker.reset();
    m_watchedElement.clear();
    m_xmlMode = XmlModeEnum::NONE;
    m_lineFlags.clear();
    m_readingTag = false;
    m_tempTag.clear();
    m_tempCharacters.clear();
    m_stringBuffer.clear();
}

void MumeXmlParser::forgetRoom()
{
    getQueue().clear();
    m_commonData.promptFlags.reset();
    m_commonData.roomExits = RoomInfoExits{};
    m_commonData.terrain = RoomTerrainEnum::UNDEFINED;
    m_commonData.roomArea.reset();
    m_commonData.roomName.reset();
    m_commonData.roomDesc.reset();
    m_commonData.roomContents.reset();
    m_serverId = INVALID_SERVER_ROOMID;
    m_move = CommandEnum::NONE;
    m_eventReady = false;
}

void MumeXmlParser::sendRoomExits(const std::string &text)
{
    m_chunkFrame.holdExits([this, text](const bool answer) {
        if (!answer) {
            sendToUser(SendToUserSourceEnum::SimulatedOutput, text);
            return;
        }
        for (const QString &line : line_text::plainOf(mmqt::toQStringUtf8(text))
                                       .split(QLatin1Char('\n'), Qt::SkipEmptyParts)) {
            m_observer.observeQuietLine(line);
        }
    });
}

void MumeXmlParser::publishItemCommands()
{
    for (const auto &command : m_itemCommands.takeReady()) {
        m_observer.observeItemCommand(command);
    }
}

MumeXmlParser::~MumeXmlParser() = default;

void MumeXmlParser::slot_parseNewMudInput(const TelnetData &data)
{
    const bool isPromptOrTwiddlers = data.type == TelnetDataEnum::Prompt
                                     || data.type == TelnetDataEnum::Backspace;
    // The pager line comes on a GA too, but it is no prompt: the one MMapper repeats after its
    // own messages stays the last real one.
    const QString previousPrompt = m_commonData.lastPrompt;
    if (isPromptOrTwiddlers) {
        m_commonData.lastPrompt = QString::fromUtf8(data.line.getQByteArray());
    }
    if (m_sincePrompt > data.from) {
        m_sincePrompt = -1;
    }
    {
        const mud_origin::Scope scope{
            MudOrigin{MudCauseEnum::LINE, data.from, data.to, m_sincePrompt}};
        parse(data, isPromptOrTwiddlers);
    }
    if (data.type == TelnetDataEnum::Prompt && !m_chunkIsPager) {
        m_sincePrompt = data.to;
    }
    if (m_chunkIsPager) {
        m_commonData.lastPrompt = previousPrompt;
    }
}

void MumeXmlParser::observeFacts(const LineFacts &facts)
{
    const mud_origin::Scope scope{mud_origin::placed(facts.from, facts.to)};
    m_observer.observeLineFacts(facts);
}

void MumeXmlParser::logFacts(const LineFacts &facts, const bool commOpen)
{
    for (const LineFacts &record : m_lineTagger.finish(facts, commOpen)) {
        if (!m_whoisHeadFacts.empty()) {
            giveUpWhoisHead();
        }
        observeFacts(record);
    }
}

void MumeXmlParser::publishXml(const std::vector<XmlElement> &elements,
                               const int64_t firstElementFrom)
{
    for (const XmlElement &xml : elements) {
        const auto from = &xml == &elements.front() ? firstElementFrom : mud_origin::current().from;
        const mud_origin::Scope scope{mud_origin::placed(from, mud_origin::current().to)};
        m_observer.observeSentToUserXml(xml);
    }
}

void MumeXmlParser::parse(const TelnetData &data, const bool isGoAhead)
{
    // The clock, taken once for the chunk: every reader below counts from it.
    const int64_t nowSecs = secondsOf(QDateTime::currentMSecsSinceEpoch());
    m_lineToUser.clear();
    m_descriptionSpans.clear();
    m_lineFlags.remove(LineFlagEnum::NONE);

    const bool elementWasOpen = m_xmlTracker.hasOpenElements();
    std::string_view utf8 = mmqt::toStdStringViewRaw(data.line.getQByteArray());
    // Don't transliterate: this text is shown to the user, and map data is sanitized separately.
    charset::foreach_codepoint_utf8_unfriendly(utf8, [this](const char32_t c) {
        if (m_readingTag) {
            if (c == char_consts::C_GREATER_THAN) {
                // send tag
                if (!m_tempTag.isEmpty()) {
                    m_xmlTracker.receiveTag(m_tempTag);
                    std::ignore = element(m_tempTag);
                }

                m_tempTag.clear();

                m_readingTag = false;
                return;
            }
            appendCodepoint(m_tempTag, c);

        } else {
            if (c == char_consts::C_LESS_THAN) {
                // characters() decodes entities in place, so the tracker is fed afterwards
                // and sees the same text the user does -- including the parts characters()
                // routes elsewhere rather than returning, such as the exits block.
                appendToLine(m_tempCharacters);
                m_xmlTracker.setLinePosition(m_lineToUser.size());
                m_xmlTracker.receiveText(m_tempCharacters);
                m_tempCharacters.clear();

                m_readingTag = true;
                return;
            }
            appendCodepoint(m_tempCharacters, c);
        }
    });

    if (!m_readingTag) {
        appendToLine(m_tempCharacters);
        m_xmlTracker.receiveText(m_tempCharacters);
        m_tempCharacters.clear();
    }
    m_xmlTracker.setLinePosition(m_lineToUser.size());
    if (data.type == TelnetDataEnum::Prompt
        && !parsePagerLine(line_text::plainOf(m_lineToUser)).has_value()) {
        m_xmlTracker.endSpeech();
    }
    const ChunkSpeech speech = m_xmlTracker.takeSpeech();
    std::vector<XmlSpan> xmlSpans = m_xmlTracker.takeSpans();
    const bool spoken = speech.spoken && !isGoAhead;
    if (!isGoAhead && !spoken
        && (m_lineToUser.contains(QStringLiteral("MMXP "))
            || m_lineToUser.contains(QStringLiteral("MMAB ")))) {
        const QString plain = line_text::plainOf(m_lineToUser);
        const auto level = parseCharLevelLine(plain);
        const auto abilities = level.has_value() ? std::nullopt : parseCharAbilitiesLine(plain);
        if (level.has_value() || abilities.has_value()) {
            if (level.has_value()) {
                m_observer.observeCharLevel(*level);
            } else {
                m_observer.observeCharAbilities(*abilities);
            }
            TerminalHidden hidden;
            hidden.kind = level.has_value() ? TerminalHiddenEnum::CHAR_LEVEL
                                            : TerminalHiddenEnum::CHAR_ABILITIES;
            hidden.text = plain.trimmed();
            m_observer.observeMudLine(MudLine{plain, MudLineMarkEnum::PLAIN});
            m_chunkFrame.hold(plain,
                              QuietTrafficEnum::REPLY,
                              mud_origin::kept([this, plain, hidden](const bool answer) {
                                  if (answer) {
                                      m_observer.observeQuietLine(plain);
                                  } else {
                                      m_observer.observeTerminalHidden(hidden);
                                  }
                              }));
            m_lineToUser.clear();
            m_descriptionSpans.clear();
            clipXmlSpans(xmlSpans, 0, 0);
        }
    }
    // What the chunk is, decided once for every reader: a line, MUME's pager line (on a GA, but
    // no prompt: it must not close replies or finish commands), the real prompt, or a twiddler.
    // A pager glued to the front of a line when no GA came is taken off the line here.
    const QString chunkText = line_text::plainOf(m_lineToUser);
    // The elements that closed on this chunk, taken here because a quiet command's window asks
    // what they say of the line before the line is sent anywhere; published further down.
    std::vector<XmlElement> elements = m_xmlTracker.take();
    // Outermost elements close in the order they opened, so only the first can be of an earlier line.
    const bool closesEarlier = elementWasOpen && !elements.empty();
    const int64_t firstElementFrom = closesEarlier ? m_elementFrom : data.from;
    if (!elementWasOpen || closesEarlier) {
        m_elementFrom = data.from;
    }
    const QString earlierWatch = m_watchedElement;
    std::optional<RemoteLine> remote;
    if (!isGoAhead && !m_lineToUser.isEmpty()) {
        if (!spoken || speech.begins) {
            remote = m_watchRoom.receiveLine(chunkText);
        }
    }
    if (!m_xmlTracker.hasOpenElements()) {
        m_watchedElement.clear();
    } else if (!elementWasOpen || closesEarlier) {
        m_watchedElement = remote ? remote->label : QString{};
    }
    if (closesEarlier && !earlierWatch.isEmpty()) {
        elements.front() = watchedTree(earlierWatch, std::move(elements.front()));
    }
    if (remote) {
        const size_t first = closesEarlier && !earlierWatch.isEmpty() ? 1 : 0;
        for (size_t i = first; i < elements.size(); ++i) {
            elements[i] = watchedTree(remote->label, std::move(elements[i]));
        }
    } else if (!isGoAhead && !earlierWatch.isEmpty()) {
        remote = RemoteLine{earlierWatch, chunkText.trimmed()};
    }
    if (remote) {
        m_observer.observeMudLine(MudLine{chunkText, MudLineMarkEnum::OTHER});
        LineFacts watched = placedFacts(remoteLineFacts(*remote, m_lineToUser));
        watched.xml = tailXmlSpans(plainXmlSpans(xmlSpans, m_lineToUser),
                                   chunkText,
                                   watched.plain.size());
        m_chunkFrame.hold(chunkText,
                          QuietTrafficEnum::OTHER,
                          mud_origin::kept([this,
                                            text = m_lineToUser,
                                            isGoAhead,
                                            elements = std::move(elements),
                                            firstElementFrom,
                                            xmlSpans = std::move(xmlSpans),
                                            facts = std::move(watched)](bool) {
                              if (!xmlSpans.empty()) {
                                  m_observer.observeTerminalSpans(text, {}, false, xmlSpans);
                              }
                              sendToUser(SendToUserSourceEnum::FromMud, text, isGoAhead);
                              publishXml(elements, firstElementFrom);
                              if (facts.plain.isEmpty()) {
                                  return;
                              }
                              logFacts(facts, false);
                          }));
        return;
    }
    // A room display is being read: its lines are nobody's reply.
    const bool inRoom = m_lineFlags.isRoom()
                        || (m_xmlMode != XmlModeEnum::NONE && m_xmlMode != XmlModeEnum::PROMPT);
    if (!isGoAhead && !inRoom && !spoken) {
        bool claimed = false;
        for (const XmlElement &xml : elements) {
            const XmlCategoryEnum category = toXmlCategory(xml.tag);
            claimed = claimed || category == XmlCategoryEnum::MOVEMENT
                      || category == XmlCategoryEnum::COMBAT;
        }
        if (!claimed) {
            QString plainLine = chunkText;
            if (auto made = plainMovementElement(plainLine)) {
                elements.push_back(std::move(*made));
            }
        }
    }
    QuietTrafficEnum traffic = QuietTrafficEnum::REPLY;
    if (!isGoAhead && !m_lineToUser.isEmpty()) {
        traffic = quietTrafficOf(inRoom,
                                 chunkText.trimmed(),
                                 elements,
                                 m_xmlTracker.openTags());
        // Speech inside a display is not the display.
        if (spoken && traffic == QuietTrafficEnum::ROOM) {
            traffic = QuietTrafficEnum::OTHER;
        }
    }
    const MudChunk chunk = m_chunkFrame.begin(data.type == TelnetDataEnum::Prompt,
                                              data.type == TelnetDataEnum::Backspace,
                                              chunkText,
                                              spoken && !speech.begins);
    if (chunk.pager.has_value()) {
        m_tradeLines.receivePager(*chunk.pager);
        m_itemTracker.receivePager(chunk.pager->percent);
        m_charTracker.receivePager(chunk.pager->percent);
        m_containerTracker.receivePager(chunk.pager->percent);
        m_whoisReader.receivePager(chunk.pager->percent);
        m_questionTracker.receivePager();
    }
    // What a player says or a room shows asks nothing. A held line is read when it is released.
    const bool asks = !speech.spoken && traffic != QuietTrafficEnum::OTHER;
    if (chunk.kind == MudChunkKindEnum::LINE && !chunk.held) {
        m_questionTracker.receiveLine(chunk.plain, asks);
    }
    const bool isRealPrompt = chunk.kind == MudChunkKindEnum::PROMPT;
    m_chunkIsPager = chunk.kind == MudChunkKindEnum::PAGER;
    LineFacts facts;
    const bool wantsFacts = !m_lineToUser.isEmpty() && !chunk.hidden
                            && chunk.kind != MudChunkKindEnum::TWIDDLER
                            && !chunk.plain.trimmed().isEmpty();
    if (chunk.kind == MudChunkKindEnum::PROMPT) {
        facts.tags.insert(LineTagEnum::PROMPT);
    } else if (chunk.kind == MudChunkKindEnum::PAGER) {
        facts.tags.insert(LineTagEnum::PAGER);
    }
    if (inRoom) {
        facts.tags.insert(LineTagEnum::ROOM);
        if (!m_descriptionSpans.empty()) {
            facts.tags.insert(LineTagEnum::ROOM_DESC);
        }
    }
    bool statLine = false;
    WhoisLineEnum whoisLine = WhoisLineEnum::NONE;
    const bool keeper = spoken
                        && isKeeperTell(chunk.plain,
                                        elements,
                                        m_xmlTracker.openElements(),
                                        m_roomContentsTracker);
    if (!isGoAhead && !m_lineToUser.isEmpty()) {
        const bool roomText = inRoom
                              || std::any_of(elements.begin(),
                                             elements.end(),
                                             [](const XmlElement &xml) {
                                                 return toXmlCategory(xml.tag)
                                                        == XmlCategoryEnum::ROOM;
                                             });
        m_observer.observeMudLine(MudLine{chunk.plain,
                                          keeper             ? MudLineMarkEnum::KEEPER
                                          : spoken           ? MudLineMarkEnum::OTHER
                                          : roomText         ? MudLineMarkEnum::ROOM
                                          : isAside(traffic) ? MudLineMarkEnum::OTHER
                                                             : MudLineMarkEnum::PLAIN});
    } else if (chunk.kind == MudChunkKindEnum::TWIDDLER) {
        m_observer.observeMudLine(MudLine{{}, MudLineMarkEnum::OTHER, true});
    }
    CharReplies charReplies;
    CharLineKindEnum charLineKind = CharLineKindEnum::NONE;
    if (!m_lineToUser.isEmpty()) {
        if (!isGoAhead && !spoken) {
            charReplies = m_charTracker.receiveLine(chunk.plain);
            charLineKind = m_charTracker.lastLineKind();
        }
        statLine = charLineKind == CharLineKindEnum::STAT;
        if (!chunk.hidden && !chunk.held) {
            if (!m_descriptionSpans.empty() || statLine || !xmlSpans.empty()) {
                m_observer.observeTerminalSpans(m_lineToUser,
                                                m_descriptionSpans,
                                                statLine,
                                                xmlSpans);
            }
            sendToUser(SendToUserSourceEnum::FromMud, m_lineToUser, isGoAhead);
        }
    }
    if (spoken) {
        readSpeech(chunk.plain, speech.tag, keeper);
    } else if (!m_lineToUser.isEmpty()) {
        QString tempStr = m_lineToUser;
        tempStr = normalizeStringCopy(tempStr.trimmed());
        // The side of the oldest move MUME has not answered yet, which is the move a refusal
        // on this line is about. Taken before the parser's own actions drop that move.
        QString moveDir;
        if (const CommandQueue &queue = getQueue();
            !queue.isEmpty() && isDirectionNESWUD(queue.head())) {
            moveDir = QString(QLatin1Char(lowercaseDirection(getDirection(queue.head()))[0]));
        }
        parseMudCommands(tempStr);

        // A fight's events are read off the text as well, and published as
        // MMapper.Combat.Event, which is what a client animates from: only the prose says
        // where a blow landed and how hard, and it carries the flights, bashes and deaths. The
        // <hit> and <miss> elements MUME brackets each blow with are still relayed below, and
        // feed a client's combat log and the participants they name. Read from the line as
        // the user sees it, colour removed but not otherwise normalised, so that a name keeps
        // the accents Room.Chars gives it and the two can be matched.
        const QString &plain = chunk.plain;
        // A fight line that is a refusal is MMapper.Char.Refused as well (below), so that a
        // frontend learns every refusal from that one package.
        const std::optional<CombatEvent> combatLine = parseCombatLine(plain);
        if (!isGoAhead) {
            publishCharReplies(charReplies);
        }
        if (auto combat = combatLine) {
            m_ownCastTracker.attribute(*combat);
            m_ownCastTracker.receiveEvent(*combat);
            m_observer.observeSentToUserCombat(*combat);
            tagCombat(facts, *combat);
        }
        // MUME's login: the name prompt, the pass phrase prompt and its refusals, for a
        // frontend that asks in a window of its own (MMapper.Session.State's `login`). Read
        // before the game state, so that the state that says "menu" for the name prompt
        // already says which prompt it is; and never in the game, where a line may end in
        // "password:" and mean nothing.
        if (!isInGame(m_observer.getGameState())) {
            if (const auto loginPrompt = m_loginTracker.receiveLine(plain)) {
                m_observer.observeLoginPrompt(*loginPrompt);
                facts.tags.insert(LineTagEnum::LOGIN);
            }
        }
        // A rent, camp rent or quit, or MUME's menu: the character has left the game with the
        // connection still open, which nothing in GMCP says. Prompts too, for "Account> ".
        if (const auto gameState = parseGameStateLine(plain)) {
            if (!isInGame(*gameState)) {
                publishTradeReplies(m_observer, m_tradeLines.receivePrompt());
            }
            m_observer.observeGameState(*gameState);
        }
        // The account menu, `list`'s characters and the menu's refusals. The `Account> ` prompt
        // comes as a line or glued to the next, so this reads every chunk, GO-AHEAD or not;
        // the rows are columns, so the line is not trimmed.
        {
            const AccountReplies account = m_accountTracker.receiveLine(plain);
            if (!account.empty() || m_accountTracker.reading()) {
                facts.tags.insert(LineTagEnum::ACCOUNT);
            }
            publishAccountReplies(account);
        }
        // Replies to the player's container commands: "Ok.", "*click*", a listing. A prompt
        // is not one, and ends the reply being gathered instead (below).
        if (!isGoAhead) {
            if (!isAside(traffic)) {
                m_itemCommands.receiveLine(plain);
            }
            {
                const std::vector<ContainerEvent> events = m_containerTracker.receiveLine(plain,
                                                                                          nowSecs);
                if (!events.empty()) {
                    facts.tags.insert(LineTagEnum::CONTAINER);
                }
                publishContainerEvents(events);
            }
            // The doors of the room: the answers to the player's door commands, which the
            // container tracker paired, and the lines that tell of a door by themselves. And
            // the refusals no other reader takes, a door's among them.
            {
                const int64_t now = nowSecs;
                for (const DoorReply &reply : m_containerTracker.takeDoorReplies()) {
                    facts.tags.insert(LineTagEnum::DOOR);
                    if (const auto doors = m_doorTracker.receiveDoorReply(reply, now)) {
                        m_observer.observeRoomDoors(*doors);
                    }
                    if (const auto refused = refusedFromDoorReply(reply)) {
                        m_observer.observeCharRefused(*refused);
                        facts.tags.insert(LineTagEnum::REFUSED);
                    }
                }
                if (const auto doors = m_doorTracker.receiveLine(plain, moveDir, now)) {
                    m_observer.observeRoomDoors(*doors);
                    facts.tags.insert(LineTagEnum::DOOR);
                }
                if (const auto consider = m_considerReader.receiveLine(plain)) {
                    m_observer.observeCharConsider(*consider);
                }
                if (const auto track = m_trackReader.receiveLine(plain)) {
                    m_observer.observeCharTrack(*track);
                }
                const auto need = parseNeedLine(plain);
                const bool endsSpeech = std::any_of(elements.begin(), elements.end(), isSpeech);
                const QuietTrafficEnum behindSpeech = endsSpeech
                                                          ? quietTrafficOf(inRoom,
                                                                           plain.trimmed(),
                                                                           withoutSpeech(elements),
                                                                           m_xmlTracker.openTags())
                                                          : traffic;
                if (!isAside(behindSpeech) && !(endsSpeech && plain.trimmed().isEmpty())) {
                    whoisLine = receiveWhoisLine(plain, behindSpeech, need);
                }
                if (need) {
                    m_observer.observeCharNeedLine(*need);
                }
                if (auto refused = refusalOfLine(plain, combatLine)) {
                    if (refused->action == QStringLiteral("move")) {
                        refused->dir = moveDir;
                    }
                    m_observer.observeCharRefused(*refused);
                    facts.tags.insert(LineTagEnum::REFUSED);
                }
                // Somebody asking to be grouped (MMapper.Room.HandRaised).
                if (const auto hand = parseHandRaised(plain)) {
                    m_observer.observeHandRaised(*hand);
                }
                m_roomContentsTracker.receiveLine(plain);
                if (const auto roomEvent = parseRoomEventLine(plain)) {
                    m_roomContentsTracker.receiveRoomEvent(*roomEvent);
                    m_observer.observeRoomEvent(*roomEvent);
                }
            }
            // What the player wears and carries: listings that name themselves in their first
            // line and end at a blank line or the prompt, and the one-line replies to wear,
            // remove, get, put, drop and give.
            {
                const std::vector<ItemBlock> blocks = m_itemTracker.receiveLine(plain);
                if (m_itemTracker.lastLineClaimed()) {
                    // The player's own listings are the inventory window's, not the Log's;
                    // another's (examine, look, peek) is a reply the player asked to read.
                    tagItemLine(facts, m_itemTracker.lastLineOwner());
                }
                publishItemBlocks(blocks);
            }
            if (const auto item = parseItemEvent(plain)) {
                m_itemCommands.receiveEvent(*item);
                m_observer.observeItemEvent(*item);
                facts.tags.insert(LineTagEnum::ITEM);
            }
            switch (charLineKind) {
            case CharLineKindEnum::STAT:
                facts.tags.insert(LineTagEnum::STAT);
                break;
            case CharLineKindEnum::SCORE:
                facts.tags.insert(LineTagEnum::SCORE);
                break;
            case CharLineKindEnum::INFO:
                facts.tags.insert(LineTagEnum::INFO);
                break;
            case CharLineKindEnum::NONE:
                break;
            }
            // Who follows the player and takes its orders: a bond made or ended, one left
            // behind or back. The answer to an `order` goes out at the prompt that ends it.
            if (const auto followers = m_followersTracker.receiveLine(plain, nowSecs)) {
                m_observer.observeCharFollowers(*followers);
                if (const auto charm = m_ownCastTracker.charmChange(*followers, plain.trimmed())) {
                    m_observer.observeSentToUserCombat(*charm);
                    tagCombat(facts, *charm);
                }
                facts.tags.insert(LineTagEnum::FOLLOWERS);
            }
            // Shops, guilds, inns and trophies, read the same way.
            publishTradeReplies(m_observer, m_tradeLines.receiveLine(plain));
            switch (m_tradeLines.lastLineKind()) {
            case TradeLineKindEnum::SHOP:
                facts.tags.insert(LineTagEnum::SHOP);
                break;
            case TradeLineKindEnum::GUILD:
                facts.tags.insert(LineTagEnum::GUILD);
                break;
            case TradeLineKindEnum::INN:
                facts.tags.insert(LineTagEnum::INN);
                break;
            case TradeLineKindEnum::TROPHIES:
                facts.tags.insert(LineTagEnum::TROPHIES);
                break;
            case TradeLineKindEnum::NONE:
                break;
            }
        }
    }
    if (data.type == TelnetDataEnum::Backspace) {
        if (const auto step = m_ownCastTracker.receiveTwiddler(data.line.getQByteArray())) {
            m_observer.observeSentToUserCombat(*step);
        }
    }
    if (isRealPrompt) {
        // Every prompt ends a listing, in XML mode and out of it; the pager line does not.
        publishItemBlocks(m_itemTracker.receivePrompt());
        publishCharReplies(m_charTracker.receivePrompt());
        m_doorTracker.receivePrompt();
        if (const auto followers = m_followersTracker.receivePrompt(nowSecs)) {
            m_observer.observeCharFollowers(*followers);
        }
        publishTradeReplies(m_observer, m_tradeLines.receivePrompt());
        publishAccountReplies(m_accountTracker.receivePrompt());
        // A line typed with echo off is not reported, so nothing would close the question.
        if (m_observer.isEchoOn()) {
            const auto question = m_questionTracker.receivePrompt(chunk.plain,
                                                                  asks && !chunk.hidden);
            if (question.has_value()) {
                m_observer.observeQuestion(*question);
            }
            publishQuestionOver();
        }
        if (const auto whois = m_whoisReader.receivePrompt()) {
            m_observer.observeCharWhois(*whois);
        }
    }

    // Published after the terminal output of the line that closed them, so a client can
    // line each element up against text it has already been given. An element opened on an
    // earlier line arrives with the line that finally closes it, not the one that began it.
    // What this line is to a look at a side waiting for its answer (MMapper.Room.Look): a line of
    // a room display, a fight's, MUME's own speech, movement, magic or weather, or text.
    const QString lookLine = chunk.plain.trimmed();
    LineKindEnum lookKind = LineKindEnum::TEXT;
    if (inRoom) {
        lookKind = LineKindEnum::ROOM;
    } else if (spoken) {
        lookKind = LineKindEnum::ASYNC;
    } else if (!isGoAhead && !lookLine.isEmpty() && parseCombatLine(chunk.plain).has_value()) {
        lookKind = LineKindEnum::COMBAT;
    }
    for (const XmlElement &xml : elements) {
        const mud_origin::Scope scope{
            mud_origin::placed(&xml == &elements.front() ? firstElementFrom : data.from, data.to)};
        if (!chunk.held) {
            m_observer.observeSentToUserXml(xml);
        }
        // The group's channel: a <tell> to the group.
        if (xml.tag == XmlTagEnum::TELL) {
            if (const auto group = parseGroupTell(plainTextOf(xml))) {
                m_observer.observeCommGroup(*group);
            }
        }
        // The socials and emotes of others, which MUME marks and the social table names.
        if (xml.tag == XmlTagEnum::SOCIAL) {
            for (const QString &socialLine :
                 plainTextOf(xml).split(QLatin1Char('\n'), Qt::SkipEmptyParts)) {
                if (const auto social = parseSocialLine(socialLine)) {
                    m_observer.observeRoomSocial(*social);
                }
            }
        }
        if (lookKind == LineKindEnum::TEXT && !lookLine.isEmpty()) {
            const QString elementText = plainTextOf(xml);
            const bool covers = !elementText.isEmpty()
                                && (elementText.contains(lookLine)
                                    || lookLine.contains(elementText));
            switch (toXmlCategory(xml.tag)) {
            case XmlCategoryEnum::ROOM:
                lookKind = LineKindEnum::ROOM;
                break;
            case XmlCategoryEnum::COMBAT:
                lookKind = covers ? LineKindEnum::COMBAT : lookKind;
                break;
            case XmlCategoryEnum::COMMUNICATION:
            case XmlCategoryEnum::MOVEMENT:
            case XmlCategoryEnum::MAGIC:
            case XmlCategoryEnum::PROGRESS:
                lookKind = covers ? LineKindEnum::ASYNC : lookKind;
                break;
            case XmlCategoryEnum::STATUS:
                lookKind = covers && xml.tag == XmlTagEnum::WEATHER ? LineKindEnum::ASYNC
                                                                    : lookKind;
                break;
            case XmlCategoryEnum::ENTITY:
            case XmlCategoryEnum::FORMATTING:
            case XmlCategoryEnum::UNKNOWN:
                break;
            }
        }
        // The room's description, whole, once its display has closed: what a frontend that
        // was spared it in the terminal (MMapper.Terminal.Filter) can still show. A snooped
        // room lies inside <snoop>, and is not reported.
        if (xml.tag == XmlTagEnum::ROOM || xml.tag == XmlTagEnum::DESCRIPTION) {
            const XmlElement *description = xml.tag == XmlTagEnum::DESCRIPTION ? &xml : nullptr;
            for (const XmlElement &child : xml.children) {
                if (child.tag == XmlTagEnum::DESCRIPTION) {
                    description = &child;
                }
            }
            if (description != nullptr) {
                TerminalHidden hidden;
                hidden.kind = TerminalHiddenEnum::ROOM_DESCRIPTION;
                hidden.text = line_text::plainOf(description->text);
                hidden.text.remove(QLatin1Char('\r'));
                while (hidden.text.endsWith(QLatin1Char('\n'))) {
                    hidden.text.chop(1);
                }
                if (m_serverId != INVALID_SERVER_ROOMID) {
                    hidden.roomId = m_serverId.asUint32();
                }
                if (!hidden.text.isEmpty()) {
                    m_observer.observeTerminalHidden(hidden);
                }
            }
        }
        // The door marks of a room display's exits line: "[north]", "(east)", "#up#".
        if (xml.tag == XmlTagEnum::EXITS) {
            if (const auto doors = m_doorTracker.receiveExitsLine(plainTextOf(xml), nowSecs)) {
                m_observer.observeRoomDoors(*doors);
            }
        }
        // The weather's prose, read once here: lightning seen, fog, frost, ice, snow lying,
        // storms and magic. The ground's state is complete at the prompt that ends a room
        // display, which comes after MMapper has moved the player, so it describes the room
        // MMapper.Map.Position has just named.
        const std::optional<WeatherLine> weather = parseWeatherElement(xml);
        if (weather.has_value()) {
            m_observer.observeWeatherLine(*weather);
            facts.tags.insert(LineTagEnum::WEATHER);
        }
        if (const auto ground = m_groundTracker.receive(xml, weather)) {
            m_observer.observeGround(*ground);
        }

        // The objects in the room, complete at the prompt that ends its display, like the
        // ground above. A prompt also ends any container reply being gathered, which goes
        // first, so that what it said is in the room's objects.
        if (xml.tag == XmlTagEnum::PROMPT && !m_chunkIsPager) {
            publishContainerEvents(m_containerTracker.receivePrompt(nowSecs));
            // A consider's level sentence that came without its advice.
            if (const auto consider = m_considerReader.receivePrompt()) {
                m_observer.observeCharConsider(*consider);
            }
            if (const auto track = m_trackReader.receivePrompt()) {
                m_observer.observeCharTrack(*track);
            }
            // The prompt coming back is the only sign the player's own spell went off.
            if (const auto done = m_ownCastTracker.receivePrompt()) {
                m_observer.observeSentToUserCombat(*done);
            }
        }
        if (xml.tag == XmlTagEnum::ROOM) {
            m_trackReader.receiveRoom();
        }
        const QString roomLines = (xml.tag == XmlTagEnum::ROOM
                                   && m_commonData.roomContents.has_value())
                                      ? m_commonData.roomContents->toQString()
                                      : QString{};
        if (auto contents = m_roomContentsTracker.receive(xml, roomLines, roomKey())) {
            m_containerTracker.decorate(*contents);
            std::ignore = m_containerTracker.takeChanged();
            m_itemCommands.receiveRoom(contents->seen);
            m_observer.observeRoomContents(*contents);
        } else if (xml.tag == XmlTagEnum::PROMPT && !m_chunkIsPager
                   && m_containerTracker.takeChanged()) {
            // A reply changed what is known about a container here: the room's objects are
            // published again, so that a frontend that subscribes later is told.
            RoomContentsSnapshot changed = m_containerTracker.current();
            changed.entered = false;
            m_observer.observeRoomContents(changed);
        }
    }
    if (!isGoAhead) {
        m_exitLooks.receiveLine(lookLine, lookKind);
    }
    if (isRealPrompt) {
        for (const ExitLook &look : m_exitLooks.receivePrompt()) {
            m_observer.observeExitLook(look);
        }
    }
    if (isRealPrompt) {
        // Finish after all listings and room snapshots at this prompt have been published.
        for (const auto &command : m_itemCommands.finish(true)) {
            m_observer.observeItemCommand(command);
        }
    }
    // The Log's record of the chunk, now that every reader has read it; a message of
    // communication MUME wraps over several lines is held until its element closes.
    bool commOpen = false;
    for (const XmlTagEnum tag : m_xmlTracker.openTags()) {
        commOpen = commOpen || toXmlCategory(tag) == XmlCategoryEnum::COMMUNICATION;
    }
    facts.text = m_lineToUser;
    facts.plain = chunk.plain;
    facts.from = data.from;
    facts.to = data.to;
    if (wantsFacts && whoisLine == WhoisLineEnum::NONE) {
        giveUpWhoisHead();
    }
    const bool wantsLog = wantsFacts && whoisLine != WhoisLineEnum::REPLY;
    const auto logParts =
        [this](const std::vector<SpeechPart> &parts, const bool wanted, const bool holdsHead) {
            for (const SpeechPart &part : parts) {
                if (!part.isLogged(wanted)) {
                    continue;
                }
                if (!holdsHead || part.always) {
                    logFacts(part.facts, part.commOpen);
                    continue;
                }
                for (LineFacts &record : m_lineTagger.finish(part.facts, part.commOpen)) {
                    m_whoisHeadFacts.push_back(std::move(record));
                }
            }
        };
    std::vector<SpeechPart> parts = splitAfterSpeech(facts, chunkText, xmlSpans, elements, commOpen);
    if (!chunk.held) {
        logParts(parts, wantsLog, whoisLine == WhoisLineEnum::HEAD);
    }
    if (chunk.held) {
        m_chunkFrame.hold(chunk,
                          traffic,
                          mud_origin::kept([this,
                                            text = m_lineToUser,
                                            spans = m_descriptionSpans,
                                            xmlSpans = std::move(xmlSpans),
                                            statLine,
                                            isGoAhead,
                                            asks,
                                            plain = chunk.plain,
                                            elements = std::move(elements),
                                            firstElementFrom,
                                            wantsLog,
                                            whoisHead = m_whoisHead,
                                            parts = std::move(parts),
                                            logParts](const bool answer) {
                              if (!isGoAhead) {
                                  m_questionTracker.receiveLine(plain, asks && !answer);
                              }
                              if (answer) {
                                  m_observer.observeQuietLine(plain);
                              } else if (!text.isEmpty()) {
                                  if (!spans.empty() || statLine || !xmlSpans.empty()) {
                                      m_observer.observeTerminalSpans(text,
                                                                      spans,
                                                                      statLine,
                                                                      xmlSpans);
                                  }
                                  sendToUser(SendToUserSourceEnum::FromMud, text, isGoAhead);
                              }
                              publishXml(elements, firstElementFrom);
                              const bool isWhois = whoisHead && *whoisHead;
                              logParts(parts, wantsLog && !answer && !isWhois, false);
                          }));
    }
    // Last of all: sig2_realPrompt, once every reader of this prompt has published.
    m_chunkFrame.end();
}

WhoisLineEnum MumeXmlParser::receiveWhoisLine(const QString &plain,
                                              const QuietTrafficEnum traffic,
                                              const std::optional<CharNeedLine> &need)
{
    const bool aside = (need && need->on)
                       || (traffic == QuietTrafficEnum::UNSURE
                           && (!m_whoisReader.headRead() || m_whoisReader.waiting()));
    const WhoisLineEnum line = m_whoisReader.receiveLine(plain, aside);
    if (line != WhoisLineEnum::NONE && m_whoisReader.atFirstLine()) {
        releaseWhoisHead();
    }
    if (line == WhoisLineEnum::HEAD && m_whoisHead == nullptr) {
        m_whoisHead = std::make_shared<bool>(false);
    } else if (line == WhoisLineEnum::REPLY && m_whoisHead != nullptr) {
        *m_whoisHead = true;
        m_whoisHead.reset();
        m_whoisHeadFacts.clear();
    }
    return line;
}

void MumeXmlParser::giveUpWhoisHead()
{
    m_whoisReader.giveUpHead();
    releaseWhoisHead();
}

void MumeXmlParser::releaseWhoisHead()
{
    m_whoisHead.reset();
    for (const LineFacts &record : std::exchange(m_whoisHeadFacts, {})) {
        observeFacts(record);
    }
}

QString MumeXmlParser::roomKey() const
{
    if (m_serverId != INVALID_SERVER_ROOMID) {
        return QString::number(m_serverId.asUint32());
    }
    // Without MUME's id, the room's name and description are the next best thing: they are
    // what MMapper matches rooms by as well.
    QString key;
    if (m_commonData.roomName.has_value()) {
        key = m_commonData.roomName->toQString();
    }
    if (m_commonData.roomDesc.has_value()) {
        key += QLatin1Char('\n') + m_commonData.roomDesc->toQString();
    }
    return key;
}

void MumeXmlParser::readSpeech(const QString &plain, const XmlTagEnum tag, const bool keeper)
{
    if (tag == XmlTagEnum::SOCIAL) {
        if (const auto hand = parseHandRaised(plain)) {
            m_observer.observeHandRaised(*hand);
        }
    }
    if (keeper) {
        publishTradeReplies(m_observer, m_tradeLines.receiveLine(plain));
    }
}

void MumeXmlParser::publishContainerEvents(const std::vector<ContainerEvent> &events)
{
    for (const ContainerEvent &event : events) {
        m_observer.observeContainerEvent(event);
    }
}

void MumeXmlParser::publishItemBlocks(const std::vector<ItemBlock> &blocks)
{
    for (const ItemBlock &block : blocks) {
        m_itemCommands.receiveBlock(block);
        m_observer.observeItemBlock(block);
    }
}

void MumeXmlParser::publishAccountReplies(const AccountReplies &replies)
{
    for (const AccountMenu &menu : replies.menus) {
        m_observer.observeAccountMenu(menu);
    }
    for (const AccountChars &chars : replies.lists) {
        m_observer.observeAccountChars(chars);
    }
    for (const AccountReply &reply : replies.replies) {
        m_observer.observeAccountReply(reply);
    }
}

void MumeXmlParser::publishCharReplies(const CharReplies &replies)
{
    for (const CharStat &stat : replies.stats) {
        m_observer.observeCharStat(stat);
    }
    for (const CharScore &score : replies.scores) {
        m_observer.observeCharScore(score);
    }
    for (const CharBurden &burden : replies.burdens) {
        m_observer.observeCharBurden(burden);
    }
    // After the `stat` or sheet that stated it.
    for (const CharWimpy &wimpy : replies.wimpies) {
        m_observer.observeCharWimpy(wimpy);
    }
    for (const CharImproved &improved : replies.improved) {
        m_observer.observeCharImproved(improved);
    }
    for (const CharLanguages &languages : replies.languages) {
        m_observer.observeCharLanguages(languages);
    }
}

bool MumeXmlParser::element(const QString &line)
{
    using namespace char_consts;
    const auto length = line.length();

    if (line.startsWith("movement")) {
        m_chunkFrame.noteQuietMoved();
    } else if (line.startsWith("/room") && !m_lineFlags.isSnoop()) {
        m_chunkFrame.noteQuietRoom();
    }

    // The attributes of this tag are parsed by parseXmlAttributes(), which
    // XmlElementTracker feeds to the frontend. The room state machine below has never
    // needed them, so only <link>'s are parsed here.

    // <link href="...">text</link> is passed on to the user as an OSC 8 hyperlink.
    if (line == "/link") {
        m_lineToUser.append(QStringLiteral("\x1B]8;;\x1B\\"));
        return true;
    }
    if (line == "link" || line.startsWith("link ")) {
        for (const auto &[key, value] : parseXmlAttributes(line)) {
            if (key != "href") {
                continue;
            }
            const auto latin1 = QString::fromLatin1(value.data(),
                                                    static_cast<qsizetype>(value.size()));
            const QString href = entities::decode(entities::EncodedString{latin1});
            // URLs are printable ASCII (RFC 3986); this also keeps C0/C1 controls out of the OSC.
            const bool isPrintableAscii = std::all_of(href.begin(), href.end(), [](const QChar qc) {
                return qc.unicode() > 0x20 && qc.unicode() < 0x7F;
            });
            if (!href.isEmpty() && isPrintableAscii) {
                m_lineToUser.append(QStringLiteral("\x1B]8;;") + href + QStringLiteral("\x1B\\"));
            }
            break;
        }
        return true;
    }

    switch (m_xmlMode) {
    case XmlModeEnum::NONE:
        if (length > 0) {
            switch (line.front().unicode()) {
            case C_SLASH:
                if (line.startsWith("/snoop")) {
                    m_lineFlags.remove(LineFlagEnum::SNOOP);

                } else if (line.startsWith("/status")) {
                    m_lineFlags.remove(LineFlagEnum::STATUS);

                } else if (line.startsWith("/weather")) {
                    m_lineFlags.remove(LineFlagEnum::WEATHER);
                    // Certain weather events happen on ticks

                } else if (line.startsWith("/xml")) {
                    sendToUser(SendToUserSourceEnum::FromMMapper,
                               "[MMapper] Mapper cannot function without XML mode\n");
                    getQueue().clear();
                    m_lineFlags.clear();
                    resetReaders(ResetReason::XML_LOST);
                }
                break;
            case 'p':
                if (line.startsWith("prompt")) {
                    m_xmlMode = XmlModeEnum::PROMPT;
                    m_lineFlags.insert(LineFlagEnum::PROMPT);
                    m_commonData.lastPrompt = emptyByteArray;
                }
                break;
            case 'e':
                if (line.startsWith("exits")) {
                    m_commonData.exits
                        = nullString; // Reset string since payload can be from the 'exit' command
                    m_xmlMode = XmlModeEnum::EXITS;
                    m_lineFlags.insert(LineFlagEnum::EXITS);
                }
                break;
            case 'r':
                if (line.startsWith("room")) {
                    m_xmlMode = XmlModeEnum::ROOM;
                    m_lineFlags.insert(LineFlagEnum::ROOM);
                    if (!m_lineFlags.isSnoop()) {
                        m_descriptionReady = false;
                        m_exitsReady = false;
                        m_commonData.exits = nullString;
                        m_stringBuffer = nullString;
                        m_commonData.roomContents.reset();
                    }
                }
                break;
            case 'w':
                if (line.startsWith("weather")) {
                    m_lineFlags.insert(LineFlagEnum::WEATHER);
                }
                break;
            case 's':
                if (line.startsWith("status")) {
                    m_lineFlags.insert(LineFlagEnum::STATUS);

                } else if (line.startsWith("snoop")) {
                    m_lineFlags.insert(LineFlagEnum::SNOOP);
                }
                break;
            }
        }
        break;

    case XmlModeEnum::ROOM:
        if (length > 0) {
            switch (line.front().unicode()) {
            case 'e':
                if (line.startsWith("exits")) {
                    m_xmlMode = XmlModeEnum::EXITS;
                    m_lineFlags.insert(LineFlagEnum::EXITS);
                    if (!m_lineFlags.isSnoop()) {
                        m_commonData.exits
                            = nullString; // Reset string since payload can be from the 'exit' command
                        m_descriptionReady = true;
                    }
                }
                break;
            case 'n':
                if (line.startsWith("name")) {
                    m_xmlMode = XmlModeEnum::NAME;
                    m_lineFlags.insert(LineFlagEnum::NAME);
                }
                break;
            case 'd':
                if (line.startsWith("description")) {
                    m_xmlMode = XmlModeEnum::DESCRIPTION;
                    m_lineFlags.insert(LineFlagEnum::DESCRIPTION);
                }
                break;
            case 't': // terrain tag only comes up in blindness or fog
                if (line.startsWith("terrain")) {
                    m_xmlMode = XmlModeEnum::TERRAIN;
                    m_lineFlags.insert(LineFlagEnum::TERRAIN);
                }
                break;
            case 'h': // Gods have an "Obvious exits" header
                if (line.startsWith("header")) {
                    m_xmlMode = XmlModeEnum::HEADER;
                    m_lineFlags.insert(LineFlagEnum::HEADER);
                    if (!m_lineFlags.isSnoop()) {
                        m_descriptionReady = true;
                    }
                }
                break;
            case C_SLASH:
                if (line.startsWith("/room")) {
                    m_xmlMode = XmlModeEnum::NONE;
                    m_lineFlags.remove(LineFlagEnum::ROOM);
                    if (!m_lineFlags.isSnoop()) {
                        m_commonData.roomContents = mmqt::makeRoomContents(m_stringBuffer);
                        m_descriptionReady = true;
                    }
                }
                break;
            }
        }
        break;
    case XmlModeEnum::NAME:
        if (line.startsWith("/name")) {
            m_xmlMode = XmlModeEnum::ROOM;
            m_lineFlags.remove(LineFlagEnum::NAME);
        }
        break;
    case XmlModeEnum::DESCRIPTION:
        if (length > 0) {
            switch (line.front().unicode()) {
            case C_SLASH:
                if (line.startsWith("/description")) {
                    m_xmlMode = XmlModeEnum::ROOM;
                    m_lineFlags.remove(LineFlagEnum::DESCRIPTION);
                }
                break;
            }
        }
        break;
    case XmlModeEnum::EXITS:
        if (length > 0) {
            switch (line.front().unicode()) {
            case C_SLASH:
                if (line.startsWith("/exits")) {
                    if (!m_lineFlags.isSnoop()) {
                        std::ostringstream os;
                        parseExits(os);
                        sendRoomExits(os.str());
                        m_exitsReady = true;
                    }
                    m_lineFlags.remove(LineFlagEnum::EXITS);
                    m_xmlMode = (m_lineFlags.contains(LineFlagEnum::ROOM) ? XmlModeEnum::ROOM
                                                                          : XmlModeEnum::NONE);
                }
                break;
            }
        }
        break;
    case XmlModeEnum::PROMPT:
        if (length > 0) {
            switch (line.front().unicode()) {
            case C_SLASH:
                if (line.startsWith("/prompt")) {
                    m_xmlMode = XmlModeEnum::NONE;
                    m_lineFlags.remove(LineFlagEnum::PROMPT);
                    m_commonData.overrideSendPrompt = false;

                    if (m_eventReady) {
                        move();
                    }
                }
                break;
            }
        }
        break;
    case XmlModeEnum::TERRAIN:
        if (length > 0) {
            switch (line.front().unicode()) {
            case C_SLASH:
                if (line.startsWith("/terrain")) {
                    m_xmlMode = XmlModeEnum::ROOM;
                    m_lineFlags.remove(LineFlagEnum::TERRAIN);
                }
                break;
            }
        }
        break;
    case XmlModeEnum::HEADER:
        if (length > 0) {
            switch (line.front().unicode()) {
            case C_SLASH:
                if (line.startsWith("/header")) {
                    m_xmlMode = XmlModeEnum::ROOM;
                    m_lineFlags.remove(LineFlagEnum::HEADER);
                }
                break;
            }
        }
        break;
    }

    return true;
}

void MumeXmlParser::appendToLine(QString &ch)
{
    // As characters() reads the flags: a prompt, the exits and the name come before the
    // description. A snooped room's is somebody else's output, and left alone.
    const bool description = m_lineFlags.isDescription() && !m_lineFlags.isPrompt()
                             && !m_lineFlags.isExits() && !m_lineFlags.isName()
                             && !m_lineFlags.isSnoop();
    const qsizetype start = m_lineToUser.size();
    m_lineToUser.append(characters(ch));
    const qsizetype length = m_lineToUser.size() - start;
    if (description && length > 0) {
        m_descriptionSpans.push_back(TerminalSpan{start, length});
    }
}

QString MumeXmlParser::characters(QString &ch)
{
    if (ch.isEmpty()) {
        return ch;
    }

    // replace > and < chars
    decodeXmlEntities(ch);

    QString toUser;

    const XmlModeEnum mode = std::invoke([this]() -> XmlModeEnum {
        if (m_lineFlags.isPrompt()) {
            return XmlModeEnum::PROMPT;
        } else if (m_lineFlags.isExits()) {
            return XmlModeEnum::EXITS;
        } else if (m_lineFlags.isName()) {
            return XmlModeEnum::NAME;
        } else if (m_lineFlags.isDescription()) {
            return XmlModeEnum::DESCRIPTION;
        } else if (m_lineFlags.isRoom()) {
            return XmlModeEnum::ROOM;
        }
        return m_xmlMode;
    });

    switch (mode) {
    case XmlModeEnum::NONE:  // non room info
        if (!ch.isEmpty()) { // an empty one is the standard end of a description
            m_lineFlags.insert(LineFlagEnum::NONE);
            toUser.append(ch);
        }
        break;

    case XmlModeEnum::ROOM: // dynamic line
        if (!m_descriptionReady && !m_lineFlags.isSnoop()) {
            // REVISIT: Ask a Vala to build GMCP Room.Objects so we can use that and Room.Chars
            m_stringBuffer += ch;
        }
        toUser.append(ch);
        break;

    case XmlModeEnum::NAME:
        toUser.append(ch);
        break;

    case XmlModeEnum::DESCRIPTION: // static line
        toUser.append(ch);
        break;

    case XmlModeEnum::EXITS:
        if (m_lineFlags.isSnoop()) {
            toUser.append(ch);
        } else {
            m_commonData.exits += ch;
        }
        break;

    case XmlModeEnum::PROMPT:
        // Store prompts in case an internal command is executed
        m_commonData.lastPrompt += ch;
        toUser.append(ch);
        break;

    case XmlModeEnum::HEADER:
    case XmlModeEnum::TERRAIN:
    default:
        toUser.append(ch);
        break;
    }

    return toUser;
}

void MumeXmlParser::setMove(const CommandEnum move)
{
    m_move = move;
}

void MumeXmlParser::move()
{
    m_descriptionReady = false;
    m_eventReady = false;

    // non-standard end of description parsed (blindness, fog, dark or so ...)
    if (!m_commonData.roomName.has_value()) {
        m_commonData.roomContents.reset();
        m_commonData.roomDesc.reset();
    }

    // Where MUME says the player is: its own room id and what Room.Info (or the room display)
    // named, never a mapped room (MMapper.Map.Position).
    RoomPosition position;
    position.serverId = m_serverId;
    position.name = m_commonData.roomName.value_or(RoomName{}).toQString();
    position.area = m_commonData.roomArea.value_or(RoomArea{}).toQString();
    position.terrain = m_commonData.terrain;
    position.exits = m_commonData.roomExits;
    if (m_commonData.roomDesc.has_value()) {
        position.description = m_commonData.roomDesc->toQString();
        position.descriptionShown = true;
    }
    position.moved = m_move;
    {
        const QString lowered = position.name.trimmed().toLower();
        const bool blindLine = lowered.startsWith("it is pitch black")
                               || lowered.startsWith("you just see a dense fog");
        const PromptFlagsType &prompt = m_commonData.promptFlags;
        const bool darkPrompt = prompt.isValid() && prompt.isDark();
        const bool heavyFog = prompt.isValid() && prompt.getFogType() == PromptFogEnum::HEAVY_FOG;
        position.canSee = !position.name.isEmpty() && !blindLine && !darkPrompt && !heavyFog;
    }
    m_observer.observeRoomPosition(position);

    auto &queue = getQueue();
    if (!queue.isEmpty()) {
        const CommandEnum c = queue.dequeue();
        if (c != m_move) {
            MMLOG() << "[XML parser] move " << getUppercase(m_move) << " doesn't match command "
                    << getUppercase(c);
            queue.clear();
        }
    }

    setMove(CommandEnum::LOOK);
}

void MumeXmlParser::parseMudCommands(const QString &str)
{
    // REVISIT: Add XML tag-based actions that match on a given LineFlag
    const auto stdString = mmqt::toStdStringUtf8(str);
    if (evalActionMap(StringView{stdString})) {
        return;
    }
}
