#pragma once
// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2019 The MMapper Authors
// Author: Ulf Hermann <ulfonk_mennhar@gmx.de> (Alve)
// Author: Marek Krejza <krejza@gmail.com> (Caligor)
// Author: Nils Schimmelmann <nschimme@gmail.com> (Jahara)

#include "../global/Charset.h"
#include "../global/Signal2.h"
#include "../map/CommandId.h"
#include "../map/PromptFlags.h"
#include "../observer/gameobserver.h"
#include "mumetext/AccountLines.h"
#include "mumetext/CharConsider.h"
#include "mumetext/CharFollowers.h"
#include "mumetext/CharLines.h"
#include "mumetext/CharNeeds.h"
#include "mumetext/CharRefused.h"
#include "mumetext/ChunkFrame.h"
#include "mumetext/CombatLines.h"
#include "mumetext/CommGroup.h"
#include "mumetext/ContainerLines.h"
#include "mumetext/ExitLooks.h"
#include "mumetext/ItemLines.h"
#include "LineFlags.h"
#include "mumetext/LineReader.h"
#include "mumetext/LineTags.h"
#include "mumetext/LoginLines.h"
#include "mumetext/RoomContents.h"
#include "mumetext/RoomDoors.h"
#include "mumetext/RoomSocial.h"
#include "mumetext/TradeLines.h"
#include "mumetext/WeatherLines.h"
#include "mumetext/XmlElementTracker.h"
#include "abstractparser.h"

#include <optional>
#include <string_view>

#include <QByteArray>
#include <QString>
#include <QtCore/QFile>
#include <QtCore>
#include <QtGlobal>
class GmcpMessage;
class JsonObj;
class MumeClock;
class QFile;
class QObject;
struct TelnetData;

enum class NODISCARD XmlModeEnum : uint8_t {
    NONE,
    ROOM,
    NAME,
    DESCRIPTION,
    EXITS,
    PROMPT,
    TERRAIN,
    HEADER
};

/// Publishes what a TradeLinesTracker read, in the order of the packages: the shops' lists and
/// deals, the guilds, the inns, the trophies.
void publishTradeReplies(GameObserver &observer, const TradeReplies &replies);

/// mumetext's ChunkFrame reports the pager, the end of a quiet command's window and the real
/// prompt to a listener; this one passes them to the GameObserver (sig2_pager, sig2_quietEnded,
/// sig2_realPrompt).
class NODISCARD ObserverChunkListener final : public ChunkFrameListener
{
private:
    GameObserver &m_observer;

public:
    explicit ObserverChunkListener(GameObserver &observer)
        : m_observer{observer}
    {}
    void onPager(const PagerLine &pager) override;
    void onQuietEnded() override;
    void onRealPrompt() override;
};

class NODISCARD_QOBJECT MumeXmlParser final : public MumeXmlParserBase
{
    Q_OBJECT

private:
    XmlModeEnum m_xmlMode = XmlModeEnum::NONE;
    LineFlags m_lineFlags{};
    QString m_lineToUser;
    /// The parts of m_lineToUser that are the room's description, which a frontend may ask to
    /// be spared (MMapper.Terminal.Filter). The user's telnet is sent the whole line.
    std::vector<TerminalSpan> m_descriptionSpans;
    QString m_tempCharacters;
    QString m_tempTag;
    QString m_stringBuffer;
    /// Reassembles the tags this parser strips out of the stream into whole elements, which
    /// are handed to the GameObserver. The room state machine above is unaffected by it.
    XmlElementTracker m_xmlTracker;
    /// The ground where the body stands, followed through the room displays and the weather
    /// lines after them. See GroundTracker.
    GroundTracker m_groundTracker;
    /// The objects lying in the room, from each room display's dynamic lines less the people
    /// Room.Chars names. See RoomContentsTracker.
    RoomContentsTracker m_roomContentsTracker;
    /// The player's container commands paired with MUME's replies, and what those said about
    /// each container. See ContainerTracker.
    ContainerTracker m_containerTracker;
    /// The listings of what the player wears and carries, of their containers, and of what
    /// someone looked at wears. See ItemBlockTracker.
    ItemBlockTracker m_itemTracker;
    /// MUME's replies to `stat`, `score` and `info`: the character's figures GMCP does not carry.
    /// See CharLinesTracker.
    CharLinesTracker m_charTracker;
    /// The creatures that follow the player and take its orders, and the answers to `order`.
    /// See CharFollowersTracker.
    CharFollowersTracker m_followersTracker;
    /// The doors of the current room as MUME told the player. See RoomDoorTracker.
    RoomDoorTracker m_doorTracker;
    /// MUME's answers to `look <side>`, paired with the looks. See ExitLookTracker.
    ExitLookTracker m_exitLooks;
    /// See AccountLinesTracker.
    AccountLinesTracker m_accountTracker;
    /// See LoginLinesTracker.
    LoginLinesTracker m_loginTracker;
    ItemCommandTracker m_itemCommands;
    /// The reply to the last `consider` sent, until its verdict comes (MMapper.Char.Consider).
    ConsiderReader m_considerReader;
    /// MUME's replies at shops, guilds and inns and to `trop`. See TradeLinesTracker.
    TradeLinesTracker m_tradeLines;
    /// What the chunk frame reports, passed on to the GameObserver.
    ObserverChunkListener m_chunkListener;
    /// What each chunk of MUME's output is (a line, the pager, the real prompt, a twiddler),
    /// the pager, and the quiet command's window. See ChunkFrame.
    ChunkFrame m_chunkFrame;
    /// Every line reader above and below, in one list: the player's commands go to each, and a
    /// ResetReason resets each that declares it.
    LineReaders m_readers;
    /// Joins a message of communication over several lines into one record for the Log.
    LineTagger m_lineTagger;
    /// The chunk being parsed was the pager line, not a prompt.
    bool m_chunkIsPager = false;
    /// When the player's own spell goes off, which MUME marks only by sending the prompt
    /// again. See OwnCastTracker.
    OwnCastTracker m_ownCastTracker;
    Signal2Lifetime m_lifetime;
    CommandEnum m_move = CommandEnum::NONE;
    ServerRoomId m_serverId = INVALID_SERVER_ROOMID;
    bool m_readingTag = false;
    bool m_exitsReady = false;
    bool m_descriptionReady = false;
    bool m_eventReady = false;
    GameObserver &m_observer;

private:
public:
    explicit MumeXmlParser(MumeClock &,
                           GameObserver &,
                           QObject *parent,
                           AbstractParserOutputs &outputs,
                           ParserCommonData &parserCommonData);
    ~MumeXmlParser() final;

private:
    void parse(const TelnetData &, bool isGoAhead);

public:
    void slot_parseNewMudInput(const TelnetData &data);
    void slot_parseGmcpInput(const GmcpMessage &msg);

private:
    void parseMudCommands(const QString &str);
    /// A string on its way to MUME: one command for each line, to every reader.
    void receiveSent(const QString &text);
    /// Resets every reader that declares `reason`, in one place.
    void resetReaders(ResetReason reason);
    /// Tells the GameObserver of the item commands that began or ended.
    void publishItemCommands();
    NODISCARD QString characters(QString &ch);
    /// Appends what characters() makes of `ch` to m_lineToUser, noting a room's description.
    void appendToLine(QString &ch);
    NODISCARD bool element(const QString &);
    void setMove(CommandEnum dir);
    void move();
    void parseGmcpCharVitals(const JsonObj &obj);
    void parseGmcpEventMoved(const JsonObj &obj);
    void parseGmcpRoomInfo(const JsonObj &obj);
    /// Which room the room display is of, for keeping container state per room.
    NODISCARD QString roomKey() const;
    void publishContainerEvents(const std::vector<ContainerEvent> &events);
    void publishItemBlocks(const std::vector<ItemBlock> &blocks);
    void publishCharReplies(const CharReplies &replies);
    void publishAccountReplies(const AccountReplies &replies);
};
