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
of a repeated word within joined or reflowed text. Per-match XML conditions need a source map
through entity decoding, ANSI removal, trimming and joining before the line engine evaluates rules.
