#pragma once
// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 The MMapper Authors

#include "global/macros.h"
#include "mumeproto/Host.h"

#include <optional>
#include <vector>

#include <QJsonDocument>
#include <QJsonObject>
#include <QString>

/// A host for the tests: no room, no map, and the account and the user's Log rules in memory,
/// with switches for a host without a keychain and for storage that refuses to keep the rules.
class NODISCARD TestHost final : public mumeproto::FrontendHost
{
public:
    struct NODISCARD Saved final
    {
        mumeproto::HostAccount account;
        std::optional<QString> passPhrase;
    };

    bool keychain = true;
    mumeproto::HostAccount kept;
    /// Every saveAccount() in order.
    std::vector<Saved> saved;

    /// What loadUserRules() gives.
    mumeproto::HostUserRules rules;
    /// saveUserRules() refuses with this error when it is set.
    QString refuse;
    /// How often saveUserRules() kept the rules.
    int rulesSaved = 0;

public:
    NODISCARD std::optional<mumeproto::HostRoom> currentRoom() const final { return std::nullopt; }

    NODISCARD mumeproto::HostAccount account() const final { return kept; }
    NODISCARD bool keychainAvailable() const final { return keychain; }
    void saveAccount(const mumeproto::HostAccount &account, std::optional<QString> passPhrase) final
    {
        kept = account;
        saved.push_back(Saved{account, std::move(passPhrase)});
    }

    NODISCARD mumeproto::HostUserRules loadUserRules() final { return rules; }
    NODISCARD bool saveUserRules(const QJsonObject &json, QString *const error) final
    {
        if (!refuse.isEmpty()) {
            *error = refuse;
            return false;
        }
        rules.json = QJsonDocument{json}.toJson(QJsonDocument::Compact);
        ++rulesSaved;
        return true;
    }
};
