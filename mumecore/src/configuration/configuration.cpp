// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2019 The MMapper Authors
// Author: Ulf Hermann <ulfonk_mennhar@gmx.de> (Alve)
// Author: Marek Krejza <krejza@gmail.com> (Caligor)
// Author: Nils Schimmelmann <nschimme@gmail.com> (Jahara)

#include "configuration.h"

#include <atomic>
#include <cassert>
#include <thread>

namespace { // anonymous
std::thread::id g_thread{};
std::atomic_bool g_config_enteredMain{false};
} // namespace

Configuration::Configuration()
{
    // The core has no network of its own (no Qt Network): the standalone mmapper-core sets
    // connection.tlsEncryption from QSslSocket::supportsSsl() in main().
    connection.tlsEncryption = true;
}

void setEnteredMain()
{
    g_thread = std::this_thread::get_id();
    g_config_enteredMain = true;
}

Configuration &setConfig()
{
    assert(g_config_enteredMain);
    assert(g_thread == std::this_thread::get_id());
    static Configuration conf;
    return conf;
}

const Configuration &getConfig()
{
    return setConfig();
}
