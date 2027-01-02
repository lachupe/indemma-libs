# indemma-libs

The C++ libraries [Indemma](https://github.com/lachupe/indemma), a 3D client for the MUD [MUME](https://mume.org),
shares with [MMapper](https://github.com/MUME/MMapper), MUME's mapper. The code comes from MMapper: its core with the
GUI taken off, MUME's text parsing, and the protocol a mapper speaks to a graphical frontend. It is used in two places,
and one copy here replaces the copies that had drifted apart:

- **The game.** Indemma's `mumecore_godot` GDExtension links `mumecore` (with Qt 6 Core) into the game, so Indemma
  connects to MUME by itself. The wrapper and Indemma's other GDExtensions (the band bodies, the gag matcher) are in
  Indemma's `native/`, not here.
- **Our MMapper fork.** [lachupe/MMapper](https://github.com/lachupe/MMapper), branch `mume3d`, has this repository
  as the submodule `external/indemma-libs` and links `mumetext` and `mumeproto`, for playing with Indemma beside
  your own client.

| Library | What it is |
|---|---|
| `mumetext` | MUME's lines and markup read into values: combat, trade (shops, guilds, inns, the pager), the character (stat, score, info, affects, followers, needs, refusals), items and containers, the room's contents, doors and social lines, looks along exits, weather, the account menu and login, questions with their answers listed, MUME's XML elements and the quiet-command window. No I/O: the host feeds lines and commands, and takes the values. |
| `mumesync` | Keeping the player's position on the map without MUME's room id, from the room's name, description and exits. Plain C++17, no Qt. |
| `mumecore` | MMapper's core as a library without GUI, I/O or threads of its own, behind a small C++ API (`mumecore/src/core/MumeCore.h`); `mumecore/CORE-BACKEND.md` tells how it was cut from MMapper. The optional program `mmapper-core` (`WITH_STANDALONE`) puts Qt Network around it. |
| `mumeproto` | The line engine (one answer per line from the shipped Log rules and the player's layered rules, `LineEngine.h`). The frontend protocol: the `MMapper.*` GMCP messages, their JSON, replay and subscriptions, behind a small host interface (rooms, clock, game events) each build implements (`docs/mumeproto-design.md`). |

Qt 6 Core only (mumesync: none). mumeproto is built on its host's MMapper foundation (`global/`,
`map/`: Signal2, TaggedString, JsonDoc, the room enums, ServerRoomId), which both builds have and
which its types are made of; see below. The protocol's specification is in Indemma:
`docs/specs/mmapper_frontend_protocol_spec.md`.

## Licence

GPL-2.0-or-later (`COPYING.txt`), as the code comes from MMapper; its authors are in `AUTHORS.txt`.

## Build and test

Needs CMake 3.21 or newer, a C++20 compiler and Qt 6 (Core; Test for the tests).

```sh
cmake -S . -B build -G Ninja
cmake --build build
ctest --test-dir build
```

`-DINDEMMA_LIBS_CORE=OFF` leaves mumecore out; `-DINDEMMA_LIBS_TESTS=OFF` the tests.

## How Indemma builds it

This repository has no pipeline of its own; the game's does the building.

- **A development checkout.** Indemma expects this repository checked out beside it (`INDEMMA_LIBS_DIR` names another
  place). Its `tools/native_libs.py` builds `libmumecore_godot.so` from `mumecore` with the machine's own compiler and
  Qt, and keeps each build in a cache keyed by the sources.
- **A release.** Indemma's `tools/release/native.sh` builds the game's native libraries in a builder image,
  `ghcr.io/lachupe/indemma-builder:<platform>-qt6.12.0` (Linux: Ubuntu 22.04; Windows: MinGW-w64 cross-compile), with Qt
  Core linked in statically, so a release ships no Qt file. macOS libraries are built on a Mac against a static
  universal Qt Core.
- **The GitHub pipeline.** Indemma's workflow `.github/workflows/release.yml` runs the same build per platform, on a
  version tag or by hand, from this repository's `main` (or a named ref). The finished libraries are kept on the game
  repository's draft release `ci-native`, under a key made of the builder image's digest, this repository's commit
  and the game's native sources. `native.sh` asks that store first and builds only on a miss.

Indemma's `docs/manual/releasing.md` describes the whole release procedure.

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

## Patterns

Every regular expression is a file-level `mumetext::Pattern` (`mumetext/support/Pattern.h`), never a
`QRegularExpression` and never built inside a function. A `Pattern` lists itself when it is constructed, and
`mumetext::Pattern::prepareAll()` compiles and JIT-compiles all of them at once: mumecore calls it when `MumeCore` is
constructed. A host without mumecore must call it at its own start; MMapper does not yet, so there each pattern
still compiles at its first use. A pattern made from data at run time (a Log rule's `regex`) is
`mumetext::Pattern::fromData(...)`, ready when it returns. Matching on a prepared `const` pattern is reentrant, so
threads may share one.

Two tests hold this. `TestMumeCore` checks that every listed pattern is prepared once a core exists, and that its
whole session builds no pattern afterwards except through `fromData` (`Pattern::lateCount()` counts them, so it sees
only the code that test runs). `PatternOnly` scans the sources of mumetext, mumeproto and mumecore for a stray
`QRegularExpression`, `std::regex` or `QRegExp` outside comments; it does not judge where a `Pattern` is declared.

## Changing a game line or a message

One commit here, then a submodule bump in each MMapper branch. Format with clang-format 18:

```sh
docker run --rm -v "$PWD:$PWD" -w "$PWD" ghcr.io/jidicula/clang-format:18 -i --style=file \
    $(find mumetext -name '*.h' -o -name '*.cpp')
```
