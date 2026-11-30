#pragma once
// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2019 The MMapper Authors
// Author: Ulf Hermann <ulfonk_mennhar@gmx.de> (Alve)
// Author: Marek Krejza <krejza@gmail.com> (Caligor)
// Author: Nils Schimmelmann <nschimme@gmail.com> (Jahara)

#include "../global/ConfigConsts-Computed.h"
#include "../global/ConfigConsts.h"
#include "../global/ConfigEnums.h"
#include "../global/Consts.h"
#include "../global/RuleOf5.h"

#include <cstdint>

#include <QString>

/// MMapper's settings, in memory only: the core backend reads and writes no settings file.
/// The defaults are MMapper's; main() applies the command line, and the frontend's requests
/// (MMapper.Session.RememberLogin) fill the account for this run.
class NODISCARD Configuration final
{
public:
    struct NODISCARD GeneralSettings final
    {
        CharacterEncodingEnum characterEncoding = CharacterEncodingEnum::LATIN1;
    } general;

    struct NODISCARD ConnectionSettings final
    {
        QString remoteServerName = "mume.org"; /// Remote host and port settings
        uint16_t remotePort = 4242u;
        uint16_t localPort = 4242u; /// Port to bind to on local machine
        bool tlsEncryption = false;
        bool proxyConnectionStatus = false;
        bool proxyListensOnAnyInterface = false;
        /// The frontend protocol endpoint (loopback WebSocket); off by default.
        bool frontendEnabled = false;
        uint16_t frontendPort = 4243u;
    } connection;

    struct NODISCARD AccountSettings final
    {
        QString accountName;
        bool accountPassword = false;
        bool rememberLogin = false;
        /// The remembered pass phrase, held in memory for this run only.
        QString password;
    } account;

    struct NODISCARD MumeClockSettings final
    {
        int64_t startEpoch = 1517443173;
    } mumeClock;

public:
    DELETE_CTORS_AND_ASSIGN_OPS(Configuration);

private:
    Configuration();
    friend Configuration &setConfig();
};

/// Must be called before you can call setConfig() or getConfig().
/// Please don't try to cheat it. Only call this function from main().
void setEnteredMain();
/// Returns a reference to the application configuration object.
NODISCARD Configuration &setConfig();
NODISCARD const Configuration &getConfig();
