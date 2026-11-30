// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2019 The MMapper Authors
// Author: Ulf Hermann <ulfonk_mennhar@gmx.de> (Alve)
// Author: Marek Krejza <krejza@gmail.com> (Caligor)
// Author: Nils Schimmelmann <nschimme@gmail.com> (Jahara)

#include "abstractparser.h"

#include "../global/Consts.h"
#include "../global/LineUtils.h"
#include "../global/StringView.h"
#include "../global/TextUtils.h"
#include "../global/logging.h"
#include "../global/parserutils.h"
#include "../map/CommandId.h"
#include "../map/ExitDirection.h"
#include "CommandQueue.h"
#include "mumeproto/mumeclock.h"

#include <algorithm>
#include <cassert>
#include <memory>
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include <QObject>
#include <QStringList>

using namespace char_consts;

AbstractParserOutputs::~AbstractParserOutputs() = default;

AbstractParser::AbstractParser(MumeClock &mc,
                               QObject *const parent,
                               AbstractParserOutputs &outputs,
                               ParserCommonData &commonData)
    : ParserCommon{parent, mc, outputs, commonData}
{}

MumeXmlParserBase::~MumeXmlParserBase() = default;
AbstractParser::~AbstractParser() = default;

void MumeXmlParserBase::onReset()
{
    m_commonData.promptFlags.reset();
    m_commonData.lastPrompt = "";
    getQueue().clear();
}

void MumeXmlParserBase::parseExits(std::ostream &os)
{
    os << mmqt::toStdStringUtf8(m_commonData.exits);
}

// NOTE: This is now fully redundant, since room sanitizer::sanitizeXXX()
// handles whitespace, removes ansi codes, and converts from Utf8 to ASCII.
//
QString normalizeStringCopy(QString string)
{
    // Remove ANSI first, since we don't want Utf8
    // transliterations to accidentally count as ANSI.
    ParserUtils::removeAnsiMarksInPlace(string);
    mmqt::toAsciiInPlace(string);
    string.remove(char_consts::C_CARRIAGE_RETURN);
    return string;
}

void AbstractParser::slot_parseNewUserInput(const TelnetData &data)
{
    const auto &line = data.line.getQByteArray();
    auto parse_and_send = [this, &line]() {
        sendToUser(SendToUserSourceEnum::NoLongerPrompted, "", true);

        auto parse = [this, &line]() -> bool {
            const QString input = mmqt::getCommand(line);

            try {
                return parseSimpleCommand(input);
            } catch (const std::exception &ex) {
                qWarning() << "Exception: " << ex.what();
                sendToUser(SendToUserSourceEnum::FromMMapper,
                           QString::asprintf("An exception occurred: %s\n", ex.what()));
                sendPromptToUser();
                return false;
            }
        };

        if (parse()) {
            sendToMud(QString::fromUtf8(line));
        }
    };

    switch (data.type) {
    case TelnetDataEnum::Backspace:
    case TelnetDataEnum::Empty:
        qWarning() << "unexpected Backspace or Empty command";
        sendToMud(QString::fromUtf8(line));
        break;
    case TelnetDataEnum::Prompt:
        qWarning() << "prompt sent from user to mud";
        sendToMud(QString::fromUtf8(line));
        break;
    case TelnetDataEnum::CRLF:
    case TelnetDataEnum::LF:
        parse_and_send();
        break;
    }
}

void AbstractParser::doMove(const CommandEnum cmd)
{
    // REVISIT: should "look" commands be queued?
    assert(isDirectionNESWUD(cmd) || cmd == CommandEnum::LOOK);
    getQueue().enqueue(cmd);
}

void ParserCommon::sendPromptToUser()
{
    auto &overrideSendPrompt = m_commonData.overrideSendPrompt;
    if (overrideSendPrompt) {
        overrideSendPrompt = false;
        return;
    }

    auto &lastPrompt = m_commonData.lastPrompt;
    if (!lastPrompt.isEmpty()) {
        // REVISIT: Technically this is from MUME, but it's being duplicated here.
        sendToUser(SendToUserSourceEnum::DuplicatePrompt, lastPrompt, true);
        return;
    }

    sendToUser(SendToUserSourceEnum::SimulatedPrompt, QStringLiteral("?>"), true);
}
