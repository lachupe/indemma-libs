// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2019 The MMapper Authors
// Author: Ulf Hermann <ulfonk_mennhar@gmx.de> (Alve)
// Author: Marek Krejza <krejza@gmail.com> (Caligor)
// Author: Nils Schimmelmann <nschimme@gmail.com> (Jahara)

// MMapper's core: a headless backend for a frontend such as mume3d. It connects to MUME, offers
// the local telnet proxy port for a MUD client, parses what MUME sends, and publishes it over
// the frontend protocol's local WebSocket. It keeps no map and shows no window.
//
// This program is the network around the core library (mumecore, Qt Core only): the MUME socket
// (NetworkMudSocket), the proxy port (ProxyPortServer) and the frontend WebSocket
// (FrontendWebSocketServer). The core's timers run off this program's event loop through
// core_timers' wake hook.

#include "./configuration/configuration.h"
#include "./global/ConfigConsts-Computed.h"
#include "./global/ConfigConsts.h"
#include "./global/CoreTimer.h"
#include "./global/Version.h"
#include "./global/WinSock.h"
#include "./proxy/connectionlistener.h"
#include "./standalone/NetworkMudSocket.h"
#include "./standalone/ProxyPortServer.h"
#include "mumeproto/gameobserver.h"
#include "mumeproto/mumeclock.h"

#ifndef MMAPPER_NO_FRONTEND
#include "./frontend/FrontendServer.h"
#include "./standalone/FrontendWebSocketServer.h"
#endif

#include <algorithm>
#include <climits>
#include <csignal>
#include <cstdio>
#include <memory>
#include <optional>

#include <QCommandLineOption>
#include <QCommandLineParser>
#include <QCoreApplication>
#include <QDebug>
#include <QElapsedTimer>
#include <QSslSocket>
#include <QTimer>

namespace {

volatile std::sig_atomic_t g_quitRequested = 0;

void onQuitSignal(int /*signal*/)
{
    g_quitRequested = 1;
}

NODISCARD std::optional<uint16_t> parsePort(const QString &text)
{
    bool ok = false;
    const uint value = text.toUInt(&ok);
    if (!ok || value == 0 || value > 65535) {
        return std::nullopt;
    }
    return static_cast<uint16_t>(value);
}

/// Applies the command line to the settings, which start from MMapper's defaults: the core
/// backend reads no settings file. Returns false, having said why, for a value that is not one.
NODISCARD bool applyCommandLine(const QCommandLineParser &parser,
                                const QCommandLineOption &host,
                                const QCommandLineOption &port,
                                const QCommandLineOption &allowInsecure,
                                const QCommandLineOption &proxyPort,
                                const QCommandLineOption &listenAny,
                                const QCommandLineOption &frontendPort,
                                const QCommandLineOption &noFrontend)
{
    auto &connection = setConfig().connection;
    // Encryption is required wherever TLS is there (MMapper's default).
    connection.tlsEncryption = QSslSocket::supportsSsl();
    const auto readPort = [&parser](const QCommandLineOption &option, uint16_t &into) {
        if (!parser.isSet(option)) {
            return true;
        }
        const auto value = parsePort(parser.value(option));
        if (!value) {
            std::fprintf(stderr,
                         "mmapper-core: --%s needs a port number from 1 to 65535\n",
                         qPrintable(option.names().constFirst()));
            return false;
        }
        into = *value;
        return true;
    };

    if (parser.isSet(host)) {
        connection.remoteServerName = parser.value(host);
    }
    if (!readPort(port, connection.remotePort) || !readPort(proxyPort, connection.localPort)) {
        return false;
    }
    if (parser.isSet(allowInsecure)) {
        connection.tlsEncryption = false;
    }
    if (parser.isSet(listenAny)) {
        connection.proxyListensOnAnyInterface = true;
    }
    if (parser.isSet(frontendPort)) {
        if (!readPort(frontendPort, connection.frontendPort)) {
            return false;
        }
        connection.frontendEnabled = true;
    }
    if (parser.isSet(noFrontend)) {
        connection.frontendEnabled = false;
    }
    return true;
}

} // namespace

int main(int argc, char **argv)
{
    setEnteredMain();
    // A backend's log is its standard error, also when that is a pipe or a file (Qt would send
    // it to the system journal then).
    if (!qEnvironmentVariableIsSet("QT_FORCE_STDERR_LOGGING")) {
        qputenv("QT_FORCE_STDERR_LOGGING", "1");
    }
    if constexpr (IS_DEBUG_BUILD) {
        // see http://doc.qt.io/qt-5/qtglobal.html#qSetMessagePattern
        // also allows environment variable QT_MESSAGE_PATTERN
        qSetMessagePattern("[%{time} %{threadid}] %{type} in %{function}: %{message}");
    }

    QCoreApplication app(argc, argv);
    // The shipped Log rules (:/log/rules.json) are in the core library's resources.
    Q_INIT_RESOURCE(core);
    QCoreApplication::setApplicationName(QStringLiteral("mmapper-core"));
    QCoreApplication::setApplicationVersion(QString::fromUtf8(getMMapperVersion()));

    QCommandLineParser parser;
    parser.setApplicationDescription(
        "MMapper's headless core: connects to MUME, offers the telnet proxy port and publishes "
        "the frontend protocol. It reads and writes no settings file: these options are all there is.");
    parser.addHelpOption();
    parser.addVersionOption();
    const QCommandLineOption host{"mume-host", "MUME's host (default mume.org).", "host"};
    const QCommandLineOption port{"mume-port", "MUME's port (default 4242).", "port"};
    const QCommandLineOption allowInsecure{"allow-insecure",
                                           "Allow a plain-text connection when no encrypted one "
                                           "can be made. TLS is always tried first."};
    const QCommandLineOption proxyPort{"proxy-port",
                                       "The local telnet proxy port (default 4242).",
                                       "port"};
    const QCommandLineOption listenAny{"listen-any",
                                       "The proxy port listens on every interface, not only "
                                       "localhost."};
    const QCommandLineOption frontendPort{"frontend-port",
                                          "Turns the frontend WebSocket on, on this loopback "
                                          "port (it is off without this option).",
                                          "port"};
    const QCommandLineOption noFrontend{"no-frontend", "Turns the frontend WebSocket off."};
    for (const auto *option :
         {&host, &port, &allowInsecure, &proxyPort, &listenAny, &frontendPort, &noFrontend}) {
        parser.addOption(*option);
    }
    parser.process(app);

    if (!applyCommandLine(
            parser, host, port, allowInsecure, proxyPort, listenAny, frontendPort, noFrontend)) {
        return 2;
    }

    auto tryLoadingWinSock = std::make_unique<WinSock>();

    // The core's timers (CoreTimer) on this program's clock and event loop: whenever one is
    // started, `pump` is set for the earliest that is due.
    QElapsedTimer monotonic;
    monotonic.start();
    const auto nowMs = [&monotonic]() { return static_cast<int64_t>(monotonic.elapsed()); };
    core_timers::advanceTo(nowMs());
    QTimer pump;
    pump.setSingleShot(true);
    const auto armPump = [&pump, &nowMs]() {
        if (const auto due = core_timers::nextDue()) {
            const int delay = static_cast<int>(
                std::clamp<int64_t>(*due - nowMs(), 0, static_cast<int64_t>(INT_MAX)));
            if (!pump.isActive() || pump.remainingTime() > delay) {
                pump.start(delay);
            }
        }
    };
    QObject::connect(&pump, &QTimer::timeout, &app, [&nowMs, &armPump]() {
        core_timers::advanceTo(nowMs());
        armPump();
    });
    core_timers::setWakeHook([&armPump](int64_t) { armPump(); });

    const auto &connection = getConfig().connection;
    qInfo().noquote() << "[core] MUME" << connection.remoteServerName << connection.remotePort
                      << (connection.tlsEncryption ? "(encrypted only)" : "(plain text allowed)");

    GameObserver observer;
    MumeClock clock{getConfig().mumeClock.startEpoch,
                    observer,
                    mumeproto::hostTimerFactory<CoreTimer>(),
                    nullptr};
    QObject::connect(&clock, &MumeClock::sig_startEpochChanged, [](const int64_t startEpoch) {
        setConfig().mumeClock.startEpoch = startEpoch;
    });
    ConnectionListener listener{clock, observer, nullptr};
    listener.setMudSocketFactory([](QObject *const parent, MumeSocketOutputs &outputs) {
        return std::unique_ptr<MudSocket>{std::make_unique<NetworkMudSocket>(parent, outputs)};
    });
    ProxyPortServer proxyPortServer{listener, nullptr};
    QObject::connect(&listener,
                     &ConnectionListener::sig_log,
                     &app,
                     [](const QString &mod, const QString &msg) {
                         qInfo().noquote() << "[" + mod + "]" << msg;
                     });
    try {
        proxyPortServer.listen();
    } catch (const std::exception &e) {
        qCritical().noquote() << "[core] Cannot listen on the proxy port" << connection.localPort
                              << ":" << e.what();
        return 1;
    }
    qInfo().noquote() << "[core] Proxy port" << connection.localPort
                      << (connection.proxyListensOnAnyInterface ? "on every interface"
                                                                : "on localhost");

#ifndef MMAPPER_NO_FRONTEND
    std::unique_ptr<FrontendServer> frontend;
    std::unique_ptr<FrontendWebSocketServer> frontendSocket;
    if (connection.frontendEnabled) {
        frontend = std::make_unique<FrontendServer>(observer, listener, nullptr);
        frontend->setClock(clock);
        frontendSocket = std::make_unique<FrontendWebSocketServer>(*frontend, nullptr);
        if (!frontendSocket->listen(connection.frontendPort)) {
            return 1;
        }
    } else {
        qInfo() << "[core] The frontend WebSocket is off (--frontend-port turns it on)";
    }
#endif

    // Ctrl-C and SIGTERM end the event loop, so that everything is torn down in order.
    std::signal(SIGINT, onQuitSignal);
    std::signal(SIGTERM, onQuitSignal);
    QTimer quitPoll;
    QObject::connect(&quitPoll, &QTimer::timeout, &app, []() {
        if (g_quitRequested != 0) {
            QCoreApplication::quit();
        }
    });
    quitPoll.start(100);
    armPump();

    const int ret = QCoreApplication::exec();
    qInfo() << "[core] Exiting.";
#ifndef MMAPPER_NO_FRONTEND
    frontendSocket.reset();
    frontend.reset();
#endif
    core_timers::setWakeHook({});
    return ret;
}
