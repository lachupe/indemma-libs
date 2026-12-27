# mumeproto: design note (FEAT.423 step 5), for review before code

Status: revised after the user's review, 2026-11-30. Measured on MMapper `mume3d` 4078071e (GUI) and indemma-libs
mumecore af39ea8 (core).

## Why
The frontend protocol (the `MMapper.*` packages) lives twice: 37 files in the GUI's src/frontend (9,597 lines) and
37 in the core's (9,230). A new package or field is written twice and the copies drift. mumetext already ended this for
the line readers; mumeproto does the same for the messages. Two paths, one set of messages:

- MUME → MMapper (GUI) → websocket → game
- MUME → mumecore (embedded) → game

## Decisions from the review (the user, 2026-11-30)
1. **Two libraries, not three:** mumetext and mumeproto. No `mumeevents`.
2. **One Map.Position for both paths.** Both send the same package with the map position. The core has no map, so it
   leaves MMapper's own fields empty (room id, external id, grid position, fingerprint, ridable); it sends what MUME
   says (name, area, terrain, exits with hidden) plus sync. The game has the map and finds the room from those. This
   is a spec change in Indemma (docs/specs/mmapper_frontend_protocol_spec.md): today's two variants become one with
   optional fields.
3. **Session.State and LoginMemory are their own items**, not part of Map.Position. Session.State stays its own package
   (the map identity is an optional part only the GUI fills). LoginMemory is internal storage, never a package.
4. **No `outdoors()`.** Only one rule uses it (sun sickness for trolls). The core already leaves that condition to the
   game, and the GUI will too: the game has the map and decides in both builds.
5. **Timers: one shared library, the same messages from both builds.**
   - The trade pacing (CommandRunner) moves into mumeproto once. The GUI and the core send exactly the same trade
     messages at the same pace. Each build only hands the library a timer hook: Qt's event loop in the GUI, CoreTimer
     in the core.
   - Bleeding expiry moves to the game: MMapper sends the bleeding lines as events; the game runs its own timer and
     decides when the bleeding has stopped.
   - The Log batching window is dropped (or done in the game): MMapper.Log sends each line as it is ranked.
   - So the library keeps exactly one timer, the trade pacing.

## What the two copies are today
- **Identical (moves as is):** CommandRunner, FrontendReplay{Cache,Policy,State}, FrontendSubscriptions, ViewerClaim,
  TradeMessages, protocol_vocab.json, and the Account, Char and Xml builders. Their differences are include order only.
- **Small differences (merged when moved):** FrontendMessagesTime and FrontendMessagesSession, FrontendPublishers,
  FrontendJson, ImportantLog.
- **Real differences, each solved separately:**
  - Map.Position: one schema with optional fields (decision 2). 4 of the 20 golden frames differ today (Map.Position,
    Room.Contents, Session.State, Weather.Ground).
  - Session.State: only the GUI has the map identity; it stays an optional part (decision 3).
  - LoginMemory: keychain in the GUI, memory in the core; behind the host's account storage (decision 3).
  - LogRules: the GUI keeps the user's rules in a file, the core in memory; behind the host's rule storage. `outdoors`
    goes to the game (decision 4).
  - Timers: decision 5.
- **Shared foundations, nearly identical:** the game observer (26 changed lines), the clock and mumemoment (3),
  GmcpMessage (0), plus small helpers (TextUtils, Signal2, char_consts, utils::erase_if, CaseUtils, the room enums and
  ServerRoomId).

## Proposal
1. **mumeproto holds the protocol, not the transport:**
   - the message builders (all six FrontendMessages files), FrontendJson, Replay*, Subscriptions, ViewerClaim,
     TradeMessages, CommandRunner and Publishers;
   - LogRules, ImportantLog and rules.json;
   - LoginMemory and protocol_vocab.json with its check;
   - a new **FrontendHub**, cut out of FrontendServer: subscriptions, replay, dispatch of incoming packages, login and
     the CommandRunner.
2. **The game observer, the clock and GmcpMessage go into mumeproto too.** Both parsers publish into the observer and
   the protocol listens, so it must be one type for both builds. Their small differences are merged; the core's
   sig2_roomPosition stays.
3. **The host interface**, one small abstract class each build implements:
   - `currentRoom()` returns a HostRoom: serverId, name, area, terrain, exits (exists, hidden, targets), and the
     optional id, externalId, ridable, fingerprint and grid position. The GUI fills all of it from its map; the core
     fills what MUME says, plus sync.
   - `mapIdentity()`: optional. The GUI gives it; the core gives none.
   - `account()`, `saveAccount()` and `keychainAvailable()`.
   - `loadUserRules()` and `saveUserRules(json)`: a file in the GUI, memory in the core.
   - `startTimer(ms, fn)` and `stopTimer(id)`: used only by the trade pacing. QTimer in the GUI, CoreTimer in the core.
4. **Transport stays in each build:** the GUI's WebSocket server, session, MapIdentity and RenderPause; the core's
   FrontendPeer and FrontendSync. Each is a thin adapter around FrontendHub.
5. **Game-side changes in indemma** (one branch, with the spec):
   - read the single Map.Position, filling missing fields from its own map;
   - evaluate the `outdoors` condition of Log rules;
   - run the bleeding expiry from the bleeding events;
   - batch Log lines itself if it wants batching.
   The goldens become one set, with a GUI-host case and a core-host case for the frames that differ.

## Order (one branch each, tests green at every step)
- 5a: the observer, the clock, GmcpMessage and the helpers into mumeproto; both builds switch to them.
- 5b: the identical files (CommandRunner, Replay*, Subscriptions, ViewerClaim, TradeMessages, the Account, Char and Xml
  builders) and their tests.
- 5c: the host interface, the Time, Session and Room builders, Publishers, and the single Map.Position with the
  Indemma spec and reader change.
- 5d: LogRules, ImportantLog and LoginMemory on the host's storage; drop `outdoors` and the Log batching; the bleeding
  expiry moves to the game.
- 5e: FrontendHub out of FrontendServer; both transports become adapters.
- Each step ends with: indemma-libs ctest, MMapper ctest, the game's protocol smokes (mumecore_godot_smoke,
  link_transports_smoke) and an Xvfb start check of the GUI. One live check at the end, if the user wants one.

## Open
Nothing for the user. Code starts with 5a on the user's go.

## The line engine (Indemma FEAT.456, ADR 0302-0304)

`LineEngine::evaluate(LineInput) -> LineFate` answers, for one line of MUME's, everything the client decides about it:
the Log level (0 keeps the line out of the Log), the route, the zone, the sound, the mark (colour, bold, attention, the
marked span) and the actions that fire with their captures. Three stages, in this order:

1. Recognise: the shipped rules (`LogRuleSet`, `resources/log/rules.json`) classify the line by its reader tags, text and
   situation; the winning rule gives the level, the route and the kind id (`comm.tell`; a text rule keeps its own id).
2. Reactions: rows keyed by kind id (`FateRuleKindEnum::REACTION`; level, zone, sound, colour) of the system layer, then
   the player's; `off` cuts every earlier reaction row of that id.
3. The player's rules, in layer order (system, core, character) and file order: `LEVEL` (a pattern or a kind id; a gag
   is level 0), `MARK`, `ACTION`. Patterns are powwow's (`PowwowPattern`: `$1`..`$9` a word, `&1`..`&9` a span, `^` the
   line's start, `\x` the character), matched on the cleaned line (`cleanLine`: glued prompts taken off) after a literal
   prefilter. A line the player's own command produced (`LineInput::own`) is never gagged and fires no action.

Each field has one answer: the later layer wins, within a layer the later row; `LineFate::decisions` names the winner of
each field, `matched` every row that matched. Every matching action fires. `explain()` evaluates without counting hits.
The client parses the layer files and hands the engine each rule as a `FateRuleSpec`; an action's commands are opaque here.

## XML trees in the embedded core (Indemma FEAT.820)

`MMapper.Xml.Element` carries a closed outer element with its attributes, text and ordered children.
An unrecognized tag keeps its name and has category `unknown`. Text between tags still travels
as terminal output. A movement inferred from plain text may have a synthetic mover. A recognized
watched line wraps each completed tree in an outer `watch` element with category `unknown` and
`attributes.label` set to the watch name. Its sole child is the original tree. This keeps remote
objects, speech and combat out of the local top-level event channels. A continued tree keeps its
original watch label.

On XML loss, completed trees including a closed `xml` wrapper survive the reset. Unfinished roots
are discarded. Disconnect clears both open and pending trees. The tracker limits nesting to 16,
element text to 8192 UTF-16 units, children to 1024 per element, and pending completed trees to 256
between drains. Exceeding the last limit drops newer trees. Other truncation propagates up the tree.
The feed describes received markup only. It never echoes player passwords or reconstructs hidden
commands. Quiet capture decides which response text reaches the terminal separately.

A package's origin covers the contributing chunks. It does not identify a particular occurrence
of a repeated word within joined or reflowed text. The ranges below do.

### Where each element stands in a line

`MMapper.Terminal.Output` and `MMapper.Log.Line` carry an optional `xml` list, one entry per element
that covers text of that line, in the order the elements opened (an outer one before its children):

```json
{"plain": "gold says 'gold gold'",
 "xml": [{"tag": "say", "id": 41, "start": 5, "end": 21},
         {"tag": "em", "id": 42, "parent": 41, "start": 11, "end": 15}]}
```

- **Unit.** `start` and `end` count UTF-16 code units, `end` excluded, as `LineMark`, `PowwowSpan`, `TerminalSpan`
  and the tracker's text limit do. Godot counts code points: the same number up to the first character
  beyond U+FFFF, which is two units here. `LineEngine` takes the ranges as they came.
- **Text they count in.** For `Log.Line` it is `plain`. For `Terminal.Output` it is `text` with the escape sequences
  taken out (CSI, and OSC up to BEL or ESC `\`) and nothing else: the line end is counted. Entities are
  decoded, tags are gone. A client that joins chunks adds the length of what it already holds.
- **Element.** `id` numbers the occurrences in the order they opened and is never used twice in one run of the core.
  The same `id` is on the element in `MMapper.Xml.Element`, children included, which brings its attributes when
  the outer element closes. `parent` is the element around it, absent for an outermost one.
  An element MMapper made itself (a watch wrapper, a movement or a mover read from plain words) has no `id`.
- **Several lines.** `continued` says the element opened on an earlier line, `open` that it had not closed at the end
  of this one. A joined message in the Log has one range per element over all its lines.
  A message ends where its communication tag closes, also in the middle of a line or alone on one; the words
  behind the tag are a `Log.Line` of their own. In such a part the two flags speak of the part.
- **`truncated`** is the tree's flag as far as it is known at this line: closed without its own tag, nested too deep, or cut
  by the text limit. The range itself stays exact. Elements dropped at an XML loss end where the loss was,
  `truncated`, and no tree follows for them.
- An element without text in the line (`<exit dir=north/>`, the exits, which MMapper writes itself) is not listed. The
  list is absent when it would be empty. No other field changed, so a client that does not know `xml` reads on.

`XmlElementTracker` notes the position when a tag is consumed; nothing is found by searching for words. The parser
tells it the length of the line so far (`setLinePosition`) and takes the ranges once per chunk (`takeSpans`).
A host that never calls `setLinePosition` records nothing and pays nothing. `XmlSpans.h` moves ranges through what
is taken out of a line (escape sequences, a spared room description, a glued pager or prompt, the trim).
`LineInput::xml` takes ranges in `plain`; `LineFate::xml` gives them in `cleaned`, where `LineMark` and
`FiredAction::spans` count too; `innermostXmlSpan` names the element around a range. No rule asks for an element yet.

Cost per line: none without markup but an empty list. With it, one entry per element, one pass over the
line's escape sequences where it has any, and a binary search per position. No tree is copied.
Measured without the JSON (release build, desktop, 2026-12-27): 16 ns more on a plain line, 0.1 us on a tell, 0.9 us on
a coloured blow with two inner elements, 0.8 ms on a made-up line of 2,000 coloured elements.
