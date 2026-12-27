#pragma once
// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 The MMapper Authors

#include "LineReader.h"
#include "RoomEvents.h"
#include "XmlElement.h"
#include "support/macros.h"

#include <cstdint>
#include <map>
#include <optional>
#include <vector>

#include <QByteArray>
#include <QString>
#include <QStringList>

/// Which of GMCP's Room.Chars messages a payload came in.
enum class NODISCARD RoomCharsChangeEnum : uint8_t { SET, ADD, UPDATE, REMOVE };

/// What MMapper has seen of one container in the room this session.
///
/// MUME's room line for a chest never says whether it is open or locked. That is only learnt
/// from the replies to commands aimed at it -- "Ok.", "*click*", "It seems to be locked." --
/// which ContainerTracker pairs with the command that caused them. A field is empty until
/// such a reply has said something about it.
struct NODISCARD ContainerState final
{
    std::optional<bool> open;
    std::optional<bool> locked;
    std::optional<bool> pickproof;
    std::optional<bool> empty;
    /// When the latest evidence arrived, in seconds since the Unix epoch; 0 when there is none.
    int64_t known = 0;
};

/// One line of the room's object list.
struct NODISCARD HeldItem final
{
    QString name;
    int count = 1;
    QString text;
};

struct NODISCARD RoomObject final
{
    /// Display row from 0, characters left out. Grouped look output does NOT prove
    /// the order used by MUME command selectors.
    int index = 0;
    /// How many identical objects the line stands for, when MUME folds them into one line.
    int count = 1;
    /// The line as MUME showed it, colour removed.
    QString line;
    /// The text of the <object> element MUME put inside the line ("street-lamp", "corpse of a
    /// rooster"). MUME's live room displays of 2026-10 mark every object line this way; it is
    /// empty only when the line carried none.
    QString name;
    /// The word a command can name the object by: for a container, the container noun of its
    /// line ("chest", "corpse"); for anything else, the head noun of `name` ("lamp" is not
    /// assumed: "street-lamp" stays whole). Empty when there is neither.
    QString keyword;
    /// What a command sent now would have to say to reach it: "chest" for the first object in
    /// the list answering to "chest", "2.chest" for the second. Empty without a keyword.
    QString target;
    bool container = false;
    ContainerState state;
    std::vector<HeldItem> holds;
};

/// The objects lying in the room where the body stands, as the last room display showed them.
struct NODISCARD RoomContentsSnapshot final
{
    /// Which room this is, for keeping container state per room: MUME's room id when Room.Info
    /// gave one, and otherwise the room's name and description.
    QString roomKey;
    QString snapshotId;
    std::vector<RoomObject> objects;
    /// False when the display could not show the room (darkness, dense fog, blindness), so
    /// that an empty list says nothing about what lies there.
    bool seen = true;
    /// True when a room display produced this, false when only a container's state changed.
    bool entered = true;
};

/// The container noun a room line names, lowercased, or an empty string when the line names
/// none. The first such noun in the line wins: "The corpse of a rooster is lying here." is a
/// corpse.
NODISCARD QString containerKeyword(const QString &line);

/// The word a command names an object by, read from the name MUME marked up for it: the last
/// word of its first phrase, lowercased ("rack" for "weapons rack", "corpse" for "corpse of a
/// rooster"), or what follows " of " after a measure ("boots" for "a pair of boots"). Empty for
/// an empty name.
NODISCARD QString objectKeyword(const QString &name);

/// True when `word`, as a command would say it ("chest", "che", "stonechest"), can name a
/// container whose noun is `keyword`, or any container when `keyword` is empty.
NODISCARD bool namesContainer(const QString &word, const QString &keyword = QString{});

/// Follows MUME's room displays to keep the list of objects in the room.
///
/// MumeXmlParser already gathers the lines of a room display that are neither its name nor its
/// description -- what lies there and who is there -- into ParserCommonData::roomContents at
/// </room>. They are handed in with the room's element here. The people among them are the
/// lines equal to a Room.Chars `desc`, and the lines holding a <character>, <player>, <enemy>
/// or <familiar> element; they are left out, and what remains are the objects, in MUME's
/// order. The list is complete at the prompt that ends the display, which comes after MMapper
/// has moved the player, so it describes the room MMapper.Map.Position has just named.
class NODISCARD RoomContentsTracker final : public LineReader
{
private:
    struct NODISCARD Person final
    {
        QString desc;
        QString name;
        bool npc = false;
    };
    std::map<int64_t, Person> m_chars;
    QStringList m_lines;
    QStringList m_objectNames;
    QStringList m_people;
    QStringList m_scenery;
    QString m_roomKey;
    bool m_seen = true;
    bool m_dirty = false;
    bool m_fromDisplay = true;

public:
    /// Folds a Room.Chars.Set, .Add, .Update or .Remove into who is in the room: `json` is the
    /// message's payload as MUME sent it (an array, an object, or for .Remove a bare number).
    void receiveChars(RoomCharsChangeEnum change, const QByteArray &json);
    /// Feeds one completed element. For a <room>, `roomLines` are its dynamic lines and
    /// `roomKey` names the room; both are ignored for any other element. Returns the room's
    /// objects at the prompt that ends a room display, and nullopt otherwise.
    NODISCARD std::optional<RoomContentsSnapshot> receive(const XmlElement &element,
                                                          const QString &roomLines,
                                                          const QString &roomKey);
    void receiveRoomEvent(const RoomEvent &event);
    void receiveLine(const QString &line);
    NODISCARD bool isNpcHere(const QString &nameInLine) const;
    NODISCARD ResetSet resetsOn() const override
    {
        return {ResetReason::DISCONNECTED, ResetReason::LEFT_GAME, ResetReason::XML_LOST};
    }
    void reset() override;

private:
    void changed();
    void addObject(const QString &line, const QString &name);
    NODISCARD RoomContentsSnapshot build() const;
    NODISCARD bool isCharacterLine(const QString &line) const;
};
