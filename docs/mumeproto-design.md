# mumeproto: design note (FEAT.423 step 5), for review before code

Status: proposal, 2026-11-30. Measured on MMapper `mume3d` 4078071e (GUI) and mume3d-libs mumecore af39ea8 (core).

## Why
The frontend protocol (the `MMapper.*` packages) lives twice: 37 files in the GUI's src/frontend (9,597 lines) and
37 in the core's (9,230). A new package or field is written twice and the copies drift. mumetext already ended this for
the line readers. mumeproto does the same for the messages.

## What the two copies are today
- **Identical (moves as is):** CommandRunner, FrontendReplay{Cache,Policy,State}, FrontendSubscriptions, ViewerClaim,
  TradeMessages, protocol_vocab.json, and the Account, Char and Xml builders. Their differences are include order only.
- **Small differences (merged when moved):** FrontendMessagesTime and FrontendMessagesSession, FrontendPublishers,
  FrontendJson, ImportantLog.
- **Real differences, solved by the host interface below:**
  - **Map.Position:** the GUI sends id, externalId, fingerprint, grid layout and ridable from its map. The core sends
    name, area, terrain, exits with hidden, and sync from RoomPosition. 4 of the 20 golden frames differ
    (Map.Position, Room.Contents, Session.State, Weather.Ground).
  - **Session.State:** only the GUI has the map identity (loaded, name, rooms, generation).
  - **LoginMemory:** keychain in the GUI, in memory in the core.
  - **LogRules:** the GUI keeps the user's rules in a file and evaluates `outdoors` (sundeath from its map). The core
    keeps them in memory and ignores `outdoors`.
  - **Timers:** QTimer in the GUI, CoreTimer in the core, which has no event loop.
- **Shared foundations, nearly identical:** observer/gameobserver (26 changed lines), clock/mumeclock and mumemoment (3),
  proxy/GmcpMessage (0), plus small helpers (TextUtils, Signal2, char_consts, utils::erase_if, CaseUtils, the room
  enums and ServerRoomId).

## Proposal
1. **mumeproto holds the protocol, not the transport.** It gets:
   - the message builders (all six FrontendMessages files), FrontendJson, Replay*, Subscriptions, ViewerClaim,
     TradeMessages, CommandRunner and Publishers;
   - LogRules, ImportantLog and rules.json;
   - LoginMemory and protocol_vocab.json with its check;
   - a new **FrontendHub**, cut out of FrontendServer: subscriptions, replay, dispatch of incoming packages, login and
     the CommandRunner.
2. **The game observer, the clock and GmcpMessage move with it**, into mumeproto or a small `mumeevents` beside it.
   Both parsers publish into the observer and the protocol listens, so it must be one type for both builds. Its small
   differences are merged, and the core's sig2_roomPosition stays.
3. **The host interface:** one small abstract class that each build implements:
   - `currentRoom()` returns a HostRoom: serverId, name, area, terrain, exits (exists, hidden, targets), and optional
     id, externalId, ridable, fingerprint and grid position. The GUI fills all of it from its map; the core fills what
     RoomPosition knows, plus sync.
   - `mapIdentity()`: optional. The GUI gives it; the core gives none.
   - `outdoors()`: optional. The GUI answers from sundeath; the core gives none.
   - `account()` and `saveAccount()`, plus `keychainAvailable()`.
   - `loadUserRules()` and `saveUserRules(json)`: a file in the GUI, memory in the core.
   - `startTimer(ms, fn)` and `stopTimer(id)`: QTimer in the GUI, CoreTimer in the core.
4. **Transport stays in each build:** the GUI's WebSocket server, session, MapIdentity and RenderPause; the core's
   FrontendPeer and FrontendSync. Each is a thin adapter around FrontendHub.
5. **One Map.Position schema:** a field is sent when the host knows it. That is a spec change in mume3d
   (docs/specs/mmapper_frontend_protocol_spec.md): today's two variants become one with optional fields, so mume3d
   reads the same package from either link. The goldens become one set, with a GUI-host case and a core-host case for
   the 4 frames that differ.

## Order (one branch each, tests green at every step)
- 5a: the observer, the clock, GmcpMessage and the helpers into mume3d-libs; both builds switch to them.
- 5b: the identical files (CommandRunner, Replay*, Subscriptions, ViewerClaim, TradeMessages, the Account, Char and Xml
  builders) and their tests.
- 5c: the host interface, the Time, Session and Room builders, Publishers, and the unified Map.Position (with the spec).
- 5d: LogRules, ImportantLog and LoginMemory on the host's storage and timer.
- 5e: FrontendHub out of FrontendServer; both transports become adapters.
- Each step ends with: mume3d-libs ctest, MMapper ctest, the game's protocol smokes (mumecore_godot_smoke,
  link_transports_smoke) and an Xvfb start check of the GUI. One live check at the end, if the user wants one.

## Questions for the user
1. **Map.Position:** one schema with optional fields (recommended), or keep the two variants?
2. **The observer and the clock:** inside mumeproto (recommended: fewer libraries), or their own small `mumeevents`?
