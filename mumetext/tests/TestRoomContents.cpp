// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 The MMapper Authors

#include "FakeCommandList.h"
#include "TestRoomContents.h"

#include "mumetext/ContainerLines.h"
#include "mumetext/KeeperTell.h"
#include "mumetext/RoomContents.h"
#include "mumetext/XmlElement.h"

#include <QtTest/QtTest>

// The room lines and replies here are MUME's own, from the powwow logs (2005-2009) and from
// MMapper's logs of 2026. Those are one player's settings with a client's additions mixed in,
// so what is tested is the stable core of each message.

namespace {

/// A GMCP message as MUME sends it ("Room.Chars.Set [...]"), the way MMapper hands it on.
void receiveGmcp(RoomContentsTracker &tracker, const QByteArray &raw)
{
    const qsizetype space = raw.indexOf(' ');
    const QByteArray name = (space < 0 ? raw : raw.left(space)).toLower();
    const QByteArray json = space < 0 ? QByteArray{} : raw.mid(space + 1);
    if (name == "room.chars.set") {
        tracker.receiveChars(RoomCharsChangeEnum::SET, json);
    } else if (name == "room.chars.add") {
        tracker.receiveChars(RoomCharsChangeEnum::ADD, json);
    } else if (name == "room.chars.update") {
        tracker.receiveChars(RoomCharsChangeEnum::UPDATE, json);
    } else if (name == "room.chars.remove") {
        tracker.receiveChars(RoomCharsChangeEnum::REMOVE, json);
    }
}

constexpr int64_t NOW = 1790000000;

NODISCARD XmlElement element(const XmlTagEnum tag, const QString &text = QString{})
{
    XmlElement result;
    result.tag = tag;
    result.name = std::string{to_string_view(tag)};
    result.text = text;
    return result;
}

/// A room display: its name, its description, and the element MMapper hands the tracker.
NODISCARD XmlElement room(const QString &name, const std::vector<XmlElement> &extra = {})
{
    XmlElement result = element(XmlTagEnum::ROOM);
    result.children.push_back(element(XmlTagEnum::NAME, name));
    result.children.push_back(
        element(XmlTagEnum::DESCRIPTION,
                QStringLiteral("This small room is cluttered with the belongings of the guards.")));
    for (const XmlElement &child : extra) {
        result.children.push_back(child);
    }
    return result;
}

/// The objects of a room display with `lines` as its dynamic lines, as at its prompt.
NODISCARD RoomContentsSnapshot shown(RoomContentsTracker &tracker,
                                     const XmlElement &display,
                                     const QString &lines,
                                     const QString &key = QStringLiteral("1234"))
{
    std::ignore = tracker.receive(display, lines, key);
    const auto result = tracker.receive(element(XmlTagEnum::PROMPT), QString{}, QString{});
    if (!result.has_value()) {
        QTest::qFail("no contents at the prompt", __FILE__, __LINE__);
        return RoomContentsSnapshot{};
    }
    return *result;
}

NODISCARD std::vector<ContainerEvent> exchange(ContainerTracker &tracker,
                                               FakeCommandList &commands,
                                               const QString &command,
                                               const QStringList &replies)
{
    std::vector<ContainerEvent> events;
    if (!command.isEmpty()) {
        std::ignore = commands.add(command);
    }
    for (const QString &line : replies) {
        for (ContainerEvent &event : tracker.receiveLine(line, NOW)) {
            events.push_back(std::move(event));
        }
    }
    for (ContainerEvent &event : tracker.receivePrompt(NOW)) {
        events.push_back(std::move(event));
    }
    if (!command.isEmpty()) {
        commands.pop();
    }
    return events;
}

/// A tracker whose room holds a wooden chest, a torch, a stone chest and a corpse.
NODISCARD ContainerTracker trackerInRoom()
{
    RoomContentsTracker contents;
    RoomContentsSnapshot snapshot = shown(contents,
                                          room(QStringLiteral("The Guard Room")),
                                          QStringLiteral(
                                              "A wooden chest stands in the corner.\n"
                                              "A large torch lies here among the dust.\n"
                                              "A large stone chest is here.\n"
                                              "The corpse of a rooster is lying here.\n"));
    ContainerTracker tracker;
    tracker.decorate(snapshot);
    return tracker;
}

NODISCARD ContainerEvent only(const std::vector<ContainerEvent> &events)
{
    if (events.size() != 1) {
        QTest::qFail(qPrintable(QStringLiteral("expected one event, got %1").arg(events.size())),
                     __FILE__,
                     __LINE__);
        return ContainerEvent{};
    }
    return events.front();
}

} // namespace

void TestRoomContents::keywordTest()
{
    QCOMPARE(containerKeyword(QStringLiteral("A wooden chest stands in the corner.")),
             QStringLiteral("chest"));
    QCOMPARE(containerKeyword(QStringLiteral("The corpse of a rooster is lying here.")),
             QStringLiteral("corpse"));
    QCOMPARE(containerKeyword(QStringLiteral("A sturdy leather backpack has been left here.")),
             QStringLiteral("backpack"));
    QVERIFY(containerKeyword(QStringLiteral("A large torch lies here among the dust.")).isEmpty());
    // A table and a desk are containers: what lies on them is taken from them (the user, 2026-11-03); the line of what lies on one is not a second.
    QCOMPARE(containerKeyword(QStringLiteral("A small oaken table has been set here.")),
             QStringLiteral("table"));
    QCOMPARE(containerKeyword(QStringLiteral("A heavy desk, made of solid oak, stands here.")),
             QStringLiteral("desk"));
    QVERIFY(containerKeyword(QStringLiteral("On the table, there is a torch.")).isEmpty());
    // Indemma's live test of 2026-10-03: a container's contents on a line of their own.
    QVERIFY(containerKeyword(QStringLiteral("In the rack is a cudgel.")).isEmpty());
    QCOMPARE(containerKeyword(QStringLiteral("A weapons rack stands against the wall.")),
             QStringLiteral("rack"));
    QVERIFY(
        containerKeyword(
            QStringLiteral(
                "A large bulletin board, entitled \"Board of the Free Peoples\", is mounted here."))
            .isEmpty());
    // Whole words only, and a tree's trunk is no chest.
    QVERIFY(containerKeyword(QStringLiteral("A chestnut tree grows here.")).isEmpty());
    QVERIFY(containerKeyword(QStringLiteral("The trunk of an ancient oak is covered in moss."))
                .isEmpty());
}

void TestRoomContents::namesContainerTest()
{
    QVERIFY(namesContainer(QStringLiteral("chest")));
    QVERIFY(namesContainer(QStringLiteral("che")));
    // MUME's own first keyword for "A large stone chest is here." is "stonechest".
    QVERIFY(namesContainer(QStringLiteral("stonechest"), QStringLiteral("chest")));
    QVERIFY(!namesContainer(QStringLiteral("corpse"), QStringLiteral("chest")));
    QVERIFY(!namesContainer(QStringLiteral("door")));
    QVERIFY(!namesContainer(QStringLiteral("exit")));
}

void TestRoomContents::objectKeywordTest()
{
    // The <object> texts of Indemma's live logs of 2026-10-03 and 2026-10-11.
    QCOMPARE(objectKeyword(QStringLiteral("street-lamp")), QStringLiteral("street-lamp"));
    QCOMPARE(objectKeyword(QStringLiteral("torch")), QStringLiteral("torch"));
    QCOMPARE(objectKeyword(QStringLiteral("weapons rack")), QStringLiteral("rack"));
    QCOMPARE(objectKeyword(QStringLiteral("bulletin board")), QStringLiteral("board"));
    QCOMPARE(objectKeyword(QStringLiteral("white fountain")), QStringLiteral("fountain"));
    QCOMPARE(objectKeyword(QStringLiteral("corpse of a rooster")), QStringLiteral("corpse"));
    QCOMPARE(objectKeyword(QStringLiteral("water of a small stream")), QStringLiteral("water"));
    // Articles, measures and what describes rather than names.
    QCOMPARE(objectKeyword(QStringLiteral("A large stone chest")), QStringLiteral("chest"));
    QCOMPARE(objectKeyword(QStringLiteral("a pair of leather boots")), QStringLiteral("boots"));
    QCOMPARE(objectKeyword(QStringLiteral("a keyring with several keys")),
             QStringLiteral("keyring"));
    QVERIFY(objectKeyword(QString{}).isEmpty());
}

void TestRoomContents::objectNamesTest()
{
    // Fornost as Indemma's live log of 2026-10-11 shows it, with the <object> elements MUME put
    // in the lines, in their order: a linkless player's weapon among them.
    RoomContentsTracker tracker;
    receiveGmcp(
        tracker,
        (QByteArray{
            R"(Room.Chars.Set [{"id":7,"name":"Cainmir","desc":"Cainmir the Dúnadan, wielding a backsword, is standing here."}])"}));
    std::vector<XmlElement> marked;
    for (const char *const name : {"torch",
                                   "backsword",
                                   "street-lamp",
                                   "torch",
                                   "weapons rack",
                                   "cudgel",
                                   "water of a small stream",
                                   "small stream"}) {
        marked.push_back(element(XmlTagEnum::OBJECT, QString::fromUtf8(name)));
    }
    const RoomContentsSnapshot snapshot
        = shown(tracker,
                room(QStringLiteral("Fornost Market"), marked),
                QStringLiteral(
                    "A large torch lies here among the dust.\n"
                    "Cainmir the Dunadan, wielding a backsword, is standing here (linkless).\n"
                    "There is an old street-lamp on the border of the street.\n"
                    "A large torch lies here among the dust.\n"
                    "A weapons rack stands against the wall.\n"
                    "In the rack is a cudgel.\n"
                    "The water of a small stream flows softly over the rocks here.\n"
                    "A Dunadan soldier is here busily performing his duties.\n"));
    QCOMPARE(snapshot.objects.size(), size_t{6});

    const RoomObject &torch = snapshot.objects.at(0);
    QCOMPARE(torch.name, QStringLiteral("torch"));
    QCOMPARE(torch.keyword, QStringLiteral("torch"));
    QCOMPARE(torch.target, QStringLiteral("torch"));
    QVERIFY(!torch.container);

    const RoomObject &lamp = snapshot.objects.at(1);
    QCOMPARE(lamp.name, QStringLiteral("street-lamp"));
    QCOMPARE(lamp.keyword, QStringLiteral("street-lamp"));

    const RoomObject &second = snapshot.objects.at(2);
    QCOMPARE(second.name, QStringLiteral("torch"));
    QCOMPARE(second.target, QStringLiteral("2.torch"));

    const RoomObject &rack = snapshot.objects.at(3);
    QCOMPARE(rack.name, QStringLiteral("weapons rack"));
    QVERIFY(rack.container);
    QCOMPARE(rack.keyword, QStringLiteral("rack"));
    QCOMPARE(rack.target, QStringLiteral("rack"));
    QCOMPARE(rack.holds.size(), size_t{1});
    QCOMPARE(rack.holds.at(0).name, QStringLiteral("cudgel"));

    const RoomObject &stream = snapshot.objects.at(4);
    QCOMPARE(stream.name, QStringLiteral("water of a small stream"));
    QCOMPARE(stream.keyword, QStringLiteral("water"));

    const RoomObject &soldier = snapshot.objects.at(5);
    QVERIFY(soldier.name.isEmpty());
    QVERIFY(soldier.keyword.isEmpty());
    QVERIFY(soldier.target.isEmpty());
}

void TestRoomContents::thingsOnAFixtureTest()
{
    RoomContentsTracker tracker;
    std::vector<XmlElement> marked;
    for (const char *const name : {"Welcome Sign",
                                   "throne of Mandos",
                                   "piece of cheese",
                                   "torch",
                                   "hunting knife",
                                   "large fountain"}) {
        marked.push_back(element(XmlTagEnum::OBJECT, QString::fromUtf8(name)));
    }
    const RoomContentsSnapshot snapshot
        = shown(tracker,
                room(QStringLiteral("Halls of Mandos"), marked),
                QStringLiteral(
                    "A Welcome Sign for new players is here.\n"
                    "The throne of Mandos can be seen in the largest cavern.\n"
                    "On the throne, there are a piece of cheese, a torch, and a hunting knife.\n"
                    "A large fountain, made from grey stone, pours water from its centre.\n"));
    QCOMPARE(snapshot.objects.size(), size_t{3});
    const RoomObject &throne = snapshot.objects.at(1);
    QCOMPARE(throne.name, QStringLiteral("throne of Mandos"));
    QVERIFY(throne.container);
    QCOMPARE(throne.keyword, QStringLiteral("throne"));
    QCOMPARE(throne.target, QStringLiteral("throne"));
    QCOMPARE(throne.holds.size(), size_t{3});
    QCOMPARE(throne.holds.at(0).name, QStringLiteral("piece of cheese"));
    QCOMPARE(throne.holds.at(1).name, QStringLiteral("torch"));
    QCOMPARE(throne.holds.at(2).name, QStringLiteral("hunting knife"));
    QCOMPARE(snapshot.objects.at(2).name, QStringLiteral("large fountain"));
    QCOMPARE(snapshot.objects.at(2).index, 2);

    RoomContentsTracker twice;
    std::vector<XmlElement> rack;
    for (const char *const name : {"weapons rack", "cudgel", "cudgel"}) {
        rack.push_back(element(XmlTagEnum::OBJECT, QString::fromUtf8(name)));
    }
    const RoomContentsSnapshot racked = shown(twice,
                                              room(QStringLiteral("Guild"), rack),
                                              QStringLiteral(
                                                  "A weapons rack stands against the wall.\n"
                                                  "In the rack are a cudgel and a cudgel.\n"));
    QCOMPARE(racked.objects.size(), size_t{1});
    QCOMPARE(racked.objects.at(0).holds.size(), size_t{2});
}

void TestRoomContents::accentedCharactersLeftOutTest()
{
    // Indemma's live log of 2026-10-11: Room.Chars spells the soldier "Dúnadan", the room display
    // "Dunadan", and every soldier and officer of Fornost was listed as loot for it.
    RoomContentsTracker tracker;
    receiveGmcp(
        tracker,
        (QByteArray{
            R"(Room.Chars.Set [{"id":4,"name":"Dúnadan soldier","desc":"A Dúnadan soldier is here busily performing his duties."},)"
            R"({"id":5,"name":"Dúnadan officer","desc":"An experienced Dúnadan officer is standing here, keeping things under control."}])"}));
    const RoomContentsSnapshot snapshot
        = shown(tracker,
                room(QStringLiteral("Fornost Gate"),
                     {element(XmlTagEnum::OBJECT, QStringLiteral("street-lamp"))}),
                QStringLiteral(
                    "There is an old street-lamp on the border of the street.\n"
                    "A Dunadan soldier is here busily performing his duties.\n"
                    "A Dunadan soldier is here busily performing his duties.\n"
                    "An experienced Dunadan officer is standing here, keeping things under "
                    "control.\n"));
    QCOMPARE(snapshot.objects.size(), size_t{1});
    QCOMPARE(snapshot.objects.at(0).name, QStringLiteral("street-lamp"));
}

void TestRoomContents::objectsTest()
{
    RoomContentsTracker tracker;
    const RoomContentsSnapshot snapshot = shown(tracker,
                                                room(QStringLiteral("The Guard Room")),
                                                QStringLiteral(
                                                    "A wooden chest stands in the corner.\n"
                                                    "A large torch lies here among the dust.\n"
                                                    "A wooden chest stands in the corner.\n"
                                                    "The corpse of a rooster is lying here.\n"));
    QCOMPARE(snapshot.roomKey, QStringLiteral("1234"));
    QVERIFY(snapshot.seen);
    QVERIFY(snapshot.entered);
    QCOMPARE(snapshot.objects.size(), size_t{4});

    const RoomObject &first = snapshot.objects.at(0);
    QCOMPARE(first.index, 0);
    QCOMPARE(first.line, QStringLiteral("A wooden chest stands in the corner."));
    QVERIFY(first.container);
    QCOMPARE(first.keyword, QStringLiteral("chest"));
    QCOMPARE(first.target, QStringLiteral("chest"));
    QVERIFY(!first.state.open.has_value());
    QCOMPARE(first.state.known, int64_t{0});

    const RoomObject &torch = snapshot.objects.at(1);
    QVERIFY(!torch.container);
    QVERIFY(torch.keyword.isEmpty());
    QVERIFY(torch.target.isEmpty());

    // Two identical chests are two objects, and MUME counts the second as 2.chest.
    const RoomObject &second = snapshot.objects.at(2);
    QCOMPARE(second.index, 2);
    QCOMPARE(second.target, QStringLiteral("2.chest"));

    QCOMPARE(snapshot.objects.at(3).target, QStringLiteral("corpse"));
}

void TestRoomContents::charactersLeftOutTest()
{
    RoomContentsTracker tracker;
    // Room.Chars as MUME sends it: the desc is the character's line in the room.
    receiveGmcp(
        tracker,
        (QByteArray{
            R"(Room.Chars.Set [{"id":101,"name":"a rooster","desc":"A rooster is here, strutting about."}])"}));

    XmlElement player = element(XmlTagEnum::PLAYER, QStringLiteral("Kazadoe"));
    const RoomContentsSnapshot snapshot = shown(tracker,
                                                room(QStringLiteral("Market Square"), {player}),
                                                QStringLiteral(
                                                    "A rooster is here, strutting about.\n"
                                                    "Kazadoe the Dwarf is standing here.\n"
                                                    "The corpse of a rooster is lying here.\n"));
    QCOMPARE(snapshot.objects.size(), size_t{1});
    QCOMPARE(snapshot.objects.at(0).line, QStringLiteral("The corpse of a rooster is lying here."));
    QCOMPARE(snapshot.objects.at(0).index, 0);

    // Once the rooster is gone, a line like its own is an object again.
    receiveGmcp(tracker, (QByteArray{"Room.Chars.Remove 101"}));
    const RoomContentsSnapshot later = shown(tracker,
                                             room(QStringLiteral("Market Square")),
                                             QStringLiteral(
                                                 "A rooster is here, strutting about.\n"));
    QCOMPARE(later.objects.size(), size_t{1});
}

void TestRoomContents::nameInsideAWordTest()
{
    RoomContentsTracker tracker;
    XmlElement player = element(XmlTagEnum::PLAYER, QStringLiteral("Tor"));
    const RoomContentsSnapshot snapshot = shown(tracker,
                                                room(QStringLiteral("Market Square"), {player}),
                                                QStringLiteral("Tor the Dwarf is standing here.\n"
                                                               "A Torch lies here.\n"
                                                               "A Hector statue is here.\n"));
    QCOMPARE(snapshot.objects.size(), size_t{2});
    QCOMPARE(snapshot.objects.at(0).line, QStringLiteral("A Torch lies here."));
}

void TestRoomContents::terrainLeftOutTest()
{
    // MMapper's buffer of dynamic lines takes in the <terrain> text too, which is the ground,
    // not an object; and an <object> element inside a line names it.
    RoomContentsTracker tracker;
    XmlElement terrain = element(XmlTagEnum::TERRAIN,
                                 QStringLiteral("There is a lot of snow on the ground."));
    XmlElement object = element(XmlTagEnum::OBJECT, QStringLiteral("A large stone chest"));
    const RoomContentsSnapshot snapshot
        = shown(tracker,
                room(QStringLiteral("A Snowy Glade"), {terrain, object}),
                QStringLiteral("There is a lot of snow on the ground.\n"
                               "\x1b[33mA large stone chest is here.\x1b[0m\n"));
    QCOMPARE(snapshot.objects.size(), size_t{1});
    QCOMPARE(snapshot.objects.at(0).line, QStringLiteral("A large stone chest is here."));
    QCOMPARE(snapshot.objects.at(0).name, QStringLiteral("A large stone chest"));
}

void TestRoomContents::unseenRoomTest()
{
    RoomContentsTracker tracker;
    XmlElement dark = element(XmlTagEnum::ROOM);
    dark.children.push_back(element(XmlTagEnum::NAME, QStringLiteral("It is pitch black...")));
    const RoomContentsSnapshot snapshot = shown(tracker,
                                                dark,
                                                QStringLiteral("You see nothing but darkness.\n"));
    QVERIFY(!snapshot.seen);
    QVERIFY(snapshot.objects.empty());
}

void TestRoomContents::onlyAtPromptTest()
{
    RoomContentsTracker tracker;
    // A prompt with no room display before it says nothing about the room.
    QVERIFY(!tracker.receive(element(XmlTagEnum::PROMPT), QString{}, QString{}).has_value());
    QVERIFY(!tracker
                 .receive(room(QStringLiteral("The Guard Room")),
                          QStringLiteral("A wooden chest stands in the corner.\n"),
                          QStringLiteral("1"))
                 .has_value());
    QVERIFY(!tracker.receive(element(XmlTagEnum::WEATHER), QString{}, QString{}).has_value());
    QVERIFY(tracker.receive(element(XmlTagEnum::PROMPT), QString{}, QString{}).has_value());
    QVERIFY(!tracker.receive(element(XmlTagEnum::PROMPT), QString{}, QString{}).has_value());
}

void TestRoomContents::commandTest()
{
    const auto open = parseContainerCommand(QStringLiteral("op chest"));
    QVERIFY(open.has_value());
    QCOMPARE(open->action, ContainerActionEnum::OPEN);
    QCOMPARE(open->target, QStringLiteral("chest"));
    QVERIFY(open->container);

    const auto second = parseContainerCommand(QStringLiteral("unlock 2.chest"));
    QVERIFY(second.has_value());
    QCOMPARE(second->action, ContainerActionEnum::UNLOCK);
    QCOMPARE(second->target, QStringLiteral("2.chest"));
    QCOMPARE(second->word, QStringLiteral("chest"));
    QCOMPARE(second->ordinal, 2);

    const auto examine = parseContainerCommand(QStringLiteral("exami chest"));
    QVERIFY(examine.has_value());
    QCOMPARE(examine->action, ContainerActionEnum::LOOK);

    const auto lookIn = parseContainerCommand(QStringLiteral("look in corpse"));
    QVERIFY(lookIn.has_value());
    QCOMPARE(lookIn->action, ContainerActionEnum::LOOK);
    QCOMPARE(lookIn->target, QStringLiteral("corpse"));

    const auto get = parseContainerCommand(QStringLiteral("get all chest"));
    QVERIFY(get.has_value());
    QCOMPARE(get->action, ContainerActionEnum::GET);
    QCOMPARE(get->item, QStringLiteral("all"));
    QCOMPARE(get->target, QStringLiteral("chest"));

    const auto put = parseContainerCommand(QStringLiteral("put all backpack"));
    QVERIFY(put.has_value());
    QCOMPARE(put->action, ContainerActionEnum::PUT);

    // Doors keep their place in line but are not containers.
    const auto door = parseContainerCommand(QStringLiteral("open exit w"));
    QVERIFY(door.has_value());
    QVERIFY(!door->container);
    const auto sarcophagusDoor = parseContainerCommand(QStringLiteral("open sarcophagus d"));
    QVERIFY(sarcophagusDoor.has_value());
    QVERIFY(!sarcophagusDoor->container);

    // Not container commands at all.
    QVERIFY(!parseContainerCommand(QStringLiteral("get torch")).has_value());
    QVERIFY(!parseContainerCommand(QStringLiteral("look chest")).has_value());
    QVERIFY(!parseContainerCommand(QStringLiteral("north")).has_value());
    QVERIFY(!parseContainerCommand(QStringLiteral("o chest")).has_value());
}

void TestRoomContents::itemTest()
{
    const ContainerItem ring = parseContainerItem(QStringLiteral("a gold ring"));
    QCOMPARE(ring.name, QStringLiteral("a gold ring"));
    QCOMPARE(ring.count, 1);

    const ContainerItem scrolls = parseContainerItem(QStringLiteral("three azure scrolls"));
    QCOMPARE(scrolls.name, QStringLiteral("azure scrolls"));
    QCOMPARE(scrolls.count, 3);

    const ContainerItem sword = parseContainerItem(QStringLiteral(
        "the black sword (flawless); it glows blue; it emits a faint humming sound"));
    QCOMPARE(sword.name, QStringLiteral("the black sword"));
    QCOMPARE(sword.text,
             QStringLiteral(
                 "the black sword (flawless); it glows blue; it emits a faint humming sound"));

    QCOMPARE(parseContainerItem(QStringLiteral("a nasty orkish fang (flawless)")).name,
             QStringLiteral("a nasty orkish fang"));
}

void TestRoomContents::openTest()
{
    ContainerTracker tracker = trackerInRoom();
    FakeCommandList commands;
    commands.attach(tracker);
    const ContainerEvent opened = only(
        exchange(tracker, commands, QStringLiteral("op chest"), {"Ok.", ""}));
    QCOMPARE(opened.command.action, ContainerActionEnum::OPEN);
    QCOMPARE(opened.result, ContainerResultEnum::OPENED);
    QCOMPARE(opened.index, 0);
    QCOMPARE(opened.text, QStringLiteral("Ok."));

    const ContainerEvent already = only(
        exchange(tracker,
                 commands,
                 QStringLiteral("op chest"),
                 {"But it's already open!",
                  "\x1b[31;1mA mastiff\x1b[31;1m tries to hit you, but your parry is "
                  "successful.\x1b[0m",
                  ""}));
    QCOMPARE(already.result, ContainerResultEnum::ALREADY_OPEN);

    const ContainerEvent closed = only(
        exchange(tracker, commands, QStringLiteral("close chest"), {"Ok."}));
    QCOMPARE(closed.result, ContainerResultEnum::CLOSED);
}

void TestRoomContents::lockedTest()
{
    ContainerTracker tracker = trackerInRoom();
    FakeCommandList commands;
    commands.attach(tracker);
    const ContainerEvent locked = only(
        exchange(tracker, commands, QStringLiteral("op 2.chest"), {"It seems to be locked.", ""}));
    QCOMPARE(locked.result, ContainerResultEnum::LOCKED);
    QCOMPARE(locked.index, 2);

    const ContainerEvent noKey = only(
        exchange(tracker,
                 commands,
                 QStringLiteral("unlock 2.chest"),
                 {"You don't have the proper key."}));
    QCOMPARE(noKey.result, ContainerResultEnum::NO_KEY);

    const RoomContentsSnapshot now = tracker.current();
    QCOMPARE(now.objects.at(2).state.locked, std::optional<bool>{true});
    QCOMPARE(now.objects.at(2).state.open, std::optional<bool>{false});
    QCOMPARE(now.objects.at(2).state.known, NOW);
    QVERIFY(!now.objects.at(0).state.locked.has_value());
}

void TestRoomContents::unlockTest()
{
    ContainerTracker tracker = trackerInRoom();
    FakeCommandList commands;
    commands.attach(tracker);
    std::ignore = commands.add(QStringLiteral("unlock chest"));
    const std::vector<ContainerEvent> events = exchange(
        tracker,
        commands,
        QStringLiteral("open chest"),
        {"*click*",
         "As you unlock the stonechest there is a sharp crack, and you are left holding only "
         "the handle of the key.",
         ""});
    commands.clear();
    QCOMPARE(events.size(), size_t{2});
    QCOMPARE(events.at(0).command.action, ContainerActionEnum::UNLOCK);
    QCOMPARE(events.at(0).result, ContainerResultEnum::UNLOCKED);
    QCOMPARE(events.at(1).command.action, ContainerActionEnum::UNLOCK);
    QCOMPARE(events.at(1).result, ContainerResultEnum::KEY_BROKE);
    QCOMPARE(tracker.current().objects.at(0).state.locked, std::optional<bool>{false});

    const ContainerEvent already = only(
        exchange(tracker,
                 commands,
                 QStringLiteral("unl chest"),
                 {"It's already unlocked, it seems."}));
    QCOMPARE(already.result, ContainerResultEnum::UNLOCKED);
}

void TestRoomContents::pickTest()
{
    ContainerTracker tracker = trackerInRoom();
    FakeCommandList commands;
    commands.attach(tracker);
    const ContainerEvent picking = only(
        exchange(tracker,
                 commands,
                 QStringLiteral("pick chest"),
                 {"Using your lockpicks, you try to pick the lock..."}));
    QCOMPARE(picking.result, ContainerResultEnum::PICKING);

    std::ignore = tracker.receivePrompt(NOW);
    std::ignore = tracker.receivePrompt(NOW);
    std::ignore = tracker.receivePrompt(NOW);
    std::ignore = tracker.receivePrompt(NOW);
    const ContainerEvent picked = only(
        exchange(tracker, commands, QString{}, {"/-\\|/The lock finally yields to your skill."}));
    QCOMPARE(picked.result, ContainerResultEnum::PICKED);
    QCOMPARE(picked.text, QStringLiteral("The lock finally yields to your skill."));
    QCOMPARE(tracker.current().objects.at(0).state.locked, std::optional<bool>{false});

    std::ignore = exchange(tracker,
                           commands,
                           QStringLiteral("pick 2.chest"),
                           {"Using your lockpicks, you try to pick the lock..."});
    const ContainerEvent proof = only(
        exchange(tracker, commands, QString{}, {"You seem to be unable to pick this lock."}));
    QCOMPARE(proof.result, ContainerResultEnum::PICKPROOF);
    QCOMPARE(proof.index, 2);
    QCOMPARE(tracker.current().objects.at(2).state.pickproof, std::optional<bool>{true});

    std::ignore = exchange(tracker,
                           commands,
                           QStringLiteral("pick 2.chest"),
                           {"Using your lockpicks, you try to pick the lock..."});
    const ContainerEvent failed = only(
        exchange(tracker, commands, QString{}, {"You failed to pick the lock."}));
    QCOMPARE(failed.result, ContainerResultEnum::PICK_FAILED);

    std::ignore = exchange(tracker,
                           commands,
                           QStringLiteral("pick 2.chest"),
                           {"Using your lockpicks, you try to pick the lock..."});
    const ContainerEvent stopped = only(
        exchange(tracker, commands, QString{}, {"|You stop trying to pick the lock."}));
    QCOMPARE(stopped.result, ContainerResultEnum::PICK_STOPPED);
}

void TestRoomContents::lookInTest()
{
    ContainerTracker tracker = trackerInRoom();
    FakeCommandList commands;
    commands.attach(tracker);
    const ContainerEvent contents = only(
        exchange(tracker,
                 commands,
                 QStringLiteral("exami chest"),
                 {"chest (here) : ", "a gold ring", "a gold coin", ""}));
    QCOMPARE(contents.command.action, ContainerActionEnum::LOOK);
    QCOMPARE(contents.result, ContainerResultEnum::CONTENTS);
    QCOMPARE(contents.index, 0);
    QCOMPARE(contents.items.size(), size_t{2});
    QCOMPARE(contents.items.at(0).name, QStringLiteral("a gold ring"));
    QCOMPARE(contents.items.at(1).name, QStringLiteral("a gold coin"));
    QCOMPARE(tracker.current().objects.at(0).state.open, std::optional<bool>{true});
    QCOMPARE(tracker.current().objects.at(0).state.empty, std::optional<bool>{false});

    // The header names the object by its first keyword, and a line from someone else ends the
    // listing without being one of its items.
    const ContainerEvent interrupted = only(
        exchange(tracker,
                 commands,
                 QStringLiteral("exami 2.chest"),
                 {"stonechest (here) : ",
                  "a silver rod, marked with glyphs",
                  "a nasty orkish fang (flawless)",
                  "Zmej gets a jewelled ring from a sable pouch.",
                  ""}));
    QCOMPARE(interrupted.items.size(), size_t{2});
    QCOMPARE(interrupted.index, 2);

    const ContainerEvent empty = only(
        exchange(tracker,
                 commands,
                 QStringLiteral("examine chest"),
                 {"stonechest (here) : ", "Nothing."}));
    QCOMPARE(empty.result, ContainerResultEnum::EMPTY);
    QVERIFY(empty.items.empty());

    const ContainerEvent closed = only(
        exchange(tracker, commands, QStringLiteral("exa corpse"), {"It is closed."}));
    QCOMPARE(closed.result, ContainerResultEnum::CLOSED);
    QCOMPARE(closed.index, 3);

    QVERIFY(exchange(tracker,
                     commands,
                     QStringLiteral("l in backpack"),
                     {"backpack (used) : ", "an amethyst", "two amethysts"})
                .empty());
}

void TestRoomContents::getTest()
{
    ContainerTracker tracker = trackerInRoom();
    FakeCommandList commands;
    commands.attach(tracker);
    const ContainerEvent taken = only(
        exchange(tracker,
                 commands,
                 QStringLiteral("get all chest"),
                 {"You get a leather wallet from a silver-embellished chest.",
                  "You get a chunk of metal from a silver-embellished chest.",
                  "You get a pile of coins from a silver-embellished chest.",
                  "There was 3 gold coins.",
                  ""}));
    QCOMPARE(taken.command.action, ContainerActionEnum::GET);
    QCOMPARE(taken.result, ContainerResultEnum::CONTENTS);
    QCOMPARE(taken.items.size(), size_t{4});
    QCOMPARE(taken.items.at(0).name, QStringLiteral("a leather wallet"));
    QCOMPARE(taken.items.at(3).name, QStringLiteral("gold coins"));
    QCOMPARE(taken.items.at(3).count, 3);

    const ContainerEvent nothing = only(exchange(tracker,
                                                 commands,
                                                 QStringLiteral("get all chest"),
                                                 {"You can't find anything in the chest."}));
    QCOMPARE(nothing.result, ContainerResultEnum::EMPTY);
    QCOMPARE(tracker.current().objects.at(0).state.empty, std::optional<bool>{true});

    QVERIFY(exchange(tracker,
                     commands,
                     QStringLiteral("get flask backpack"),
                     {"You get a flask of orkish draught from a leather backpack."})
                .empty());
}

void TestRoomContents::doorRepliesTest()
{
    ContainerTracker tracker = trackerInRoom();
    FakeCommandList commands;
    commands.attach(tracker);
    std::ignore = commands.add(QStringLiteral("open exit w"));
    std::ignore = commands.add(QStringLiteral("op chest"));
    QVERIFY(tracker.receiveLine(QStringLiteral("Ok."), NOW).empty());
    commands.pop();
    const std::vector<ContainerEvent> events = tracker.receiveLine(QStringLiteral("Ok."), NOW);
    commands.pop();
    QCOMPARE(events.size(), size_t{1});
    QCOMPARE(events.front().result, ContainerResultEnum::OPENED);

    QVERIFY(tracker.receiveLine(QStringLiteral("*click*"), NOW).empty());
}

void TestRoomContents::notFoundTest()
{
    ContainerTracker tracker = trackerInRoom();
    FakeCommandList commands;
    commands.attach(tracker);
    const ContainerEvent missing = only(
        exchange(tracker,
                 commands,
                 QStringLiteral("open cabinet"),
                 {"You don't see any cabinet here."}));
    QCOMPARE(missing.result, ContainerResultEnum::NOT_FOUND);
    QCOMPARE(missing.index, -1);

    const ContainerEvent notOne = only(
        exchange(tracker, commands, QStringLiteral("open corpse"), {"That's not a container."}));
    QCOMPARE(notOne.result, ContainerResultEnum::CANNOT);
}

void TestRoomContents::stateRidesAlongTest()
{
    ContainerTracker tracker = trackerInRoom();
    FakeCommandList commands;
    commands.attach(tracker);
    QVERIFY(!tracker.takeChanged());
    std::ignore = exchange(tracker,
                           commands,
                           QStringLiteral("op 2.chest"),
                           {"It seems to be locked."});
    QVERIFY(tracker.takeChanged());
    QVERIFY(!tracker.takeChanged());

    // Coming back to the room: the same lines in the same room keep what was learnt.
    RoomContentsTracker contents;
    RoomContentsSnapshot again = shown(contents,
                                       room(QStringLiteral("The Guard Room")),
                                       QStringLiteral("A wooden chest stands in the corner.\n"
                                                      "A large torch lies here among the dust.\n"
                                                      "A large stone chest is here.\n"
                                                      "The corpse of a rooster is lying here.\n"));
    tracker.decorate(again);
    QCOMPARE(again.objects.at(2).state.locked, std::optional<bool>{true});

    // Another room with a chest in it knows nothing of it.
    RoomContentsSnapshot elsewhere = shown(contents,
                                           room(QStringLiteral("A Dusty Attic")),
                                           QStringLiteral("A large stone chest is here.\n"),
                                           QStringLiteral("5678"));
    tracker.decorate(elsewhere);
    QVERIFY(!elsewhere.objects.at(0).state.locked.has_value());
}

void TestRoomContents::stateGoesWithTheObjectTest()
{
    ContainerTracker tracker = trackerInRoom();
    FakeCommandList commands;
    commands.attach(tracker);
    std::ignore = exchange(tracker,
                           commands,
                           QStringLiteral("op 2.chest"),
                           {"It seems to be locked."});

    RoomContentsTracker contents;
    RoomContentsSnapshot without = shown(contents,
                                         room(QStringLiteral("The Guard Room")),
                                         QStringLiteral("A wooden chest stands in the corner.\n"));
    tracker.decorate(without);
    RoomContentsSnapshot again = shown(contents,
                                       room(QStringLiteral("The Guard Room")),
                                       QStringLiteral("A large stone chest is here.\n"));
    tracker.decorate(again);
    QVERIFY(!again.objects.at(0).state.locked.has_value());
}

void TestRoomContents::expiryTest()
{
    ContainerTracker tracker = trackerInRoom();
    FakeCommandList commands;
    commands.attach(tracker);
    std::ignore = commands.add(QStringLiteral("op chest"));
    commands.clear();
    QVERIFY(tracker.receiveLine(QStringLiteral("Ok."), NOW).empty());
}

void TestRoomContents::npcHereTest()
{
    RoomContentsTracker room;
    QVERIFY(!room.isNpcHere("The innkeeper"));
    receiveGmcp(room,
                R"(Room.Chars.Set [{"id":1,"name":"innkeeper","type":"npc"},)"
                R"({"id":2,"name":"Dori the armourer","type":"npc"},)"
                R"({"id":3,"name":"ranger","type":"npc"},)"
                R"({"id":4,"name":"Bob","type":"ally"},)"
                R"({"id":5,"name":"citizen mercenary","type":"npc"},)"
                R"({"id":6,"name":"Kili"}])");
    QVERIFY(room.isNpcHere("The innkeeper"));
    QVERIFY(room.isNpcHere("Dori the armourer"));
    QVERIFY(room.isNpcHere("A citizen-mercenary"));
    QVERIFY(!room.isNpcHere("Ranger"));
    QVERIFY(!room.isNpcHere("Bob"));
    QVERIFY(!room.isNpcHere("Kili"));
    QVERIFY(!room.isNpcHere("Dori"));
    QVERIFY(!room.isNpcHere("A friend"));
    QVERIFY(!room.isNpcHere("Someone"));
    receiveGmcp(room, R"(Room.Chars.Update {"id":1,"position":"sleeping"})");
    QVERIFY(room.isNpcHere("The innkeeper"));
    receiveGmcp(room, R"(Room.Chars.Add {"id":7,"name":"Dori the armourer","type":"enemy"})");
    QVERIFY(!room.isNpcHere("Dori the armourer"));
    receiveGmcp(room, "Room.Chars.Remove 1");
    QVERIFY(!room.isNpcHere("The innkeeper"));
}

void TestRoomContents::keeperTellTest()
{
    RoomContentsTracker room;
    receiveGmcp(room, R"(Room.Chars.Set [{"id":1,"name":"innkeeper","type":"npc"}])");
    const auto element = [](const XmlTagEnum tag, const char *const text) {
        XmlElement xml;
        xml.tag = tag;
        xml.text = QString::fromUtf8(text);
        return xml;
    };
    const char *const first = "The innkeeper tells you 'It will cost you 9 gold coins, 1 silver";
    const char *const whole = "The innkeeper tells you 'It will cost you 9 gold coins, 1 silver\r\n"
                              "penny per day.'";
    QVERIFY(isKeeperTell(first, {}, {element(XmlTagEnum::TELL, first)}, room));
    QVERIFY(isKeeperTell("penny per day.'", {element(XmlTagEnum::TELL, whole)}, {}, room));
    QVERIFY(isKeeperTell(first,
                         {element(XmlTagEnum::TELL, "Bob tells you 'hello'")},
                         {element(XmlTagEnum::TELL, first)},
                         room));
    QVERIFY(!isKeeperTell(first, {}, {}, room));
    QVERIFY(!isKeeperTell(first, {element(XmlTagEnum::EMOTE, first)}, {}, room));
    QVERIFY(
        !isKeeperTell(first,
                      {element(XmlTagEnum::TELL,
                               "Bob tells you 'he said\r\n"
                               "The innkeeper tells you 'It will cost you 9 gold coins, 1 silver")},
                      {},
                      room));
    XmlElement player = element(XmlTagEnum::TELL, first);
    player.children.push_back(element(XmlTagEnum::CHARACTER, "innkeeper"));
    player.children.front().children.push_back(element(XmlTagEnum::PLAYER, "innkeeper"));
    QVERIFY(!isKeeperTell(first, {player}, {}, room));
}

QTEST_MAIN(TestRoomContents)

void TestRoomContents::campfireTest()
{
    const QString torch = QStringLiteral("A large torch lies here among the dust.");
    const QString burning = QStringLiteral(
        "A small campfire burns here, its low flames giving off only a little light.");
    const QString embers = QStringLiteral(
        "A small campfire burns here, its embers barely giving off any light.");
    const QString laid = QStringLiteral("A small campfire is here, ready to be lit.");
    const QString madeAt131733 = QString::fromUtf8(
        "Kwar\u00edn finishes gathering the wood into a pile and sets it on fire.");
    const QString madeByYou = QStringLiteral(
        "You finish gathering the wood into a pile and set it on fire.");
    const XmlElement display = room(QStringLiteral("The Guard Room"),
                                    {element(XmlTagEnum::OBJECT, QStringLiteral("torch"))});
    const XmlElement withFire = room(QStringLiteral("The Guard Room"),
                                     {element(XmlTagEnum::OBJECT, QStringLiteral("torch")),
                                      element(XmlTagEnum::OBJECT, QStringLiteral("campfire"))});
    RoomContentsTracker tracker;
    const auto prompt = [&tracker]() {
        return tracker.receive(element(XmlTagEnum::PROMPT), QString{}, QString{});
    };
    std::ignore = shown(tracker, display, torch);

    tracker.receiveLine(QString::fromUtf8("Kwar\u00edn starts gathering wood for a campfire."));
    QVERIFY(!prompt().has_value());
    tracker.receiveLine(madeAt131733);
    tracker.receiveLine(QStringLiteral("A warm fire lights the place."));
    auto made = prompt();
    QVERIFY(made.has_value());
    QVERIFY(!made->entered);
    QCOMPARE(made->objects.size(), size_t{2});
    QCOMPARE(made->objects.back().line, burning);
    QCOMPARE(made->objects.back().name, QStringLiteral("campfire"));
    QCOMPARE(made->objects.back().keyword, QStringLiteral("campfire"));
    QCOMPARE(made->objects.back().target, QStringLiteral("campfire"));

    tracker.receiveLine(madeAt131733);
    QVERIFY(!prompt().has_value());

    const auto listed = shown(tracker, withFire, torch + QLatin1Char('\n') + burning);
    QCOMPARE(listed.objects.size(), size_t{2});
    QCOMPARE(listed.objects.back().line, made->objects.back().line);
    QCOMPARE(listed.objects.back().name, made->objects.back().name);
    QCOMPARE(listed.objects.back().keyword, made->objects.back().keyword);
    QCOMPARE(listed.objects.back().target, made->objects.back().target);

    tracker.receiveLine(QString::fromUtf8("\u00dcd\u00e2g covers a campfire."));
    auto snapshot = prompt();
    QVERIFY(snapshot.has_value());
    QCOMPARE(snapshot->objects.size(), size_t{2});
    QCOMPARE(snapshot->objects.back().line, embers);

    tracker.receiveLine(QStringLiteral("A fire slowly decays into dust."));
    QVERIFY(!prompt().has_value());
    tracker.receiveLine(QStringLiteral("A campfire slowly decays into dust."));
    snapshot = prompt();
    QVERIFY(snapshot.has_value());
    QCOMPARE(snapshot->objects.size(), size_t{1});
    QCOMPARE(snapshot->objects.front().name, QStringLiteral("torch"));

    tracker.receiveLine(madeByYou);
    snapshot = prompt();
    QVERIFY(snapshot.has_value());
    QCOMPARE(snapshot->objects.size(), size_t{2});
    QCOMPARE(snapshot->objects.back().name, QStringLiteral("campfire"));
    tracker.receiveLine(QStringLiteral("The small campfire flickers and diminishes into ashes."));
    snapshot = prompt();
    QVERIFY(snapshot.has_value());
    QCOMPARE(snapshot->objects.size(), size_t{1});

    std::ignore = shown(tracker, withFire, torch + QLatin1Char('\n') + laid);
    tracker.receiveLine(madeByYou);
    snapshot = prompt();
    QVERIFY(snapshot.has_value());
    QCOMPARE(snapshot->objects.size(), size_t{2});
    QCOMPARE(snapshot->objects.back().line, burning);
    QCOMPARE(snapshot->objects.back().name, QStringLiteral("campfire"));

    std::ignore = shown(tracker, display, torch);
    tracker.receiveLine(QStringLiteral(
        "Alice says 'Bob finishes gathering the wood into a pile and sets it on fire.'"));
    tracker.receiveLine(QStringLiteral(
        "[onsmiuxlha] Bob finishes gathering the wood into a pile and sets it on fire."));
    tracker.receiveLine(QStringLiteral("You cover a campfire."));
    QVERIFY(!prompt().has_value());
}

void TestRoomContents::refreshReplacesItemsTest()
{
    RoomContentsTracker tracker;
    const auto display = room(QStringLiteral("The Guard Room"));
    const QString torch = QStringLiteral("A torch lies here.");
    // No movement or local item command: another player adds or removes objects.
    auto snapshot = shown(tracker, display, torch + QLatin1Char('\n') + torch);
    QCOMPARE(snapshot.objects.size(), size_t{2});
    QCOMPARE(snapshot.objects.front().count, 1);
    snapshot = shown(tracker, display, torch);
    QCOMPARE(snapshot.objects.size(), size_t{1});
    snapshot = shown(tracker, display, QString{});
    QVERIFY(snapshot.seen);
    QVERIFY(snapshot.objects.empty());
}
