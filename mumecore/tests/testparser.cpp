// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2019 The MMapper Authors

#include "testparser.h"

#include "../src/global/Charset.h"
#include "../src/global/TextUtils.h"
#include "../src/global/parserutils.h"
#include "../src/map/mmapper2room.h"
#include "../src/map/sanitizer.h"

#include <QDebug>
#include <QString>
#include <QtTest/QtTest>

// FIXME: This is effectively a duplication of the map sanitizer functions.
namespace { // anonymous
template<typename T>
T sanitize(const T &input) = delete;
template<>
RoomName sanitize<>(const RoomName &nameStr)
{
    return RoomName{sanitizer::sanitizeOneLine(nameStr.toStdStringUtf8())};
}
template<>
RoomDesc sanitize(const RoomDesc &descStr)
{
    return RoomDesc{sanitizer::sanitizeMultiline(descStr.toStdStringUtf8())};
}
template<>
RoomContents sanitize(const RoomContents &descStr)
{
    return RoomContents{sanitizer::sanitizeMultiline(descStr.toStdStringUtf8())};
}
} // namespace

TestParser::TestParser() = default;

TestParser::~TestParser() = default;

void TestParser::removeAnsiMarksTest()
{
    QString ansiString("\033[32mHello world\033[0m");
    QString expected("Hello world");
    ParserUtils::removeAnsiMarksInPlace(ansiString);
    QCOMPARE(ansiString, expected);

    // OSC 8 hyperlinks, terminated by ST (ESC \) or BEL
    QString oscString("see \033]8;;https://mume.org/\033\\MUME\033]8;;\a now");
    ParserUtils::removeAnsiMarksInPlace(oscString);
    QCOMPARE(oscString, QString("see MUME now"));
}

void TestParser::toAsciiTest()
{
    const QString qs("N\u00F3rui N\u00EDnui");
    QCOMPARE(qs.length(), 11);
    {
        const QString expectedAscii("Norui Ninui");
        QCOMPARE(expectedAscii.length(), 11);

        auto copy = qs;
        mmqt::toAsciiInPlace(copy);
        QCOMPARE(copy, expectedAscii);
    }
    {
        const auto latin1 = mmqt::toStdStringLatin1(qs); // sanity checking
        QCOMPARE(latin1.length(), 11);
        QCOMPARE(latin1[1], '\xF3');
        QCOMPARE(latin1[7], '\xED');
    }
    {
        const auto utf8 = mmqt::toStdStringUtf8(qs);
        QCOMPARE(utf8.length(), 13);
        QCOMPARE(utf8[1], '\xC3');
        QCOMPARE(utf8[2], '\xB3');

        QCOMPARE(utf8[8], '\xC3');
        QCOMPARE(utf8[9], '\xAD');
    }
}

void TestParser::roomTextTest()
{
    // What the parser keeps of a room display: the same text the map's sanitizer made of it.
    const auto name = mmqt::makeRoomName("Room");
    const auto desc = mmqt::makeRoomDesc("Description");
    const auto contents = mmqt::makeRoomContents("Contents");
    QCOMPARE(name, sanitize(name));
    QCOMPARE(desc, sanitize(desc));
    QCOMPARE(contents, sanitize(contents));
    QCOMPARE(name.toQString(), QString("Room"));
    QCOMPARE(desc.toQString(), QString("Description\n"));
}

QTEST_MAIN(TestParser)
