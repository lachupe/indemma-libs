// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 The MMapper Authors

#include "../../mumetext/tests/FakeCommandList.h"
#include "TestFrontendFrames.h"

#include "mumeproto/FrontendJson.h"
#include "mumeproto/FrontendMessages.h"
#include "mumeproto/GmcpMessage.h"
#include "mumeproto/Host.h"
#include "mumetext/AccountLines.h"
#include "mumetext/CharConsider.h"
#include "mumetext/CharFollowers.h"
#include "mumetext/CharLines.h"
#include "mumetext/CharNeeds.h"
#include "mumetext/CharRefused.h"
#include "mumetext/CombatLines.h"
#include "mumetext/CommGroup.h"
#include "mumetext/ExitLooks.h"
#include "mumetext/QuestionLines.h"
#include "mumetext/RoomContents.h"
#include "mumetext/RoomEvents.h"
#include "mumetext/RoomSocial.h"
#include "mumetext/TrackLines.h"
#include "mumetext/WeatherLines.h"
#include "mumetext/WhoisLines.h"
#include "mumetext/XmlElement.h"

#include <optional>
#include <utility>
#include <vector>

#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QtTest/QtTest>

// The golden frames (ARCH.4): one frame per builder, as mumeproto makes it today, kept in
// mumeproto/tests/golden/frontend/ and replayed by Indemma's tests/protocol_frames_smoke.gd into the
// game's readers (copied by hand into Indemma's tests/fixtures/protocol_frames/). A builder that
// changes a field fails here until the folder is rewritten (MM_UPDATE_GOLDEN=1 ctest -R
// TestFrontendFrames) and copied, where the client test then shows what the reader makes of it.
//
// One set for both MMapper builds (FEAT.423 5c, decision 2 of docs/mumeproto-design.md). Where the
// host honestly fills a package differently -- the GUI has a map, the core has none -- the package
// has two cases with the same shape: `<package>.gui-host.json` and `<package>.core-host.json`
// (MMapper.Map.Position, MMapper.Room.Contents, MMapper.Session.State, MMapper.Weather.Ground).
// Each build's own TestFrontend checks that its host gives its cases.

TestFrontendFrames::TestFrontendFrames() = default;
TestFrontendFrames::~TestFrontendFrames() = default;

namespace {

/// The one-line form a golden frame is kept in: the package and its payload, keys in the order
/// QJsonObject keeps them (sorted), the way Indemma's PackageRouter is handed a frame.
NODISCARD QByteArray goldenText(const GmcpMessage &msg)
{
    QJsonObject frame;
    frame.insert(QStringLiteral("package"), msg.getName().toQString());
    const auto &optJson = msg.getJson();
    frame.insert(QStringLiteral("payload"),
                 optJson.has_value()
                     ? QJsonValue{QJsonDocument::fromJson(optJson->toQByteArray()).object()}
                     : QJsonValue{QJsonObject{}});
    return QJsonDocument{frame}.toJson(QJsonDocument::Indented);
}

NODISCARD QJsonObject payloadOf(const GmcpMessage &msg)
{
    return QJsonDocument::fromJson(msg.getJson()->toQByteArray()).object();
}

/// The room the GUI's host gives for MMapper's one-room test map (TestFrontend's makeOneRoomMap()):
/// all of it from the map, no exits.
NODISCARD mumeproto::HostRoom guiRoom()
{
    mumeproto::HostRoom room;
    room.serverId = ServerRoomId{812345};
    room.name = QStringLiteral("A forest path");
    room.area = QStringLiteral("The Shire");
    room.terrain = RoomTerrainEnum::FOREST;
    room.id = RoomId{0};
    room.externalId = ExternalRoomId{1};
    room.ridable = mumeproto::MapRidableEnum::UNDEFINED;
    room.fingerprint = QStringLiteral("a7793e150db4");
    room.grid = mumeproto::HostGridPosition{12, -34, 2};
    return room;
}

/// The room the core's host gives for the same place from MUME's Room.Info: its id, the name,
/// area and terrain, an exit north to MUME's 812346 and a hidden exit east. No map.
NODISCARD mumeproto::HostRoom coreRoom()
{
    mumeproto::HostRoom room;
    room.serverId = ServerRoomId{812345};
    room.name = QStringLiteral("A forest path");
    room.area = QStringLiteral("The Shire");
    room.terrain = RoomTerrainEnum::FOREST;
    room.exits[ExitDirEnum::NORTH].exists = true;
    room.exits[ExitDirEnum::NORTH].to.serverId = ServerRoomId{812346};
    room.exits[ExitDirEnum::EAST].exists = true;
    room.exits[ExitDirEnum::EAST].hidden = true;
    return room;
}

/// A frame and the file it is kept in.
using Frame = std::pair<QString, GmcpMessage>;

void add(std::vector<Frame> &frames, const GmcpMessage &msg, const char *const which = nullptr)
{
    QString file = msg.getName().toQString();
    if (which != nullptr) {
        file += QLatin1Char('.') + QString::fromLatin1(which);
    }
    frames.emplace_back(file + QStringLiteral(".json"), msg);
}

} // namespace

void TestFrontendFrames::goldenFramesTest()
{
    std::vector<Frame> frames;
    const mumeproto::HostRoom gui = guiRoom();
    const mumeproto::HostRoom core = coreRoom();

    // The map identity is the GUI's; the core has no map.
    mumeproto::MapIdentity arda;
    arda.name = QStringLiteral("arda.mm2");
    arda.rooms = 31000;
    arda.generation = 7;
    for (const auto &[host, map] :
         {std::pair{"gui-host", std::optional<mumeproto::MapIdentity>{arda}},
          std::pair{"core-host", std::optional<mumeproto::MapIdentity>{}}}) {
        add(frames,
            frontend_messages::makeSessionState(true,
                                                map,
                                                true,
                                                true,
                                                GameStateEnum::PLAYING,
                                                QStringLiteral("external")),
            host);
    }
    add(frames, frontend_messages::makeError("read-only", "nope"));
    add(frames, frontend_messages::makeMapPosition(gui), "gui-host");
    add(frames, frontend_messages::makeMapPosition(core), "core-host");

    XmlElement character;
    character.tag = XmlTagEnum::CHARACTER;
    character.name = "character";
    character.text = QStringLiteral("A dirty uruk");
    XmlElement hit;
    hit.tag = XmlTagEnum::HIT;
    hit.name = "hit";
    hit.text = QStringLiteral("A dirty uruk barely slashes your body.");
    hit.attributes.emplace_back("dir", "north");
    hit.children.emplace_back(character);
    add(frames, frontend_messages::makeXmlElement(hit));

    add(frames,
        frontend_messages::makeCombatEvent(*parseCombatLine(QStringLiteral(
            "You pound the one-eyed orc's left arm extremely hard and shatter it."))));
    add(frames,
        frontend_messages::makeTimeState(MumeMoment{3030, 8, 17, 15, 12},
                                         MumeClockPrecisionEnum::MINUTE));
    add(frames,
        frontend_messages::makeWeatherEvent(
            parseWeatherLine(QStringLiteral("You see some fog coming from the north."))));

    GroundState ground;
    ground.snow = "lot";
    ground.frost = "very";
    ground.entered = true;
    add(frames, frontend_messages::makeGroundState(ground, gui), "gui-host");
    add(frames, frontend_messages::makeGroundState(ground, core), "core-host");

    RoomContentsSnapshot contents;
    contents.roomKey = QStringLiteral("812345");
    RoomObject chest;
    chest.index = 0;
    chest.line = QStringLiteral("A wooden chest stands in the corner.");
    chest.keyword = QStringLiteral("chest");
    chest.target = QStringLiteral("chest");
    chest.container = true;
    chest.state.locked = true;
    chest.state.open = false;
    chest.state.known = 1790000000;
    contents.objects.push_back(chest);
    add(frames, frontend_messages::makeRoomContents(contents, gui), "gui-host");
    add(frames, frontend_messages::makeRoomContents(contents, core), "core-host");

    add(frames,
        frontend_messages::makeCharLevel(
            *parseCharLevelLine(QStringLiteral("MMXP 56 45,370,716 1,029,284 271,013 0"))));
    add(frames,
        frontend_messages::makeCharWimpy(*parseWimpyLine(QStringLiteral("Wimpy set to: 120"))));
    auto consider = *parseConsiderLine(QStringLiteral("You would need some luck!"));
    consider.target = considerTarget(QStringLiteral("con orc"));
    add(frames, frontend_messages::makeCharConsider(consider));
    TrackEvent track;
    track.kind = TrackKindEnum::ROOM;
    track.tracks.push_back(*parseTrackBullet(QStringLiteral(
        "   - two apparent, bloody tracks of *an Orc* coming from the east done less than 2 hours ago")));
    add(frames, frontend_messages::makeCharTrack(track));
    CharWhois whois = *parseWhois(
        QStringList{QStringLiteral("Tolmir the Quiet is a male Beorning."),
                    QStringLiteral("He is forty-three years and sixty days old."),
                    QStringLiteral("This ranks him as Tolmir the Quiet (level 12)."),
                    QStringLiteral("He is nineteen feet one and weighs twenty-two stone."),
                    QStringLiteral("He can get an age reset now."),
                    QStringLiteral("He whistles at crows.")});
    whois.asked = whoisTarget(QStringLiteral("whois tolmir"));
    add(frames, frontend_messages::makeCharWhois(whois));
    CharNeedsTracker needs;
    QVERIFY(needs.receive(*parseNeedLine(QStringLiteral("You begin to feel hungry."))));
    QVERIFY(needs.receive(*parseNeedLine(QStringLiteral("You drink the water."))));
    add(frames, frontend_messages::makeCharNeeds(needs));
    add(frames,
        frontend_messages::makeCharRefused(
            *parseRefusedLine(QStringLiteral("Rest while fighting? Are you MAD?"))));
    add(frames,
        frontend_messages::makeCommGroup(
            *parseGroupTell(QStringLiteral("Gandalf tells the group 'all west'"))));
    add(frames,
        frontend_messages::makeRoomSocial(
            *parseSocialLine(QStringLiteral("The cityguard agrees with you."))));
    add(frames,
        frontend_messages::makeRoomHandRaised(
            *parseHandRaised(QStringLiteral("Tipp raises his hand."))));
    add(frames,
        frontend_messages::makeRoomEvent(
            *parseRoomEventLine(QStringLiteral("There is a portal up, leading to 'tzadyeomoo'."))));

    ExitLookTracker looks;
    FakeCommandList lookCommands;
    lookCommands.attach(looks);
    looks.receiveRoom(1101);
    looks.receiveCommand(lookCommands.add(QStringLiteral("l n")));
    looks.receiveLine(QStringLiteral("The giant, thick wooden is open."), LineKindEnum::TEXT);
    const auto doneLooks = looks.receivePrompt();
    lookCommands.pop();
    QCOMPARE(doneLooks.size(), size_t{1});
    add(frames, frontend_messages::makeRoomLook(doneLooks[0]));

    AccountChars list;
    list.account = QStringLiteral("dmitry");
    AccountChar porien;
    porien.name = QStringLiteral("Porien");
    list.chars.push_back(porien);
    add(frames, frontend_messages::makeAccountChars(list));
    AccountReply promptReply;
    promptReply.kind = AccountReplyKindEnum::PROMPT;
    promptReply.text = QStringLiteral("Account>");
    add(frames, frontend_messages::makeAccountReply(promptReply));

    QuestionState question;
    question.id = 3;
    question.question = parseQuestionLine(
        QStringLiteral("Are you sure you want to leave retirement? [yes/no]"));
    add(frames, frontend_messages::makeQuestionState(question), "open");
    question.question.reset();
    add(frames, frontend_messages::makeQuestionState(question), "closed");

    const QDir dir{QStringLiteral(MM_FRONTEND_GOLDEN_DIR)};
    const bool update = qEnvironmentVariableIsSet("MM_UPDATE_GOLDEN");
    QStringList written;
    for (const auto &[file, msg] : frames) {
        const QByteArray text = goldenText(msg);
        written.append(file);
        if (update) {
            QVERIFY(dir.mkpath(QStringLiteral(".")));
            QFile out{dir.filePath(file)};
            QVERIFY2(out.open(QIODevice::WriteOnly | QIODevice::Truncate), qPrintable(file));
            QCOMPARE(out.write(text), text.size());
            continue;
        }
        QFile in{dir.filePath(file)};
        QVERIFY2(in.open(QIODevice::ReadOnly), qPrintable("missing golden frame " + file));
        QVERIFY2(in.readAll() == text,
                 qPrintable("golden frame " + file + " differs from its builder"));
    }

    // No frame in the folder without a builder here.
    if (!update) {
        written.sort();
        QStringList kept = dir.entryList({QStringLiteral("*.json")}, QDir::Files, QDir::Name);
        kept.sort();
        QCOMPARE(kept, written);
    }
}

void TestFrontendFrames::hostFieldsTest()
{
    // One package, one shape: the core-host case has the same keys as the GUI-host case, less
    // the GUI map's own, plus the core's sync where it runs.
    const QJsonObject gui = payloadOf(frontend_messages::makeMapPosition(guiRoom()));
    mumeproto::HostRoom synced = coreRoom();
    synced.sync = QJsonObject{{QStringLiteral("how"), QStringLiteral("confirmed")}};
    const QJsonObject core = payloadOf(frontend_messages::makeMapPosition(synced));
    for (const char *const both : {"serverId", "name", "area", "terrain", "exits"}) {
        QVERIFY2(gui.contains(QLatin1String(both)) && core.contains(QLatin1String(both)), both);
    }
    for (const char *const mapOnly : {"id", "externalId", "ridable", "fingerprint", "layout"}) {
        QVERIFY2(gui.contains(QLatin1String(mapOnly)), mapOnly);
        QVERIFY2(!core.contains(QLatin1String(mapOnly)), mapOnly);
    }
    QVERIFY(!gui.contains("sync"));
    QCOMPARE(core["sync"].toObject()["how"].toString(), QStringLiteral("confirmed"));

    // A field the host does not know is left out, never zeroed: no MUME id, no target known.
    mumeproto::HostRoom unknown = coreRoom();
    unknown.serverId = INVALID_SERVER_ROOMID;
    unknown.exits[ExitDirEnum::NORTH].to = mumeproto::HostRoomRef{};
    const QJsonObject bare = payloadOf(frontend_messages::makeMapPosition(unknown));
    QVERIFY(!bare.contains("serverId"));
    QVERIFY(bare["exits"].toObject()["n"].toObject().isEmpty());
    QCOMPARE(bare["exits"].toObject()["e"].toObject()["hidden"], QJsonValue{true});

    // An exit of the GUI's map: the room beyond with its ids and riding; null where the map does
    // not say, and the hidden flag beside them.
    mumeproto::HostRoom mapped = guiRoom();
    mapped.exits[ExitDirEnum::DOWN].exists = true;
    mapped.exits[ExitDirEnum::DOWN].hidden = true;
    mapped.exits[ExitDirEnum::DOWN].to = mumeproto::HostRoomRef{ServerRoomId{9},
                                                                ExternalRoomId{4},
                                                                mumeproto::MapRidableEnum::UNDEFINED};
    const QJsonObject down
        = payloadOf(frontend_messages::makeMapPosition(mapped))["exits"].toObject()["d"].toObject();
    QCOMPARE(down["serverId"].toInteger(), 9);
    QCOMPARE(down["externalId"].toInteger(), 4);
    QVERIFY(down.contains("ridable") && down["ridable"].isNull());
    QCOMPARE(down["hidden"], QJsonValue{true});

    // The packages that name the room name it as Map.Position did; none without a room or an id.
    QCOMPARE(payloadOf(frontend_messages::makeGroundState(GroundState{}, std::nullopt))
                 .contains("room"),
             false);
    QCOMPARE(payloadOf(frontend_messages::makeGroundState(GroundState{}, unknown)).contains("room"),
             false);
    const QJsonObject inCore = payloadOf(
        frontend_messages::makeRoomContents(RoomContentsSnapshot{}, coreRoom()));
    QCOMPARE(inCore["serverId"].toInteger(), 812345);
    QVERIFY(!inCore.contains("externalId"));

    // Session.State: the map identity only where the host has a map.
    QVERIFY(!payloadOf(frontend_messages::makeSessionState(true, std::nullopt, true, true))
                 .contains("mapName"));
    QVERIFY(
        payloadOf(frontend_messages::makeSessionState(true, mumeproto::MapIdentity{}, true, true))
            .contains("mapLoaded"));
}

QTEST_MAIN(TestFrontendFrames)
