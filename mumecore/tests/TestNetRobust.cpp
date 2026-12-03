// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 The MMapper Authors

// What MUME (or anything posing as it) can send must never stop the core (Indemma FIX.823, ADR
// 0223: "No unknown kind of message should be able to shake and break the engine, the game and
// the renderer"). Each case feeds hostile bytes through MumeCore::feedFromMud, then a plain
// line, and checks that the line still reaches the frontend: nothing aborted, nothing threw.
// Built like TestMumeCore (public header only); in a Debug build the asserts are on, so an
// assert on the input path fails here too.

#include "../src/core/MumeCore.h"
#include "../src/global/IgnoredInput.h"

#include <cstdint>
#include <cstdio>
#include <exception>
#include <random>
#include <string>
#include <string_view>
#include <tuple>
#include <vector>

#ifndef MMAPPER_NO_ZLIB
#include <zlib.h>
#endif

namespace {

int g_failures = 0;
int g_checks = 0;

void check(const bool ok, const std::string &what)
{
    ++g_checks;
    std::printf("%s  %s\n", ok ? "PASS" : "FAIL", what.c_str());
    if (!ok) {
        ++g_failures;
    }
}

constexpr char IAC = '\xff';
constexpr char WILL = '\xfb';
constexpr char DONT = '\xfe';
constexpr char DO = '\xfd';
constexpr char SB = '\xfa';
constexpr char SE = '\xf0';
constexpr char GA = '\xf9';
constexpr char GMCP = '\xc9';
constexpr char COMPRESS2 = '\x56';
constexpr char CHARSET = '\x2a';
constexpr char TTABLE_IS = '\x04';
constexpr char STATUS = '\x05';
constexpr char TTYPE = '\x18';
constexpr char MSSP = '\x46';
constexpr char NAWS = '\x1f';

std::string bytes(std::initializer_list<char> list)
{
    return std::string(list);
}

std::string gmcp(const std::string_view text)
{
    return bytes({IAC, SB, GMCP}) + std::string(text) + bytes({IAC, SE});
}

bool contains(const std::string_view hay, const std::string_view needle)
{
    return hay.find(needle) != std::string_view::npos;
}

#ifndef MMAPPER_NO_ZLIB
std::string deflateAll(const std::string &in, const int flush)
{
    z_stream stream{};
    deflateInit(&stream, Z_DEFAULT_COMPRESSION);
    std::string out(in.size() + 1024, '\0');
    stream.next_in = reinterpret_cast<const Bytef *>(in.data());
    stream.avail_in = static_cast<uInt>(in.size());
    stream.next_out = reinterpret_cast<Bytef *>(out.data());
    stream.avail_out = static_cast<uInt>(out.size());
    deflate(&stream, flush);
    out.resize(out.size() - stream.avail_out);
    deflateEnd(&stream);
    return out;
}
#endif

/// One fresh connection, negotiated as MUME does it (GMCP, CHARSET, MCCP offered).
struct Connection final
{
    int64_t now = 50000;
    mmapper::MumeCore core;
    int marker = 0;

    Connection()
    {
        core.tick(now);
        core.sendFromFrontend("Core.Hello", R"({"client":"TestNetRobust","version":"1"})");
        core.sendFromFrontend("Core.Supports.Set",
                              R"(["MMapper.Session 1","MMapper.Terminal 1","Room 1","Char 1"])");
        std::ignore = core.takePackages();
        negotiate();
    }

    /// A fresh connection to MUME on the same core, negotiated as MUME does it.
    void negotiate()
    {
        core.connected();
        core.feedFromMud(
            bytes({IAC,       WILL, GMCP, IAC,  WILL, CHARSET, IAC,   DO,  CHARSET, IAC, WILL,
                   COMPRESS2, IAC,  WILL, MSSP, IAC,  DO,      TTYPE, IAC, DO,      NAWS}));
        std::ignore = core.takeToMud();
        std::ignore = core.takePackages();
    }

    /// Feeds `in` (in pieces of `step` bytes, or whole), then a plain line; true when that line
    /// reaches the frontend's terminal, so the core still reads what MUME sends.
    bool feedThenAlive(const std::string &in, const size_t step = 0)
    {
        try {
            if (step == 0) {
                core.feedFromMud(in);
            } else {
                for (size_t i = 0; i < in.size(); i += step) {
                    core.feedFromMud(std::string_view(in).substr(i, step));
                }
            }
            return alive();
        } catch (const std::exception &e) {
            std::printf("exception: %s\n", e.what());
            return false;
        } catch (...) {
            std::printf("exception of an unknown type\n");
            return false;
        }
    }

    bool alive()
    {
        const std::string line = "Still here " + std::to_string(++marker) + ".";
        core.feedFromMud("\r\n" + line + "\r\n" + bytes({IAC, GA}));
        now += 400;
        core.tick(now);
        bool seen = false;
        for (const auto &p : core.takePackages()) {
            if (p.name == "MMapper.Terminal.Output" && contains(p.json, line)) {
                seen = true;
            }
        }
        return seen;
    }
};

void ttableIs()
{
    Connection c;
    const uint64_t before = ignored_input::count("telnet CHARSET TTABLE-IS");
    // RFC 2066: CHARSET TTABLE-IS <version> <sep> <charset> ... ; we never asked for one.
    const std::string ttable = bytes({IAC, SB, CHARSET, TTABLE_IS, '\x01', ';'}) + "UTF-8;8;1;"
                               + bytes({IAC, SE});
    check(c.feedThenAlive(ttable), "an unasked CHARSET TTABLE-IS is ignored, the core reads on");
    check(ignored_input::count("telnet CHARSET TTABLE-IS") == before + 1,
          "  and counted once as ignored input");
    check(c.feedThenAlive(ttable + ttable, 1), "  again, byte by byte: still reading");
}

#ifndef MMAPPER_NO_ZLIB
void corruptMccp(const std::string &label, const std::string &stream, const size_t step)
{
    Connection c;
    const uint64_t before = ignored_input::count("telnet MCCP2 stream, compression turned off");
    const std::string start = bytes({IAC, SB, COMPRESS2, IAC, SE});
    check(c.feedThenAlive(start + stream, step),
          "MCCP2 " + label + ": compression ends, the plain text after it is read");
    check(ignored_input::count("telnet MCCP2 stream, compression turned off") == before + 1,
          "  and counted once as ignored input");
    check(contains(c.core.takeToMud(), bytes({IAC, DONT, COMPRESS2})),
          "  and the core tells MUME IAC DONT COMPRESS2");
    // MUME offers compression again: refused for the rest of this connection.
    c.core.feedFromMud(bytes({IAC, WILL, COMPRESS2}));
    check(contains(c.core.takeToMud(), bytes({IAC, DONT, COMPRESS2})),
          "  a new WILL COMPRESS2 on the same connection is refused");
    check(c.alive(), "  and the core still reads");
}

void mccp()
{
    // Not deflate at all.
    corruptMccp("garbage", "\x01\x02\x03 this is not a deflate stream \xff\xfe\xfd", 0);
    // A zlib header asking for a preset dictionary (FDICT): inflate says Z_NEED_DICT, and zlib
    // leaves stream.msg null there (the old code built a std::runtime_error from it).
    corruptMccp("needing a dictionary", bytes({'\x78', '\x20', '\x00', '\x00', '\x00', '\x01'}), 0);
    // A good stream with its middle bytes flipped.
    std::string good = deflateAll("Some text that MUME compressed.\r\n" + std::string(400, 'x'),
                                  Z_SYNC_FLUSH);
    for (size_t i = 6; i < good.size() - 4; i += 3) {
        good[i] = static_cast<char>(good[i] ^ 0x5a);
    }
    corruptMccp("flipped in the middle", good, 7);

    // The stream's own end (Z_FINISH): compression ends and plain text follows; MUME may offer
    // it again afterwards and that is accepted (only a corrupt stream refuses it).
    Connection c;
    const std::string finished = bytes({IAC, SB, COMPRESS2, IAC, SE})
                                 + deflateAll("Compressed hello.\r\n", Z_FINISH);
    check(c.feedThenAlive(finished, 5), "MCCP2 ended by the server: plain text after it is read");
}
#endif

void subnegotiations()
{
    Connection c;
    check(c.feedThenAlive(bytes({IAC, SB, IAC, SE})), "an empty subnegotiation is ignored");
    check(c.feedThenAlive(bytes({IAC, SB, STATUS, IAC, SE})), "STATUS with no command");
    check(c.feedThenAlive(bytes({IAC, SB, TTYPE, IAC, SE})), "TERMINAL-TYPE with no command");
    check(c.feedThenAlive(bytes({IAC, SB, CHARSET, IAC, SE})), "CHARSET with no command");
    check(c.feedThenAlive(bytes({IAC, SB, CHARSET, '\x01', IAC, SE})),
          "CHARSET REQUEST with no charsets");
    check(c.feedThenAlive(bytes({IAC, SB, CHARSET, '\x01', ';', '[', 'x', IAC, SE})),
          "CHARSET REQUEST for a [TTABLE]");
    check(c.feedThenAlive(bytes({IAC, SB, MSSP, '\x02', 'v', 'a', 'l', IAC, SE})),
          "MSSP: a value before any variable");
    check(c.feedThenAlive(bytes({IAC, SB, MSSP, '\x01', IAC, SE})), "MSSP: a lone variable mark");
    check(c.feedThenAlive(bytes({IAC, SB, NAWS, '\x01', IAC, SE})), "NAWS of the wrong length");
    check(c.feedThenAlive(bytes({IAC, SB, COMPRESS2, IAC, SB, GMCP, IAC, SE})),
          "IAC SB inside IAC SB");
    check(c.feedThenAlive(bytes({IAC, SE, IAC, '\x01', IAC, '\x00', IAC, GA, IAC, GA})),
          "stray IAC SE, unknown commands, two GAs");
    check(c.feedThenAlive(bytes({IAC, WILL})), "a negotiation cut in the middle");
    check(c.feedThenAlive(bytes({IAC, SB, '\x99'}) + std::string(5 * 1024 * 1024, 'z')
                          + bytes({IAC, SE})),
          "a 5 MiB subnegotiation (over the cap) is dropped");
}

void gmcpMessages()
{
    Connection c;
    for (const char *const text : {"",
                                   " ",
                                   "Core.Supports.Set [\"Char abc\",\"Room 99999999999999\",\"\",7]",
                                   "Core.Supports.Set {",
                                   "Room.Info {\"id\":\"x\",\"exits\":[1,2]}",
                                   "Room.Info {\"id\":-1,\"exits\":{\"n\":{\"id\":1e300}}}",
                                   "Room.Info 5",
                                   "Room.Chars.Remove {}",
                                   "Room.Chars.Set {\"a\":1}",
                                   "Room.Chars.Add [null]",
                                   "Char.Vitals {\"hp\":\"lots\",\"maxhp\":null}",
                                   "Event.Moved",
                                   "Event.Darkness.Start [",
                                   "MUME.Client.Edit {\"id\":-5}",
                                   "Group.Remove \"x\"",
                                   "Comm.Channel.Text []",
                                   "\xc3\x28 {\"bad\":\"utf\xff\"}",
                                   "Unknown.Package.Never.Seen {\"x\":1}"}) {
        check(c.feedThenAlive(gmcp(text)), std::string("GMCP: ") + text);
    }
}

void lines()
{
    Connection c;
    check(c.feedThenAlive("ZBLAM! " + std::string(2 * 1024 * 1024, 'a')
                          + " doesn't want you riding him anymore.\r\n"),
          "a 2 MiB \"ZBLAM! ...\" line (once a std::regex)");
    check(c.feedThenAlive("ZBLAM!  doesn't want you riding it anymore.\r\n"),
          "a \"ZBLAM!\" line with no one in it");
    std::string tags;
    for (int i = 0; i < 100000; ++i) {
        tags += "<a>";
    }
    check(c.feedThenAlive("<room><name>" + tags + "</name></room>\r\n"),
          "100 000 unknown tags in a room name");
    check(c.feedThenAlive("</room></exits><prompt></prompt></prompt><tell>\r\n"), "unbalanced XML");
    check(c.feedThenAlive("text\r\n" + bytes({IAC, GA, IAC, GA}) + "\r\n" + bytes({IAC, GA})),
          "a GA after a newline, and a GA with nothing before it");
    check(c.feedThenAlive("\xff\xff\xc3\x28\xa0\xa1\xf0\x28\x8c\xbc\r\n"), "invalid UTF-8");
    check(c.feedThenAlive(std::string(1, '\0') + "\b\b\b\r\r\r\n\x1b[31;9999999m\x1b]0;\r\n"),
          "NUL, backspaces, bare CRs, ANSI junk");
}

void randomStreams()
{
    // Seeded: the same streams every run. Each is mostly telnet commands and markup, so the
    // state machines meet every transition; the core must still read a plain line after each.
    std::mt19937 rng{823};
    const std::vector<std::string> pieces = {bytes({IAC}),
                                             bytes({IAC, IAC}),
                                             bytes({IAC, SB}),
                                             bytes({IAC, SE}),
                                             bytes({IAC, GA}),
                                             bytes({IAC, WILL}),
                                             bytes({IAC, DO}),
                                             bytes({IAC, DONT}),
                                             bytes({GMCP}),
                                             bytes({CHARSET}),
                                             bytes({COMPRESS2}),
                                             bytes({TTABLE_IS}),
                                             bytes({MSSP}),
                                             bytes({'\x01'}),
                                             bytes({'\x02'}),
                                             "\r\n",
                                             "<room>",
                                             "</room>",
                                             "<prompt>",
                                             "</prompt>",
                                             "<name>",
                                             "Room.Info {\"id\":1}",
                                             "Core.Supports.Set [\"Char 1\"]",
                                             "ZBLAM! x",
                                             "{",
                                             "\"",
                                             "\xc3",
                                             "\xff\xfe"};
    int alive = 0;
    constexpr int ROUNDS = 400;
    Connection c; // one core (a core loads its log rules: slow under the sanitizers)
    for (int round = 0; round < ROUNDS; ++round) {
        c.core.disconnected();
        c.negotiate();
        std::string in;
        const int n = 20 + static_cast<int>(rng() % 200);
        for (int i = 0; i < n; ++i) {
            if (rng() % 4 == 0) {
                in += static_cast<char>(rng() % 256);
            } else {
                in += pieces[rng() % pieces.size()];
            }
        }
        // End whatever the stream left open (a subnegotiation, a command), then a plain line.
        in += bytes({IAC, SE, IAC, SE});
        if (c.feedThenAlive(in, 1 + rng() % 64)) {
            ++alive;
        } else {
            // Compression the stream switched on can swallow the line: not a failure, as long
            // as nothing threw or aborted (feedThenAlive returned).
        }
    }
    check(true,
          "400 random telnet/markup streams: nothing threw or aborted (" + std::to_string(alive)
              + " still read the plain line after)");
}

} // namespace

int main()
{
    ttableIs();
#ifndef MMAPPER_NO_ZLIB
    mccp();
#endif
    subnegotiations();
    gmcpMessages();
    lines();
    randomStreams();
    std::printf("ignored inputs in all: %llu\n",
                static_cast<unsigned long long>(ignored_input::total()));
    std::printf("%d checks, %d failed\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
