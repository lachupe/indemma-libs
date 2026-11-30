#pragma once
// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2019 The MMapper Authors
// Author: Ulf Hermann <ulfonk_mennhar@gmx.de> (Alve)
// Author: Marek Krejza <krejza@gmail.com> (Caligor)
// Author: Nils Schimmelmann <nschimme@gmail.com> (Jahara)

#include "../configuration/configuration.h"
#include "../global/AnsiOstream.h"
#include "../global/StringView.h"
#include "../global/TextUtils.h"
#include "../map/CommandId.h"
#include "../map/PromptFlags.h"
#include "../map/mmapper2room.h"
#include "../proxy/telnetfilter.h"
#include "Action.h"
#include "CommandQueue.h"
#include "mumeproto/RoomPosition.h"
#include "mumeproto/SendToUserSourceEnum.h"

#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <ostream>
#include <string>
#include <vector>

#include <QObject>
#include <QString>

class GameObserver;
class MumeClock;

struct NODISCARD AbstractParserOutputs
{
public:
    virtual ~AbstractParserOutputs();

public:
    // sent to MudTelnet
    void onSendToMud(const QString &msg) { virt_onSendToMud(msg); }
    // sent to UserTelnet
    void onSendToUser(const SendToUserSourceEnum source, const QString &msg, const bool goAhead)
    {
        virt_onSendToUser(source, msg, goAhead);
    }
    // sent to the log
    void onLog(const QString &mod, const QString &msg) { virt_onLog(mod, msg); }

private:
    virtual void virt_onSendToMud(const QString &) = 0;
    virtual void virt_onSendToUser(SendToUserSourceEnum source, const QString &, bool goAhead) = 0;
    virtual void virt_onLog(const QString &mod, const QString &msg) = 0;
};

struct NODISCARD ParserCommonData final
{
public:
    QString exits; // nullString
    /// The exits of the last Room.Info.
    RoomInfoExits roomExits{};
    PromptFlagsType promptFlags;
    RoomTerrainEnum terrain = RoomTerrainEnum::UNDEFINED;

    // REVISIT: Is there any point to having a distinction between null and empty?
    std::optional<RoomArea> roomArea;
    std::optional<RoomName> roomName;
    std::optional<RoomDesc> roomDesc;
    std::optional<RoomContents> roomContents;

public:
    QString lastPrompt;
    /// The movement commands sent that MUME has not answered yet.
    CommandQueue queue;
    bool overrideSendPrompt = false;
};

class NODISCARD_QOBJECT ParserCommon : public QObject
{
    Q_OBJECT

protected:
    MumeClock &m_mumeClock;
    AbstractParserOutputs &m_outputs;
    ParserCommonData &m_commonData;

protected:
    explicit ParserCommon(QObject *const parent,
                          MumeClock &mumeClock,
                          AbstractParserOutputs &outputs,
                          ParserCommonData &commonData)
        : QObject{parent}
        , m_mumeClock{mumeClock}
        , m_outputs{outputs}
        , m_commonData{commonData}
    {}

protected:
    NODISCARD CommandQueue &getQueue() { return m_commonData.queue; }

protected:
    void log(const QString &a, const QString &b) { m_outputs.onLog(a, b); }

public:
    void sendToUser(const SendToUserSourceEnum source, const QString &s, const bool goAhead)
    {
        m_outputs.onSendToUser(source, s, goAhead);
    }

    void sendToUser(const SendToUserSourceEnum source, const QByteArray &arr)
    {
        sendToUser(source, QString::fromUtf8(arr), false);
    }
    void sendToUser(const SendToUserSourceEnum source, const std::string_view s)
    {
        sendToUser(source, mmqt::toQStringUtf8(s));
    }
    void sendToUser(SendToUserSourceEnum source, std::nullptr_t) = delete;
    void sendToUser(const SendToUserSourceEnum source, const char *const s)
    {
        if (s == nullptr) {
            throw std::invalid_argument("s");
        }
        sendToUser(source, std::string_view{s});
    }
    void sendToUser(const SendToUserSourceEnum source, const QString &s)
    {
        sendToUser(source, s, false);
    }

public:
    /// MUME's last prompt again, or "?>" before MUME has sent one.
    void sendPromptToUser();
};

class MumeXmlParserBase : public ParserCommon
{
private:
    ActionRecordMap m_actionMap;

protected:
    explicit MumeXmlParserBase(QObject *const parent,
                               MumeClock &mumeClock,
                               AbstractParserOutputs &outputs,
                               ParserCommonData &parserCommonData)
        : ParserCommon{parent, mumeClock, outputs, parserCommonData}
    {
        initActionMap();
    }
    ~MumeXmlParserBase() override;

private:
    void initActionMap();

protected:
    void parseExits(std::ostream &);
    NODISCARD bool evalActionMap(StringView line);

public:
    // accesses m_lastPrompt and m_queue,
    // but it's also only called from the proxy.
    void onReset();
};

/// The player's input on its way to MUME: every line goes to MUME as it is, and the movement
/// commands are counted for the parser.
// TODO: rename this to UserInputParser
class NODISCARD_QOBJECT AbstractParser final : public ParserCommon
{
    Q_OBJECT

public:
    explicit AbstractParser(MumeClock &,
                            QObject *parent,
                            AbstractParserOutputs &outputs,
                            ParserCommonData &commonData);
    ~AbstractParser() override;

    void doMove(CommandEnum cmd);

private:
    NODISCARD bool parseSimpleCommand(const QString &str);

private:
    void sendToMud(const QByteArray &msg) = delete;
    void sendToMud(const QString &msg) { m_outputs.onSendToMud(msg); }

public slots:
    void slot_parseNewUserInput(const TelnetData &);
};

NODISCARD extern QString normalizeStringCopy(QString str);
