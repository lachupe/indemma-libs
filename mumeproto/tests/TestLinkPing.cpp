// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 The MMapper Authors

#include "TestLinkPing.h"

#include "mumeproto/GmcpMessage.h"
#include "mumeproto/HostTimer.h"
#include "mumeproto/LinkPing.h"

#include <functional>
#include <memory>
#include <vector>

#include <QtTest/QtTest>

namespace {

/// MMapper's side of a link to a scripted MUME: what was sent, what the frontends got, a clock
/// the test moves and the timer it fires.
struct NODISCARD Link final
{
    int64_t now = 1000;
    bool connected = true;
    std::vector<QByteArray> toMud;
    std::vector<QByteArray> toFrontends;
    std::function<void()> fire;
    int timerMs = -1; // -1: stopped
    std::unique_ptr<mumeproto::LinkPing> ping;

    Link()
    {
        struct NODISCARD FakeTimer final : mumeproto::HostTimer
        {
            Link &link;
            explicit FakeTimer(Link &l)
                : link{l}
            {}
            void start(const int ms) final { link.timerMs = ms; }
            void stop() final { link.timerMs = -1; }
        };
        ping = std::make_unique<mumeproto::LinkPing>(
            [this](std::function<void()> onTimeout) -> std::unique_ptr<mumeproto::HostTimer> {
                fire = std::move(onTimeout);
                return std::make_unique<FakeTimer>(*this);
            },
            [this]() { return now; });
        ping->setSendToMud([this](const GmcpMessage &msg) {
            if (!connected) {
                return false;
            }
            toMud.push_back(msg.toRawBytes());
            return true;
        });
        ping->setPublish(
            [this](const GmcpMessage &msg) { toFrontends.push_back(msg.toRawBytes()); });
    }

    /// The timer runs out.
    void timeout()
    {
        QVERIFY(timerMs >= 0);
        fire();
    }
};

} // namespace

void TestLinkPing::pingAndAnswerTest()
{
    Link link;
    link.ping->request();
    QCOMPARE(link.toMud, (std::vector<QByteArray>{"Core.Ping"}));
    QCOMPARE(link.timerMs, mumeproto::LinkPing::TIMEOUT_MS);
    QVERIFY(link.ping->inFlight());

    link.now += 120;
    QVERIFY(link.ping->claimAnswer()); // ours: not relayed to the player
    QCOMPARE(link.toFrontends, (std::vector<QByteArray>{R"(MMapper.Link.Ping {"rttMs":120})"}));
    QCOMPARE(link.timerMs, -1);
    QVERIFY(!link.ping->inFlight());

    // The next ping carries the average so far.
    link.ping->request();
    link.now += 81;
    QVERIFY(link.ping->claimAnswer());
    QCOMPARE(link.toMud.back(), QByteArray("Core.Ping 120"));
    QCOMPARE(link.ping->averageMs(), std::optional<int64_t>{101}); // (120 + 81) / 2, rounded
    link.ping->request();
    QCOMPARE(link.toMud.back(), QByteArray("Core.Ping 101"));
}

void TestLinkPing::inFlightTest()
{
    Link link;
    link.ping->request();
    link.ping->request();
    link.ping->request();
    QCOMPARE(link.toMud.size(), size_t{1});
    link.now += 30;
    QVERIFY(link.ping->claimAnswer());
    QCOMPARE(link.toFrontends.size(), size_t{1});
    // A second Core.Ping from MUME answers nobody we know of: relayed as before.
    QVERIFY(!link.ping->claimAnswer());
    QCOMPARE(link.toFrontends.size(), size_t{1});
}

void TestLinkPing::timeoutTest()
{
    Link link;
    link.ping->request();
    link.now += mumeproto::LinkPing::TIMEOUT_MS;
    link.timeout();
    QCOMPARE(link.toFrontends, (std::vector<QByteArray>{R"(MMapper.Link.Ping {"lost":true})"}));
    QVERIFY(!link.ping->inFlight());

    // The next request sends again; the late answer to the lost one is ours (taken, unmeasured),
    // and then the new one's answer is measured.
    link.ping->request();
    QCOMPARE(link.toMud.size(), size_t{2});
    QCOMPARE(link.toMud.back(), QByteArray("Core.Ping")); // nothing measured yet
    link.now += 10;
    QVERIFY(link.ping->claimAnswer());
    QCOMPARE(link.toFrontends.size(), size_t{1});
    QVERIFY(link.ping->inFlight());
    link.now += 5;
    QVERIFY(link.ping->claimAnswer());
    QCOMPARE(link.toFrontends.back(), QByteArray(R"(MMapper.Link.Ping {"rttMs":15})"));
}

void TestLinkPing::neverAnsweredTest()
{
    Link link;
    link.ping->request();
    link.now += mumeproto::LinkPing::TIMEOUT_MS;
    link.timeout();

    link.ping->request();
    link.now += 10;
    QVERIFY(link.ping->claimAnswer());
    link.now += mumeproto::LinkPing::TIMEOUT_MS;
    link.timeout();

    link.ping->request();
    link.now += 20;
    QVERIFY(link.ping->claimAnswer());
    QCOMPARE(link.toFrontends.back(), QByteArray(R"(MMapper.Link.Ping {"rttMs":20})"));
    QVERIFY(!link.ping->inFlight());
}

void TestLinkPing::userPingTest()
{
    Link link;
    // The player's client pings first, then ours: MUME answers in order.
    link.ping->noteUserPing();
    link.ping->request();
    link.now += 50;
    QVERIFY(!link.ping->claimAnswer()); // the player's: relayed to the player
    QVERIFY(link.toFrontends.empty());
    QVERIFY(link.ping->claimAnswer()); // ours
    QCOMPARE(link.toFrontends, (std::vector<QByteArray>{R"(MMapper.Link.Ping {"rttMs":50})"}));

    // Ours first, then the player's.
    link.ping->request();
    link.ping->noteUserPing();
    link.now += 20;
    QVERIFY(link.ping->claimAnswer());
    QVERIFY(!link.ping->claimAnswer());
    QCOMPARE(link.toFrontends.size(), size_t{2});

    // Only the player's: never taken.
    link.ping->noteUserPing();
    QVERIFY(!link.ping->claimAnswer());
    QCOMPARE(link.toFrontends.size(), size_t{2});
}

void TestLinkPing::noConnectionTest()
{
    Link link;
    link.connected = false;
    link.ping->request();
    QVERIFY(link.toMud.empty());
    QVERIFY(!link.ping->inFlight());
    QCOMPARE(link.timerMs, -1);
    QVERIFY(link.toFrontends.empty());
}

void TestLinkPing::resetTest()
{
    Link link;
    link.ping->request();
    link.now += 40;
    QVERIFY(link.ping->claimAnswer());
    link.ping->request();
    // A new connection: the average starts again, and ours still out is lost.
    link.ping->reset();
    QCOMPARE(link.ping->averageMs(), std::optional<int64_t>{});
    QCOMPARE(link.toFrontends.back(), QByteArray(R"(MMapper.Link.Ping {"lost":true})"));
    QCOMPARE(link.timerMs, -1);
    QVERIFY(!link.ping->inFlight());
    QVERIFY(!link.ping->claimAnswer()); // nothing is owed on the new connection
    link.ping->request();
    QCOMPARE(link.toMud.back(), QByteArray("Core.Ping"));
}

QTEST_MAIN(TestLinkPing)
