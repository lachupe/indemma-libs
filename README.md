# indemma-libs

Indemma's C++ libraries around MMapper: what both MMapper builds behind Indemma share (the GUI
mapper with Indemma's protocol, MMapper's `mume3d` branch, and the game's core) and the core
itself. One copy here replaces the copies that drifted apart. Indemma's own GDExtensions (the band
bodies, the gag matcher, the core's Godot wrapper) stay in Indemma's `native/`.

| Library | What it is | State |
|---|---|---|
| `mumetext` | MUME's lines and markup read into values: combat, trade (shops, guilds, inns, the pager), the character (stat, score, info, affects, followers, needs, refusals), items and containers, the room's contents, doors and social lines, looks along exits, weather, the account menu and login, MUME's XML elements and the quiet-command window. No I/O: the host feeds lines and commands, and takes the values. | moved (step 1) |
| `mumesync` | Keeping the player's position on the map without MUME's room id, from the room's name, description and exits (FEAT.414). Plain C++17, no Qt. | moved |
| `mumecore` | MMapper's core without GUI, I/O or threads, built into the game through Indemma's `mumecore_godot` GDExtension. | moved (from `exp/core-backend` 7bcd9e9a; 26/26 tests) |
| `mumeproto` | The frontend protocol: the `MMapper.*` GMCP messages, their JSON, replay and subscriptions, behind a small host interface (rooms, clock, game events) each build implements (docs/mumeproto-design.md). | step 5a: the game observer, the MUME clock and mumemoment, GmcpMessage, RoomPosition; 5b: CommandRunner (trades, quiet command), the replay, FrontendSubscriptions and GmcpModule, ViewerClaim, TradeMessages, the Account, Char and Xml builders; the rest follows (5c-5e). Also the client language's reader (Indemma FEAT.457, ADR 0214): tt++ text read losslessly into Mudlet-shaped rule records (`TtScript.h`), the tt++ pattern compiler (`TtPattern.h`, plain C++), `#macro` key names (`TtKeys.h`) |

Qt 6 Core only (mumesync: none). mumeproto is built on its host's MMapper foundation (`global/`,
`map/`: Signal2, TaggedString, JsonDoc, the room enums, ServerRoomId), which both MMapper builds
have and which its types are made of; see below. Licence GPL-2.0-or-later (COPYING.txt), as the code comes from MMapper (AUTHORS.txt).

## Build and test

```sh
cmake -S . -B build -G Ninja
cmake --build build
ctest --test-dir build
```

## Use from MMapper

Add this repository as a submodule (for example `external/indemma-libs`), then:

```cmake
add_subdirectory(external/indemma-libs)        # tests are off when not the top-level project
target_link_libraries(mmapper PRIVATE indemma::mumetext)
```

Include as `#include "mumetext/CombatLines.h"`.

mumeproto needs the host's foundation, named before the `add_subdirectory` (mumecore names its
own):

```cmake
set(MUMEPROTO_HOST_DIR ${CMAKE_SOURCE_DIR}/src)   # holds global/ and map/
set(MUMEPROTO_HOST_LIBS mm_global mm_map)         # the targets that build them
add_subdirectory(external/indemma-libs)
target_link_libraries(mmapper PRIVATE indemma::mumetext indemma::mumeproto)
```

Include as `#include "mumeproto/gameobserver.h"`. The host hands the clock its timer
(`mumeproto::hostTimerFactory<QTimer>()`, or `<CoreTimer>` in the core) and keeps the epoch the
clock reports (`MumeClock::sig_startEpochChanged`) in its configuration. CommandRunner takes the
same kind of factory for its trade pacing (four times a second while an operation runs).

What the host provides, where MMapper's own code used to be called directly:

- `ChunkFrameListener` (ChunkFrame.h): the pager line, the end of a quiet command's window, and
  the real prompt. MMapper forwards them to its GameObserver (`observePager`,
  `observeQuietEnded`, `observeRealPrompt`).
- `RoomContentsTracker::receiveChars(change, json)`: a GMCP `Room.Chars.*` message's kind and its
  payload bytes.
- Publishing a `TradeReplies` (formerly MMapper's `publishTradeReplies`) is the host's: each list,
  deal, teacher, practice, skills, inn and trophies, in that order.

The few MMapper helpers the readers use are copied into `mumetext/support` under the namespace
`mumetext::text`, so a program that links MMapper's own helpers as well has one definition of
each. `support/macros.h` defines MMapper's attribute macros (NODISCARD, ...) only where they are
not defined yet.

## Changing a game line or a message

One commit here, then a submodule bump in each MMapper branch. Format with clang-format 18:

```sh
docker run --rm -v "$PWD:$PWD" -w "$PWD" ghcr.io/jidicula/clang-format:18 -i --style=file \
    $(find mumetext -name '*.h' -o -name '*.cpp')
```
