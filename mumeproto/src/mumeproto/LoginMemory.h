#pragma once
// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 The MMapper Authors

#include "global/macros.h"
#include "mumeproto/Host.h"
#include "mumetext/LoginLines.h"

#include <optional>

#include <QString>

class GmcpMessage;

/// MMapper.Session.RememberLogin {"remember": true|false}: the driving frontend asks MMapper to
/// remember the account it is logging in to as MMapper's own auto-login, so that the next
/// connection logs in by itself (GMCP Char.Login, Proxy's virt_onTryCharLogin()). Where it is kept
/// is the host's (mumeproto::FrontendHost::saveAccount()): the GUI's configuration (Preferences >
/// General > "auto login") with the pass phrase in the system keychain; the core's configuration
/// in memory, for this run only.
///
/// The request carries only the flag. What is remembered is what MMapper itself relayed to MUME
/// while MUME waited at its own login prompts (LoginLinesTracker): the line sent at the name
/// prompt is the account, the line sent at the pass phrase prompt after it is the pass phrase.
/// Both are held here, in memory, until MUME accepts them -- its account menu, or a character in
/// the game -- and then handed once to the host and forgotten (rememberAccepted()). They are
/// dropped when the frontend withdraws the request, when MUME goes, and when the session is
/// released.
///
/// The pass phrase never leaves this object except through takeAccepted(), whose one caller gives
/// it to the host: it is in no package, no log and no replay cache.
///
/// A host that cannot keep a pass phrase (the GUI built with WITH_QTKEYCHAIN=OFF) refuses the
/// request: unavailableReason() says why, and MMapper.Session.State carries it as
/// `rememberUnavailable`. Nothing is ever written to the GUI's plain configuration but the
/// account name and the two flags.
class NODISCARD LoginMemory final
{
public:
    struct NODISCARD Credentials final
    {
        QString account;
        QString passPhrase;
    };

    /// MMapper.Session.State's `rememberUnavailable` from a host without a keychain.
    static constexpr const char *const NO_KEYCHAIN = "no keychain";

private:
    mumeproto::FrontendHost &m_host;
    bool m_requested = false;
    QString m_account;
    QString m_passPhrase;
    /// Why the host's keychain failed the last time; empty while it did not.
    QString m_failure;

public:
    explicit LoginMemory(mumeproto::FrontendHost &host);

public:
    NODISCARD bool requested() const { return m_requested; }
    /// Why remembering cannot be done: NO_KEYCHAIN, or the keychain's own error; empty while it
    /// can (MMapper.Session.State's `rememberUnavailable`).
    NODISCARD QString unavailableReason() const;
    /// MMapper.Session.State's `rememberedAccount`: the host's auto-login, if it has one.
    NODISCARD QString rememberedAccount() const;

    /// The frontend's request. Remembering on is refused where the host cannot keep a pass
    /// phrase (false returned); off is always taken, drops whatever was held, and turns the
    /// host's auto-login off if it was on.
    NODISCARD bool setRequested(bool remember);

    /// A line the driving frontend sent while MUME waited at `prompt` (MMapper.Session.State's
    /// `login`). Kept only while remembering was asked for, and only at a login prompt.
    /// `promptText` is MUME's prompt as it printed it: an answer to a character's own password
    /// ("Character password:") is never kept, so it cannot replace the account's pass phrase
    /// (Indemma FEAT.436, the user 2026-12-01: "mume sometimes gas passoerd for account and then
    /// additionally password for a char. They might be different").
    void noteSent(LoginPromptKindEnum prompt, const QString &line, const QString &promptText = {});

    /// MUME accepted the login (its account menu, or a character in the game): the account and
    /// pass phrase to store, once, if remembering was asked for and both were relayed; both are
    /// forgotten here either way, and the request is spent.
    NODISCARD std::optional<Credentials> takeAccepted();
    /// MUME accepted the login: what takeAccepted() gives goes to the host's account storage.
    /// True when something was handed over.
    bool rememberAccepted();

    /// MUME went, or the session was released: everything held is dropped, the request too.
    void reset();

    /// The host's keychain stored the pass phrase, or failed to: said in the state until
    /// remembering works again.
    void stored() { m_failure.clear(); }
    void failed(const QString &reason) { m_failure = reason; }
};

/// The flag of an MMapper.Session.RememberLogin, or nothing when the payload is not an object
/// with a boolean `remember`.
NODISCARD std::optional<bool> parseRememberLogin(const GmcpMessage &msg);

/// MMapper.Session.State's `rememberedAccount`: the account MMapper logs in to by itself, from
/// its configuration, or an empty string (sent as null) when it remembers none. Never the pass
/// phrase.
NODISCARD QString rememberedAccountName(const QString &accountName,
                                        bool passwordStored,
                                        bool rememberLogin,
                                        bool keychainAvailable);
