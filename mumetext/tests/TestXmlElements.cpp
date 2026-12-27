// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 The MMapper Authors

#include "TestXmlElements.h"

#include "mumetext/LineTags.h"
#include "mumetext/LineText.h"
#include "mumetext/XmlElement.h"
#include "mumetext/XmlElementTracker.h"
#include "mumetext/XmlSpans.h"

#include <tuple>

#include <QtTest/QtTest>

namespace {

/// Feeds a document the way MumeXmlParser does: tags without their angle brackets, and the
/// text between them, in order.
void feed(XmlElementTracker &tracker, const QString &document)
{
    QString text;
    bool inTag = false;
    QString tag;
    for (const QChar c : document) {
        if (inTag) {
            if (c == QChar{'>'}) {
                inTag = false;
                tracker.receiveTag(tag);
                tag.clear();
            } else {
                tag.append(c);
            }
            continue;
        }
        if (c == QChar{'<'}) {
            tracker.receiveText(text);
            text.clear();
            inTag = true;
            continue;
        }
        text.append(c);
    }
    tracker.receiveText(text);
}

NODISCARD QString attributeOf(const XmlElement &element, const std::string &key)
{
    for (const auto &attribute : element.attributes) {
        if (attribute.first == key) {
            return QString::fromStdString(attribute.second);
        }
    }
    return QString{};
}

} // namespace

void TestXmlElements::tagNamesTest()
{
    QCOMPARE(toXmlTag("hit"), XmlTagEnum::HIT);
    QCOMPARE(toXmlTag("avoid_damage"), XmlTagEnum::AVOID_DAMAGE);
    QCOMPARE(toXmlTag("object"), XmlTagEnum::OBJECT);
    QCOMPARE(toXmlTag("nonsense"), XmlTagEnum::UNKNOWN);

    // The categories are what lets a client subscribe to combat without knowing every tag.
    QCOMPARE(toXmlCategory(XmlTagEnum::HIT), XmlCategoryEnum::COMBAT);
    QCOMPARE(toXmlCategory(XmlTagEnum::MISS), XmlCategoryEnum::COMBAT);
    QCOMPARE(toXmlCategory(XmlTagEnum::CHARACTER), XmlCategoryEnum::ENTITY);
    QCOMPARE(toXmlCategory(XmlTagEnum::OBJECT), XmlCategoryEnum::ENTITY);
    QCOMPARE(toXmlCategory(XmlTagEnum::TELL), XmlCategoryEnum::COMMUNICATION);
    QCOMPARE(toXmlCategory(XmlTagEnum::UNKNOWN), XmlCategoryEnum::UNKNOWN);

    QCOMPARE(to_string_view(XmlTagEnum::AVOID_DAMAGE), std::string_view{"avoid_damage"});
    QCOMPARE(to_string_view(XmlCategoryEnum::COMBAT), std::string_view{"combat"});
}

void TestXmlElements::manyChildrenTest()
{
    XmlElementTracker tracker;
    feed(tracker, QStringLiteral("<room>") + QStringLiteral("<exit dir=north/>").repeated(5000));
    QVERIFY(tracker.openElements().front().children.size() <= size_t{2000});
    feed(tracker, QStringLiteral("</room>"));
    const std::vector<XmlElement> elements = tracker.take();
    QCOMPARE(elements.size(), size_t{1});
    QVERIFY(elements.front().truncated);
}

void TestXmlElements::simpleElementTest()
{
    XmlElementTracker tracker;
    feed(tracker, "<tell>Gandalf tells you 'Fly, you fools!'</tell>");

    const std::vector<XmlElement> elements = tracker.take();
    QCOMPARE(elements.size(), static_cast<size_t>(1));
    QCOMPARE(elements[0].tag, XmlTagEnum::TELL);
    QCOMPARE(elements[0].text, QString{"Gandalf tells you 'Fly, you fools!'"});
    QVERIFY(!elements[0].truncated);
    QVERIFY(elements[0].children.empty());

    // Taking drains: the same element is not reported twice.
    QVERIFY(tracker.take().empty());
}

void TestXmlElements::nestedElementTest()
{
    XmlElementTracker tracker;
    feed(tracker,
         "<hit><character>A dirty uruk</character> barely slashes your body and tickles it."
         "</hit>");

    const std::vector<XmlElement> elements = tracker.take();
    // The participants come inside the blow, not as separate messages before it.
    QCOMPARE(elements.size(), static_cast<size_t>(1));

    const XmlElement &hit = elements[0];
    QCOMPARE(hit.tag, XmlTagEnum::HIT);
    QCOMPARE(hit.text, QString{"A dirty uruk barely slashes your body and tickles it."});
    QCOMPARE(hit.children.size(), static_cast<size_t>(1));
    QCOMPARE(hit.children[0].tag, XmlTagEnum::CHARACTER);
    QCOMPARE(hit.children[0].text, QString{"A dirty uruk"});
}

void TestXmlElements::attributesTest()
{
    XmlElementTracker tracker;
    // MUME's own description of its XML is "not very strict": values may be double quoted,
    // single quoted or bare.
    feed(tracker, "<room terrain=\"field\" area='The Shire' id=4711>Bag End</room>");

    const std::vector<XmlElement> elements = tracker.take();
    QCOMPARE(elements.size(), static_cast<size_t>(1));
    QCOMPARE(elements[0].tag, XmlTagEnum::ROOM);
    QCOMPARE(attributeOf(elements[0], "terrain"), QString{"field"});
    QCOMPARE(attributeOf(elements[0], "area"), QString{"The Shire"});
    QCOMPARE(attributeOf(elements[0], "id"), QString{"4711"});
    QCOMPARE(elements[0].text, QString{"Bag End"});
}

void TestXmlElements::selfClosingTest()
{
    XmlElementTracker tracker;
    feed(tracker, "<exits><exit dir=north/>north</exits>");

    const std::vector<XmlElement> elements = tracker.take();
    QCOMPARE(elements.size(), static_cast<size_t>(1));
    QCOMPARE(elements[0].tag, XmlTagEnum::EXITS);
    QCOMPARE(elements[0].children.size(), static_cast<size_t>(1));

    const XmlElement &exit = elements[0].children[0];
    QCOMPARE(exit.tag, XmlTagEnum::EXIT);
    QCOMPARE(attributeOf(exit, "dir"), QString{"north"});
    // Closed by its own slash, so the text that follows belongs to the parent.
    QVERIFY(exit.text.isEmpty());
    QCOMPARE(elements[0].text, QString{"north"});
}

void TestXmlElements::unknownTagTest()
{
    XmlElementTracker tracker;
    // MUME's documentation says outright that there will be more tags, so one this build
    // has never heard of is reported rather than dropped.
    feed(tracker, "<somethingnew>content</somethingnew>");

    const std::vector<XmlElement> elements = tracker.take();
    QCOMPARE(elements.size(), static_cast<size_t>(1));
    QCOMPARE(elements[0].tag, XmlTagEnum::UNKNOWN);
    QCOMPARE(elements[0].name, std::string{"somethingnew"});
    QCOMPARE(elements[0].text, QString{"content"});
}

void TestXmlElements::strayCloseTest()
{
    XmlElementTracker tracker;
    // What a client sees if it attaches in the middle of an element.
    feed(tracker, "already in progress</description>and more");

    QVERIFY(tracker.take().empty());
    QCOMPARE(tracker.depth(), static_cast<size_t>(0));
}

void TestXmlElements::mismatchedCloseTest()
{
    XmlElementTracker tracker;
    feed(tracker, "<hit><character>A dirty uruk</hit>");

    const std::vector<XmlElement> elements = tracker.take();
    QCOMPARE(elements.size(), static_cast<size_t>(1));

    const XmlElement &hit = elements[0];
    QCOMPARE(hit.tag, XmlTagEnum::HIT);
    // The unclosed child is still reported, marked so that nobody trusts its extent.
    QCOMPARE(hit.children.size(), static_cast<size_t>(1));
    QCOMPARE(hit.children[0].tag, XmlTagEnum::CHARACTER);
    QVERIFY(hit.children[0].truncated);
    QVERIFY(hit.truncated);
    QCOMPARE(tracker.depth(), static_cast<size_t>(0));
}

void TestXmlElements::textOutsideElementsTest()
{
    XmlElementTracker tracker;
    feed(tracker, "You feel hungry.");
    QVERIFY(tracker.take().empty());

    // Ordinary output with no markup produces nothing; it still reaches the user through
    // the terminal stream.
    feed(tracker, "before<em>middle</em>after");
    const std::vector<XmlElement> elements = tracker.take();
    QCOMPARE(elements.size(), static_cast<size_t>(1));
    QCOMPARE(elements[0].text, QString{"middle"});
}

void TestXmlElements::multiLineElementTest()
{
    XmlElementTracker tracker;
    // A description spans several lines; nothing is reported until it closes.
    feed(tracker, "<description>The road runs east.\n");
    QVERIFY(tracker.take().empty());
    QCOMPARE(tracker.depth(), static_cast<size_t>(1));

    feed(tracker, "A signpost stands here.\n</description>");
    const std::vector<XmlElement> elements = tracker.take();
    QCOMPARE(elements.size(), static_cast<size_t>(1));
    QCOMPARE(elements[0].tag, XmlTagEnum::DESCRIPTION);
    QCOMPARE(elements[0].text, QString{"The road runs east.\nA signpost stands here.\n"});
    QVERIFY(!elements[0].truncated);
}

void TestXmlElements::resetTest()
{
    XmlElementTracker tracker;
    feed(tracker, "<description>half a room");
    QCOMPARE(tracker.depth(), static_cast<size_t>(1));
    QVERIFY(tracker.hasOpenElements());

    // A new session, or XML mode going away: what was open will never be closed.
    tracker.reset();
    QCOMPARE(tracker.depth(), static_cast<size_t>(0));
    QVERIFY(!tracker.hasOpenElements());
    QVERIFY(tracker.take().empty());
}

void TestXmlElements::depthLimitTest()
{
    XmlElementTracker tracker;
    QString document;
    const size_t excess = XmlElementTracker::MAX_DEPTH + 4;
    for (size_t i = 0; i < excess; ++i) {
        document += "<em>";
    }
    document += "deep";
    for (size_t i = 0; i < excess; ++i) {
        document += "</em>";
    }
    feed(tracker, document);

    // Everything opened past the limit is refused, and its closing tag is refused with it,
    // so the stack comes back to empty rather than drifting.
    QCOMPARE(tracker.depth(), static_cast<size_t>(0));
    const std::vector<XmlElement> elements = tracker.take();
    QCOMPARE(elements.size(), static_cast<size_t>(1));
    QVERIFY(elements[0].truncated);
}

void TestXmlElements::textLimitTest()
{
    XmlElementTracker tracker;
    const QString huge(XmlElementTracker::MAX_TEXT_LENGTH + 100, QChar{'x'});
    feed(tracker, "<description>" + huge + "</description>");

    const std::vector<XmlElement> elements = tracker.take();
    QCOMPARE(elements.size(), static_cast<size_t>(1));
    QCOMPARE(elements[0].text.length(), static_cast<qsizetype>(XmlElementTracker::MAX_TEXT_LENGTH));
    QVERIFY(elements[0].truncated);
}

/// Which way someone moved, as MMapper reads it for the frontend. MUME states a direction only on
/// the player's own <movement>; for others it is in the line.
void TestXmlElements::movementDirectionTest()
{
    const auto directionOf = [](const QString &document) -> QString {
        XmlElementTracker tracker;
        feed(tracker, document);
        const std::vector<XmlElement> elements = tracker.take();
        if (elements.size() != 1) {
            return QStringLiteral("<%1 elements>").arg(elements.size());
        }
        return QString::fromStdString(elements[0].direction);
    };

    // Lines from real sessions.
    QCOMPARE(directionOf(
                 "<move_in><character>A scholar</character> has arrived from the south.</move_in>"),
             QStringLiteral("south"));
    QCOMPARE(directionOf(
                 "<move_in><character>Tundur the Lamplighter</character> has arrived from the "
                 "north.</move_in>"),
             QStringLiteral("north"));
    QCOMPARE(directionOf(
                 "<move_out><character>A D\u00fanadan soldier</character> leaves east.</move_out>"),
             QStringLiteral("east"));
    QCOMPARE(directionOf(
                 "<move_out><character>Tundur the Lamplighter</character> leaves west.</move_out>"),
             QStringLiteral("west"));
    // Nothing to read, so nothing is claimed.
    QCOMPARE(directionOf(
                 "<move_out><character>An old man</character> leaves with a sigh.</move_out>"),
             QString{});

    // Up and down, in either of the ways MUME words them.
    QCOMPARE(directionOf(
                 "<move_in><character>A dwarf</character> has arrived from above.</move_in>"),
             QStringLiteral("up"));
    QCOMPARE(directionOf("<move_in><character>A mole</character> has arrived from below.</move_in>"),
             QStringLiteral("down"));
    QCOMPARE(directionOf("<move_out><character>A mole</character> leaves down.</move_out>"),
             QStringLiteral("down"));
    QCOMPARE(directionOf("<move_out><character>A climber</character> leaves up.</move_out>"),
             QStringLiteral("up"));

    // The way a character went, not the words in its name, and not the rest of the clause.
    QCOMPARE(directionOf("<move_out><character>The North Wind</character> leaves south.</move_out>"),
             QStringLiteral("south"));
    QCOMPARE(directionOf(
                 "<move_in><character><player>Eastwind</player></character> has arrived from "
                 "the west.</move_in>"),
             QStringLiteral("west"));
    QCOMPARE(directionOf(
                 "<move_in><character>A rider</character> has arrived from the north, riding "
                 "a pony.</move_in>"),
             QStringLiteral("north"));
    QCOMPARE(directionOf("<move_out><character>A trout</character> swims east.</move_out>"),
             QStringLiteral("east"));
    // Some creatures that are meant to seem like plants carry no name markup at all.
    QCOMPARE(directionOf("<move_out>The willow leaves north.</move_out>"), QStringLiteral("north"));

    // MUME's own statement wins wherever it makes one.
    QCOMPARE(directionOf("<move_in dir=east><character>A scholar</character> has arrived from the "
                         "west.</move_in>"),
             QStringLiteral("east"));
    QCOMPARE(directionOf("<movement dir=north/>"), QStringLiteral("north"));
    QCOMPARE(directionOf("<movement/>"), QString{});

    // Only the movement tags carry one.
    QCOMPARE(directionOf("<tell>Gandalf tells you 'go north'</tell>"), QString{});
    QCOMPARE(directionOf("<hit dir=north><character>A dirty uruk</character> hits you.</hit>"),
             QString{});

    // A movement nested inside another element is read too.
    XmlElementTracker tracker;
    feed(tracker,
         "<xml><move_in><character>A cat</character> has arrived from the east.</move_in></xml>");
    const std::vector<XmlElement> outer = tracker.take();
    QCOMPARE(outer.size(), static_cast<size_t>(1));
    QCOMPARE(outer[0].children.size(), static_cast<size_t>(1));
    QCOMPARE(QString::fromStdString(outer[0].children[0].direction), QStringLiteral("east"));
    QVERIFY(outer[0].direction.empty());
}

/// Who moved, as MMapper puts it on every move_in and move_out: MUME's own tag where it names
/// them, and otherwise a character child read from the line, group label off.
void TestXmlElements::moverNameTest()
{
    const auto only = [](const QString &document) -> XmlElement {
        XmlElementTracker tracker;
        feed(tracker, document);
        std::vector<XmlElement> elements = tracker.take();
        if (elements.size() != 1) {
            return XmlElement{};
        }
        return std::move(elements[0]);
    };
    // The first child's text, when it is a character; what a client matches the line by.
    const auto moverOf = [&only](const QString &document) -> QString {
        const XmlElement element = only(document);
        if (element.children.empty() || element.children[0].tag != XmlTagEnum::CHARACTER
            || element.children[0].name != "character") {
            return QStringLiteral("<none>");
        }
        return element.children[0].text;
    };

    // No markup at all: the name is read from the line, and the direction still found.
    const XmlElement willow = only("<move_out>The willow leaves north.</move_out>");
    QCOMPARE(willow.children.size(), static_cast<size_t>(1));
    QCOMPARE(willow.children[0].text, QStringLiteral("The willow"));
    QCOMPARE(QString::fromStdString(willow.direction), QStringLiteral("north"));
    QCOMPARE(willow.text, QStringLiteral("The willow leaves north."));

    // Shapes from real sessions, group labels off, a player's stars kept.
    QCOMPARE(moverOf("<move_out>Ugúlukk (lead) leaves east riding a slavering "
                     "warg.</move_out>"),
             QStringLiteral("Ugúlukk"));
    QCOMPARE(moverOf("<move_in>*Lysithea the Half-Elf* (o) has arrived from the west.</move_in>"),
             QStringLiteral("*Lysithea the Half-Elf*"));
    QCOMPARE(moverOf("<move_in>*Stolb the Orc* [stolb] has arrived from above.</move_in>"),
             QStringLiteral("*Stolb the Orc*"));
    QCOMPARE(moverOf("<move_out>*Rael the Fallohide Hobbit* leaves east sneaking.</move_out>"),
             QStringLiteral("*Rael the Fallohide Hobbit*"));
    QCOMPARE(moverOf("<move_out>A mountain troll (a) leaves west.</move_out>"),
             QStringLiteral("A mountain troll"));
    QCOMPARE(moverOf("<move_out>A trout swims east.</move_out>"), QStringLiteral("A trout"));
    QCOMPARE(moverOf("<move_out>An old man leaves with a sigh.</move_out>"),
             QStringLiteral("An old man"));

    // A direction word in a name read from the line is left out of the direction's search.
    const XmlElement wind = only("<move_out>The North Wind leaves south.</move_out>");
    QCOMPARE(wind.children[0].text, QStringLiteral("The North Wind"));
    QCOMPARE(QString::fromStdString(wind.direction), QStringLiteral("south"));
    const XmlElement rider = only(
        "<move_in>Kohrn (koh) has arrived from the east riding a pack horse.</move_in>");
    QCOMPARE(rider.children[0].text, QStringLiteral("Kohrn"));
    QCOMPARE(QString::fromStdString(rider.direction), QStringLiteral("east"));

    // MUME's tag is kept as it is and nothing is added.
    const XmlElement scholar = only(
        "<move_in><character>A scholar</character> has arrived from the south.</move_in>");
    QCOMPARE(scholar.children.size(), static_cast<size_t>(1));
    QCOMPARE(scholar.children[0].text, QStringLiteral("A scholar"));
    const XmlElement labelled = only(
        "<move_out><character>Kohrn</character> (koh) leaves west.</move_out>");
    QCOMPARE(labelled.children.size(), static_cast<size_t>(1));
    QCOMPARE(labelled.children[0].text, QStringLiteral("Kohrn"));
    const XmlElement starred = only("<move_out>*<enemy>an Orc</enemy>* leaves north.</move_out>");
    QCOMPARE(starred.children.size(), static_cast<size_t>(1));
    QCOMPARE(starred.children[0].tag, XmlTagEnum::ENEMY);
    const XmlElement nested = only(
        "<move_in><character><player>Eastwind</player></character> has arrived from the "
        "west.</move_in>");
    QCOMPARE(nested.children.size(), static_cast<size_t>(1));

    // A tagged mount is not the one moving: the rider's name goes first.
    const XmlElement mounted = only(
        "<move_out>Kohrn (koh) leaves west riding <character>a pony</character>.</move_out>");
    QCOMPARE(mounted.children.size(), static_cast<size_t>(2));
    QCOMPARE(mounted.children[0].text, QStringLiteral("Kohrn"));
    QCOMPARE(mounted.children[1].text, QStringLiteral("a pony"));
    QCOMPARE(QString::fromStdString(mounted.direction), QStringLiteral("west"));

    // A line of another shape, and other tags, get nothing.
    QCOMPARE(moverOf("<move_out>Something vanishes.</move_out>"), QStringLiteral("<none>"));
    QCOMPARE(moverOf(
                 "<move_out>\x1b[36mA \x1b[1mgrey wolf\x1b[0;36m leaves north.\x1b[0m</move_out>"),
             moverOf("<move_out>A grey wolf leaves north.</move_out>"));
    QCOMPARE(moverOf("<tell>Gandalf leaves north.</tell>"), QStringLiteral("<none>"));
    QCOMPARE(moverOf("<movement dir=north/>"), QStringLiteral("<none>"));
    XmlElement hit;
    hit.tag = XmlTagEnum::HIT;
    hit.text = QStringLiteral("A dirty uruk leaves you bleeding.");
    QVERIFY(readMoverName(hit).isEmpty());
}

void TestXmlElements::plainMovementTest()
{
    // Indemma's live test of 2026-10-03: MUME sent these with no movement markup.
    const auto out = plainMovementElement(QStringLiteral("A townsman leaves east."));
    QVERIFY(out.has_value());
    QCOMPARE(out->tag, XmlTagEnum::MOVE_OUT);
    QCOMPARE(out->direction, std::string{"east"});
    QCOMPARE(out->children.front().text, QStringLiteral("A townsman"));
    const auto in = plainMovementElement(QStringLiteral("An old man has arrived from the north."));
    QVERIFY(in.has_value());
    QCOMPARE(in->tag, XmlTagEnum::MOVE_IN);
    QCOMPARE(in->direction, std::string{"north"});
    QCOMPARE(in->children.front().text, QStringLiteral("An old man"));
    const auto below = plainMovementElement(QStringLiteral("A rat arrives from below."));
    QVERIFY(below.has_value());
    QCOMPARE(below->direction, std::string{"down"});
    const auto riding = plainMovementElement(
        QStringLiteral("*Stolb* leaves west riding a hungry warg."));
    QVERIFY(riding.has_value());
    QCOMPARE(riding->direction, std::string{"west"});
    // No way named, or another shape: nothing.
    QVERIFY(!plainMovementElement(QStringLiteral("An old man leaves with a sigh.")).has_value());
    QVERIFY(!plainMovementElement(QStringLiteral("You are hungry.")).has_value());
    QVERIFY(
        !plainMovementElement(QStringLiteral("The coach from Tharbad has arrived.")).has_value());
}

void TestXmlElements::speechTest()
{
    XmlElementTracker tracker;
    feed(tracker, "Bob is dead! R.I.P.\n");
    QVERIFY(!tracker.takeSpeech().spoken);
    feed(tracker, "<hit>Bob hits you.</hit>\n");
    QVERIFY(!tracker.takeSpeech().spoken);

    feed(tracker, "<emote><character>Bob</character> is dead! R.I.P.</emote>\n");
    ChunkSpeech speech = tracker.takeSpeech();
    QVERIFY(speech.spoken);
    QVERIFY(speech.begins);
    QCOMPARE(speech.tag, XmlTagEnum::EMOTE);
    QVERIFY(!tracker.takeSpeech().spoken);

    feed(tracker, "<say>Bob says 'one\n");
    QVERIFY(tracker.takeSpeech().begins);
    feed(tracker, "\n");
    speech = tracker.takeSpeech();
    QVERIFY(speech.spoken);
    QVERIFY(!speech.begins);
    feed(tracker, "You are hungry.'\x1b[0m\n");
    QVERIFY(tracker.takeSpeech().spoken);
    feed(tracker, "\x1b[0m</say>You are hungry.\n");
    QVERIFY(!tracker.takeSpeech().spoken);
}

void TestXmlElements::promptEndsSpeechTest()
{
    XmlElementTracker tracker;
    feed(tracker, "<snoop><tell>Bob tells you 'hello'\n");
    feed(tracker, "<prompt>*></prompt>");
    std::ignore = tracker.takeSpeech();
    QCOMPARE(tracker.depth(), size_t{1});
    feed(tracker, "You are hungry.\n");
    QVERIFY(!tracker.takeSpeech().spoken);
    feed(tracker, "</tell></snoop>");
    const auto elements = tracker.take();
    QCOMPARE(elements.size(), size_t{1});
    QCOMPARE(elements[0].children.size(), size_t{2});
    QCOMPARE(elements[0].children[0].tag, XmlTagEnum::TELL);
    QVERIFY(elements[0].children[0].truncated);
    QCOMPARE(elements[0].children[1].tag, XmlTagEnum::PROMPT);
}

namespace {

struct NODISCARD SpannedLine final
{
    QString line;
    std::vector<XmlSpan> spans;

    NODISCARD QString words(const size_t index) const
    {
        const XmlSpan &span = spans.at(index);
        return line.mid(span.start, span.end - span.start);
    }
};

NODISCARD SpannedLine feedLine(XmlElementTracker &tracker, const QString &document)
{
    SpannedLine out;
    qsizetype at = 0;
    const auto text = [&](const qsizetype end) {
        const QString run = document.mid(at, end - at);
        out.line += run;
        tracker.setLinePosition(out.line.size());
        tracker.receiveText(run);
    };
    for (qsizetype open = document.indexOf(QLatin1Char('<')); open >= 0;
         open = document.indexOf(QLatin1Char('<'), at)) {
        text(open);
        const qsizetype close = document.indexOf(QLatin1Char('>'), open);
        tracker.receiveTag(document.mid(open + 1, close - open - 1));
        at = close + 1;
    }
    text(document.size());
    out.spans = tracker.takeSpans();
    return out;
}

} // namespace

void TestXmlElements::spanRepeatedWordsTest()
{
    XmlElementTracker tracker;
    const SpannedLine got
        = feedLine(tracker,
                   QStringLiteral(
                       "\u00e9\u4e2d\U0001F600 gold <say>gold <future a=1>gold</future></say> gold "
                       "<say>gold</say><exit dir=north/>"));
    QCOMPARE(got.spans.size(), size_t{3});
    QCOMPARE(got.spans[0].start, qsizetype{10});
    QCOMPARE(got.words(0), QStringLiteral("gold gold"));
    QCOMPARE(got.spans[1].start, qsizetype{15});
    QCOMPARE(got.words(1), QStringLiteral("gold"));
    QCOMPARE(got.spans[1].name, std::string{"future"});
    QCOMPARE(got.spans[1].parent, got.spans[0].element);
    QCOMPARE(got.spans[2].start, qsizetype{25});
    QCOMPARE(got.words(2), QStringLiteral("gold"));
    QCOMPARE(innermostXmlSpan(got.spans, 5, 9), nullptr);
    QCOMPARE(innermostXmlSpan(got.spans, 10, 14)->element, got.spans[0].element);
    QCOMPARE(innermostXmlSpan(got.spans, 15, 19)->element, got.spans[1].element);
    QCOMPARE(innermostXmlSpan(got.spans, 20, 24), nullptr);
    QCOMPARE(innermostXmlSpan(got.spans, 25, 29)->element, got.spans[2].element);

    const std::vector<XmlElement> trees = tracker.take();
    QCOMPARE(trees.size(), size_t{3});
    QCOMPARE(trees[0].id, got.spans[0].element);
    QCOMPARE(trees[0].children.front().id, got.spans[1].element);
    QCOMPARE(trees[1].id, got.spans[2].element);
}

void TestXmlElements::spanLinesTest()
{
    XmlElementTracker tracker;
    const SpannedLine first = feedLine(tracker, QStringLiteral("one <tell>one <em>one\r\n"));
    const SpannedLine middle = feedLine(tracker, QStringLiteral("one\r\n"));
    const SpannedLine last = feedLine(tracker, QStringLiteral("one</em> one</tell> one\r\n"));
    const SpannedLine after = feedLine(tracker, QStringLiteral("one\r\n"));
    QCOMPARE(first.spans.size(), size_t{2});
    QCOMPARE(first.words(0), QStringLiteral("one one\r\n"));
    QVERIFY(!first.spans[0].continued && first.spans[0].open);
    QCOMPARE(middle.spans.size(), size_t{2});
    QCOMPARE(middle.words(1), QStringLiteral("one\r\n"));
    QVERIFY(middle.spans[1].continued && middle.spans[1].open);
    QCOMPARE(last.words(0), QStringLiteral("one one"));
    QCOMPARE(last.words(1), QStringLiteral("one"));
    QVERIFY(last.spans[0].continued && !last.spans[0].open && !last.spans[0].truncated);
    QCOMPARE(last.spans[1].element, first.spans[1].element);
    QCOMPARE(last.spans[1].parent, first.spans[0].element);
    QVERIFY(after.spans.empty());
}

void TestXmlElements::spanLossTest()
{
    XmlElementTracker tracker;
    const SpannedLine implicit = feedLine(tracker, QStringLiteral("<say>a <em>b</say> b</em>"));
    QCOMPARE(implicit.words(0), QStringLiteral("a b"));
    QCOMPARE(implicit.words(1), QStringLiteral("b"));
    QVERIFY(implicit.spans[0].truncated && implicit.spans[1].truncated);

    tracker.setLinePosition(0);
    tracker.receiveTag(QStringLiteral("em"));
    tracker.receiveText(QStringLiteral("lost"));
    tracker.setLinePosition(4);
    tracker.discardOpen();
    tracker.receiveText(QStringLiteral(" kept"));
    tracker.setLinePosition(9);
    const std::vector<XmlSpan> lost = tracker.takeSpans();
    QCOMPARE(lost.size(), size_t{1});
    QCOMPARE(lost[0].end, qsizetype{4});
    QVERIFY(lost[0].truncated && !lost[0].open);

    std::ignore = feedLine(tracker, QStringLiteral("<tell>open"));
    tracker.reset();
    const SpannedLine fresh = feedLine(tracker, QStringLiteral("a <say>b</say>"));
    QCOMPARE(fresh.spans.size(), size_t{1});
    QCOMPARE(fresh.words(0), QStringLiteral("b"));
    QVERIFY(!fresh.spans[0].continued);
    QVERIFY(fresh.spans[0].element > lost[0].element);
}

void TestXmlElements::spanLimitsTest()
{
    XmlElementTracker tracker;
    const QString body(XmlElementTracker::MAX_TEXT_LENGTH + 100, QLatin1Char('x'));
    const SpannedLine longText = feedLine(tracker,
                                          QStringLiteral("<say>") + body
                                              + QStringLiteral("</say><em>y</em>"));
    QCOMPARE(longText.words(0), body);
    QVERIFY(longText.spans[0].truncated);
    QCOMPARE(longText.words(1), QStringLiteral("y"));
    QVERIFY(!longText.spans[1].truncated);

    const int deep = static_cast<int>(XmlElementTracker::MAX_DEPTH) + 3;
    const SpannedLine nested = feedLine(tracker,
                                        QStringLiteral("<em>").repeated(deep) + QStringLiteral("z")
                                            + QStringLiteral("</em>").repeated(deep)
                                            + QStringLiteral("z"));
    QCOMPARE(nested.spans.size(), XmlElementTracker::MAX_DEPTH);
    for (size_t i = 0; i < nested.spans.size(); ++i) {
        QCOMPARE(nested.words(i), QStringLiteral("z"));
        QVERIFY(nested.spans[i].truncated);
    }
}

void TestXmlElements::spanAnsiTest()
{
    XmlElementTracker tracker;
    const QString red = QStringLiteral("\x1b[31m");
    const QString link = QStringLiteral("\x1b]8;;http://a.b\x1b\\");
    const SpannedLine got = feedLine(tracker,
                                     red + QStringLiteral("gold ") + link
                                         + QStringLiteral(
                                             "<say>gold\x1b[0m</say>\x1b[3<em>2mgold</em> ")
                                         + red + QStringLiteral("gold"));
    const std::vector<XmlSpan> spans = plainXmlSpans(got.spans, got.line);
    const QString plain = line_text::plainOf(got.line);
    QCOMPARE(plain, QStringLiteral("gold goldgold gold"));
    QCOMPARE(spans.size(), size_t{2});
    QCOMPARE(spans[0].start, qsizetype{5});
    QCOMPARE(spans[0].end, qsizetype{9});
    QCOMPARE(spans[1].start, qsizetype{9});
    QCOMPARE(spans[1].end, qsizetype{13});
}

void TestXmlElements::spanTailTest()
{
    XmlElementTracker tracker;
    const SpannedLine got
        = feedLine(tracker,
                   QStringLiteral("<em>pager</em>  <say>gold </say>gold \r\n<em>x</em> \r\n"));
    const std::vector<XmlSpan> spans = tailXmlSpans(got.spans, got.line, 13);
    QCOMPARE(spans.size(), size_t{3});
    QVERIFY(spans[0].empty());
    QCOMPARE(spans[1].start, qsizetype{0});
    QCOMPARE(spans[1].end, qsizetype{5});
    QCOMPARE(spans[2].start, qsizetype{12});
    QCOMPARE(spans[2].end, qsizetype{13});
}

void TestXmlElements::spanJoinTest()
{
    const auto join = [](const std::vector<const char *> &rows) {
        XmlElementTracker tracker;
        SpannedLine held;
        for (const char *const row : rows) {
            const SpannedLine line = feedLine(tracker, QString::fromUtf8(row));
            const QString plain = line.line.trimmed();
            const qsizetype shift = held.line.isEmpty() ? 0 : held.line.size() + 1;
            joinXmlSpans(held.spans, tailXmlSpans(line.spans, line.line, plain.size()), shift);
            held.line += held.line.isEmpty() ? plain : QLatin1Char(' ') + plain;
        }
        return held;
    };
    const SpannedLine joined = join({"Kili <tell>gold <em>gold\r\n",
                                     "gold</em> gold\r\n",
                                     "<object>gold</object></tell> gold\r\n"});
    QCOMPARE(joined.line, QStringLiteral("Kili gold gold gold gold gold gold"));
    QCOMPARE(joined.spans.size(), size_t{3});
    QCOMPARE(joined.spans[0].start, qsizetype{5});
    QCOMPARE(joined.spans[0].end, qsizetype{29});
    QVERIFY(!joined.spans[0].open && !joined.spans[0].continued);
    QCOMPARE(joined.spans[1].start, qsizetype{10});
    QCOMPARE(joined.spans[1].end, qsizetype{19});
    QCOMPARE(joined.spans[2].start, qsizetype{25});
    QCOMPARE(joined.spans[2].end, qsizetype{29});

    const SpannedLine closedFirst = join({"<tell>gold gold\r\n", "</tell>gold\r\n"});
    QCOMPARE(closedFirst.words(0), QStringLiteral("gold gold"));
    QVERIFY(!closedFirst.spans[0].open);
    const SpannedLine openedLast = join({"<tell>gold<em>\r\n", "gold</em> gold</tell>\r\n"});
    QCOMPARE(openedLast.words(0), QStringLiteral("gold gold gold"));
    QCOMPARE(openedLast.spans[1].start, qsizetype{5});
    QCOMPARE(openedLast.words(1), QStringLiteral("gold"));
}

void TestXmlElements::spanUnrecordedTest()
{
    XmlElementTracker tracker;
    feed(tracker, QStringLiteral("<say>gold <em>gold</em></say><tell>open"));
    QVERIFY(tracker.takeSpans().empty());
    QCOMPARE(tracker.take().size(), size_t{1});
}

QTEST_MAIN(TestXmlElements)
