// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 The MMapper Authors

#include "MumeCore.h"

#include "../configuration/configuration.h"
#include "../frontend/FrontendPeer.h"
#include "../frontend/FrontendServer.h"
#include "../global/CoreTimer.h"
#include "../global/MudOrigin.h"
#include "../global/thread_utils.h"
#include "../proxy/MudSocket.h"
#include "../proxy/connectionlistener.h"
#include "HostMudSocket.h"
#include "mumeproto/gameobserver.h"
#include "mumeproto/mumeclock.h"
#include "mumetext/support/Pattern.h"

#include <deque>
#include <iterator>
#include <optional>
#include <string>
#include <utility>

#include <QByteArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPointer>
#include <QString>

namespace {

NODISCARD const char *nameOf(const MudCauseEnum cause)
{
    switch (cause) {
    case MudCauseEnum::NOTHING:
        break;
    case MudCauseEnum::LINE:
        return "line";
    case MudCauseEnum::TELNET:
        return "telnet";
    case MudCauseEnum::TIMER:
        return "timer";
    case MudCauseEnum::FRONTEND:
        return "frontend";
    case MudCauseEnum::LINK:
        return "link";
    }
    return "";
}

void runDue()
{
    const mud_origin::Scope scope{MudOrigin{MudCauseEnum::TIMER}};
    core_timers::runDue();
}

/// The embedding program as the driving frontend: its frames are queued for takePackages().
class NODISCARD InProcessPeer final : public FrontendPeer
{
private:
    std::vector<mmapper::MumeCore::Package> m_packages;
    const std::optional<KeptFromMud> &m_fromMud;

public:
    explicit InProcessPeer(const std::optional<KeptFromMud> &fromMud)
        : m_fromMud{fromMud}
    {}
    NODISCARD std::vector<mmapper::MumeCore::Package> take()
    {
        return std::exchange(m_packages, {});
    }

private:
    void virt_sendFrame(const QString &frame) final
    {
        const QByteArray utf8 = frame.toUtf8();
        const qsizetype space = utf8.indexOf(' ');
        mmapper::MumeCore::Package package;
        if (space < 0) {
            package.name = utf8.toStdString();
        } else {
            package.name = utf8.left(space).toStdString();
            package.json = utf8.mid(space + 1).toStdString();
        }
        if (m_fromMud) {
            const MudOrigin &origin = mud_origin::current();
            package.cause = nameOf(origin.cause);
            package.from = origin.from;
            package.to = origin.to;
            package.since = origin.since;
        }
        m_packages.push_back(std::move(package));
    }
    // There is no connection to drop: the frame that was too big is simply not taken.
    void virt_closePeer() final {}
};

constexpr size_t MAX_LOG_LINES = 1000;

/// Once per thread, before the first core: the settings and the main-thread checks belong to
/// the thread that makes the core.
void enterCore()
{
    thread_utils::setMainThreadWithoutApplication();
    setEnteredMain();
}

} // namespace

namespace mmapper {

struct MumeCore::Impl final
{
    // In this order: the frontend is torn down before the session slot and its proxy, as the
    // standalone program does it.
    // What the proxy's socket and log write to outlives the session slot, which deletes the
    // proxy last.
    std::string toMud;
    std::optional<KeptFromMud> fromMud;
    bool closeRequested = false;
    std::deque<std::string> log;
    GameObserver observer;
    MumeClock clock{getConfig().mumeClock.startEpoch,
                    observer,
                    mumeproto::hostTimerFactory<CoreTimer>(),
                    nullptr};
    ConnectionListener listener{clock, observer, nullptr};
    QPointer<HostMudSocket> mud;
    InProcessPeer peer{fromMud};
    std::unique_ptr<FrontendServer> frontend;

    Impl()
    {
        QObject::connect(&clock, &MumeClock::sig_startEpochChanged, [](const int64_t startEpoch) {
            setConfig().mumeClock.startEpoch = startEpoch;
        });
        listener.setMudSocketFactory(
            [this](QObject *const parent, MumeSocketOutputs &outputs) -> std::unique_ptr<MudSocket> {
                auto socket = std::make_unique<HostMudSocket>(parent,
                                                              outputs,
                                                              toMud,
                                                              fromMud,
                                                              closeRequested);
                mud = socket.get();
                return socket;
            });
        QObject::connect(&listener,
                         &ConnectionListener::sig_log,
                         [this](const QString &mod, const QString &msg) {
                             note(QString("[%1] %2").arg(mod, msg).toStdString());
                         });
        frontend = std::make_unique<FrontendServer>(observer, listener, nullptr);
        frontend->setClock(clock);
        QObject::connect(frontend.get(),
                         &FrontendServer::sig_log,
                         [this](const QString &mod, const QString &msg) {
                             note(QString("[%1] %2").arg(mod, msg).toStdString());
                         });
        // The embedding program is the first frontend, so it drives the session: that starts
        // the proxy, which asks for its connection to MUME (HostMudSocket).
        frontend->addPeer(peer);
        runDue();
    }

    ~Impl()
    {
        frontend->removePeer(peer);
        frontend.reset();
    }

    DELETE_CTORS_AND_ASSIGN_OPS(Impl);

    void note(std::string line)
    {
        log.push_back(std::move(line));
        while (log.size() > MAX_LOG_LINES) {
            log.pop_front();
        }
    }

    NODISCARD HostMudSocket *mudSocket()
    {
        if (mud == nullptr) {
            note("[core] No session to connect to MUME");
        }
        return mud.data();
    }
};

MumeCore::MumeCore()
{
    enterCore();
    mumetext::Pattern::prepareAll();
    m_impl = std::make_unique<Impl>();
}

MumeCore::~MumeCore() = default;

void MumeCore::connected()
{
    if (HostMudSocket *const socket = m_impl->mudSocket()) {
        const mud_origin::Scope scope{MudOrigin{MudCauseEnum::LINK}};
        socket->hostConnected();
    }
    runDue();
}

void MumeCore::disconnected()
{
    if (HostMudSocket *const socket = m_impl->mudSocket()) {
        const mud_origin::Scope scope{MudOrigin{MudCauseEnum::LINK}};
        socket->hostDisconnected();
    }
    runDue();
}

void MumeCore::connectionFailed(const std::string_view reason)
{
    if (HostMudSocket *const socket = m_impl->mudSocket()) {
        const mud_origin::Scope scope{MudOrigin{MudCauseEnum::LINK}};
        socket->hostFailed(QString::fromUtf8(reason.data(), static_cast<qsizetype>(reason.size())));
    }
    runDue();
}

void MumeCore::feedFromMud(const std::string_view bytes)
{
    if (!bytes.empty()) {
        if (HostMudSocket *const socket = m_impl->mudSocket()) {
            socket->hostData(QByteArray(bytes.data(), static_cast<qsizetype>(bytes.size())));
        }
    }
    runDue();
}

std::string MumeCore::takeToMud()
{
    runDue();
    return std::exchange(m_impl->toMud, {});
}

void MumeCore::keepFromMud(const bool keep)
{
    if (!keep) {
        m_impl->fromMud.reset();
    } else if (!m_impl->fromMud) {
        m_impl->fromMud.emplace();
    }
}

std::string MumeCore::takeFromMud()
{
    if (!m_impl->fromMud) {
        return {};
    }
    KeptFromMud &kept = *m_impl->fromMud;
    kept.at += static_cast<int64_t>(kept.bytes.size());
    return std::exchange(kept.bytes, {});
}

int64_t MumeCore::fromMudAt() const
{
    return m_impl->fromMud ? m_impl->fromMud->at : 0;
}

bool MumeCore::takeCloseRequest()
{
    return std::exchange(m_impl->closeRequested, false);
}

void MumeCore::sendFromFrontend(const std::string_view name, const std::string_view json)
{
    QByteArray frame(name.data(), static_cast<qsizetype>(name.size()));
    if (!json.empty()) {
        frame.append(' ');
        frame.append(json.data(), static_cast<qsizetype>(json.size()));
    }
    {
        const mud_origin::Scope scope{MudOrigin{MudCauseEnum::FRONTEND}};
        m_impl->frontend->receiveFrame(m_impl->peer, QString::fromUtf8(frame));
    }
    runDue();
}

void MumeCore::typeLine(const std::string_view line)
{
    QJsonObject payload;
    payload.insert("text", QString::fromUtf8(line.data(), static_cast<qsizetype>(line.size())));
    const QByteArray json = QJsonDocument(payload).toJson(QJsonDocument::Compact);
    sendFromFrontend("MMapper.Input.Command",
                     std::string_view(json.constData(), static_cast<size_t>(json.size())));
}

std::vector<MumeCore::Package> MumeCore::takePackages()
{
    runDue();
    return m_impl->peer.take();
}

void MumeCore::tick(const int64_t nowMs)
{
    const mud_origin::Scope scope{MudOrigin{MudCauseEnum::TIMER}};
    core_timers::advanceTo(nowMs);
}

std::optional<int64_t> MumeCore::nextTimerDueMs() const
{
    return core_timers::nextDue();
}

bool MumeCore::loadSyncMap(const std::string_view path, std::string *const error)
{
    QString why;
    const bool ok = m_impl->frontend->loadSyncMap(QString::fromUtf8(path.data(),
                                                                    static_cast<qsizetype>(
                                                                        path.size())),
                                                  why);
    if (!ok && error != nullptr) {
        *error = why.toStdString();
    }
    m_impl->note(ok ? "[core] Position sync: map loaded ("
                          + std::to_string(m_impl->frontend->sync().roomCount()) + " rooms)"
                    : "[core] Position sync: " + why.toStdString());
    return ok;
}

std::vector<std::string> MumeCore::takeLog()
{
    std::deque<std::string> &log = m_impl->log;
    std::vector<std::string> lines{std::make_move_iterator(log.begin()),
                                   std::make_move_iterator(log.end())};
    log.clear();
    return lines;
}

} // namespace mmapper
