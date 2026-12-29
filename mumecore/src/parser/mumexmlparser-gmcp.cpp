// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2024 The MMapper Authors

#include "../global/CaseUtils.h"
#include "../map/PromptFlags.h"
#include "abstractparser.h"
#include "mumeproto/GmcpMessage.h"
#include "mumexmlparser.h"

#include <optional>
#include <utility>

#include <QByteArray>
#include <QDateTime>
#include <QJsonDocument>
#include <QJsonObject>
#include <QString>

namespace { // anonymous
static volatile bool verbose_debugging = IS_DEBUG_BUILD;
} // namespace

void MumeXmlParser::slot_parseGmcpInput(const GmcpMessage &msg)
{
    // Who is in the room, so that their lines in a room display are not taken for objects.
    // Room.Chars.Set is an array and .Remove a bare number, so this comes before the check
    // for an object below.
    if (const auto change = msg.isRoomCharsSet()      ? std::optional{RoomCharsChangeEnum::SET}
                            : msg.isRoomCharsAdd()    ? std::optional{RoomCharsChangeEnum::ADD}
                            : msg.isRoomCharsUpdate() ? std::optional{RoomCharsChangeEnum::UPDATE}
                            : msg.isRoomCharsRemove() ? std::optional{RoomCharsChangeEnum::REMOVE}
                                                      : std::nullopt;
        change.has_value() && msg.getJson().has_value()) {
        m_roomContentsTracker.receiveChars(*change, msg.getJson()->toQByteArray());
    }

    // Char.Name is sent only on login, and Room.Info only in the game: a character is playing. In the
    // void a Room.Info may be MUME's of the void itself: only a command sent brings the character back.
    if (msg.isCharName()
        || (msg.isRoomInfo() && m_observer.getGameState() != GameStateEnum::IN_VOID)) {
        m_observer.observeGameState(GameStateEnum::PLAYING);
    }

    if (!msg.getJsonDocument().has_value()) {
        return;
    }

    // The doors of the room, as MUME states them: Room.Info for the room entered or looked at,
    // Room.UpdateExits for an exit that changed. See RoomDoorTracker.
    if ((msg.isRoomInfo() || msg.isRoomUpdateExits()) && msg.getJson().has_value()) {
        const QJsonObject json = QJsonDocument::fromJson(msg.getJson()->toQByteArray()).object();
        const int64_t now = QDateTime::currentSecsSinceEpoch();
        const auto doors = msg.isRoomInfo()
                               ? m_doorTracker.receiveRoomInfo(parseRoomInfoDoors(json), now)
                               : m_doorTracker.receiveUpdateExits(parseExitsObject(json), now);
        if (doors.has_value()) {
            m_observer.observeRoomDoors(*doors);
        }
        // The room the looks at its sides are sent in (MMapper.Room.Look). See ExitLookTracker.
        if (msg.isRoomInfo()) {
            m_exitLooks.receiveRoom(parseRoomInfoDoors(json).room);
        }
    }

    auto pObj = msg.getJsonDocument()->getObject();
    if (!pObj) {
        return;
    }
    const auto &obj = *pObj;

    if (msg.isCharVitals()) {
        parseGmcpCharVitals(obj);
    } else if (msg.isEventMoved()) {
        parseGmcpEventMoved(obj);
    } else if (msg.isRoomInfo()) {
        parseGmcpRoomInfo(obj);
    }
}

namespace mume_xml_parser_gmcp_detail {

NODISCARD static CommandEnum getMove(const JsonObj &obj)
{
    if (auto dir = obj.getString("dir")) {
        if (verbose_debugging) {
            qInfo().noquote() << "MOVED" << *dir;
        }
        if (dir == "north") {
            return CommandEnum::NORTH;
        } else if (dir == "south") {
            return CommandEnum::SOUTH;
        } else if (dir == "east") {
            return CommandEnum::EAST;
        } else if (dir == "west") {
            return CommandEnum::WEST;
        } else if (dir == "up") {
            return CommandEnum::UP;
        } else if (dir == "down") {
            return CommandEnum::DOWN;
        } else if (dir == "none") {
            return CommandEnum::NONE;
        } else {
            qWarning().noquote() << "unknown movement direction:" << *dir;
            return CommandEnum::UNKNOWN;
        }
    }

    if (verbose_debugging) {
        qInfo().noquote() << "MOVED (unknown)";
    }
    return CommandEnum::UNKNOWN;
}

NODISCARD static RoomTerrainEnum getTerrain(const JsonObj &obj)
{
    const auto pEnv = obj.getString("environment");
    if (!pEnv) {
        return RoomTerrainEnum::UNDEFINED;
    }

    auto &env = *pEnv;
    if (env == "building") {
        return RoomTerrainEnum::INDOORS;
    } else if (env == "shallows") {
        return RoomTerrainEnum::SHALLOW;
    }

    const std::string s = mmqt::toStdStringUtf8(env);

    do {
#define X_CASE(x) \
    if (areEqualAsLowerUtf8(#x, s)) { \
        return RoomTerrainEnum::x; \
    }
        XFOREACH_RoomTerrainEnum(X_CASE)
#undef X_CASE
    } while (false);

    //
    qWarning() << "Unknown room terrain" << env;
    return RoomTerrainEnum::UNDEFINED;
}

NODISCARD static ServerRoomId asServerId(const JsonInt room)
{
    // CAUTION: static analysis is wrong here, because room is a signed integer,
    // so (room < 1) can happen.
    static_assert(std::is_signed_v<decltype(room)>);
    return (room < 1) ? INVALID_SERVER_ROOMID : ServerRoomId{static_cast<uint32_t>(room)};
}

NODISCARD static ServerRoomId getServerId(const JsonObj &obj)
{
    const auto optRoom = obj.getInt("id");
    if (!optRoom) {
        return INVALID_SERVER_ROOMID;
    }
    const JsonInt &room = *optRoom;
    if (verbose_debugging) {
        qInfo().noquote() << "ID:" << room;
    }
    return asServerId(room);
}

NODISCARD static RoomArea getRoomArea(const JsonObj &obj)
{
    if (auto area = obj.getString("area")) {
        if (verbose_debugging) {
            qInfo().noquote() << "Area:" << *area;
        }
        return mmqt::makeRoomArea(*area);
    }
    return RoomArea{};
}

NODISCARD static RoomName getRoomName(const JsonObj &obj)
{
    if (auto name = obj.getString("name")) { // can be null
        if (verbose_debugging) {
            qInfo().noquote() << "Name:" << *name;
        }
        return mmqt::makeRoomName(*name);
    }
    return RoomName{};
}

NODISCARD static RoomDesc getRoomDesc(const JsonObj &obj)
{
    if (auto desc = obj.getString("desc")) {
        if (verbose_debugging) {
            qInfo() << "Desc:" << *desc;
        }
        return mmqt::makeRoomDesc(*desc);
    }
    return RoomDesc{};
}

/// The exits Room.Info lists: which there are, which are hidden, and MUME's id of the room each
/// leads to where it says.
NODISCARD static RoomInfoExits getExits(const JsonObj &obj, const ServerRoomId room)
{
    RoomInfoExits result{};
    auto exits = obj.getObject("exits");
    if (!exits) {
        return result;
    }

    for (const ExitDirEnum d : ALL_EXITS_NESWUD) {
        const char dir[2] = {lowercaseDirection(d)[0], char_consts::C_NUL};
        const auto optExit = exits->getObject(dir);
        if (!optExit) {
            continue;
        }

        RoomInfoExit &currentExit = result[d];
        currentExit.exists = true;

        const JsonObj &exit = *optExit;
        const auto optTo = exit.getInt("id");
        if (optTo) {
            const JsonInt &to = *optTo;
            if (verbose_debugging && room != INVALID_SERVER_ROOMID) {
                qInfo().noquote() << "EXIT from" << room.asUint32() << dir << "to"
                                  << asServerId(to).asUint32();
            }
            currentExit.to = asServerId(to);
        }

        const auto optFlags = exit.getArray("flags");
        if (!optFlags) {
            continue;
        }
        for (const JsonValue &pflag : *optFlags) {
            if (auto optString = pflag.getString(); optString && *optString == "hidden") {
                currentExit.hidden = true;
            }
        }
    }
    return result;
}

} // namespace mume_xml_parser_gmcp_detail

void MumeXmlParser::parseGmcpCharVitals(const JsonObj &obj)
{
    auto &promptFlags = m_commonData.promptFlags;
    using namespace mume_xml_parser_gmcp_detail;

    promptFlags.setValid();

    if (auto fog = obj.getString("fog")) {
        if (verbose_debugging) {
            qInfo().noquote() << "fog" << *fog;
        }
        if (fog == mmqt::QS_MINUS_SIGN) {
            promptFlags.setFogType(PromptFogEnum::LIGHT_FOG);
        } else if (fog == mmqt::QS_EQUALS) {
            promptFlags.setFogType(PromptFogEnum::HEAVY_FOG);
        } else {
            qWarning().noquote() << "prompt has unknown fog flag:" << *fog;
        }
        m_observer.observeFog(promptFlags.getFogType());
    } else if (obj.getNull("fog")) {
        if (verbose_debugging) {
            qInfo().noquote() << "fog null";
        }
        promptFlags.setFogType(PromptFogEnum::NO_FOG);
        m_observer.observeFog(promptFlags.getFogType());
    }

    if (auto light = obj.getString("light")) {
        if (verbose_debugging) {
            qInfo().noquote() << "light" << *light;
        }
        if (light == mmqt::QS_ASTERISK           // indoor/sun (direct and indirect)
            || light == mmqt::QS_CLOSE_PARENS) { // moon (direct and indirect)
            promptFlags.setLit();
        } else if (light == "o") { // darkness (magical, night, or permanent)
            promptFlags.setDark();
        } else if (light == mmqt::QS_EXCLAMATION) { // artifical light
            promptFlags.setArtificial();
        } else {
            qWarning().noquote() << "prompt has unknown light flag:" << *light;
        }
    }

    if (auto weather = obj.getString("weather")) {
        if (verbose_debugging) {
            qInfo().noquote() << "weather" << *weather;
        }
        if (weather == mmqt::QS_TILDE) {
            promptFlags.setWeatherType(PromptWeatherEnum::CLOUDS);
        } else if (weather == mmqt::QS_SQUOTE) {
            promptFlags.setWeatherType(PromptWeatherEnum::RAIN);
        } else if (weather == mmqt::QS_DQUOTE) {
            promptFlags.setWeatherType(PromptWeatherEnum::HEAVY_RAIN);
        } else if (weather == mmqt::QS_ASTERISK) {
            promptFlags.setWeatherType(PromptWeatherEnum::SNOW);
        } else if (weather == mmqt::QS_SPACE) {
            promptFlags.setWeatherType(PromptWeatherEnum::NICE);
        } else {
            qWarning().noquote() << "prompt has unknown weather flag:" << *weather;
        }
        m_observer.observeWeather(promptFlags.getWeatherType());
    } else if (obj.getNull("weather")) {
        if (verbose_debugging) {
            qInfo().noquote() << "weather null";
        }
        promptFlags.setWeatherType(PromptWeatherEnum::NICE);
        m_observer.observeWeather(promptFlags.getWeatherType());
    }
}

void MumeXmlParser::parseGmcpEventMoved(const JsonObj &obj)
{
    // In-game falls do not send a prompt, so we check if an event is ready to fire
    if (m_eventReady) {
        move();
    }
    using namespace mume_xml_parser_gmcp_detail;
    const CommandEnum move = getMove(obj);
    setMove(move);
}

void MumeXmlParser::parseGmcpRoomInfo(const JsonObj &obj)
{
    using namespace mume_xml_parser_gmcp_detail;
    const ServerRoomId serverId = getServerId(obj);
    if (m_serverId != INVALID_SERVER_ROOMID && serverId != m_serverId) {
        m_chunkFrame.noteQuietMoved();
    }
    m_serverId = serverId;

    m_commonData.terrain = getTerrain(obj);
    m_commonData.roomArea = getRoomArea(obj);
    m_commonData.roomName = getRoomName(obj);
    m_commonData.roomDesc = getRoomDesc(obj);

    m_commonData.roomExits = getExits(obj, m_serverId);

    m_eventReady = true;
}
