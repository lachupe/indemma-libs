#pragma once
// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 The MMapper Authors

// MMapper's core as a library with no I/O of its own: bytes in, packages out.
//
// The program that embeds it (Indemma's GDExtension) opens the connection to MUME itself (TCP,
// TLS), feeds what it reads to feedFromMud() and writes what takeToMud() returns. The core
// speaks telnet, GMCP and MCCP on that stream, parses MUME's XML and GMCP, and returns the same
// packages a frontend gets on the standalone program's WebSocket: MMapper.* and the relayed GMCP,
// each a name and a JSON object (spec: Indemma docs/specs/mmapper_frontend_protocol_spec.md).
//
// The caller is the one frontend that drives the session, and it speaks the protocol as a
// WebSocket frontend would: nothing arrives until it subscribes (Core.Supports.Set), and
// subscribing replays the state so far. Its input goes through sendFromFrontend()
// (MMapper.Input.Command, .Input.Quiet, .Input.Ping, .Log.SetRule, .Session.RememberLogin, ...).
// MMapper.Input.Ping times GMCP Core.Ping on the clock tick() is given (MMapper.Link.Ping).
//
// There is no event loop and no thread: everything happens inside these calls. Timers (the
// Log's window, the fight window, the game clock, trade steps) run off tick(): call it often
// (every frame is fine) with a monotonic clock in milliseconds. Use one MumeCore per process,
// from one thread (the one that made it): the core's settings and timers are that thread's.
//
// This header uses the standard library only; the library links Qt6::Core and zlib.

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace mmapper {

class MumeCore final
{
public:
    /// One package for the frontend: a GMCP-style name ("MMapper.Map.Position", "Char.Vitals")
    /// and its JSON text (an object as a rule; empty when the package has none).
    struct Package final
    {
        std::string name;
        std::string json;
        /// What it was made from, while MUME's bytes are kept (keepFromMud): "line", "telnet"
        /// (GMCP among it), "timer", "frontend", "link"; empty otherwise. The places count in
        /// the bytes of takeFromMud(), `to` one past the last; -1 is unknown. `since` is where
        /// the lines after the last real prompt begin.
        std::string cause;
        int64_t from = -1;
        int64_t to = -1;
        int64_t since = -1;
    };

private:
    struct Impl;
    std::unique_ptr<Impl> m_impl;

public:
    MumeCore();
    ~MumeCore();
    MumeCore(const MumeCore &) = delete;
    MumeCore &operator=(const MumeCore &) = delete;

public:
    // The caller's connection to MUME.

    /// The caller's stream to MUME is open: the core starts telnet negotiation when MUME offers it.
    /// After disconnected(), a new connected() starts a fresh connection in the same session.
    void connected();
    /// The caller's stream to MUME closed (MUME closed it, or the caller did).
    void disconnected();
    /// The caller could not connect; `reason` is shown to the player as MMapper's error.
    void connectionFailed(std::string_view reason);
    /// Raw bytes read from MUME: telnet with IAC sequences, MCCP-compressed or not.
    void feedFromMud(std::string_view bytes);
    /// Bytes to write to MUME, in order (telnet negotiation, GMCP, the player's lines); empties
    /// the queue. What is queued when the stream closes is dropped.
    [[nodiscard]] std::string takeToMud();
    /// Keep MUME's bytes for takeFromMud(), or stop and drop what is kept. Off at first.
    void keepFromMud(bool keep);
    /// What MUME sent since the last call while kept: exact and in order, MCCP undone, telnet,
    /// GMCP and XML as they came. What the core could not decompress is not in it.
    [[nodiscard]] std::string takeFromMud();
    /// The place of the first byte the next takeFromMud() returns, counted since the connection
    /// began or keeping did.
    [[nodiscard]] int64_t fromMudAt() const;
    /// True once if the core asked to close the stream to MUME since the last call.
    [[nodiscard]] bool takeCloseRequest();

public:
    // The caller as the driving frontend.

    /// One package from the frontend, exactly as a WebSocket frontend sends it: `name` such as
    /// "Core.Supports.Set" or "MMapper.Input.Command", `json` its payload (may be empty).
    void sendFromFrontend(std::string_view name, std::string_view json);
    /// A typed line, as MMapper.Input.Command {"text": line}.
    void typeLine(std::string_view line);
    /// The packages for the frontend since the last call, in order.
    [[nodiscard]] std::vector<Package> takePackages();

public:
    // Time.

    /// The caller's clock (monotonic milliseconds). Fires the timers that are due.
    void tick(int64_t nowMs);
    /// When the next timer is due on the clock tick() is given, if one runs.
    [[nodiscard]] std::optional<int64_t> nextTimerDueMs() const;

public:
    /// The host's map for the position sync (FEAT.414; FrontendSync.h has the file's format).
    /// With it, MMapper.Map.Position carries `sync`: where the player is when MUME gives no id.
    /// False with `error` set when the file cannot be read; the map loaded before stays.
    bool loadSyncMap(std::string_view path, std::string *error = nullptr);

    /// The core's log lines ("[Proxy] Connection to server established ...") since the last
    /// call. They also go to Qt's message handler (standard error by default).
    [[nodiscard]] std::vector<std::string> takeLog();
};

} // namespace mmapper
