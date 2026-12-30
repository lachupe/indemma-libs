#pragma once
// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2019 The MMapper Authors

#include "global/Flags.h"
#include "global/JsonDoc.h"
#include "global/TaggedString.h"

#include <cstdint>
#include <optional>
#include <string>

#include <QByteArray>
#include <QJsonDocument>
#include <QString>

class ParseEvent;

// X(UPPER_CASE, CamelCase, "normalized name", "friendly name")
#define XFOREACH_GMCP_MESSAGE_TYPE(X) \
    X(CHAR_NAME, CharName, "char.name", "Char.Name") \
    X(CHAR_STATUSVARS, CharStatusVars, "char.statusvars", "Char.StatusVars") \
    X(CHAR_VITALS, CharVitals, "char.vitals", "Char.Vitals") \
    X(CHAR_LOGIN, CharLogin, "char.login", "Char.Login") \
    X(CLIENT_GUI, ClientGui, "client.gui", "Client.GUI") \
    X(CLIENT_MAP, ClientMap, "client.map", "Client.Map") \
    X(COMM_CHANNEL_ENABLE, CommChannelEnable, "comm.channel.enable", "Comm.Channel.Enable") \
    X(COMM_CHANNEL_LIST, CommChannelList, "comm.channel.list", "Comm.Channel.List") \
    X(COMM_CHANNEL_TEXT, CommChannelText, "comm.channel.text", "Comm.Channel.Text") \
    X(CORE_GOODBYE, CoreGoodbye, "core.goodbye", "Core.Goodbye") \
    X(CORE_HELLO, CoreHello, "core.hello", "Core.Hello") \
    X(CORE_KEEPALIVE, CoreKeepAlive, "core.keepalive", "Core.KeepAlive") \
    X(CORE_PING, CorePing, "core.ping", "Core.Ping") \
    X(CORE_SUPPORTS_ADD, CoreSupportsAdd, "core.supports.add", "Core.Supports.Add") \
    X(CORE_SUPPORTS_REMOVE, CoreSupportsRemove, "core.supports.remove", "Core.Supports.Remove") \
    X(CORE_SUPPORTS_SET, CoreSupportsSet, "core.supports.set", "Core.Supports.Set") \
    X(EVENT_ACHIEVED, EventAchieved, "event.achieved", "Event.Achieved") \
    X(EVENT_DARKNESS, EventDarkness, "event.darkness", "Event.Darkness") \
    X(EVENT_MOVED, EventMoved, "event.moved", "Event.Moved") \
    X(EVENT_MOON, EventMoon, "event.moon", "Event.Moon") \
    X(EVENT_SUN, EventSun, "event.sun", "Event.Sun") \
    X(EXTERNAL_DISCORD_HELLO, \
      ExternalDiscordHello, \
      "external.discord.hello", \
      "External.Discord.Hello") \
    X(GROUP_ADD, GroupAdd, "group.add", "Group.Add") \
    X(GROUP_REMOVE, GroupRemove, "group.remove", "Group.Remove") \
    X(GROUP_SET, GroupSet, "group.set", "Group.Set") \
    X(GROUP_UPDATE, GroupUpdate, "group.update", "Group.Update") \
    X(MUME_CLIENT_EDIT, MumeClientEdit, "mume.client.edit", "MUME.Client.Edit") \
    X(MUME_CLIENT_ERROR, MumeClientError, "mume.client.error", "MUME.Client.Error") \
    X(MUME_CLIENT_VIEW, MumeClientView, "mume.client.view", "MUME.Client.View") \
    X(MUME_CLIENT_CANCEL_EDIT, \
      MumeClientCancelEdit, \
      "mume.client.canceledit", \
      "MUME.Client.CancelEdit") \
    X(MUME_CLIENT_WRITE, MumeClientWrite, "mume.client.write", "MUME.Client.Write") \
    X(MUME_CLIENT_XML, MumeClientXml, "mume.client.xml", "MUME.Client.XML") \
    X(ROOM_CHARS_ADD, RoomCharsAdd, "room.chars.add", "Room.Chars.Add") \
    X(ROOM_CHARS_REMOVE, RoomCharsRemove, "room.chars.remove", "Room.Chars.Remove") \
    X(ROOM_CHARS_SET, RoomCharsSet, "room.chars.set", "Room.Chars.Set") \
    X(ROOM_CHARS_UPDATE, RoomCharsUpdate, "room.chars.update", "Room.Chars.Update") \
    X(ROOM_KNOWN_ADD, RoomKnownAdd, "room.known.add", "Room.Known.Add") \
    X(ROOM_KNOWN_LIST, RoomKnownList, "room.known.list", "Room.Known.List") \
    X(ROOM_KNOWN_UPDATED, RoomKnownUpdated, "room.known.updated", "Room.Known.Updated") \
    X(ROOM_INFO, RoomInfo, "room.info", "Room.Info") \
    /* One word, as MUME's help page gmcp_room spells it; not Room.Update.Exits. */ \
    X(ROOM_UPDATE_EXITS, RoomUpdateExits, "room.updateexits", "Room.UpdateExits") \
    /* MMapper-specific messages; these are never forwarded upstream to MUME. */ \
    X(MMAPPER_CHAR_CONTAINER, \
      MMapperCharContainer, \
      "mmapper.char.container", \
      "MMapper.Char.Container") \
    X(MMAPPER_ACCOUNT_CHARS, MMapperAccountChars, "mmapper.account.chars", "MMapper.Account.Chars") \
    X(MMAPPER_ACCOUNT_MENU, MMapperAccountMenu, "mmapper.account.menu", "MMapper.Account.Menu") \
    X(MMAPPER_ACCOUNT_REPLY, MMapperAccountReply, "mmapper.account.reply", "MMapper.Account.Reply") \
    X(MMAPPER_CHAR_EQUIPMENT, \
      MMapperCharEquipment, \
      "mmapper.char.equipment", \
      "MMapper.Char.Equipment") \
    X(MMAPPER_CHAR_INVENTORY, \
      MMapperCharInventory, \
      "mmapper.char.inventory", \
      "MMapper.Char.Inventory") \
    X(MMAPPER_CHAR_COMMAND, MMapperCharCommand, "mmapper.char.command", "MMapper.Char.Command") \
    X(MMAPPER_CHAR_ITEM, MMapperCharItem, "mmapper.char.item", "MMapper.Char.Item") \
    X(MMAPPER_CHAR_AFFECTS, MMapperCharAffects, "mmapper.char.affects", "MMapper.Char.Affects") \
    X(MMAPPER_CHAR_BURDEN, MMapperCharBurden, "mmapper.char.burden", "MMapper.Char.Burden") \
    X(MMAPPER_CHAR_FOLLOWERS, \
      MMapperCharFollowers, \
      "mmapper.char.followers", \
      "MMapper.Char.Followers") \
    X(MMAPPER_CHAR_LEVEL, MMapperCharLevel, "mmapper.char.level", "MMapper.Char.Level") \
    X(MMAPPER_CHAR_ABILITIES, \
      MMapperCharAbilities, \
      "mmapper.char.abilities", \
      "MMapper.Char.Abilities") \
    X(MMAPPER_CHAR_CONSIDER, MMapperCharConsider, "mmapper.char.consider", "MMapper.Char.Consider") \
    X(MMAPPER_CHAR_NEEDS, MMapperCharNeeds, "mmapper.char.needs", "MMapper.Char.Needs") \
    X(MMAPPER_CHAR_REFUSED, MMapperCharRefused, "mmapper.char.refused", "MMapper.Char.Refused") \
    X(MMAPPER_CHAR_SCORE, MMapperCharScore, "mmapper.char.score", "MMapper.Char.Score") \
    X(MMAPPER_CHAR_SKILLS, MMapperCharSkills, "mmapper.char.skills", "MMapper.Char.Skills") \
    X(MMAPPER_CHAR_STAT, MMapperCharStat, "mmapper.char.stat", "MMapper.Char.Stat") \
    X(MMAPPER_CHAR_TRACK, MMapperCharTrack, "mmapper.char.track", "MMapper.Char.Track") \
    X(MMAPPER_CHAR_TROPHIES, MMapperCharTrophies, "mmapper.char.trophies", "MMapper.Char.Trophies") \
    X(MMAPPER_CHAR_WHOIS, MMapperCharWhois, "mmapper.char.whois", "MMapper.Char.Whois") \
    X(MMAPPER_CHAR_WIMPY, MMapperCharWimpy, "mmapper.char.wimpy", "MMapper.Char.Wimpy") \
    X(MMAPPER_CHAR_IMPROVED, MMapperCharImproved, "mmapper.char.improved", "MMapper.Char.Improved") \
    X(MMAPPER_CHAR_LANGUAGES, \
      MMapperCharLanguages, \
      "mmapper.char.languages", \
      "MMapper.Char.Languages") \
    X(MMAPPER_COMBAT_EVENT, MMapperCombatEvent, "mmapper.combat.event", "MMapper.Combat.Event") \
    X(MMAPPER_COMMAND_DROP, MMapperCommandDrop, "mmapper.command.drop", "MMapper.Command.Drop") \
    X(MMAPPER_COMMAND_STATE, MMapperCommandState, "mmapper.command.state", "MMapper.Command.State") \
    X(MMAPPER_COMM_GROUP, MMapperCommGroup, "mmapper.comm.group", "MMapper.Comm.Group") \
    X(MMAPPER_GUILD_PRACTISED, \
      MMapperGuildPractised, \
      "mmapper.guild.practised", \
      "MMapper.Guild.Practised") \
    X(MMAPPER_GUILD_TEACHER, MMapperGuildTeacher, "mmapper.guild.teacher", "MMapper.Guild.Teacher") \
    X(MMAPPER_INN_OFFER, MMapperInnOffer, "mmapper.inn.offer", "MMapper.Inn.Offer") \
    X(MMAPPER_INPUT_COMMAND, MMapperInputCommand, "mmapper.input.command", "MMapper.Input.Command") \
    X(MMAPPER_INPUT_PING, MMapperInputPing, "mmapper.input.ping", "MMapper.Input.Ping") \
    X(MMAPPER_INPUT_QUIET, MMapperInputQuiet, "mmapper.input.quiet", "MMapper.Input.Quiet") \
    X(MMAPPER_INPUT_REPLY, MMapperInputReply, "mmapper.input.reply", "MMapper.Input.Reply") \
    X(MMAPPER_LINK_PING, MMapperLinkPing, "mmapper.link.ping", "MMapper.Link.Ping") \
    X(MMAPPER_LOG_DELETE_RULE, \
      MMapperLogDeleteRule, \
      "mmapper.log.deleterule", \
      "MMapper.Log.DeleteRule") \
    X(MMAPPER_LOG_EXPLAIN, MMapperLogExplain, "mmapper.log.explain", "MMapper.Log.Explain") \
    X(MMAPPER_LOG_EXPLAINED, MMapperLogExplained, "mmapper.log.explained", "MMapper.Log.Explained") \
    X(MMAPPER_LOG_LINE, MMapperLogLine, "mmapper.log.line", "MMapper.Log.Line") \
    X(MMAPPER_LOG_RULE_SAVED, \
      MMapperLogRuleSaved, \
      "mmapper.log.rulesaved", \
      "MMapper.Log.RuleSaved") \
    X(MMAPPER_LOG_RULES, MMapperLogRules, "mmapper.log.rules", "MMapper.Log.Rules") \
    X(MMAPPER_LOG_SET_RULE, MMapperLogSetRule, "mmapper.log.setrule", "MMapper.Log.SetRule") \
    X(MMAPPER_MAP_POSITION, MMapperMapPosition, "mmapper.map.position", "MMapper.Map.Position") \
    X(MMAPPER_QUESTION_STATE, \
      MMapperQuestionState, \
      "mmapper.question.state", \
      "MMapper.Question.State") \
    X(MMAPPER_ROOM_CONTAINER, \
      MMapperRoomContainer, \
      "mmapper.room.container", \
      "MMapper.Room.Container") \
    X(MMAPPER_ROOM_CONTENTS, MMapperRoomContents, "mmapper.room.contents", "MMapper.Room.Contents") \
    X(MMAPPER_ROOM_DOOR, MMapperRoomDoor, "mmapper.room.door", "MMapper.Room.Door") \
    X(MMAPPER_ROOM_EVENT, MMapperRoomEvent, "mmapper.room.event", "MMapper.Room.Event") \
    X(MMAPPER_ROOM_HAND_RAISED, \
      MMapperRoomHandRaised, \
      "mmapper.room.handraised", \
      "MMapper.Room.HandRaised") \
    X(MMAPPER_ROOM_LOOK, MMapperRoomLook, "mmapper.room.look", "MMapper.Room.Look") \
    X(MMAPPER_ROOM_SOCIAL, MMapperRoomSocial, "mmapper.room.social", "MMapper.Room.Social") \
    X(MMAPPER_SESSION_ERROR, MMapperSessionError, "mmapper.session.error", "MMapper.Session.Error") \
    X(MMAPPER_SESSION_REMEMBER_LOGIN, \
      MMapperSessionRememberLogin, \
      "mmapper.session.rememberlogin", \
      "MMapper.Session.RememberLogin") \
    X(MMAPPER_SESSION_STATE, MMapperSessionState, "mmapper.session.state", "MMapper.Session.State") \
    X(MMAPPER_SHOP_DEAL, MMapperShopDeal, "mmapper.shop.deal", "MMapper.Shop.Deal") \
    X(MMAPPER_SHOP_LIST, MMapperShopList, "mmapper.shop.list", "MMapper.Shop.List") \
    X(MMAPPER_TERMINAL_FILTER, \
      MMapperTerminalFilter, \
      "mmapper.terminal.filter", \
      "MMapper.Terminal.Filter") \
    X(MMAPPER_TERMINAL_HIDDEN, \
      MMapperTerminalHidden, \
      "mmapper.terminal.hidden", \
      "MMapper.Terminal.Hidden") \
    X(MMAPPER_TERMINAL_OUTPUT, \
      MMapperTerminalOutput, \
      "mmapper.terminal.output", \
      "MMapper.Terminal.Output") \
    X(MMAPPER_TIME_STATE, MMapperTimeState, "mmapper.time.state", "MMapper.Time.State") \
    X(MMAPPER_TRADE_CANCEL, MMapperTradeCancel, "mmapper.trade.cancel", "MMapper.Trade.Cancel") \
    X(MMAPPER_TRADE_OPERATION, \
      MMapperTradeOperation, \
      "mmapper.trade.operation", \
      "MMapper.Trade.Operation") \
    X(MMAPPER_TRADE_REQUEST, MMapperTradeRequest, "mmapper.trade.request", "MMapper.Trade.Request") \
    X(MMAPPER_VIEW_TEXT, MMapperViewText, "mmapper.view.text", "MMapper.View.Text") \
    X(MMAPPER_WEATHER_EVENT, MMapperWeatherEvent, "mmapper.weather.event", "MMapper.Weather.Event") \
    X(MMAPPER_WEATHER_GROUND, \
      MMapperWeatherGround, \
      "mmapper.weather.ground", \
      "MMapper.Weather.Ground") \
    X(MMAPPER_XML_ELEMENT, MMapperXmlElement, "mmapper.xml.element", "MMapper.Xml.Element") \
    /* define gmcp message types above */

enum class NODISCARD GmcpMessageTypeEnum {
    UNKNOWN = -1,
#define X_DECL_GMCP_MESSAGE_TYPE(UPPER_CASE, CamelCase, normalized, friendly) UPPER_CASE,
    XFOREACH_GMCP_MESSAGE_TYPE(X_DECL_GMCP_MESSAGE_TYPE)
#undef X_DECL_GMCP_MESSAGE_TYPE
};

#define X_COUNT(...) +1
static constexpr const size_t NUM_GMCP_MESSAGES = XFOREACH_GMCP_MESSAGE_TYPE(X_COUNT);
#undef X_COUNT
static_assert(NUM_GMCP_MESSAGES == 110);
DEFINE_ENUM_COUNT(GmcpMessageTypeEnum, NUM_GMCP_MESSAGES)

namespace tags {
struct NODISCARD GmcpMessageNameTag final
{
    NODISCARD static bool isValid(std::string_view) { return true; }
};
} // namespace tags

using GmcpMessageName = TaggedStringUtf8<tags::GmcpMessageNameTag>;

namespace tags {
struct NODISCARD GmcpJsonTag final
{
    NODISCARD static bool isValid(std::string_view) { return true; }
};
} // namespace tags

using GmcpJson = TaggedStringUtf8<tags::GmcpJsonTag>;
using GmcpJsonDocument = JsonDoc<tags::GmcpJsonTag>;

class NODISCARD GmcpMessage final
{
private:
    GmcpMessageName m_name;
    std::optional<GmcpJson> m_json;
    std::optional<GmcpJsonDocument> m_document;
    GmcpMessageTypeEnum m_type = GmcpMessageTypeEnum::UNKNOWN;

public:
    explicit GmcpMessage() = default;
    explicit GmcpMessage(GmcpMessageName package);
    explicit GmcpMessage(GmcpMessageName package, GmcpJson json);
    explicit GmcpMessage(GmcpMessageTypeEnum type);
    explicit GmcpMessage(GmcpMessageTypeEnum type, GmcpJson json);

public:
#define X_DECL_GETTERS_AND_SETTERS(UPPER_CASE, CamelCase, normalized, friendly) \
    NODISCARD inline bool is##CamelCase() const \
    { \
        return m_type == GmcpMessageTypeEnum::UPPER_CASE; \
    }
    XFOREACH_GMCP_MESSAGE_TYPE(X_DECL_GETTERS_AND_SETTERS)
#undef X_DECL_GETTERS_AND_SETTERS

public:
    NODISCARD GmcpMessageTypeEnum getType() const { return m_type; }
    NODISCARD const GmcpMessageName &getName() const { return m_name; }
    NODISCARD const std::optional<GmcpJson> &getJson() const { return m_json; }
    NODISCARD const std::optional<GmcpJsonDocument> &getJsonDocument() const { return m_document; }

public:
    NODISCARD QByteArray toRawBytes() const;
    NODISCARD static GmcpMessage fromRawBytes(const QByteArray &ba);
};
