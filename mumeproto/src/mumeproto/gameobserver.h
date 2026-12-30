#pragma once
// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2023 The MMapper Authors
// Author: Mike Repass <mike.repass@gmail.com> (Taryn)

#include "global/Signal2.h"
#include "map/PromptFlags.h"
#include "mumeproto/GmcpMessage.h"
#include "mumeproto/RoomPosition.h"
#include "mumeproto/SendToUserSourceEnum.h"
#include "mumeproto/mumemoment.h"
#include "mumetext/AccountLines.h"
#include "mumetext/CharConsider.h"
#include "mumetext/CharFollowers.h"
#include "mumetext/CharLines.h"
#include "mumetext/CharNeeds.h"
#include "mumetext/CharRefused.h"
#include "mumetext/CombatLines.h"
#include "mumetext/CommGroup.h"
#include "mumetext/CommandWords.h"
#include "mumetext/ContainerLines.h"
#include "mumetext/ExitLooks.h"
#include "mumetext/GameStateLines.h"
#include "mumetext/ItemLines.h"
#include "mumetext/LineReader.h"
#include "mumetext/LineTags.h"
#include "mumetext/LoginLines.h"
#include "mumetext/QuestionLines.h"
#include "mumetext/QuietCapture.h"
#include "mumetext/RoomContents.h"
#include "mumetext/RoomDoors.h"
#include "mumetext/RoomEvents.h"
#include "mumetext/RoomSocial.h"
#include "mumetext/TrackLines.h"
#include "mumetext/TradeLines.h"
#include "mumetext/WeatherLines.h"
#include "mumetext/WhoisLines.h"
#include "mumetext/XmlElement.h"
#include "mumetext/XmlSpans.h"

#include <cstdint>
#include <optional>
#include <vector>

#include <QString>
#include <QStringList>

/// A part of a terminal chunk's text: `length` characters from `start`.
struct NODISCARD TerminalSpan final
{
    qsizetype start = 0;
    qsizetype length = 0;
};

/// What MMapper kept out of a terminal, for a frontend to say so and to show on demand
/// (MMapper.Terminal.Hidden).
enum class NODISCARD TerminalHiddenEnum : uint8_t {
    /// A room's description, left out for the frontends that asked (MMapper.Terminal.Filter).
    ROOM_DESCRIPTION,
    /// The reply to CHAR_LEVEL_REQUEST, the MMXP line, which no terminal is sent.
    CHAR_LEVEL,
    /// The reply to a CHAR_ABILITIES_*_REQUEST, the MMAB line, which no terminal is sent.
    CHAR_ABILITIES
};

struct NODISCARD TerminalHidden final
{
    TerminalHiddenEnum kind = TerminalHiddenEnum::ROOM_DESCRIPTION;
    /// The text, colour removed, its lines joined by a newline and none at its end.
    QString text;
    /// MUME's id of the room a description is of, as far as MMapper knew it then.
    std::optional<uint32_t> roomId;
};

/// A chunk of downstream terminal output, exactly as it was handed to UserTelnet.
///
/// Unlike GameObserver::sig2_sentToUserString, the text retains its ANSI escapes and
/// carries the metadata a terminal needs in order to reproduce the stream faithfully.
struct NODISCARD TerminalOutput final
{
    /// Who produced this chunk: MUME, or one of MMapper's own injectors.
    SendToUserSourceEnum source = SendToUserSourceEnum::FromMud;
    /// Text with ANSI escapes intact; not necessarily a whole line.
    QString text;
    /// True when the chunk ends at a telnet GO-AHEAD, i.e. it is a prompt or twiddler
    /// rather than a newline-terminated line.
    bool goAhead = false;
    /// The parts of `text` that are a room's description, in order; none for most chunks. The
    /// telnet client is sent them like the rest; a frontend may ask to be spared them
    /// (MMapper.Terminal.Filter).
    std::vector<TerminalSpan> roomDescription;
    /// The chunk is a line of the reply to a `stat` the player typed (CharLinesTracker's STAT);
    /// a frontend may ask to be spared it (MMapper.Terminal.Filter `stat`).
    bool stat = false;
    std::vector<XmlSpan> xml;
};

/// The question MUME waits at, or that the one numbered `id` is over.
struct NODISCARD QuestionState final
{
    /// One more for every question, over connections too, so that a late answer never fits the next.
    int64_t id = 0;
    std::optional<Question> question;
};

class NODISCARD GameObserver final
{
public:
    Signal2<> sig2_connected;
    Signal2<> sig2_disconnected;

    Signal2<QString> sig2_leavingToMud;
    Signal2<QString> sig2_sentToMudString;
    Signal2<QString> sig2_sentToUserString;
    Signal2<MudLine> sig2_mudLine;

    // Same stream as sig2_sentToUserString, but with ANSI and framing metadata intact.
    Signal2<TerminalOutput> sig2_sentToUserTerminal;

    Signal2<GmcpMessage> sig2_sentToUserGmcp;

    /// One complete element from MUME's XML mode, once its closing tag arrived.
    ///
    /// The parser strips these tags before anything downstream sees the text, so this is
    /// the only place the markup survives. It carries what GMCP has no package for: which
    /// blow landed on whom, what is lying in the room, and who spoke. Emitted after the
    /// terminal output of the line that closed the element.
    Signal2<XmlElement> sig2_sentToUserXml;

    /// One event in a fight -- a blow, a flee, a bash, a cast starting or breaking -- read off
    /// a line of MUME's output. GMCP carries the state of a fight but none of its events, so
    /// these are recognised once, here, instead of by every frontend. Emitted after the line's
    /// own terminal output. A line that ends an effect and starts its after-effect gives two:
    /// the end, then the start (afterEffectOf()).
    Signal2<CombatEvent> sig2_sentToUserCombat;

    /// One of MUME's weather or terrain lines, as WeatherLines reads it: lightning seen, thunder
    /// heard, fog drifting in, frost, ice or snow on the ground, a storm, weather magic, the
    /// Necromancer's Darkness. Only the prompt's symbols carry the sky's state in GMCP; the rest
    /// is prose, recognised here once. Emitted after the XML element it came in.
    Signal2<WeatherLine> sig2_weatherLine;
    /// The ground where the body stands -- snow lying, frost, ice on water -- complete at each
    /// prompt that ends a room display or a change of the ground. See GroundTracker.
    Signal2<GroundState> sig2_groundChanged;
    /// The objects lying in the room where the body stands, from the room display's lines less
    /// the people Room.Chars names, with what is known of each container. Complete at the
    /// prompt that ends a room display, and again at the prompt after a reply that changed what
    /// is known of a container there. See RoomContentsTracker.
    Signal2<RoomContentsSnapshot> sig2_roomContents;
    /// One reply to a container command, paired with the command that caused it: a chest
    /// opened, found locked, picked, looked into. See ContainerTracker.
    Signal2<ContainerEvent> sig2_containerEvent;
    /// A listing of what someone wears or carries, or of a container, complete: "You are
    /// using:", "You are carrying:", "backpack (used) :", "Miltar is using:". See
    /// ItemBlockTracker.
    Signal2<ItemBlock> sig2_itemBlock;
    /// One line that changed, or refused to change, what the player wears or carries: "You
    /// fasten a sable pouch on your belt." See parseItemEvent.
    Signal2<ItemEvent> sig2_itemEvent;
    Signal2<ItemCommandObservation> sig2_itemCommand;
    /// MUME's replies to `stat`, `score` and `info`, and the burden line of `info`, complete.
    /// See CharLinesTracker.
    Signal2<CharStat> sig2_charStat;
    Signal2<CharScore> sig2_charScore;
    Signal2<CharBurden> sig2_charBurden;
    /// The wimpy as MUME last stated it: "Wimpy set to: 120", or a `stat` or `info` saying it.
    Signal2<CharWimpy> sig2_charWimpy;
    Signal2<CharImproved> sig2_charImproved;
    Signal2<CharLanguages> sig2_charLanguages;
    /// The followers of the player's character after a change -- a bond made or ended, one left
    /// behind or back, an order answered. See CharFollowersTracker.
    Signal2<CharFollowers> sig2_charFollowers;
    /// MUME's verdict on `consider <character>`. An event. See CharConsider.
    Signal2<CharConsider> sig2_charConsider;
    Signal2<TrackEvent> sig2_charTrack;
    Signal2<CharWhois> sig2_charWhois;
    /// A line that turned the player's hunger or thirst on or off. See CharNeedsTracker.
    Signal2<CharNeedLine> sig2_charNeedLine;
    /// A command MUME refused, in a sentence no other reader takes. An event. See CharRefused.
    Signal2<CharRefused> sig2_charRefused;
    /// A message on the group's channel. An event. See CommGroup.
    Signal2<CommGroup> sig2_commGroup;
    /// A social or emote someone in the room did. An event. See RoomSocial.
    Signal2<RoomSocial> sig2_roomSocial;
    /// A player in the room raised a hand to be grouped. An event. See HandRaised.
    Signal2<HandRaised> sig2_handRaised;
    Signal2<RoomEvent> sig2_roomEvent;
    /// The doors of the room the character stands in, whole, after a change. See RoomDoorTracker.
    Signal2<RoomDoors> sig2_roomDoors;
    /// Where MUME says the player is, at the end of each room display (MMapper.Map.Position).
    /// State. See RoomPosition.
    Signal2<RoomPosition> sig2_roomPosition;
    /// MUME's answer to a look at a side, paired with the look, whichever client sent it. An
    /// event. See ExitLookTracker.
    Signal2<ExitLook> sig2_exitLook;
    /// The reply to CHAR_LEVEL_REQUEST, which is kept out of the terminal. See parseCharLevelLine.
    Signal2<CharLevel> sig2_charLevel;
    /// The reply to a CHAR_ABILITIES_*_REQUEST, which is kept out of the terminal. See
    /// parseCharAbilitiesLine.
    Signal2<CharAbilitySet> sig2_charAbilities;
    /// MUME's account menu, its `list` of characters and its one-line answers. See
    /// AccountLinesTracker.
    Signal2<AccountMenu> sig2_accountMenu;
    Signal2<AccountChars> sig2_accountChars;
    Signal2<AccountReply> sig2_accountReply;
    /// A question with its choices began to wait for an answer, or is over. See QuestionTracker.
    Signal2<QuestionState> sig2_questionState;
    /// The login prompt MUME waits at, each time it prints one, and a prompt of kind NONE when
    /// the login is over. See LoginLinesTracker. Never what the player answered.
    Signal2<LoginPrompt> sig2_loginPrompt;
    /// MUME's replies at shops, guilds and inns, and to `trop`, complete. See TradeLinesTracker.
    /// The tables and deals come at the real prompt that ends them, before sig2_realPrompt; a
    /// practised line at once, an inn quote once its "You have enough money" line came.
    Signal2<ShopList> sig2_shopList;
    Signal2<ShopDeal> sig2_shopDeal;
    Signal2<GuildTeacher> sig2_guildTeacher;
    Signal2<GuildPractised> sig2_guildPractised;
    Signal2<CharSkills> sig2_charSkills;
    Signal2<InnOffer> sig2_innOffer;
    Signal2<CharTrophies> sig2_charTrophies;
    /// Every pager line MUME sends, whoever's reply it cuts. The parser treats it as no prompt:
    /// replies stay open, the last prompt is kept, and the next line sent is its answer.
    Signal2<PagerLine> sig2_pager;
    /// A real prompt (a GA chunk that is not the pager), emitted after every reader of that
    /// prompt has published what it completed.
    Signal2<> sig2_realPrompt;
    Signal2<QuietCommandEnum, QString> sig2_quietCommand;
    Signal2<QString> sig2_quietLine;
    /// Asks whether a marked command with this token was sent lately (CommandRunner).
    Signal2<QString, bool *> sig2_quietMark;
    Signal2<> sig2_quietEnded;
    /// Something that was, or for some frontends is, kept out of the terminal. See TerminalHidden.
    Signal2<TerminalHidden> sig2_terminalHidden;
    /// What MumeXmlParser's readers made of one chunk of MUME's output, for the prioritised
    /// Log (MMapper.Log): emitted once per chunk after every reader, before sig2_realPrompt; a
    /// chunk kept from the terminal, a twiddler and a blank line give none, and a message of
    /// communication over several lines gives one.
    Signal2<LineFacts> sig2_lineFacts;
    /// A text MUME showed through its viewer, published instead of MMapper's own window while a
    /// frontend has claimed the viewer. See setViewerClaimed().
    Signal2<ViewText> sig2_viewText;
    Signal2<bool> sig2_toggledEchoMode;
    /// Whether a character is in the game changed: a rent, camp rent or quit line, MUME's
    /// account menu or login prompt, or GMCP Char.Name or Room.Info. See GameStateLines. Not
    /// emitted on connecting or disconnecting, which set it back to UNKNOWN on their own.
    Signal2<GameStateEnum> sig2_gameStateChanged;

    Signal2<MumeTimeEnum> sig2_timeOfDayChanged;
    Signal2<MumeMoonPhaseEnum> sig2_moonPhaseChanged;
    Signal2<MumeMoonVisibilityEnum> sig2_moonVisibilityChanged;
    Signal2<MumeSeasonEnum> sig2_seasonChanged;
    Signal2<PromptWeatherEnum> sig2_weatherChanged;
    Signal2<PromptFogEnum> sig2_fogChanged;
    Signal2<MumeMoment> sig2_tick;

    Signal2<> sig2_gainedLevel;

private:
    MumeTimeEnum m_timeOfDay = MumeTimeEnum::UNKNOWN;
    MumeMoonPhaseEnum m_moonPhase = MumeMoonPhaseEnum::UNKNOWN;
    MumeMoonVisibilityEnum m_moonVisibility = MumeMoonVisibilityEnum::UNKNOWN;
    MumeSeasonEnum m_season = MumeSeasonEnum::UNKNOWN;
    PromptWeatherEnum m_weather = PromptWeatherEnum::NICE;
    PromptFogEnum m_fog = PromptFogEnum::NO_FOG;
    GameStateEnum m_gameState = GameStateEnum::UNKNOWN;
    bool m_viewerClaimed = false;
    bool m_echo = true;
    QuestionState m_question;
    QStringList m_leavingIds;
    CommandQueryFn m_commandQuery;
    CommandOpenFn m_commandPending;
    /// What the parser said of the chunk it is about to send to the user: its text, to know the
    /// chunk by, and the parts of it that are a room's description. See observeTerminalSpans().
    struct NODISCARD PendingSpans final
    {
        QString text;
        std::vector<TerminalSpan> roomDescription;
        bool stat = false;
        std::vector<XmlSpan> xml;
    };
    std::optional<PendingSpans> m_pendingSpans;

public:
    void observeConnected();
    void observeDisconnected();
    void observeSentToMud(const QString &ba);
    void observeSentToUser(const QString &ba);
    void observeSentToUserTerminal(SendToUserSourceEnum source, const QString &text, bool goAhead);
    /// Said by the parser just before it sends MUME's chunk `text` to the user: which parts of it
    /// are a room's description, and whether it is a line of `stat`'s reply. The next chunk of MUME's that reaches the terminal carries them
    /// in sig2_sentToUserTerminal if it is that text; they are forgotten otherwise. This goes
    /// beside the output path and not through it, so that nothing between the parser and the
    /// user's telnet has to know of it.
    void observeTerminalSpans(const QString &text,
                              std::vector<TerminalSpan> roomDescription,
                              bool stat,
                              std::vector<XmlSpan> xml = {});
    void observeSentToUserGmcp(const GmcpMessage &m);
    void observeSentToUserXml(const XmlElement &element);
    void observeSentToUserCombat(const CombatEvent &event);
    void observeWeatherLine(const WeatherLine &line);
    void observeGround(const GroundState &state);
    void observeRoomContents(const RoomContentsSnapshot &contents);
    void observeContainerEvent(const ContainerEvent &event);
    void observeItemBlock(const ItemBlock &block);
    void observeItemEvent(const ItemEvent &event);
    void observeCharStat(const CharStat &stat) { sig2_charStat.invoke(stat); }
    void observeCharScore(const CharScore &score) { sig2_charScore.invoke(score); }
    void observeCharBurden(const CharBurden &burden) { sig2_charBurden.invoke(burden); }
    void observeCharWimpy(const CharWimpy &wimpy) { sig2_charWimpy.invoke(wimpy); }
    void observeCharImproved(const CharImproved &improved) { sig2_charImproved.invoke(improved); }
    void observeCharLanguages(const CharLanguages &languages)
    {
        sig2_charLanguages.invoke(languages);
    }
    void observeCharFollowers(const CharFollowers &followers)
    {
        sig2_charFollowers.invoke(followers);
    }
    void observeCharConsider(const CharConsider &consider) { sig2_charConsider.invoke(consider); }
    void observeCharTrack(const TrackEvent &track) { sig2_charTrack.invoke(track); }
    void observeCharWhois(const CharWhois &whois) { sig2_charWhois.invoke(whois); }
    void observeItemCommand(const ItemCommandObservation &command)
    {
        sig2_itemCommand.invoke(command);
    }
    void observeCharNeedLine(const CharNeedLine &line) { sig2_charNeedLine.invoke(line); }
    void observeCharRefused(const CharRefused &refused) { sig2_charRefused.invoke(refused); }
    void observeCommGroup(const CommGroup &group) { sig2_commGroup.invoke(group); }
    void observeRoomSocial(const RoomSocial &social) { sig2_roomSocial.invoke(social); }
    void observeHandRaised(const HandRaised &hand) { sig2_handRaised.invoke(hand); }
    void observeRoomEvent(const RoomEvent &event) { sig2_roomEvent.invoke(event); }
    void observeRoomDoors(const RoomDoors &doors) { sig2_roomDoors.invoke(doors); }
    void observeRoomPosition(const RoomPosition &position) { sig2_roomPosition.invoke(position); }
    void observeExitLook(const ExitLook &look) { sig2_exitLook.invoke(look); }
    void observeCharLevel(const CharLevel &level) { sig2_charLevel.invoke(level); }
    void observeCharAbilities(const CharAbilitySet &set) { sig2_charAbilities.invoke(set); }
    void observeAccountMenu(const AccountMenu &menu) { sig2_accountMenu.invoke(menu); }
    void observeAccountChars(const AccountChars &chars) { sig2_accountChars.invoke(chars); }
    void observeAccountReply(const AccountReply &reply) { sig2_accountReply.invoke(reply); }
    void observeQuestion(const Question &question);
    /// The open question is over; nothing when none is.
    void observeQuestionOver();
    void observeLoginPrompt(const LoginPrompt &prompt) { sig2_loginPrompt.invoke(prompt); }
    void observeShopList(const ShopList &list) { sig2_shopList.invoke(list); }
    void observeShopDeal(const ShopDeal &deal) { sig2_shopDeal.invoke(deal); }
    void observeGuildTeacher(const GuildTeacher &teacher) { sig2_guildTeacher.invoke(teacher); }
    void observeGuildPractised(const GuildPractised &practised)
    {
        sig2_guildPractised.invoke(practised);
    }
    void observeCharSkills(const CharSkills &skills) { sig2_charSkills.invoke(skills); }
    void observeInnOffer(const InnOffer &offer) { sig2_innOffer.invoke(offer); }
    void observeCharTrophies(const CharTrophies &trophies) { sig2_charTrophies.invoke(trophies); }
    void observePager(const PagerLine &pager) { sig2_pager.invoke(pager); }
    void observeRealPrompt() { sig2_realPrompt.invoke(); }
    void observeQuietCommand(const QuietCommandEnum what, const QString &line = {})
    {
        sig2_quietCommand.invoke(what, line);
    }
    void observeQuietLine(const QString &plain) { sig2_quietLine.invoke(plain); }
    NODISCARD bool sentQuietMark(const QString &token)
    {
        bool sent = false;
        sig2_quietMark.invoke(token, &sent);
        return sent;
    }
    void observeMudLine(const MudLine &line) { sig2_mudLine.invoke(line); }
    void setLeavingIds(const QStringList &ids) { m_leavingIds = ids; }
    NODISCARD const QStringList &leavingIds() const { return m_leavingIds; }
    void setCommandLookup(CommandQueryFn query, CommandOpenFn pending)
    {
        m_commandQuery = std::move(query);
        m_commandPending = std::move(pending);
    }
    NODISCARD std::optional<SentCommand> findCommand(const CommandMatchFn &accepts,
                                                     const CommandMatchEnum match) const
    {
        return m_commandQuery ? m_commandQuery(accepts, match) : std::nullopt;
    }
    NODISCARD CommandPendingEnum commandPending(const QString &id) const
    {
        return m_commandPending ? m_commandPending(id) : CommandPendingEnum::CLOSED;
    }
    void observeQuietEnded() { sig2_quietEnded.invoke(); }
    void observeTerminalHidden(const TerminalHidden &hidden) { sig2_terminalHidden.invoke(hidden); }
    void observeLineFacts(const LineFacts &facts) { sig2_lineFacts.invoke(facts); }
    void observeViewText(const ViewText &view) { sig2_viewText.invoke(view); }
    /// Whether a frontend has claimed MUME's viewer: viewed texts then go out as sig2_viewText
    /// and MMapper opens no window of its own for them.
    void setViewerClaimed(const bool claimed) { m_viewerClaimed = claimed; }
    void observeToggledEchoMode(bool echo);
    /// What a line or a GMCP message said about the game state; see nextGameState().
    void observeGameState(GameStateEnum seen);

    void observeTimeOfDay(MumeTimeEnum timeOfDay);
    void observeMoonPhase(MumeMoonPhaseEnum moonPhase);
    void observeMoonVisibility(MumeMoonVisibilityEnum moonVisibility);
    void observeSeason(MumeSeasonEnum season);
    void observeWeather(PromptWeatherEnum weather);
    void observeFog(PromptFogEnum fog);
    void observeTick(const MumeMoment &moment) { sig2_tick.invoke(moment); }

    void observeGainedLevel() { sig2_gainedLevel.invoke(); }

public:
    NODISCARD MumeTimeEnum getTimeOfDay() const { return m_timeOfDay; }
    NODISCARD MumeMoonPhaseEnum getMoonPhase() const { return m_moonPhase; }
    NODISCARD MumeMoonVisibilityEnum getMoonVisibility() const { return m_moonVisibility; }
    NODISCARD MumeSeasonEnum getSeason() const { return m_season; }
    NODISCARD PromptWeatherEnum getWeather() const { return m_weather; }
    NODISCARD PromptFogEnum getFog() const { return m_fog; }
    NODISCARD GameStateEnum getGameState() const { return m_gameState; }
    NODISCARD bool isViewerClaimed() const { return m_viewerClaimed; }
    NODISCARD bool isEchoOn() const { return m_echo; }
};
