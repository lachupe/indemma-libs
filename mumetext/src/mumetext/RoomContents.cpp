// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 The MMapper Authors

#include "RoomContents.h"

#include "LineText.h"

#include <array>
#include <utility>

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonValue>
#include <QRegularExpression>

namespace {

// What MUME lets a player look into, open or loot. The first half is what the powwow logs show
// as the header of a container's listing ("chest (here) :", "skeleton (here) :", "rack (here)
// :"); the rest are the furniture and vessels MUME's zones are known to hold (a table or a desk too: what lies on it can be taken, Indemma 2026-11-03). A noun only
// counts as a whole word, so "boxwood" and "chestnut" are not boxes and chests.
constexpr std::array<const char *, 49>
    NOUNS{"corpse",   "chest",   "backpack",  "skeleton",    "pouch",    "sack",     "crate",
          "cabinet",  "rack",    "peg",       "bookshelf",   "cart",     "cage",     "quiver",
          "coffer",   "casket",  "strongbox", "trunk",       "box",      "barrel",   "cask",
          "keg",      "urn",     "coffin",    "sarcophagus", "cupboard", "wardrobe", "basket",
          "bag",      "remains", "satchel",   "haversack",   "knapsack", "rucksack", "pack",
          "sable",    "wallet",  "purse",     "bladder",     "sheath",   "scabbard", "keyring",
          "moneybag", "web",     "bolt-case", "bolt case",   "key ring", "table",    "desk"};

const QString CAMPFIRE_PREFIX = QStringLiteral("A small campfire ");
const QString CAMPFIRE_NAME = QStringLiteral("campfire");
const QString CAMPFIRE_BURNING = QStringLiteral(
    "A small campfire burns here, its low flames giving off only a little light.");
const QString CAMPFIRE_EMBERS = QStringLiteral(
    "A small campfire burns here, its embers barely giving off any light.");
const QRegularExpression g_campfireMade{QStringLiteral(
    R"(^(?:You finish gathering the wood into a pile and set it|[^'\[]+? finishes gathering the wood into a pile and sets it) on fire\.$)")};
const QRegularExpression g_campfireCovered{
    QStringLiteral(R"(^(?:You cover|[^'\[]+? covers) a campfire\.$)")};
const QRegularExpression g_campfireGone{QStringLiteral(
    R"(^(?:A campfire slowly decays into dust|The small campfire flickers and diminishes into ashes)\.$)")};

NODISCARD const QRegularExpression &nounPattern()
{
    static const QRegularExpression pattern = [] {
        QStringList words;
        for (const char *const noun : NOUNS) {
            words << QString::fromLatin1(noun);
        }
        return QRegularExpression{QStringLiteral("\\b(%1)\\b").arg(words.join(QLatin1Char('|'))),
                                  QRegularExpression::CaseInsensitiveOption};
    }();
    return pattern;
}

// MUME folds identical objects into one line on some settings. Neither form is in the logs we
// have, so both usual spellings are accepted: "[ 3] A torch lies here." and "A torch lies
// here. [3]".
const QRegularExpression g_countBefore{QStringLiteral(R"(^\[\s*(\d+)\]\s*(.+)$)")};
const QRegularExpression g_countAfter{QStringLiteral(R"(^(.+?)\s*\[\s*(\d+)\]$)")};

NODISCARD QStringList linesOf(const QString &text)
{
    QStringList result;
    for (const QString &part : text.split(QLatin1Char('\n'), Qt::SkipEmptyParts)) {
        const QString line = line_text::cleaned(part);
        if (!line.isEmpty()) {
            result << line;
        }
    }
    return result;
}

NODISCARD bool isPerson(const XmlTagEnum tag)
{
    return tag == XmlTagEnum::CHARACTER || tag == XmlTagEnum::PLAYER || tag == XmlTagEnum::ENEMY
           || tag == XmlTagEnum::FAMILIAR;
}

/// The elements anywhere inside `element` whose tag satisfies `wanted`, depth first.
template<typename Predicate>
void collect(const XmlElement &element, Predicate &&wanted, QStringList &into)
{
    for (const XmlElement &child : element.children) {
        if (wanted(child.tag)) {
            const QString text = line_text::cleaned(child.text);
            if (!text.isEmpty()) {
                into << text;
            }
        }
        collect(child, wanted, into);
    }
}

NODISCARD QString withoutFinalStop(const QString &line)
{
    return line.endsWith(QLatin1Char('.')) ? line.left(line.size() - 1) : line;
}

NODISCARD QString withoutAccents(const QString &text)
{
    QString result;
    for (const QChar c : text.normalized(QString::NormalizationForm_D)) {
        if (c.category() != QChar::Mark_NonSpacing) {
            result += c;
        }
    }
    return result;
}

NODISCARD bool hasWholeWords(const QString &text, const QString &words)
{
    if (words.isEmpty()) {
        return false;
    }
    for (qsizetype at = text.indexOf(words); at >= 0; at = text.indexOf(words, at + 1)) {
        const qsizetype end = at + words.size();
        if ((at == 0 || !text.at(at - 1).isLetterOrNumber())
            && (end == text.size() || !text.at(end).isLetterOrNumber())) {
            return true;
        }
    }
    return false;
}

/// A person's line as it can be compared with Room.Chars: no final stop, no status MUME adds at
/// the end of the room line ("(linkless)"), and no accents. Room.Chars spells a name the way
/// the game does ("A Dúnadan soldier is here busily performing his duties.") while the room
/// display may carry it in ASCII ("A Dunadan soldier ..."), as in Indemma's live log of
/// 2026-10-11, where every soldier and officer of Fornost was left in the objects for that.
NODISCARD QString comparable(const QString &line)
{
    static const QRegularExpression trailingStatus{QStringLiteral(R"(\s*\([^()]*\)$)")};
    QString text = withoutFinalStop(line.trimmed());
    for (;;) {
        const QString shorter = QString{text}.remove(trailingStatus);
        if (shorter == text) {
            break;
        }
        text = withoutFinalStop(shorter.trimmed());
    }
    return withoutAccents(text).toLower();
}

struct NODISCARD SpokenName final
{
    QString bare;
    bool article = false;
};

NODISCARD SpokenName spokenName(const QString &name)
{
    static const QRegularExpression article{QStringLiteral(R"(^(?:[Aa]n?|[Tt]he) (?=\S))")};
    SpokenName result{withoutAccents(name).replace(QLatin1Char('-'), QLatin1Char(' ')), false};
    const qsizetype length = result.bare.size();
    result.bare.remove(article);
    result.article = result.bare.size() < length;
    return result;
}

/// The words of a name as a command could say them, lowercased: "weapons rack" answers to
/// "weapons" and "rack".
NODISCARD QStringList nameWords(const QString &name)
{
    QStringList words;
    for (const QString &part : name.toLower().split(QLatin1Char(' '), Qt::SkipEmptyParts)) {
        QString word = part;
        while (!word.isEmpty() && !word.front().isLetterOrNumber()) {
            word.remove(0, 1);
        }
        while (!word.isEmpty() && !word.back().isLetterOrNumber()) {
            word.chop(1);
        }
        if (!word.isEmpty()) {
            words << word;
        }
    }
    return words;
}

NODISCARD QString withoutArticle(const QString &phrase)
{
    static const QRegularExpression article{QStringLiteral(R"(^(?:(?:a|an|the|some)\s+)+)")};
    return QString{phrase}.remove(article).trimmed();
}

/// Whether `object` is one a command saying `word` counts: its keyword, or a word of its name.
NODISCARD bool answers(const RoomObject &object, const QString &word)
{
    return object.keyword == word || nameWords(object.name).contains(word);
}

/// "In the rack is a cudgel.": what lies in or on a container, shown on a line of its own.
NODISCARD bool isContentsLine(const QString &text)
{
    static const QRegularExpression contentsLine{
        QStringLiteral(
            R"(^(?:In|On|Inside|Upon) (?:the|a|an|some) .+? (?:is|are|lies|lie|rests|rest|hangs|hang|stands|stand)\b)"),
        QRegularExpression::CaseInsensitiveOption};
    return contentsLine.match(text).hasMatch();
}

NODISCARD QString contentsHolder(const QString &line)
{
    static const QRegularExpression holder{
        QStringLiteral(
            R"(^(?:In|On|Inside|Upon) (?:the|a|an|some) (.+?)(?:,| (?:is|are|lies|lie|rests|rest|hangs|hang|stands|stand)\b))"),
        QRegularExpression::CaseInsensitiveOption};
    const auto match = holder.match(line_text::cleaned(line));
    if (!match.hasMatch()) {
        return QString{};
    }
    const QStringList words = nameWords(match.captured(1).toLower());
    return words.isEmpty() ? QString{} : words.back();
}

NODISCARD RoomObject *holderOf(std::vector<RoomObject> &objects, const QString &noun)
{
    for (auto it = objects.rbegin(); it != objects.rend(); ++it) {
        if (it->keyword == noun || nameWords(it->name).contains(noun)) {
            return &*it;
        }
    }
    return nullptr;
}

} // namespace

QString containerKeyword(const QString &line)
{
    const QString text = line_text::cleaned(line);
    // What lies in or on a container, on a line of its own, is not the container: "In the rack is
    // a cudgel." (Fornost's Guild of Warriors, Indemma's live test of 2026-10-03, where the line was
    // taken for a second rack and `examine 2.rack` found none).
    if (isContentsLine(text)) {
        return QString{};
    }
    auto it = nounPattern().globalMatch(text);
    while (it.hasNext()) {
        const auto match = it.next();
        const QString noun = match.captured(1).toLower();
        // A tree's trunk is not a chest: "The trunk of an ancient oak is covered in moss."
        if (noun == QStringLiteral("trunk")
            && (text.contains(QStringLiteral("tree"), Qt::CaseInsensitive)
                || text.mid(match.capturedEnd(1)).startsWith(QStringLiteral(" of")))) {
            continue;
        }
        return noun;
    }
    return QString{};
}

QString objectKeyword(const QString &name)
{
    // Words that measure out what the name is about: "a pair of boots" is boots.
    static const QStringList measures{QStringLiteral("pair"),
                                      QStringLiteral("set"),
                                      QStringLiteral("suit"),
                                      QStringLiteral("bunch"),
                                      QStringLiteral("handful"),
                                      QStringLiteral("piece"),
                                      QStringLiteral("bundle"),
                                      QStringLiteral("pile"),
                                      QStringLiteral("heap"),
                                      QStringLiteral("lump"),
                                      QStringLiteral("sprig"),
                                      QStringLiteral("coil"),
                                      QStringLiteral("bit"),
                                      QStringLiteral("chunk"),
                                      QStringLiteral("slice"),
                                      QStringLiteral("stack"),
                                      QStringLiteral("roll")};
    // What follows these describes the thing rather than names it: "a keyring with several keys".
    static const QRegularExpression description{
        QStringLiteral(R"((?:,|\s+(?:with|that|which|named|entitled)\s).*$)")};
    QString phrase = withoutArticle(line_text::cleaned(name).toLower()).remove(description);
    for (;;) {
        const qsizetype of = phrase.indexOf(QStringLiteral(" of "));
        if (of <= 0) {
            break;
        }
        const QStringList before = nameWords(phrase.left(of));
        if (before.isEmpty()) {
            break;
        }
        QString head = before.back();
        if (head.endsWith(QLatin1Char('s'))) {
            head.chop(1);
        }
        if (!measures.contains(before.back()) && !measures.contains(head)) {
            return before.back();
        }
        phrase = withoutArticle(phrase.mid(of + 4));
    }
    const QStringList words = nameWords(phrase);
    return words.isEmpty() ? QString{} : words.back();
}

bool namesContainer(const QString &rawWord, const QString &keyword)
{
    const QString word = rawWord.toLower();
    if (word.isEmpty()) {
        return false;
    }
    const auto fits = [&word](const QString &noun) {
        // MUME takes any prefix of a keyword ("che" for chest), and an object's first keyword
        // is often a compound of the noun ("stonechest", "gccorpse").
        return (word.size() >= 3 && noun.startsWith(word)) || word == noun || word.endsWith(noun);
    };
    if (!keyword.isEmpty()) {
        return fits(keyword);
    }
    for (const char *const noun : NOUNS) {
        if (fits(QString::fromLatin1(noun))) {
            return true;
        }
    }
    return false;
}

void RoomContentsTracker::receiveChars(const RoomCharsChangeEnum change, const QByteArray &json)
{
    // Wrapped in an array, so that the bare number of a .Remove parses as well.
    QJsonParseError error{};
    const QJsonDocument doc = QJsonDocument::fromJson("[" + json + "]", &error);
    if (error.error != QJsonParseError::NoError || !doc.isArray() || doc.array().size() != 1) {
        return;
    }
    const QJsonValue payload = doc.array().first();
    if (change == RoomCharsChangeEnum::REMOVE) {
        // The payload is a bare number, the id of whoever left.
        if (payload.isDouble()) {
            m_chars.erase(static_cast<int64_t>(payload.toDouble()));
        }
        return;
    }
    const auto remember = [this](const QJsonObject &obj) {
        const QJsonValue id = obj.value(QStringLiteral("id"));
        if (!id.isDouble()) {
            return;
        }
        Person &person = m_chars[static_cast<int64_t>(id.toDouble())];
        if (const QJsonValue d = obj.value(QStringLiteral("desc")); d.isString()) {
            person.desc = line_text::cleaned(d.toString());
        }
        if (const QJsonValue n = obj.value(QStringLiteral("name")); n.isString()) {
            person.name = line_text::cleaned(n.toString());
        }
        if (const QJsonValue t = obj.value(QStringLiteral("type")); t.isString()) {
            person.npc = t.toString() == QStringLiteral("npc");
        }
    };
    if (change == RoomCharsChangeEnum::SET) {
        m_chars.clear();
        for (const QJsonValue &entry : payload.toArray()) {
            if (entry.isObject()) {
                remember(entry.toObject());
            }
        }
        return;
    }
    if (payload.isObject()) {
        remember(payload.toObject());
    }
}

std::optional<RoomContentsSnapshot> RoomContentsTracker::receive(const XmlElement &element,
                                                                 const QString &roomLines,
                                                                 const QString &roomKey)
{
    switch (element.tag) {
    case XmlTagEnum::ROOM:
        m_lines = linesOf(roomLines);
        m_roomKey = roomKey;
        m_seen = line_text::seesTheRoom(element);
        m_objectNames.clear();
        m_people.clear();
        m_scenery.clear();
        collect(element, [](XmlTagEnum tag) { return tag == XmlTagEnum::OBJECT; }, m_objectNames);
        collect(element, isPerson, m_people);
        // The room's own parts. MMapper's buffer of dynamic lines also takes in the text of a
        // <terrain> element, such as the snow lying there, which is not an object.
        for (const XmlElement &child : element.children) {
            switch (child.tag) {
            case XmlTagEnum::NAME:
            case XmlTagEnum::DESCRIPTION:
            case XmlTagEnum::TERRAIN:
            case XmlTagEnum::EXITS:
            case XmlTagEnum::HEADER:
                m_scenery << linesOf(child.text);
                break;
            default:
                break;
            }
        }
        m_dirty = true;
        m_fromDisplay = true;
        return std::nullopt;
    case XmlTagEnum::PROMPT:
        if (!m_dirty) {
            return std::nullopt;
        }
        m_dirty = false;
        return build();
    default:
        return std::nullopt;
    }
}

bool RoomContentsTracker::isCharacterLine(const QString &line) const
{
    const QString bare = comparable(line);
    for (const QString &person : m_people) {
        if (hasWholeWords(bare, comparable(person))) {
            return true;
        }
    }
    // Room.Chars gives each character's line in the room as `desc`. Whether it always ends
    // with the same full stop as the display is not known, so that is not required.
    for (const auto &[id, person] : m_chars) {
        const QString &desc = person.desc;
        if (!desc.isEmpty() && comparable(desc) == bare) {
            return true;
        }
    }
    return false;
}

RoomContentsSnapshot RoomContentsTracker::build() const
{
    RoomContentsSnapshot result;
    result.roomKey = m_roomKey;
    result.seen = m_seen;
    result.entered = m_fromDisplay;
    if (!m_seen) {
        return result;
    }

    qsizetype nextName = 0;
    const auto takeNames = [this, &nextName](const QString &line) -> QStringList {
        QStringList taken;
        for (qsizetype j = nextName; j < m_objectNames.size(); ++j) {
            if (!line.contains(m_objectNames.at(j))) {
                continue;
            }
            nextName = j;
            while (nextName < m_objectNames.size() && line.contains(m_objectNames.at(nextName))) {
                const QString &name = m_objectNames.at(nextName);
                if (taken.isEmpty() || taken.back() == name || !taken.back().contains(name)) {
                    taken << name;
                }
                ++nextName;
            }
            return taken;
        }
        return taken;
    };

    for (const QString &raw : m_lines) {
        const QStringList names = takeNames(raw);
        if (m_scenery.contains(raw) || isCharacterLine(raw)) {
            continue;
        }
        if (const QString holder = contentsHolder(raw); !holder.isEmpty()) {
            RoomObject *const owner = holderOf(result.objects, holder);
            if (owner != nullptr) {
                owner->container = true;
                owner->keyword = holder;
                for (const QString &name : names) {
                    owner->holds.push_back(HeldItem{name, 1, name});
                }
                continue;
            }
        }
        RoomObject object;
        object.index = static_cast<int>(result.objects.size());
        object.line = raw;
        if (const auto before = g_countBefore.match(raw); before.hasMatch()) {
            object.count = std::max(1, before.captured(1).toInt());
            object.line = before.captured(2);
        } else if (const auto after = g_countAfter.match(raw); after.hasMatch()) {
            object.count = std::max(1, after.captured(2).toInt());
            object.line = after.captured(1);
        }
        object.name = names.isEmpty() ? QString{} : names.front();
        const QString noun = containerKeyword(object.line);
        object.container = !noun.isEmpty();
        object.keyword = object.container ? noun : objectKeyword(object.name);
        result.objects.push_back(std::move(object));
    }

    for (RoomObject &object : result.objects) {
        if (object.keyword.isEmpty() || isContentsLine(object.line)) {
            continue;
        }
        int before = 0;
        for (const RoomObject &earlier : result.objects) {
            if (&earlier == &object) {
                break;
            }
            if (!isContentsLine(earlier.line) && answers(earlier, object.keyword)) {
                before += earlier.count;
            }
        }
        object.target = (before == 0) ? object.keyword
                                      : QStringLiteral("%1.%2").arg(before + 1).arg(object.keyword);
    }
    return result;
}

void RoomContentsTracker::receiveRoomEvent(const RoomEvent &event)
{
    const QString line = createdObjectLine(event);
    if (line.isEmpty()) {
        return;
    }
    addObject(line, event.detail);
}

void RoomContentsTracker::receiveLine(const QString &raw)
{
    if (!m_seen) {
        return;
    }
    const QString line = line_text::trimmedWithoutTwiddlers(raw);
    qsizetype at = m_lines.size() - 1;
    while (at >= 0 && !m_lines.at(at).startsWith(CAMPFIRE_PREFIX)) {
        --at;
    }
    if (g_campfireMade.match(line).hasMatch()) {
        if (at < 0) {
            addObject(CAMPFIRE_BURNING, CAMPFIRE_NAME);
        } else if (m_lines.at(at) != CAMPFIRE_BURNING) {
            m_lines[at] = CAMPFIRE_BURNING;
            changed();
        }
    } else if (at >= 0 && m_lines.at(at) == CAMPFIRE_BURNING
               && g_campfireCovered.match(line).hasMatch()) {
        m_lines[at] = CAMPFIRE_EMBERS;
        changed();
    } else if (at >= 0 && g_campfireGone.match(line).hasMatch()) {
        m_lines.removeAt(at);
        m_objectNames.removeOne(CAMPFIRE_NAME);
        changed();
    }
}

void RoomContentsTracker::changed()
{
    if (!m_dirty) {
        m_fromDisplay = false;
    }
    m_dirty = true;
}

void RoomContentsTracker::addObject(const QString &line, const QString &name)
{
    m_lines.append(line);
    m_objectNames.append(name);
    changed();
}

bool RoomContentsTracker::isNpcHere(const QString &nameInLine) const
{
    const SpokenName wanted = spokenName(nameInLine);
    bool npc = false;
    for (const auto &[id, person] : m_chars) {
        const SpokenName here = spokenName(person.name);
        if (here.bare.isEmpty() || here.bare != wanted.bare) {
            continue;
        }
        if (!person.npc) {
            return false;
        }
        const bool proper = !here.article && here.bare.front().isUpper();
        npc = npc || proper || wanted.article;
    }
    return npc;
}

void RoomContentsTracker::reset()
{
    m_chars.clear();
    m_lines.clear();
    m_objectNames.clear();
    m_people.clear();
    m_scenery.clear();
    m_roomKey.clear();
    m_seen = true;
    m_dirty = false;
    m_fromDisplay = true;
}
