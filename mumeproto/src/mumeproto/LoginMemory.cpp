// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 The MMapper Authors

#include "mumeproto/LoginMemory.h"

#include "mumeproto/GmcpMessage.h"

#include <utility>

#include <QJsonDocument>
#include <QJsonObject>

LoginMemory::LoginMemory(mumeproto::FrontendHost &host)
    : m_host{host}
{}

QString LoginMemory::unavailableReason() const
{
    if (!m_host.keychainAvailable()) {
        return QString::fromLatin1(NO_KEYCHAIN);
    }
    return m_failure;
}

QString LoginMemory::rememberedAccount() const
{
    const mumeproto::HostAccount account = m_host.account();
    return rememberedAccountName(account.name,
                                 account.passwordStored,
                                 account.rememberLogin,
                                 m_host.keychainAvailable());
}

bool LoginMemory::setRequested(const bool remember)
{
    if (!remember) {
        m_requested = false;
        m_account.clear();
        m_passPhrase.clear();
        // No more auto-login.
        mumeproto::HostAccount account = m_host.account();
        if (account.rememberLogin) {
            account.rememberLogin = false;
            m_host.saveAccount(account, std::nullopt);
        }
        return true;
    }
    if (!m_host.keychainAvailable()) {
        m_requested = false;
        return false;
    }
    m_requested = true;
    return true;
}

void LoginMemory::noteSent(const LoginPromptKindEnum prompt,
                           const QString &line,
                           const QString &promptText)
{
    if (!m_requested) {
        return;
    }
    switch (prompt) {
    case LoginPromptKindEnum::NONE:
        return;
    case LoginPromptKindEnum::NAME:
        // A name asked for anew (also after "No character or account by that name."): the pass
        // phrase that went with the last one is no longer its.
        m_account = line.trimmed();
        m_passPhrase.clear();
        return;
    case LoginPromptKindEnum::PASSWORD: {
        if (m_account.isEmpty()) {
            return;
        }
        // A character's own password is not the account's pass phrase: keeping it would replace
        // the one the auto-login needs.
        if (promptText.contains(QLatin1String("character"), Qt::CaseInsensitive)) {
            return;
        }
        // The line as relayed, less the line end; a pass phrase may begin or end with a space.
        QString phrase = line;
        while (phrase.endsWith(QLatin1Char('\n')) || phrase.endsWith(QLatin1Char('\r'))) {
            phrase.chop(1);
        }
        // After "Wrong password." the next one replaces it.
        m_passPhrase = phrase;
        return;
    }
    }
}

std::optional<LoginMemory::Credentials> LoginMemory::takeAccepted()
{
    std::optional<Credentials> taken;
    if (m_requested && !m_account.isEmpty() && !m_passPhrase.isEmpty()) {
        taken = Credentials{m_account, m_passPhrase};
        m_requested = false;
    }
    m_passPhrase.clear();
    if (taken.has_value()) {
        m_account.clear();
    }
    return taken;
}

bool LoginMemory::rememberAccepted()
{
    std::optional<Credentials> accepted = takeAccepted();
    if (!accepted.has_value()) {
        return false;
    }
    mumeproto::HostAccount account;
    account.name = accepted->account;
    account.passwordStored = true;
    account.rememberLogin = true;
    m_host.saveAccount(account, std::exchange(accepted->passPhrase, QString{}));
    return true;
}

void LoginMemory::reset()
{
    m_requested = false;
    m_account.clear();
    m_passPhrase.clear();
}

std::optional<bool> parseRememberLogin(const GmcpMessage &msg)
{
    const auto &optJson = msg.getJson();
    if (!optJson.has_value()) {
        return std::nullopt;
    }
    const QJsonDocument doc = QJsonDocument::fromJson(optJson->toQByteArray());
    if (!doc.isObject()) {
        return std::nullopt;
    }
    const QJsonValue flag = doc.object().value("remember");
    if (!flag.isBool()) {
        return std::nullopt;
    }
    return flag.toBool();
}

QString rememberedAccountName(const QString &accountName,
                              const bool passwordStored,
                              const bool rememberLogin,
                              const bool keychainAvailable)
{
    if (!keychainAvailable || !rememberLogin || !passwordStored) {
        return QString{};
    }
    return accountName.trimmed();
}
