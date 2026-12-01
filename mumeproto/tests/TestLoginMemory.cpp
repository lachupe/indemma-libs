// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 The MMapper Authors

#include "TestLoginMemory.h"

#include "TestHost.h"
#include "mumeproto/FrontendMessages.h"
#include "mumeproto/FrontendReplayCache.h"
#include "mumeproto/GmcpMessage.h"
#include "mumeproto/LoginMemory.h"
#include "mumetext/AccountLines.h"
#include "mumetext/LoginLines.h"

#include <tuple>
#include <vector>

#include <QJsonDocument>
#include <QJsonObject>
#include <QtTest/QtTest>

namespace {

NODISCARD GmcpMessage parse(const char *const raw)
{
    return GmcpMessage::fromRawBytes(QByteArray{raw});
}

NODISCARD QJsonObject payloadOf(const GmcpMessage &msg)
{
    const auto &optJson = msg.getJson();
    if (!optJson.has_value()) {
        return QJsonObject{};
    }
    return QJsonDocument::fromJson(optJson->toQByteArray()).object();
}

} // namespace

void TestLoginMemory::rememberLoginTest()
{
    // MMapper.Session.RememberLogin: a login driven through what FrontendServer does with it --
    // MUME's lines through the login tracker (the `login` of the state), the frontend's answers
    // noted at the prompt MUME waits at (handleInput), the account menu accepting it -- with every
    // package the server would publish for it kept, and its replay cache filled as the server
    // fills it. The pass phrase reaches the host's account storage (rememberAccepted) and
    // nothing else.
    const QString phrase = QStringLiteral("s3cret phrase");
    const QString wrong = QStringLiteral("wr0ng-phrase");
    frontend_messages::MapIdentity arda;
    arda.name = QStringLiteral("arda.mm2");
    arda.rooms = 31000;

    TestHost host;
    LoginLinesTracker tracker;
    LoginPrompt prompt;
    LoginMemory memory{host};
    FrontendReplayCache cache;
    std::vector<GmcpMessage> published;

    const auto state = [&]() {
        const GmcpMessage msg
            = frontend_messages::makeSessionState(true,
                                                  arda,
                                                  prompt.kind != LoginPromptKindEnum::PASSWORD,
                                                  true,
                                                  GameStateEnum::MENU,
                                                  QStringLiteral("unknown"),
                                                  prompt,
                                                  memory.rememberedAccount(),
                                                  memory.unavailableReason());
        published.push_back(msg);
        return msg;
    };
    const auto mud = [&](const QString &line, const bool goAhead) {
        published.push_back(
            frontend_messages::makeTerminalOutput(SendToUserSourceEnum::FromMud, line, goAhead));
        if (const auto seen = tracker.receiveLine(line)) {
            prompt = *seen;
            std::ignore = state();
        }
    };

    // The request carries only the flag.
    QCOMPARE(parseRememberLogin(parse(R"(MMapper.Session.RememberLogin {"remember":true})")),
             std::optional<bool>{true});
    QCOMPARE(parseRememberLogin(parse(R"(MMapper.Session.RememberLogin {"remember":false})")),
             std::optional<bool>{false});
    QVERIFY(!parseRememberLogin(parse(R"(MMapper.Session.RememberLogin {"remember":"yes"})")));
    QVERIFY(!parseRememberLogin(parse("MMapper.Session.RememberLogin")));
    QCOMPARE(parse(R"(MMapper.Session.RememberLogin {"remember":true})").getType(),
             GmcpMessageTypeEnum::MMAPPER_SESSION_REMEMBER_LOGIN);

    // Before anything is remembered the state says so: null, not absent.
    const QJsonObject before = payloadOf(state());
    QVERIFY(before.contains(QStringLiteral("rememberedAccount")));
    QVERIFY(before["rememberedAccount"].isNull());
    QVERIFY(!before.contains(QStringLiteral("rememberUnavailable")));

    // A login without the request: nothing is held.
    mud(QStringLiteral("By what name do you wish to be known? "), true);
    memory.noteSent(prompt.kind, QStringLiteral("dmitry"));
    mud(QStringLiteral("Account pass phrase: "), true);
    memory.noteSent(prompt.kind, phrase);
    QVERIFY(!memory.rememberAccepted());
    QVERIFY(host.saved.empty());

    // With it: the name at the name prompt, a refused pass phrase, then the right one.
    tracker.reset();
    QVERIFY(memory.setRequested(true));
    mud(QStringLiteral("By what name do you wish to be known? "), true);
    QCOMPARE(prompt.kind, LoginPromptKindEnum::NAME);
    memory.noteSent(prompt.kind, QStringLiteral("dmitry"));
    mud(QStringLiteral("Account pass phrase: "), true);
    QCOMPARE(prompt.kind, LoginPromptKindEnum::PASSWORD);
    memory.noteSent(prompt.kind, wrong + QStringLiteral("\r\n"));
    mud(QStringLiteral("Wrong password."), false);
    mud(QStringLiteral("Account pass phrase: "), true);
    QCOMPARE(prompt.refusedReason, QStringLiteral("wrong-password"));
    memory.noteSent(prompt.kind, phrase);
    // MUME's account menu: accepted, and handed to the host once.
    mud(QStringLiteral("Welcome to the land of Middle-earth."), false);
    AccountMenu menu;
    menu.commands.push_back(AccountMenuCommand{QStringLiteral("play"),
                                               QStringLiteral("Play <name>"),
                                               QStringLiteral("Enter the game.")});
    published.push_back(frontend_messages::makeAccountMenu(menu));
    QVERIFY(memory.rememberAccepted());
    QCOMPARE(host.saved.size(), size_t{1});
    QCOMPARE(host.saved.back().account.name, QStringLiteral("dmitry"));
    QVERIFY(host.saved.back().account.rememberLogin);
    QVERIFY(host.saved.back().account.passwordStored);
    QCOMPARE(host.saved.back().passPhrase, std::optional<QString>{phrase});
    // Taken once: a second menu stores nothing more.
    QVERIFY(!memory.rememberAccepted());
    QCOMPARE(host.saved.size(), size_t{1});
    const QJsonObject after = payloadOf(state());
    QCOMPARE(after["rememberedAccount"].toString(), QStringLiteral("dmitry"));

    // Nothing published, and nothing the replay cache keeps, carries either pass phrase.
    for (const GmcpMessage &msg : published) {
        cache.remember(msg);
    }
    QVERIFY(published.size() > 6);
    for (const GmcpMessage &msg : published) {
        QVERIFY2(!msg.toRawBytes().contains(phrase.toUtf8()), msg.toRawBytes().constData());
        QVERIFY2(!msg.toRawBytes().contains(wrong.toUtf8()), msg.toRawBytes().constData());
    }
    QVERIFY(!cache.messages().empty());
    for (const auto &[type, msg] : cache.messages()) {
        QVERIFY(!msg.toRawBytes().contains(phrase.toUtf8()));
        QVERIFY(!msg.toRawBytes().contains(wrong.toUtf8()));
    }

    // A character's own password after the account's pass phrase is not kept: the account's stays
    // (Indemma FEAT.436, the user 2026-12-01).
    tracker.reset();
    QVERIFY(memory.setRequested(true));
    mud(QStringLiteral("By what name do you wish to be known? "), true);
    memory.noteSent(prompt.kind, QStringLiteral("dmitry"), prompt.text);
    mud(QStringLiteral("Account pass phrase: "), true);
    memory.noteSent(prompt.kind, phrase, prompt.text);
    mud(QStringLiteral("Character password: "), true);
    QCOMPARE(prompt.kind, LoginPromptKindEnum::PASSWORD);
    memory.noteSent(prompt.kind, wrong, prompt.text);
    {
        const auto kept = memory.takeAccepted();
        QVERIFY(kept.has_value());
        QCOMPARE(kept->passPhrase, phrase);
    }

    // Lines sent outside a login prompt, or after the request was withdrawn, are not held.
    QVERIFY(memory.setRequested(true));
    memory.noteSent(LoginPromptKindEnum::NONE, QStringLiteral("say hello"));
    memory.noteSent(LoginPromptKindEnum::NAME, QStringLiteral("other"));
    QVERIFY(memory.setRequested(false));
    memory.noteSent(LoginPromptKindEnum::PASSWORD, phrase);
    QVERIFY(!memory.takeAccepted().has_value());
    // MUME going drops what was held.
    QVERIFY(memory.setRequested(true));
    memory.noteSent(LoginPromptKindEnum::NAME, QStringLiteral("other"));
    memory.noteSent(LoginPromptKindEnum::PASSWORD, phrase);
    memory.reset();
    QVERIFY(!memory.takeAccepted().has_value());
}

void TestLoginMemory::hostStorageTest()
{
    // Withdrawing the request turns the host's auto-login off, once, keeping the name and
    // passing no pass phrase; a host whose auto-login is off is not written to.
    TestHost host;
    host.kept = mumeproto::HostAccount{QStringLiteral("dmitry"), true, true};
    LoginMemory memory{host};
    QCOMPARE(memory.rememberedAccount(), QStringLiteral("dmitry"));
    QVERIFY(memory.setRequested(false));
    QCOMPARE(host.saved.size(), size_t{1});
    QCOMPARE(host.saved.back().account.name, QStringLiteral("dmitry"));
    QVERIFY(!host.saved.back().account.rememberLogin);
    QVERIFY(!host.saved.back().passPhrase.has_value());
    QVERIFY(memory.rememberedAccount().isEmpty());
    QVERIFY(memory.setRequested(false));
    QCOMPARE(host.saved.size(), size_t{1});

    // The keychain's answers: a failure is said in the state until a later store works.
    QVERIFY(memory.unavailableReason().isEmpty());
    memory.failed(QStringLiteral("Access denied"));
    QCOMPARE(memory.unavailableReason(), QStringLiteral("Access denied"));
    memory.stored();
    QVERIFY(memory.unavailableReason().isEmpty());

    QVERIFY(rememberedAccountName(QStringLiteral("dmitry"), true, true, false).isEmpty());
    QVERIFY(rememberedAccountName(QStringLiteral("dmitry"), false, true, true).isEmpty());
    QVERIFY(rememberedAccountName(QStringLiteral("dmitry"), true, false, true).isEmpty());
    QCOMPARE(rememberedAccountName(QStringLiteral(" dmitry "), true, true, true),
             QStringLiteral("dmitry"));
}

void TestLoginMemory::noKeychainTest()
{
    // A host that cannot keep a pass phrase refuses the request, and the state says why; a
    // configuration that says auto-login is on remembers nothing there either.
    const QString phrase = QStringLiteral("s3cret phrase");
    TestHost host;
    host.keychain = false;
    host.kept = mumeproto::HostAccount{QStringLiteral("dmitry"), true, true};
    LoginMemory bare{host};
    QVERIFY(!bare.setRequested(true));
    QVERIFY(!bare.requested());
    bare.noteSent(LoginPromptKindEnum::NAME, QStringLiteral("dmitry"));
    bare.noteSent(LoginPromptKindEnum::PASSWORD, phrase);
    QVERIFY(!bare.rememberAccepted());
    QVERIFY(host.saved.empty());
    QCOMPARE(bare.unavailableReason(), QString::fromLatin1(LoginMemory::NO_KEYCHAIN));
    // Even after a keychain answer: there is none.
    bare.stored();
    QCOMPARE(bare.unavailableReason(), QString::fromLatin1(LoginMemory::NO_KEYCHAIN));
    const QJsonObject refused = payloadOf(
        frontend_messages::makeSessionState(true,
                                            std::nullopt,
                                            true,
                                            true,
                                            GameStateEnum::MENU,
                                            QStringLiteral("unknown"),
                                            LoginPrompt{},
                                            bare.rememberedAccount(),
                                            bare.unavailableReason()));
    QVERIFY(refused["rememberedAccount"].isNull());
    QCOMPARE(refused["rememberUnavailable"].toString(), QStringLiteral("no keychain"));
}

QTEST_MAIN(TestLoginMemory)
