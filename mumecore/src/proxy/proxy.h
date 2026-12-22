#pragma once
// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2019 The MMapper Authors
// Author: Ulf Hermann <ulfonk_mennhar@gmx.de> (Alve)
// Author: Marek Krejza <krejza@gmail.com> (Caligor)
// Author: Nils Schimmelmann <nschimme@gmail.com> (Jahara)

#include "../global/AnsiOstream.h"
#include "../global/Signal2.h"
#include "../global/WeakHandle.h"
#include "../global/io.h"
#include "TaggedBytes.h"
#include "mumeproto/GmcpMessage.h"
#include "mumeproto/SendToUserSourceEnum.h"
#include "mumeproto/gameobserver.h"

#include <memory>
#include <sstream>

#include <QByteArray>
#include <QObject>
#include <QScopedPointer>
#include <QString>
#include <QtCore>
#include <QtGlobal>

class AbstractParser;
class AbstractSocket;
class ConnectionListener;
class MpiFilter;
class MpiFilterToMud;
class MudTelnet;
class MumeClock;
class MudSocket;
class MumeXmlParser;
class TelnetLineFilter;
class UserTelnet;

struct AbstractParserOutputs;
struct AnsiWarningMessage;
struct GameTime;
struct MpiFilterOutputs;
struct MudTelnetOutputs;
struct MumeSocketOutputs;
struct ParserCommonData;
struct UserTelnetOutputs;

class NODISCARD_QOBJECT Proxy final : public QObject
{
    Q_OBJECT

private:
    io::buffer<(1 << 13)> m_buffer;
    WeakHandleLifetime<Proxy> m_weakHandleLifetime{*this};

    MumeClock &m_mumeClock;
    GameObserver &m_gameObserver;
    ConnectionListener &m_listener;
    std::unique_ptr<AbstractSocket> m_userSocket;

private:
    class UserSocket;
    struct UserSocketOutputs;
    struct NODISCARD Pipeline final
    {
    public:
        struct NODISCARD Outputs final
        {
            struct NODISCARD User final
            {
                std::unique_ptr<UserSocketOutputs> userSocketOutputs;
                std::unique_ptr<UserTelnetOutputs> userTelnetOutputs;
            };
            struct NODISCARD Mud final
            {
                std::unique_ptr<MumeSocketOutputs> mudSocketOutputs;
                std::unique_ptr<MudTelnetOutputs> mudTelnetOutputs;
                std::unique_ptr<MpiFilterOutputs> mpiFilterOutputs;
            };
            std::unique_ptr<AbstractParserOutputs> parserXmlOutputs;
            User user;
            Mud mud;
        };
        Outputs outputs;
        struct NODISCARD Apis final
        {
            std::optional<Signal2Lifetime> sendToUserLifetime;
        };
        Apis apis;

        struct NODISCARD Common final
        {
            std::unique_ptr<ParserCommonData> parserCommonData;
        };
        Common common;

    public: // from user: Sock -> Telnet -> LineFilter -> Parser
        struct NODISCARD User final
        {
            std::unique_ptr<UserSocket> userSocket;
            std::unique_ptr<UserTelnet> userTelnet;
            std::unique_ptr<TelnetLineFilter> userTelnetFilter;
            std::unique_ptr<AbstractParser> userParser;
        };
        User user;

    public: // from mud: Sock -> Telnet -> LineFilter -> Mpi -> Parser
        struct NODISCARD Mud final
        {
            std::unique_ptr<MudSocket> mudSocket;
            std::unique_ptr<MudTelnet> mudTelnet;
            std::unique_ptr<TelnetLineFilter> mudTelnetFilter;
            std::unique_ptr<MpiFilter> mpiFilterFromMud;
            std::unique_ptr<MpiFilterToMud> mpiFilterToMud;
            std::unique_ptr<MumeXmlParser> mudParser;
        };
        Mud mud;

    public:
    };

private:
    std::unique_ptr<Pipeline> m_pipeline;
    // REVISIT: This might be in the wrong spot; it's not part of the pipeline
    // because it's intended for sendXXX within the lifetime of this object.
    Signal2Lifetime m_lifetime;

    enum class NODISCARD ServerStateEnum {
        Initialized,
        Offline,
        Connecting,
        Connected,
        Disconnecting,
        Disconnected,
        Error,
    };

    ServerStateEnum m_serverState = ServerStateEnum::Initialized;

public:
    NODISCARD static QPointer<Proxy> allocInit(MumeClock &,
                                               GameObserver &,
                                               std::unique_ptr<AbstractSocket>,
                                               ConnectionListener &);

public:
    explicit Proxy(Badge<Proxy>,
                   MumeClock &,
                   GameObserver &,
                   std::unique_ptr<AbstractSocket>,
                   ConnectionListener &);
    ~Proxy() final;

private:
    void init();

private:
    void allocPipelineObjects();
    void destroyPipelineObjects();

    void allocUserSocket();
    void allocMudSocket();
    void allocUserTelnet();
    void allocMudTelnet();
    void allocMudTelnetFilter();
    void allocParser();
    void allocMpiFilter();
    void allocMpiFilterToMud();

private:
    void processUserStream();
    void userTerminatedConnection();

private:
    void onMudConnected();
    void onMudError(const QString &);
    void mudTerminatedConnection();

private:
    NODISCARD bool isConnected() const;

public:
    /// Sends one GMCP message of MMapper's own to MUME (LinkPing's Core.Ping). False, and nothing
    /// sent, while there is no connection to MUME with GMCP on.
    NODISCARD bool sendOwnGmcpToMud(const GmcpMessage &msg);

private:
    void connectToMud();

private:
    void sendToMud(const QString &s);
    void sendToUser(SendToUserSourceEnum source, const QString &ba);
    void log(const QString &msg);

    class NODISCARD AnsiHelper final
    {
    public:
        using Callback = Signal2<std::string>;

    private:
        Callback m_callback;
        std::ostringstream m_oss;
        AnsiOstream m_aos{m_oss};

    public:
        explicit AnsiHelper(const Signal2Lifetime &lifetime, Callback::Function fn)
        {
            m_callback.connect(lifetime, std::move(fn));
        }
        ~AnsiHelper()
        {
            auto str = std::move(m_oss).str();
            m_callback.invoke(std::move(str));
        }
        DELETE_CTORS_AND_ASSIGN_OPS(AnsiHelper);

        template<typename T>
        void write(T &&x)
        {
            m_aos.write(std::forward<T>(x));
        }
        template<typename T>
        void writeWithColor(const RawAnsi &ansi, T &&x)
        {
            m_aos.writeWithColor(ansi, std::forward<T>(x));
        }
    };

    NODISCARD AnsiHelper getSendToUserAnsiOstream();
    void sendNewlineToUser();
    void sendPromptToUser();

    void sendWelcomeToUser();
    void sendWarningToUser(const AnsiWarningMessage &warning);
    void sendErrorToUser(std::string_view msg);
    void sendStatusToUser(std::string_view msg);

private:
    void onSendToMudSocket(const TelnetIacBytes &);

private:
    NODISCARD Pipeline &getPipeline() { return deref(m_pipeline); }

    NODISCARD GameObserver &getGameObserver() { return m_gameObserver; }
    NODISCARD MumeClock &getMumeClock() { return m_mumeClock; }

    NODISCARD MudSocket &getMudSocket() { return deref(getPipeline().mud.mudSocket); }
    NODISCARD MudTelnet &getMudTelnet() { return deref(getPipeline().mud.mudTelnet); }
    NODISCARD TelnetLineFilter &getMudTelnetFilter()
    {
        return deref(getPipeline().mud.mudTelnetFilter);
    }
    NODISCARD MpiFilter &getMpiFilterFromMud() { return deref(getPipeline().mud.mpiFilterFromMud); }
    NODISCARD MpiFilterToMud &getMpiFilterToMud()
    {
        return deref(getPipeline().mud.mpiFilterToMud);
    }

    NODISCARD UserSocket &getUserSocket() { return deref(getPipeline().user.userSocket); }
    NODISCARD UserTelnet &getUserTelnet() { return deref(getPipeline().user.userTelnet); }
    NODISCARD TelnetLineFilter &getUserTelnetFilter()
    {
        return deref(getPipeline().user.userTelnetFilter);
    }
    NODISCARD MumeXmlParser &getMudParser() { return deref(getPipeline().mud.mudParser); }
    NODISCARD AbstractParser &getUserParser() { return deref(getPipeline().user.userParser); }

private:
    NODISCARD const Pipeline &getPipeline() const { return deref(m_pipeline); }
    NODISCARD const MudTelnet &getMudTelnet() const { return deref(getPipeline().mud.mudTelnet); }
    NODISCARD const UserTelnet &getUserTelnet() const
    {
        return deref(getPipeline().user.userTelnet);
    }
};
