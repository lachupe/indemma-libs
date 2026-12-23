# MMapper core backend (branch `exp/core-backend`)

This fork of MMapper stripped down to a headless backend for mume3d, made from `mume3d` at
`32d9445d`, in three cuts:

1. **First and second cut**: no GUI, no map, no path machine, no MMapper commands, no emoji
   short codes, no settings file. What is left connects to MUME, speaks telnet, GMCP and MCCP,
   parses MUME's XML and GMCP, and builds the `MMapper.*` packages.
2. **Third cut (this report's main subject)**: that core is a **library with no I/O of its own,
   `mumecore`**, on Qt Core and zlib only, with a small public C++ API (`src/core/MumeCore.h`),
   for mume3d's GDExtension (mume3d ADR 0169). The standalone program **`mmapper-core`** stays,
   optional: the Qt Network around the same library (the MUME socket with TLS, the telnet proxy
   port, the frontend WebSocket), with the same command line and behaviour as before.

## Commits

| SHA | What |
| --- | --- |
| `7dbfbbd3` | First cut: headless main, no GUI, no map, no path machine (with its tests and golden frames) |
| `11c4c0c5` | The GUI's leftovers, resources and packaging |
| `6472c3e1` | `--allow-insecure`, logs to stderr |
| `36775eb8` | The Log passes the sun and weather lines; outdoors is mume3d's |
| `6bffe40c` | Second cut: no MMapper commands; every line goes to MUME |
| `619bd669` | No emoji short codes; MUME's text passes unchanged |
| `a53eba45` | No settings file, no keychain; all state is for this run |
| `83897708` | Unused global helpers, the clock strings and dead mpi code |
| `1d00219e` | The GUI's CI and packaging workflows |
| `ccbd3c4a` | CORE-BACKEND.md for the second cut |
| `96950b65` | Third cut: the core is a library (`mumecore`, Qt Core only) and `mmapper-core` its network |
| (this file) | CORE-BACKEND.md for the third cut |

The third cut is one commit: the timers, the socket seams, the frontend transport and the CMake
split only build together.

## The library: `mumecore`

```
src/core/MumeCore.h      the public API: standard C++ types only, no Qt in the header
src/core/MumeCore.cpp    the facade: observer, clock, session slot, frontend hub, in-process peer
src/core/HostMudSocket.* the proxy's MUME connection when the embedding program owns the real one
src/global/CoreTimer.*   the core's timers, on the caller's clock
src/proxy/MudSocket.*    the proxy's MUME connection as an interface
src/frontend/FrontendPeer.h  one frontend, whatever carries its frames
```

- **Static** (`libmumecore.a`, with `libmm_global.a` and `libmm_map.a`), built with
  `POSITION_INDEPENDENT_CODE`. Why static: it goes into exactly one shared object (the
  GDExtension) or one program, so there is no second library to ship, find (rpath) and version
  next to the game; its classes carry no export annotations, and a shared build would export
  every symbol of the parsers. GPL linking is the same either way.
- **Links** `Qt6::Core`, zlib (MCCP) and threads only. `WITH_STANDALONE=OFF` configures and
  builds the library and every test without Qt Network, Qt WebSockets or OpenSSL being looked
  up at all.
- **No QCoreApplication, no event loop, no threads**: everything happens inside the API calls.
  The library may still make QObjects and use Signal2 and direct Qt signal connections, which need
  neither.
- **Resources**: the shipped Log rules (`:/log/rules.json`) are mumeproto's since FEAT.423 step 5d
  (`mumeproto/resources/mumeproto.qrc`; `ImportantLog::loadDefaults()` calls
  `Q_INIT_RESOURCE(mumeproto)`, which a static library needs). The core has no resources of its own.

### The API

```cpp
namespace mmapper {
class MumeCore final
{
public:
    struct Package final { std::string name; std::string json; };

    MumeCore();
    ~MumeCore();

    // The caller's connection to MUME.
    void connected();                              // the stream opened (again: a fresh connection)
    void disconnected();                           // the stream closed
    void connectionFailed(std::string_view reason);
    void feedFromMud(std::string_view bytes);      // raw telnet, MCCP-compressed or not
    [[nodiscard]] std::string takeToMud();         // telnet negotiation, GMCP, typed lines
    void keepFromMud(bool keep);                   // keep MUME's bytes, MCCP undone, for takeFromMud()
    [[nodiscard]] std::string takeFromMud();       // those bytes, exact, telnet and GMCP unread
    [[nodiscard]] bool takeCloseRequest();         // the core asked to close the stream

    // The caller as the driving frontend.
    void sendFromFrontend(std::string_view name, std::string_view json);
    void typeLine(std::string_view line);          // = MMapper.Input.Command {"text": line}
    [[nodiscard]] std::vector<Package> takePackages();

    // Time.
    void tick(int64_t nowMs);                      // the caller's monotonic clock
    [[nodiscard]] std::optional<int64_t> nextTimerDueMs() const;

    [[nodiscard]] std::vector<std::string> takeLog();
};
}
```

How it works inside: `MumeCore` builds what `main()` built before (GameObserver, MumeClock,
ConnectionListener, FrontendServer) and adds itself to FrontendServer as the first
`FrontendPeer`, so it **drives the session**. That attaches the in-process FrontendSession to the
session slot, which starts the Proxy, which asks the slot's socket factory for its connection to
MUME: a `HostMudSocket`, which queues what the proxy sends (`takeToMud()`) and passes on what the
caller reports (`connected()`, `feedFromMud()`, `disconnected()`). The packages are the frames
FrontendServer sends any peer: the caller gets nothing until it subscribes (`Core.Supports.Set`),
and subscribing replays the state so far, exactly as for a WebSocket frontend. There is no
`takeToUser()`: the in-process frontend sees the terminal as `MMapper.Terminal.Output`, and the
telnet proxy port, which would need the raw bytes, is the standalone program's.

After `disconnected()`, `connected()` again is a fresh connection on the same session, the way
upstream's reconnect did it on the same Proxy (MudTelnet and the parser were reset at the
disconnect). Bytes fed before `connected()` count as the stream being open.

### Every event-loop dependency, and where it went

| Where | What | Now |
| --- | --- | --- |
| `clock/mumeclock.*` | `QTimer m_timer` (1 s, the game clock's tick) | `CoreTimer` (type and `connect` line); since FEAT.423 5a the clock is mumeproto's and takes `hostTimerFactory<CoreTimer>()` |
| `parser/mumexmlparser.cpp` | `new QTimer(this)` (1 s, item-command expiry) | `new CoreTimer(this)` |
| `frontend/ImportantLog.*` | `QTimer m_timer` (the Log's 250 ms window) | `CoreTimer`; the 8 s fight window was already a clock read (`m_nowMs`) |
| `frontend/FrontendServer.*` | `QTimer m_runnerTimer` (250 ms trade/quiet steps), `QTimer m_bleedTimer` | `CoreTimer` |
| `frontend/FrontendServer.cpp` | `Qt::QueuedConnection` on `sig_clientDisconnected` (offer the freed session) | a lambda that defers `offerSession()` with `CoreTimer::singleShot(0, ...)` |
| `frontend/FrontendServer.*` | `QWebSocketServer`, `QWebSocket`, `socket->deleteLater()`, `listen()` | out: `standalone/FrontendWebSocketServer.*`; FrontendServer has `addPeer/removePeer/receiveFrame` on `FrontendPeer` |
| `proxy/VirtualSocket.cpp` | `QTimer::singleShot(0, ...)` (readyRead to the peer) | `CoreTimer::singleShot(0, ...)` |
| `proxy/proxy.cpp` | `deleteLater()` x3 (the proxy ends itself) | `core_timers::deleteLater(this)` |
| `proxy/proxy.*` | `MumeFallbackSocket`, `QSslSocket`/`QTcpSocket` includes | `MudSocket` from the slot's factory; includes gone |
| `proxy/mumesocket.*` | `QSslSocket`, `QWebSocket`, `QTimer`, `deleteLater` | unchanged, in the program only (`standalone/NetworkMudSocket` wraps it) |
| `proxy/connectionlistener.*` | `QTcpServer`, `QHostAddress`, `listen()` | out: `standalone/ProxyPortServer.*`; the slot keeps `startClient`, `hasClient`, the log, and gains `setMudSocketFactory` |
| `proxy/TcpSocket.*` | `QTcpSocket` | unchanged, in the program only |
| `configuration/configuration.cpp` | `QSslSocket::supportsSsl()` for the TLS default | `true`; `main()` sets it from `QSslSocket::supportsSsl()` |
| `global/thread_utils.cpp` | `QCoreApplication::instance()` for "main thread" (`SendToUser` aborts off it) | with no application, the thread `MumeCore` was made on counts (`setMainThreadWithoutApplication()`) |
| `main.cpp` | `QCoreApplication`, `exec()`, the quit poll | unchanged, in the program; it also pumps the core's timers |

`CoreTimer` (`global/CoreTimer.*`, new): a QObject with QTimer's `setInterval`, `setSingleShot`,
`start`, `stop`, `isActive` and `timeout` signal, plus `CoreTimer::singleShot(ms, context, fn)`
and `core_timers::deleteLater(obj)`. The timers of a thread form one schedule (`thread_local`);
`core_timers::advanceTo(nowMs)` moves its present time and fires what is due, earliest first;
`runDue()` fires what is due now (zero-delay shots: deferred deletes, VirtualSocket reads).
`MumeCore` calls `runDue()` at the end of each API call, so a typed line reaches `takeToMud()`
in the same call. The first `advanceTo()` only sets the time (timers started before it count
from it). A program with its own event loop sets `core_timers::setWakeHook()` and arms a QTimer
for `nextDue()`; that is what `mmapper-core` does, so its timers fire on time as before.

Wall-clock reads (`QDateTime::currentSecsSinceEpoch` for the MUME clock, affects, trade times)
stay: they need no event loop, and the game time is computed from real time anyway.

## The standalone program: `mmapper-core`

`main.cpp` builds the same objects as `MumeCore` does, plus the network: `NetworkMudSocket`
(upstream's `MumeFallbackSocket`: TLS, then WebSocket, then plain telnet if allowed),
`ProxyPortServer` (the telnet proxy port; upstream's listen code, moved) and
`FrontendWebSocketServer` (the frontend WebSocket, loopback only). Same command line, same
behaviour, same frames (the functional checks below). Built when `WITH_STANDALONE=ON` (the
default); `WITH_FRONTEND` now only says whether it has the frontend WebSocket, since the frontend
packages are the library's output either way.

New files: `src/standalone/{NetworkMudSocket,ProxyPortServer,FrontendWebSocketServer}.{h,cpp}`.

## Building and running

```sh
cmake -G Ninja -B build -DCMAKE_BUILD_TYPE=Debug \
      -DCMAKE_CXX_COMPILER_LAUNCHER=ccache -DCMAKE_C_COMPILER_LAUNCHER=ccache \
      -DWITH_WEBSOCKET=ON
cmake --build build --parallel
(cd build && QT_QPA_PLATFORM=offscreen ctest)

build/src/mmapper-core --frontend-port 4243

# the library alone, as the GDExtension builds it (no Qt Network anywhere):
cmake -G Ninja -B build-lib -DCMAKE_BUILD_TYPE=Release -DWITH_STANDALONE=OFF
```

| option | default |
| --- | --- |
| `--mume-host <host>` | `mume.org` |
| `--mume-port <port>` | 4242 |
| `--allow-insecure` | off: TLS required. TLS is always tried first; this allows a plain-text fallback |
| `--proxy-port <port>` | 4242 |
| `--listen-any` | off: the proxy port listens on localhost only |
| `--frontend-port <port>` | the frontend WebSocket is off; this turns it on (loopback only) |
| `--no-frontend` | turns it off again |

Ctrl-C and SIGTERM shut the backend down cleanly. The log goes to stderr.

### Dependencies (`readelf -d`, NEEDED)

- `TestMumeCore` from a Release `WITH_STANDALONE=OFF` build: `libz.so.1`, `libQt6Core.so.6`,
  `libstdc++.so.6`, `libm.so.6`, `libgcc_s.so.1`, `libc.so.6`, `ld-linux-x86-64.so.2`. (`ldd`
  adds Qt6Core's own dependencies: ICU, glib, pcre2, double-conversion, b2, zstd, systemd and,
  on Arch's Qt build, `libcrypto` — Qt Core's, not ours.) `nm -u libmumecore.a` names no
  QSsl*/QTcp*/QWebSocket*/QAbstractSocket/QHostAddress symbol. A Debug build adds libasan and
  libubsan (MMapper's Debug sanitizers).
- `mmapper-core`: Qt6Core, Qt6Network, Qt6WebSockets (and OpenSSL through Qt Network).

## Tests

`ctest`: **24/24 pass** (21 QTest executables, ProtocolVocab, NoAbsoluteHomePaths, and the new
TestMumeCore), with **440 QTest cases, 0 failing** (as before) and TestMumeCore's **24 checks**.
The same 24/24 pass in a Release `WITH_STANDALONE=OFF` build. No test was deleted. Changed:
TestLogRules' hpDropTest, whose window closing by itself now runs on the core's clock
(`core_timers::advanceTo`) instead of `QTRY_COMPARE`. No test links Qt Network any more (it was
only there for `configuration.cpp`'s `QSslSocket`).

**TestMumeCore** (`tests/TestMumeCore.cpp`) has a plain `int main()`, includes only the public
header (and zlib), and never makes a QCoreApplication. It feeds the core, cut into 37-byte reads,
the offline check's MUME session (IAC WILL GMCP; Char.Name, Char.Vitals, Room.Info with
`"id":12345`; an XML room with an object; a prompt with IAC GA; a group tell; a prompt), drives
`tick()`, and checks: subscribing replays Session.State with `role: driving` and Log.Rules;
`IAC DO GMCP`, `Core.Hello`, `Core.Supports.Set` and `MUME.Client.XML` in the bytes to MUME;
Session.State `upstream: connected`; Terminal.Output with the room; Map.Position and
Room.Contents with `serverId 12345`; Log.Line for the tell; relayed Char.Vitals; `typeLine`
reaching MUME; `MMapper.Log.SetRule` answered `RuleSaved ok` with its `requestId` and Log.Rules
listing `u1`; no Time.State before the clock's first second and Time.State after `tick()` passes
it; `disconnected()` turning Session.State to `upstream: disconnected`; then a second connection
with `IAC WILL COMPRESS2` answered `IAC DO COMPRESS2`, GMCP negotiated again, and the session
deflated (MCCP2, 53-byte reads) giving Map.Position with `serverId 12350` and the inflated text.

## Functional checks of `mmapper-core`

The scripts are outside the repository, in
`/tmp/claude-1000/-home-aza-mume/cbf166c9-8bb6-58ee-a387-7483ca507439/scratchpad/core-check/`
(`check_offline.py`, `check_live.py`, `check_frontend_drive.py`, `wsclient.py`). After each run
`pgrep -x mmapper-core` found nothing.

- **Offline** (a fake MUME with TLS on 127.0.0.1): every check passes as before: the telnet
  client gets the welcome, "Connecting...", the two encryption warnings and the room; GMCP to MUME
  is Core.Hello, Core.Supports.Set, MUME.Client.XML; `_help`, `_time`, `_lookexits`, `north` reach
  MUME unchanged; the frontend gets the same **27 frames** as before (Char.Name/StatusVars/Vitals,
  Room.Info, Comm.Group, 4 Log.Line, Log.Rules, Map.Position `serverId 12345`, Room.Contents,
  2 Session.State, 11 Terminal.Output, Weather.Event, Weather.Ground). Exit code 0.
- **Live, read-only** (mume.org:4242, nothing typed, to the name prompt): TLS ("Peer certificate
  common name: mume.org"), 811 bytes to the telnet client with the MUME IX banner and "By what
  name do you wish to be known?", frames Client.GUI, Client.Map, Comm.Channel.List,
  3 Session.State (the last `game: menu`, `login.kind: name`), 17 Terminal.Output. Exit code 0.
- **Frontend driving** (new; the fake MUME, no telnet client): the first WebSocket frontend
  drives, gets Map.Position `serverId 12345`, and its `MMapper.Input.Command {"text":"north"}`
  reaches MUME (through the core's VirtualSocket, a CoreTimer single shot pumped by the event
  loop); a second frontend observes, and when the first disconnects it is offered the freed
  session ("Session slot freed", `role: driving`: the deferred `offerSession`). Exit code 0.

## Keeping in sync with `mume3d` and upstream

Which files are upstream code taken as-is, upstream code we changed, and ours alone: `UPSTREAM-LAYERS.md` (regenerate
with `python3 tools/upstream_layers.py`).

The cuts are deletions where they could be, and new files otherwise. Kept files were cut
locally, never moved, renamed or reformatted.

What the third cut changed in kept files (`git diff --numstat ccbd3c4a 96950b65`, added/removed
lines): `CMakeLists.txt` 16/1, `src/CMakeLists.txt` 65/21, `tests/CMakeLists.txt` 21/9,
`main.cpp` 51/2; upstream's own files: `proxy/proxy.cpp` 6/7, `proxy/proxy.h` 3/4,
`proxy/connectionlistener.cpp` 7/58 and `.h` 17/26 (the TCP half moved to ProxyPortServer),
`proxy/mumesocket.h` 1/33 and `.cpp` 0/2 (two structs moved to MudSocket.h),
`proxy/VirtualSocket.cpp` 3/2, `clock/mumeclock.cpp` 1/1 and `.h` 2/1,
`parser/mumexmlparser.cpp` 3/3, `configuration/configuration.cpp` 2/7,
`global/thread_utils.cpp` 12/0 and `.h` 3/0; the fork's own: `frontend/FrontendServer.cpp`
32/74 and `.h` 19/21, `frontend/ImportantLog.cpp` 1/1 and `.h` 2/2, `tests/TestLogRules.cpp` 6/2.
New files: 1,443 lines (16 files).

To merge new `mume3d` commits:

```sh
git switch exp/core-backend
git merge lachupe/indemma
```

- **modify/delete conflicts** on anything this branch deleted: resolve by deleting again
  (`git rm <path>`). The deleted trees are `src/{display,opengl,mainwindow,preferences,client,
  media,adventure,roompanel,viewers,font,group,logger,timers,syntax,mapdata,mapfrontend,
  mapstorage,pathmachine}/`, everything in `src/map/` but CommandId, ExitDirection, PromptFlags,
  mmapper2room, roomid and sanitizer, everything in `src/mpi/` but mpifilter and
  RemoteSessionId, `src/clock/mumeclockwidget*` and `ClockStrings*`,
  `src/configuration/PasswordConfig*`, the `src/global/` files listed below (emojis, TabUtils,
  TextBuffer, progresscounter and the first cut's), `src/parser/AbstractParser-{Config,Utils}*`,
  `AbstractParser-Commands.h`, `DoorAction*`, `src/proxy/ProxyParserApi*`, the GUI's tests,
  `src/resources/` but `core.qrc`, `log/` and the licences, `external/{map,images,audio,
  qtkeychain}`, the packaging files and `.github/workflows/` but `build-clang-format.yml`.
  A new file a merge brings into one of those places goes too.
- **content conflicts** come from the kept files edited here: the three CMake lists,
  `src/main.cpp`, `configuration/configuration.*`, `parser/abstractparser.*`,
  `parser/AbstractParser-Commands.cpp`, `proxy/proxy.*`, `proxy/MudTelnet.*`,
  `proxy/UserTelnet.cpp`, `proxy/connectionlistener.*`, `proxy/mumesocket.*`,
  `observer/gameobserver.*` and the fork's `frontend/` files. Keep this branch's side and add
  what the incoming change means for what is left; drop anything that brings back a setting, a
  command, the map or the GUI. Third-cut rules on top:
  - a change to `ConnectionListener::listen()` or the TCP server goes into
    `standalone/ProxyPortServer.cpp`; to `AnsiWarningMessage`/`MumeSocketOutputs` into
    `proxy/MudSocket.h`;
  - a new `QTimer` in library code becomes a `CoreTimer`, a `QTimer::singleShot` a
    `CoreTimer::singleShot`, a `deleteLater()` a `core_timers::deleteLater()`, a queued
    connection a deferred single shot; Qt Network stays in `main.cpp`, `standalone/`,
    `proxy/mumesocket.*` and `proxy/TcpSocket.*`. The `WITH_STANDALONE=OFF` build (which has no
    Qt Network include path) catches a slip.
  Then build, run `ctest` and the checks above.

A test merge with `git merge-tree --write-tree` (no branch or worktree touched) on 2026-11-29:
`lachupe/indemma` is still at `32d9445d`, this branch's base, so merging it brings nothing.
Merging upstream `origin/master` (`7cc85eec`) gives **47 conflicts: 33 modify/delete
(re-delete) and 14 content**, the same count and the same files as after the second cut
(`src/CMakeLists.txt`, `tests/CMakeLists.txt`, `configuration.{h,cpp}`, `ConfigEnums.h`,
`gameobserver.cpp`, `abstractparser.{h,cpp}`, `AbstractParser-Commands.cpp`, `MudTelnet.h`,
`connectionlistener.{h,cpp}`, `proxy.{h,cpp}`): the third cut touched only files that already
conflicted. (Before the second cut: 45; the fork's own `mume3d` branch: 2.)

### Upstream carried by hand: 26.12 (2026-12-21)

The libraries have no common history with MMapper any more, so upstream's changes are carried file by file. The core holds
upstream up to `4e53da7b` (v26.12.0 and the commits after it, from `7cc85eec`). Next time start from
`git log 4e53da7b..origin/master` in the fork.

- Carried: `global/{AnsiTextUtils,JsonDoc,parserutils}`, `proxy/{AbstractTelnet,MudTelnet,UserTelnet,TaggedBytes,GmcpUtils,NewEnviron,proxy}`,
  the `<link>` hyperlinks and the untouched typography in `parser/mumexmlparser.cpp`, the season names in `mumemoment`, glm's CMake file.
- Not carried, the core has no such code: the map and its loading, the settings window and `ConfigEnums`, QtKeychain, `_set season`, `thread_utils`.
- Upstream no longer folds MUME's typographic quotes and dashes to ASCII before parsing. The readers still match ASCII, so
  `text::foldTypographyInPlace` folds them for the readers only; the terminal gets MUME's own characters.
- `FrontendSession` answers a NEW-ENVIRON request with nothing defined. It announces no `OSC_HYPERLINKS`: a frontend shows a
  link's words only, so MUME should go on printing the address.

## What the GDExtension step needs from this

- **Threading**: one thread. Make the `MumeCore` on the thread that will call it (Godot's main
  thread, `_process`) and make every call there; no call blocks, nothing calls back. Settings
  (`getConfig()`) and the timer schedule are process/thread globals, so one `MumeCore` per
  process. The constructor pins the "main thread" checks (`SendToUser`) and the settings to the
  calling thread.
- **Polling model**: each frame: read the socket, `feedFromMud()`; `tick(Time.get_ticks_msec())`;
  write `takeToMud()` when connected; if `takeCloseRequest()`, close the socket; hand
  `takePackages()` to `mume_link.gd` (each `name` + `json` is the WebSocket frame
  `name + " " + json`). Call `connected()`/`disconnected()`/`connectionFailed()` from the
  StreamPeerTCP/StreamPeerTLS status. First `sendFromFrontend("Core.Hello", ...)` and
  `("Core.Supports.Set", [...])`, as `mume_link.gd` does today.
- **Ownership**: the GDExtension node owns the `MumeCore` (a `std::unique_ptr` member); all data
  crosses as copies (`std::string` is binary-safe for the telnet bytes; JSON is UTF-8). Destroy
  it before the process exits; it closes nothing outside itself.
- **Building from mume3d's `native/` CMake**:
  ```cmake
  set(WITH_STANDALONE OFF CACHE BOOL "" FORCE)
  set(WITH_TESTS OFF CACHE BOOL "" FORCE)
  add_subdirectory(${MMAPPER_CORE_DIR} mmapper-core EXCLUDE_FROM_ALL)
  target_link_libraries(mume3d_native PRIVATE mumecore)   # include "core/MumeCore.h"
  ```
  It needs Qt 6 (Core) development files (`CMAKE_PREFIX_PATH`) and zlib (MMapper falls back to
  its `external/zlib`). Build MMapper's part **Release or RelWithDebInfo**: its Debug config adds
  `-fsanitize=address,undefined` and `_GLIBCXX_DEBUG` (a different `std::vector`/`std::string`
  ABI, which would not link against an extension built without it). At run time the game ships
  `libQt6Core` (and ICU on Linux), nothing else of Qt.
- **Licence**: mume3d links GPL-2.0-or-later code (accepted in ADR 0169).

## What was removed

### First cut (`7dbfbbd3` .. `36775eb8`)

- **Whole directories:** `display/`, `opengl/`, `mainwindow/`, `preferences/`, `client/`,
  `media/`, `adventure/`, `roompanel/`, `viewers/`, `font/`, `group/` (MUME's `Group.*` GMCP is
  still relayed), `logger/`, `timers/`, `syntax/`, `mapdata/`, `mapfrontend/`, `mapstorage/`,
  `pathmachine/`, and in `mpi/` everything but the MUME.Client filter.
- **map/:** everything but the value types the parsers use (below).
- **global/:** the helpers only the removed code used, and the QColor helpers (no QtGui).
- **Commands:** all of MMapper's `_` commands but the few the second cut removed.
- **Observer signals** only the GUI used; the build's map/image/audio downloads, the Qt
  Widgets/OpenGL/Svg/Multimedia components, icons, fonts, shaders, bundles and CPack.

### Second cut (`6bffe40c` .. `1d00219e`)

1. **MMapper's commands** (`6bffe40c`, 728 lines): the command prefix, `_help`, `_set prefix`,
   `_time`, `_lookexits`, `_connect`, `_disconnect` and the ten door commands are gone, with the
   hints that named them ("Type _help for help", "You can type _connect to reconnect"). Files
   deleted: `parser/AbstractParser-Commands.h`, `parser/AbstractParser-Utils.{h,cpp}`,
   `parser/DoorAction.{h,cpp}`, `proxy/ProxyParserApi.{h,cpp}`; `Proxy::disconnectFromMud()` is
   gone too. Every line the player sends, one starting with `_` too, goes to MUME as it is. What
   stays of the user-side parser is the movement count: a typed `n`/`e`/.../`look` is queued
   (`CommandQueue`), because the parser reads the side of a refused move from it
   (`MMapper.Char.Refused`, `MMapper.Combat.Event` refusals) and matches each room display to
   its move. `frontend/CommandRunner` (Input.Command, Input.Quiet, trades) never called into the
   command parser: it sends lines through the same session as a typed line.
2. **map/**: by the sync rule below, nothing was moved. All six files that are left are used:
   `CommandId` (the move queue), `ExitDirection`, `PromptFlags`, `mmapper2room` (terrain, room
   name/area/description/contents text), `roomid` (`ServerRoomId`) and `sanitizer`.
3. **GameObserver**: every one of its 54 `Signal2` members has a subscriber (FrontendServer,
   its publishers, CommandRunner or ImportantLog), so no signal was deleted. It stays as it is:
   it is upstream's hub, and replacing it with a sink interface would rewrite upstream code the
   sync rule asks to leave alone. (Its weather, fog, moon and season state has no reader but
   `tests/testclock.cpp`; it was left, being upstream's.)
4. **Emojis** (`619bd669`, about 790 lines of code and the 9,049-entry short-code table):
   `global/emojis.{h,cpp}`, `resources/emojis/short-codes.json`, the encode step in
   `MudTelnet::submitOneLine` and the decode step in `UserTelnet`, their two settings and
   `TestGlobal::emojiTest`. Text passes through unchanged in both directions.
5. **global/** (`83897708`, 6 files): `TabUtils`, `TextBuffer` (with `mmqt::normalizeAnsi`, its
   only user), `progresscounter` (with the `parallel_for_each` templates, their only user). The
   rest was checked with the linker's map of which archive members the binary pulls and an
   include walk: every other file is used by kept code or by its tests (`tests.*` holds
   `TEST_ASSERT`, which sanitizer, GmcpUtils and telnetfilter use; `HideQDebug` is used by
   TestGlobal and testclock; `Color` by AnsiTextUtils' colour matching). Unused functions inside
   kept upstream files (much of AnsiTextUtils, for one) were left, by the sync rule.
6. **The rest:**
   - `mpi/`: kept. MUME.Client is still negotiated (`mume.client 1`, `MUME.Client.XML`), and its
     View is what `MMapper.View.Text` and the viewer claim carry. MUME has no separate switch for
     editing: an edit MUME offers is cancelled straight away and the user told, as before. Gone:
     the unused save path (`saveRemoteEdit`) and three declarations without a body.
   - `clock/`: `ClockStrings` (the clock widget's emoji and tooltip texts) and its test are gone.
     `mumeclock` and `mumemoment` stay whole (upstream's; `MMapper.Time.State`, the Log and the
     `The current time is` / `... of the Third Age.` readers use them).
   - `configuration/`: now 116 lines, the in-memory struct below. `PasswordConfig` is gone.
   - **Keychain/DBus**: gone (`WITH_QTKEYCHAIN`, `external/qtkeychain`,
     `cmake/FindQtKeychain.cmake`, `LICENSE.QTKEYCHAIN`, `NO_QTKEYCHAIN`). RememberLogin still
     works, in memory. `ldd mmapper-core`: Qt6 Core, Network, WebSockets; no keychain, no DBus.
   - **Resources** (until FEAT.423 step 5d moved it to mumeproto): `core.qrc` held only `log/rules.json` (`:/log/rules.json`, read by
     ImportantLog); it stays, as the simplest way to ship the defaults inside the binary.
   - **CMake/CI**: the GUI's ten workflows (AppImage, AppX, Flatpak, Snap, WASM, release,
     build-test, deploy-*) are deleted; the clang-format check and dependabot stay. `WITH_ZLIB`
     now says it is for MCCP. `src/frontend/protocol_vocab.json` stays: the ProtocolVocab ctest
     reads it and mume3d's `tests/protocol_smoke.gd` checks its copy against it.
   - **No settings** (the coordinator's added ask, `a53eba45`): no QSettings, no MMapper2.conf, no
     `MMAPPER_PROFILE_PATH`, nothing written on exit; see the next section.

## No settings: what is in memory now

`Configuration` is a plain struct with MMapper's defaults (`mume.org` port 4242, TLS required
when OpenSSL is there, proxy port 4242 on localhost, frontend off on 4243, Latin-1 to the user,
the clock's built-in epoch). `main()` fills it from the command line, and nothing else ever
reads or writes a file:

- **The remembered login** (MMapper.Session.RememberLogin): once MUME accepts the login relayed
  while it was asked for, account and pass phrase go to `config.account` in memory, and the
  next connection of the same run logs in by itself (GMCP Char.Login). `remember: false` clears
  them. A new run remembers nothing.
- **The user's Log rules**: `MMapper.Log.SetRule`/`.DeleteRule` from the driving frontend change
  the in-memory user layer (and a default switched off); no `MMapper-log-rules.json`, no `.bak`.
- **The MUME clock**: what the clock learns (epoch, precision) is kept for the run only; each
  run starts from the built-in epoch and relearns precision, as each connection already did.
- **Parser settings**: the command prefix and the emoji switches are gone with their features.

### What mume3d has to take over

- **Store the user's Log rules itself and send them again** with `MMapper.Log.SetRule` (and
  `.DeleteRule` for switched-off defaults) after every start of the backend; a fresh backend has
  an empty user layer. Rule ids restart at `u1` each run.
- **Store the login itself if it wants one across runs.** `rememberedAccount` is null after
  every start until a login is remembered again; `rememberUnavailable` is never sent, and
  `remember-unavailable` never returned. The login dialog's text "MMapper keeps it in the system
  keychain" (`hud/login_dialog.gd`) is no longer true.
- **The clock** relearns precision every run (and every connection, as before); mume3d sees
  `MMapper.Time.State` start imprecise after a restart.
- **Start options** come only from the command line: `--mume-host`, `--mume-port`,
  `--allow-insecure`, `--proxy-port`, `--listen-any`, `--frontend-port` (needed to get the
  WebSocket at all), `--no-frontend`. Whatever starts the backend must pass them.
- **Reconnecting**: there is no `_connect`. When MUME closes, the session stays open and idle;
  to play again the client closes the session (telnet: disconnect; frontend: release the
  session) and opens a new one, which connects afresh.

## Protocol changes

The mume3d spec, `docs/specs/mmapper_frontend_protocol_spec.md`, has not been changed: mume3d was
read-only for this work.

### First cut

1. **`MMapper.Map.Position`** is what MUME reports, sent at the end of each room display:
   `serverId` (left out when MUME gave none), `name`, `area`, `terrain`, and `exits` keyed
   `n e s w u d` as `{"serverId": n, "hidden": true}` (each when given). Removed: `id`,
   `externalId`, `fingerprint`, `layout` and `ridable`. The last one is replayed to a later
   frontend while MUME is connected.
2. **`MMapper.Weather.Ground`**: `room` is `{"serverId": n}` only, left out without an id.
3. **`MMapper.Room.Contents`**: `externalId` removed; `serverId` from the last position.
4. **`MMapper.Session.State`**: `mapLoaded`, `mapName`, `mapRooms`, `mapGeneration` removed.
5. **`MMapper.Log`**: no wire change; rules' `outdoors` is accepted and ignored.

### Second cut (all from "no settings")

6. **`MMapper.Log.Rules`**: `file` and `fileVersion` are no longer sent.
7. **`MMapper.Log.RuleSaved`**: the errors `unwritable` and `newer-file` no longer occur
   (`invalid-rule` and `read-only` remain).
8. **`MMapper.Session.State`**: `rememberUnavailable` is never sent;
   **`MMapper.Session.Error`** `remember-unavailable` is never sent.

No package was added. Removing the commands and the emojis changes no package: the text a
`_` line or an emoji line produces is now MUME's own answer.

What mume3d reads that the first cut breaks (under `src/runtime/session`): `mume_link.gd`
(`room_key()`, `external_id()`, `room_token()` fall back to `externalId`/`fingerprint`),
`map_match.gd` (`mapName`/`mapRooms`/`mapGeneration`, `fingerprint`), `action_facts.gd`
(`ridable`), `room_contents.gd` (`external_id`, now always -1), `protocol_frames.gd` and
`features/room_dossier.gd` (old fields). The second cut adds `important_log.gd` (keeps `file`,
harmless) and `hud/login_dialog.gd` (`rememberUnavailable`, now never set; keychain wording).

## What does not work, or was not done

- mume3d has not been adapted (the GDExtension and the transport switch in `mume_link.gd` are
  the next step), and the protocol spec in mume3d has not been changed: no package changed in the
  third cut.
- No `takeToUser()`: the in-process frontend has `MMapper.Terminal.Output`; raw terminal bytes
  for a telnet client are the standalone program's proxy port.
- One `MumeCore` per process and thread (global settings, thread-local timers).
- Only Linux x86_64 was built; the library was not built for Windows or macOS.
- With OpenSSL available, a failed TLS handshake ends the attempt ("Unable to connect to MUME")
  and never reaches the WebSocket or plain-text fallback (upstream behaviour,
  `MumeFallbackSocket::advanceSocketType`). So `--allow-insecure` only matters without TLS.
- The frontend WebSocket is off unless `--frontend-port` is given.
- The header ODR check (`CHECK_ODR`, Debug) runs in the program's build only; a
  `WITH_STANDALONE=OFF` build skips it.
- `BUILD.md`, the website `docs/` and the README's upstream sections still describe the GUI.
- The `#ifdef Q_OS_WASM` paths in proxy/ and configuration/ are left as they were.
- Unused functions inside kept upstream files (AnsiTextUtils, Charset, mumeclock's text
  helpers, GameObserver's weather state) were left for the sake of cheap merges.
