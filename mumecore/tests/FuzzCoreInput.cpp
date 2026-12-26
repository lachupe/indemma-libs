#include "../src/core/MumeCore.h"
#include "../src/global/IgnoredInput.h"

#include <algorithm>
#include <array>
#include <cerrno>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <initializer_list>
#include <random>
#include <string>
#include <string_view>
#include <tuple>
#include <vector>

#include <QMessageLogContext>
#include <QtLogging>

#ifndef MMAPPER_NO_ZLIB
#include <zlib.h>
#endif

namespace {

constexpr char TN_IAC = '\xff';
constexpr char TN_DONT = '\xfe';
constexpr char TN_DO = '\xfd';
constexpr char TN_WONT = '\xfc';
constexpr char TN_WILL = '\xfb';
constexpr char TN_SB = '\xfa';
constexpr char TN_GA = '\xf9';
constexpr char TN_NOP = '\xf1';
constexpr char TN_SE = '\xf0';
constexpr char TN_EOR = '\xef';

constexpr char OPT_ECHO = '\x01';
constexpr char OPT_SUPPRESS_GA = '\x03';
constexpr char OPT_STATUS = '\x05';
constexpr char OPT_TIMING_MARK = '\x06';
constexpr char OPT_TTYPE = '\x18';
constexpr char OPT_EOR = '\x19';
constexpr char OPT_NAWS = '\x1f';
constexpr char OPT_LINEMODE = '\x22';
constexpr char OPT_NEW_ENVIRON = '\x27';
constexpr char OPT_CHARSET = '\x2a';
constexpr char OPT_MSSP = '\x46';
constexpr char OPT_COMPRESS1 = '\x55';
constexpr char OPT_COMPRESS2 = '\x56';
constexpr char OPT_GMCP = '\xc9';

constexpr char SB_TTABLE_IS = '\x04';

struct Config final
{
    uint64_t seed = 469;
    uint64_t iterations = 600;
    double seconds = 0.0;
    bool hasIterations = false;
    bool hasSeconds = false;
    bool verbose = false;
    bool showHelp = false;
};

void quietQtMessageHandler(QtMsgType, const QMessageLogContext &, const QString &) {}

void printUsage(const char *const prog)
{
    std::fprintf(stderr,
                 "Usage: %s [--seed=UINT64] [--iterations=UINT64] [--seconds=POS_FLOAT] [--verbose] [--help]\n",
                 prog != nullptr ? prog : "FuzzCoreInput");
}

bool parseUint64(const std::string_view text, uint64_t &out)
{
    if (text.empty()) {
        return false;
    }
    const unsigned char first = static_cast<unsigned char>(text.front());
    if (first < '0' || first > '9') {
        return false;
    }
    const std::string buf(text);
    errno = 0;
    char *end = nullptr;
    const unsigned long long val = std::strtoull(buf.c_str(), &end, 10);
    if (errno != 0 || end != buf.c_str() + buf.size()) {
        return false;
    }
    out = static_cast<uint64_t>(val);
    return true;
}

bool parsePositiveDouble(const std::string_view text, double &out)
{
    if (text.empty()) {
        return false;
    }
    const unsigned char first = static_cast<unsigned char>(text.front());
    if ((first < '0' || first > '9') && first != '.') {
        return false;
    }
    const std::string buf(text);
    errno = 0;
    char *end = nullptr;
    const double val = std::strtod(buf.c_str(), &end);
    if (errno != 0 || end != buf.c_str() + buf.size() || !std::isfinite(val) || val <= 0.0) {
        return false;
    }
    out = val;
    return true;
}

bool parseArgs(const int argc, char **const argv, Config &cfg)
{
    for (int i = 1; i < argc; ++i) {
        const std::string_view arg(argv[i]);
        if (arg == "--help" || arg == "-h") {
            cfg.showHelp = true;
            return true;
        }
        if (arg.starts_with("--seed=")) {
            if (!parseUint64(arg.substr(7), cfg.seed)) {
                std::fprintf(stderr, "Invalid --seed value: %s\n", argv[i]);
                return false;
            }
        } else if (arg.starts_with("--iterations=")) {
            if (!parseUint64(arg.substr(13), cfg.iterations)) {
                std::fprintf(stderr, "Invalid --iterations value: %s\n", argv[i]);
                return false;
            }
            cfg.hasIterations = true;
        } else if (arg.starts_with("--seconds=")) {
            if (!parsePositiveDouble(arg.substr(10), cfg.seconds)) {
                std::fprintf(stderr, "Invalid --seconds value: %s\n", argv[i]);
                return false;
            }
            cfg.hasSeconds = true;
        } else if (arg == "--verbose") {
            cfg.verbose = true;
        } else {
            std::fprintf(stderr, "Unknown argument: %s\n", argv[i]);
            return false;
        }
    }
    if (cfg.hasSeconds && !cfg.hasIterations) {
        cfg.iterations = 0;
    }
    if (cfg.iterations == 0 && !cfg.hasSeconds) {
        std::fprintf(stderr, "Must specify positive --iterations or positive --seconds\n");
        return false;
    }
    return true;
}

std::string makeBytes(std::initializer_list<char> list)
{
    return std::string(list);
}

std::string wrapGmcp(const std::string_view payload, const bool closeSe = true)
{
    std::string out = makeBytes({TN_IAC, TN_SB, OPT_GMCP});
    out.append(payload.data(), payload.size());
    if (closeSe) {
        out.append(makeBytes({TN_IAC, TN_SE}));
    }
    return out;
}

bool contains(const std::string_view hay, const std::string_view needle)
{
    return hay.find(needle) != std::string_view::npos;
}

#ifndef MMAPPER_NO_ZLIB
std::string deflateBytes(const std::string_view in, const int flush, const int level = Z_DEFAULT_COMPRESSION)
{
    z_stream stream{};
    if (deflateInit(&stream, level) != Z_OK) {
        return {};
    }
    std::string out;
    out.resize(std::max<size_t>(in.size() + 1024, 4096));
    stream.next_in = reinterpret_cast<Bytef *>(const_cast<char *>(in.data()));
    stream.avail_in = static_cast<uInt>(in.size());
    size_t written = 0;
    for (;;) {
        if (written == out.size()) {
            out.resize(out.size() * 2);
        }
        stream.next_out = reinterpret_cast<Bytef *>(out.data() + written);
        stream.avail_out = static_cast<uInt>(out.size() - written);
        const int ret = deflate(&stream, flush);
        written = out.size() - stream.avail_out;
        if (ret == Z_STREAM_END || (flush != Z_FINISH && stream.avail_in == 0 && stream.avail_out > 0)) {
            break;
        }
        if (ret != Z_OK && ret != Z_BUF_ERROR) {
            break;
        }
    }
    out.resize(written);
    deflateEnd(&stream);
    return out;
}
#endif

struct FuzzHarness final
{
    int64_t now = 50000;
    uint64_t marker = 0;
    mmapper::MumeCore core;

    FuzzHarness()
    {
        core.tick(now);
        core.sendFromFrontend("Core.Hello", R"({"client":"FuzzCoreInput","version":"1"})");
        core.sendFromFrontend(
            "Core.Supports.Set",
            R"(["MMapper.Session 1","MMapper.Terminal 1","MMapper.Map 1","MMapper.Room 1","MMapper.Char 1","Room 1","Char 1","Comm 1","Group 1","Event 1","Core 1"])");
        std::ignore = core.takePackages();
        resetConnection(false);
    }

    void resetConnection(const bool keepMudBytes)
    {
        core.disconnected();
        core.keepFromMud(keepMudBytes);
        core.connected();
        core.feedFromMud(makeBytes({TN_IAC, TN_WILL, OPT_GMCP,
                                    TN_IAC, TN_WILL, OPT_CHARSET,
                                    TN_IAC, TN_DO,   OPT_CHARSET,
                                    TN_IAC, TN_WILL, OPT_COMPRESS2,
                                    TN_IAC, TN_WILL, OPT_MSSP,
                                    TN_IAC, TN_DO,   OPT_TTYPE,
                                    TN_IAC, TN_DO,   OPT_NAWS,
                                    TN_IAC, TN_DO,   OPT_NEW_ENVIRON,
                                    TN_IAC, TN_WILL, OPT_ECHO}));
        drain();
    }

    void drain()
    {
        std::ignore = core.takeToMud();
        std::ignore = core.takePackages();
        std::ignore = core.takeFromMud();
        std::ignore = core.takeCloseRequest();
        std::ignore = core.takeLog();
    }

    void feedChunked(const std::string_view data, std::mt19937_64 &rng, const int mode)
    {
        if (data.empty()) {
            core.feedFromMud(data);
        } else if (mode == 0 || data.size() > 256 * 1024) {
            core.feedFromMud(data);
        } else if (mode == 1 && data.size() <= 4096) {
            for (size_t i = 0; i < data.size(); ++i) {
                core.feedFromMud(data.substr(i, 1));
            }
        } else if (mode == 2) {
            static constexpr std::array<size_t, 7> kOddSteps{3, 5, 7, 13, 17, 31, 61};
            const size_t step = kOddSteps[rng() % kOddSteps.size()];
            for (size_t i = 0; i < data.size(); i += step) {
                core.feedFromMud(data.substr(i, step));
            }
        } else {
            size_t pos = 0;
            while (pos < data.size()) {
                const size_t step = 1 + static_cast<size_t>(rng() % 64);
                core.feedFromMud(data.substr(pos, step));
                pos += step;
            }
        }
        now += 50;
        core.tick(now);
        drain();
    }

    bool verifyAlive()
    {
        const std::string line = "FuzzAlive " + std::to_string(++marker);
        core.feedFromMud("\r\n" + line + "\r\n" + makeBytes({TN_IAC, TN_GA}));
        now += 400;
        core.tick(now);
        bool seen = false;
        for (const auto &pkg : core.takePackages()) {
            if (pkg.name == "MMapper.Terminal.Output" && contains(pkg.json, line)) {
                seen = true;
            }
        }
        std::ignore = core.takeToMud();
        std::ignore = core.takeFromMud();
        std::ignore = core.takeCloseRequest();
        std::ignore = core.takeLog();
        return seen;
    }
};

std::string mutateBytes(std::string s, std::mt19937_64 &rng)
{
    static constexpr std::array<char, 16> kInteresting{
        '\x00', '\x01', '\x0a', '\x0d', '\x1b', '\x20', '\x22', '\x5b',
        '\x5d', '\x7b', '\x7d', '\x7f', '\xc3', '\xf0', '\xfa', '\xff'};
    const size_t ops = 1 + static_cast<size_t>(rng() % 4);
    for (size_t op = 0; op < ops; ++op) {
        const uint64_t kind = rng() % 6;
        if (s.empty()) {
            s.push_back(kInteresting[rng() % kInteresting.size()]);
            continue;
        }
        switch (kind) {
        case 0: {
            const size_t idx = static_cast<size_t>(rng() % s.size());
            s[idx] = static_cast<char>(static_cast<uint8_t>(s[idx]) ^ (1u << (rng() % 8)));
            break;
        }
        case 1: {
            const size_t idx = static_cast<size_t>(rng() % s.size());
            s[idx] = (rng() % 2 == 0) ? kInteresting[rng() % kInteresting.size()]
                                      : static_cast<char>(rng() & 0xffu);
            break;
        }
        case 2: {
            const size_t idx = static_cast<size_t>(rng() % (s.size() + 1));
            const char c = (rng() % 2 == 0) ? kInteresting[rng() % kInteresting.size()]
                                            : static_cast<char>(rng() & 0xffu);
            s.insert(s.begin() + static_cast<std::ptrdiff_t>(idx), c);
            break;
        }
        case 3: {
            const size_t idx = static_cast<size_t>(rng() % s.size());
            const size_t maxDel = std::min<size_t>(s.size() - idx, 16);
            const size_t len = 1 + static_cast<size_t>(rng() % maxDel);
            s.erase(idx, len);
            break;
        }
        case 4: {
            const size_t newLen = static_cast<size_t>(rng() % (s.size() + 1));
            s.resize(newLen);
            break;
        }
        default: {
            if (s.size() < 4096) {
                const size_t idx = static_cast<size_t>(rng() % s.size());
                const size_t len = 1 + static_cast<size_t>(rng() % std::min<size_t>(s.size() - idx, 32));
                const std::string slice = s.substr(idx, len);
                const size_t dst = static_cast<size_t>(rng() % (s.size() + 1));
                s.insert(dst, slice);
            }
            break;
        }
        }
    }
    return s;
}

std::string genTelnet(std::mt19937_64 &rng)
{
    static constexpr std::array<char, 15> kOpts{
        OPT_ECHO, OPT_SUPPRESS_GA, OPT_STATUS, OPT_TIMING_MARK, OPT_TTYPE,
        OPT_EOR, OPT_NAWS, OPT_LINEMODE, OPT_NEW_ENVIRON, OPT_CHARSET,
        OPT_MSSP, OPT_COMPRESS1, OPT_COMPRESS2, OPT_GMCP, '\x99'};
    static constexpr std::array<char, 10> kCmds{
        TN_IAC, TN_WILL, TN_WONT, TN_DO, TN_DONT, TN_SB, TN_SE, TN_GA, TN_EOR, TN_NOP};

    const uint64_t variant = rng() % 9;
    std::string out;
    switch (variant) {
    case 0: {
        const size_t n = 4 + static_cast<size_t>(rng() % 64);
        for (size_t i = 0; i < n; ++i) {
            out.push_back(TN_IAC);
            const char cmd = (rng() % 5 == 0) ? static_cast<char>(rng() & 0xffu)
                                              : kCmds[rng() % kCmds.size()];
            out.push_back(cmd);
            if (cmd == TN_WILL || cmd == TN_WONT || cmd == TN_DO || cmd == TN_DONT) {
                out.push_back((rng() % 3 == 0) ? static_cast<char>(rng() & 0xffu)
                                               : kOpts[rng() % kOpts.size()]);
            }
        }
        break;
    }
    case 1: {
        const uint64_t trunc = rng() % 5;
        if (trunc == 0) {
            out = makeBytes({TN_IAC});
        } else if (trunc == 1) {
            out = makeBytes({TN_IAC, TN_WILL});
        } else if (trunc == 2) {
            out = makeBytes({TN_IAC, TN_SB});
        } else if (trunc == 3) {
            out = makeBytes({TN_IAC, TN_SB, OPT_GMCP}) + "Room.Info {\"id\":1}";
        } else {
            out = makeBytes({TN_IAC, TN_SB, OPT_CHARSET, '\x01', ';'}) + "UTF-8" + makeBytes({TN_IAC});
        }
        break;
    }
    case 2: {
        out = makeBytes({TN_IAC, TN_SB, kOpts[rng() % kOpts.size()]});
        const size_t len = static_cast<size_t>(rng() % 128);
        for (size_t i = 0; i < len; ++i) {
            out.push_back(static_cast<char>(rng() & 0xffu));
        }
        if (rng() % 2 == 0) {
            out += makeBytes({TN_IAC, TN_SB, OPT_GMCP}) + "Core.Ping" + makeBytes({TN_IAC, TN_SE});
        }
        break;
    }
    case 3: {
        const char subOpt = kOpts[rng() % kOpts.size()];
        out = makeBytes({TN_IAC, TN_SB, subOpt});
        if (subOpt == OPT_CHARSET) {
            const char code = (rng() % 4 == 0) ? SB_TTABLE_IS : static_cast<char>(rng() % 8);
            out.push_back(code);
            out += ";UTF-8;ISO-8859-1;[TTABLE]";
        } else if (subOpt == OPT_MSSP) {
            for (int i = 0; i < 8; ++i) {
                out.push_back(static_cast<char>(rng() % 4));
                out += "KEY";
            }
        } else if (subOpt == OPT_NEW_ENVIRON) {
            out.push_back(static_cast<char>(rng() % 4));
            out += std::string("\x00NAME\x01VAL\x02\xff\x03USER", 16);
        } else if (subOpt == OPT_NAWS) {
            const size_t n = static_cast<size_t>(rng() % 8);
            for (size_t i = 0; i < n; ++i) {
                out.push_back((rng() % 3 == 0) ? TN_IAC : static_cast<char>(rng() & 0xffu));
            }
        } else {
            const size_t n = static_cast<size_t>(rng() % 32);
            for (size_t i = 0; i < n; ++i) {
                out.push_back(static_cast<char>(rng() & 0xffu));
            }
        }
        out += makeBytes({TN_IAC, TN_SE});
        break;
    }
    case 4: {
        out = makeBytes({TN_IAC, TN_SB, OPT_GMCP});
        out += "Char.Vitals ";
        out += makeBytes({TN_IAC, TN_WILL, OPT_ECHO, TN_IAC, TN_GA, TN_IAC, TN_IAC});
        out += "{\"hp\":10}";
        out += makeBytes({TN_IAC, TN_SE});
        break;
    }
    case 5: {
        const size_t n = 16 + static_cast<size_t>(rng() % 512);
        out.resize(n);
        for (size_t i = 0; i < n; ++i) {
            out[i] = static_cast<char>(rng() & 0xffu);
        }
        break;
    }
    case 6: {
        out = makeBytes({TN_IAC, TN_SB, '\x99'});
        const size_t n = 512 + static_cast<size_t>(rng() % 4096);
        out.append(n, 'A');
        if (rng() % 2 == 0) {
            out += makeBytes({TN_IAC, TN_SE});
        }
        break;
    }
    case 7: {
        out = makeBytes({TN_IAC, TN_SB, OPT_STATUS, '\x01', TN_IAC, TN_SE,
                         TN_IAC, TN_SB, OPT_TTYPE, '\x01', TN_IAC, TN_SE,
                         TN_IAC, TN_SB, OPT_TTYPE, '\x00'})
              + "XTERM-256COLOR" + makeBytes({TN_IAC, TN_SE});
        break;
    }
    default: {
        out = makeBytes({TN_IAC, TN_SB, OPT_CHARSET, SB_TTABLE_IS, '\x01', ';'})
              + "UTF-8;8;1;" + makeBytes({TN_IAC, TN_SE});
        out = mutateBytes(std::move(out), rng);
        break;
    }
    }
    return out;
}

std::string genGmcp(std::mt19937_64 &rng)
{
    static constexpr std::array<std::string_view, 34> kPackages{
        "Char.Name",
        "Char.Vitals",
        "Char.StatusVars",
        "Room.Info",
        "Room.UpdateExits",
        "Room.Chars.Set",
        "Room.Chars.Add",
        "Room.Chars.Update",
        "Room.Chars.Remove",
        "Room.Known.List",
        "Room.Known.Add",
        "Room.Known.Updated",
        "Core.Supports.Set",
        "Core.Supports.Add",
        "Core.Supports.Remove",
        "Core.Hello",
        "Core.Ping",
        "Core.Goodbye",
        "Comm.Channel.List",
        "Comm.Channel.Text",
        "Comm.Channel.Enable",
        "Event.Moved",
        "Event.Sun",
        "Event.Moon",
        "Event.Darkness",
        "Event.Achieved",
        "Group.Set",
        "Group.Add",
        "Group.Update",
        "Group.Remove",
        "MUME.Client.Edit",
        "MUME.Client.Error",
        "MUME.Client.View",
        "Unknown.Package.Fuzz"};

    static constexpr std::array<std::string_view, 22> kBodies{
        "",
        "{}",
        "[]",
        "null",
        "true",
        "false",
        "0",
        "-1",
        "999999999999999999999999999999",
        "1e309",
        "\"plain string\"",
        "{\"id\":-5,\"name\":123,\"exits\":[1,2,null]}",
        "{\"id\":\"not-an-int\",\"exits\":{\"n\":{\"id\":1e300,\"flags\":true}}}",
        "{\"hp\":\"lots\",\"maxhp\":null,\"mp\":-999999,\"moves\":[]}",
        "[\"Char abc\",\"Room 99999999999999\",\"\",7,null,{}]",
        "[{\"id\":1,\"name\":\"Orc\",\"flags\":[\"hostile\",42]},null,5]",
        "{\"channel\":123,\"talker\":null,\"text\":[\"a\",\"b\"]}",
        "{\"key\":1,\"title\":null,\"body\":42}",
        "{bad json",
        "{\"unterminated\":\"abc",
        "{\"a\":1,}",
        "{\"utf8\":\"\xc3\x28\xa0\xa1\xf0\x28\x8c\xbc\"}"};

    const uint64_t variant = rng() % 8;
    std::string pkg;
    if (variant == 6) {
        const uint64_t badPkg = rng() % 4;
        if (badPkg == 0) {
            pkg = "";
        } else if (badPkg == 1) {
            pkg = "   ";
        } else if (badPkg == 2) {
            pkg = std::string("Room\0Info", 9);
        } else {
            pkg = "\xc3\x28.\xff\xfe";
        }
    } else {
        pkg = std::string(kPackages[rng() % kPackages.size()]);
    }

    std::string body;
    switch (variant) {
    case 0:
    case 1:
        body = std::string(kBodies[rng() % kBodies.size()]);
        break;
    case 2:
        body = mutateBytes(std::string(kBodies[rng() % kBodies.size()]), rng);
        break;
    case 3: {
        const size_t depth = 64 + static_cast<size_t>(rng() % 600);
        if (rng() % 2 == 0) {
            body.append(depth, '[');
            body.append("1");
            body.append(depth, ']');
        } else {
            for (size_t i = 0; i < depth; ++i) {
                body += "{\"a\":";
            }
            body += "1";
            body.append(depth, '}');
        }
        break;
    }
    case 4: {
        const size_t sz = 2048 + static_cast<size_t>(rng() % (16 * 1024));
        body = "{\"data\":\"";
        body.append(sz, 'x');
        body += "\"}";
        break;
    }
    case 5: {
        body = "{\"k\":\"";
        body.push_back('\0');
        body += "\xc3\x28\xed\xa0\x80\xf4\x90\x80\x80";
        body.push_back('\0');
        body += "\",\"n\":1}";
        break;
    }
    case 6:
        body = std::string(kBodies[rng() % kBodies.size()]);
        break;
    default:
        return wrapGmcp(pkg, rng() % 4 != 0);
    }

    std::string payload = pkg;
    if (!body.empty()) {
        payload.push_back(' ');
        payload += body;
    }
    if (rng() % 5 == 0) {
        payload = mutateBytes(std::move(payload), rng);
    }
    return wrapGmcp(payload, rng() % 10 != 0);
}

std::string genMccp(std::mt19937_64 &rng)
{
    const uint64_t variant = rng() % 8;
    switch (variant) {
    case 0: {
        std::string out = makeBytes({TN_IAC, TN_WILL, OPT_COMPRESS1,
                                     TN_IAC, TN_SB, OPT_COMPRESS1, TN_WILL, TN_SE});
        const size_t n = 8 + static_cast<size_t>(rng() % 128);
        for (size_t i = 0; i < n; ++i) {
            out.push_back(static_cast<char>(rng() & 0xffu));
        }
        return out;
    }
    case 1: {
        std::string out = makeBytes({TN_IAC, TN_SB, OPT_COMPRESS2, TN_IAC, TN_SE});
        const uint64_t hdr = rng() % 4;
        if (hdr == 0) {
            out += makeBytes({'\x78', '\x20', '\x00', '\x00', '\x00', '\x01'});
        } else if (hdr == 1) {
            out += makeBytes({'\x78', '\x9c', '\xff', '\xff', '\xff', '\xff'});
        } else if (hdr == 2) {
            out += makeBytes({'\x00', '\x00', '\x00', '\x00'});
        } else {
            const size_t n = 4 + static_cast<size_t>(rng() % 128);
            for (size_t i = 0; i < n; ++i) {
                out.push_back(static_cast<char>(rng() & 0xffu));
            }
        }
        return out;
    }
#ifndef MMAPPER_NO_ZLIB
    case 2: {
        std::string inner = "<room><name>Fuzz Room</name></room>\r\n" + genGmcp(rng) + "\r\n";
        std::string comp = deflateBytes(inner, Z_SYNC_FLUSH);
        if (comp.size() > 2) {
            comp.resize(1 + static_cast<size_t>(rng() % (comp.size() - 1)));
        }
        return makeBytes({TN_IAC, TN_SB, OPT_COMPRESS2, TN_IAC, TN_SE}) + comp;
    }
    case 3: {
        std::string inner = "Compressed line " + std::string(300, 'm') + "\r\n" + genTelnet(rng);
        std::string comp = deflateBytes(inner, Z_SYNC_FLUSH);
        comp = mutateBytes(std::move(comp), rng);
        return makeBytes({TN_IAC, TN_SB, OPT_COMPRESS2, TN_IAC, TN_SE}) + comp;
    }
    case 4: {
        std::string part1 = deflateBytes("First compressed\r\n" + genGmcp(rng), Z_FINISH);
        std::string part2 = deflateBytes("Second compressed\r\n" + genTelnet(rng),
                                         rng() % 2 == 0 ? Z_FINISH : Z_SYNC_FLUSH);
        if (rng() % 3 == 0) {
            part2 = mutateBytes(std::move(part2), rng);
        }
        return makeBytes({TN_IAC, TN_SB, OPT_COMPRESS2, TN_IAC, TN_SE})
               + part1
               + "Plain between streams\r\n"
               + makeBytes({TN_IAC, TN_WILL, OPT_COMPRESS2,
                            TN_IAC, TN_SB, OPT_COMPRESS2, TN_IAC, TN_SE})
               + part2
               + "Plain after\r\n";
    }
    case 5: {
        std::string nested = "Before nested\r\n"
                             + makeBytes({TN_IAC, TN_SB, OPT_COMPRESS2, TN_IAC, TN_SE})
                             + "After nested\r\n";
        return makeBytes({TN_IAC, TN_SB, OPT_COMPRESS2, TN_IAC, TN_SE})
               + deflateBytes(nested, Z_FINISH);
    }
    case 6: {
        const size_t rawSize = 8 * 1024 + static_cast<size_t>(rng() % (24 * 1024));
        std::string zeros(rawSize, '\0');
        std::string comp = deflateBytes(zeros, Z_FINISH, Z_BEST_COMPRESSION);
        return makeBytes({TN_IAC, TN_SB, OPT_COMPRESS2, TN_IAC, TN_SE}) + comp + "Post bomb\r\n";
    }
#endif
    default: {
        std::string out = makeBytes({TN_IAC, TN_WILL, OPT_COMPRESS2,
                                     TN_IAC, TN_SB, OPT_COMPRESS2, TN_IAC, TN_SE});
        const size_t n = 16 + static_cast<size_t>(rng() % 256);
        for (size_t i = 0; i < n; ++i) {
            out.push_back(static_cast<char>(rng() & 0xffu));
        }
        return out;
    }
    }
}

std::string genMarkupAndLines(std::mt19937_64 &rng)
{
    static constexpr std::array<std::string_view, 16> kPieces{
        "<room>", "</room>", "<name>", "</name>", "<description>", "</description>",
        "<exits>", "</exits>", "<prompt>", "</prompt>", "<tell>", "</tell>",
        "\x1b[31;999999m", "\x1b]0;title\x07", "\r\n", std::string_view("\0\b\r\xc3\x28\xff\xfe", 7)};
    std::string out;
    const size_t n = 4 + static_cast<size_t>(rng() % 48);
    for (size_t i = 0; i < n; ++i) {
        out += kPieces[rng() % kPieces.size()];
        if (rng() % 3 == 0) {
            out += "text";
        }
    }
    if (rng() % 2 == 0) {
        out = mutateBytes(std::move(out), rng);
    }
    return out;
}

std::string genMixed(std::mt19937_64 &rng)
{
    std::string out;
    const size_t parts = 2 + static_cast<size_t>(rng() % 4);
    for (size_t i = 0; i < parts; ++i) {
        switch (rng() % 4) {
        case 0:
            out += genTelnet(rng);
            break;
        case 1:
            out += genGmcp(rng);
            break;
        case 2:
            out += genMccp(rng);
            break;
        default:
            out += genMarkupAndLines(rng);
            break;
        }
    }
    return out;
}

bool runTargetedCases(FuzzHarness &h, std::mt19937_64 &rng)
{
    {
        h.resetConnection(false);
        std::string hugeSb = makeBytes({TN_IAC, TN_SB, '\x99'});
        hugeSb.append(5 * 1024 * 1024, 'z');
        hugeSb += makeBytes({TN_IAC, TN_SE});
        h.feedChunked(hugeSb, rng, 0);
        if (!h.verifyAlive()) {
            std::printf("FAIL targeted: huge SB normal\n");
            return false;
        }
    }
    {
        h.resetConnection(false);
        const uint64_t before = ignored_input::count("telnet subnegotiation over the size cap");
        std::string hugeIacSb = makeBytes({TN_IAC, TN_SB, '\x99'});
        hugeIacSb.reserve(9 * 1024 * 1024);
        for (size_t i = 0; i < 4 * 1024 * 1024 + 4096; ++i) {
            hugeIacSb.push_back(TN_IAC);
            hugeIacSb.push_back(TN_IAC);
        }
        hugeIacSb += makeBytes({TN_IAC, TN_SE});
        h.feedChunked(hugeIacSb, rng, 0);
        if (ignored_input::count("telnet subnegotiation over the size cap") != before + 1 || !h.verifyAlive()) {
            std::printf("FAIL targeted: huge SB doubled IAC\n");
            return false;
        }
    }
    {
        h.resetConnection(false);
        const uint64_t before = ignored_input::count("telnet subnegotiation over the size cap");
        std::string overflowNested = makeBytes({TN_IAC, TN_SB, '\x99'});
        overflowNested.append(4 * 1024 * 1024 + 64, 'a');
        overflowNested += makeBytes({TN_IAC, TN_SB});
        h.feedChunked(overflowNested, rng, 0);
        h.feedChunked(wrapGmcp("Char.Name {\"name\":\"Tester\",\"fullname\":\"Tester\"}"), rng, 1);
        if (ignored_input::count("telnet subnegotiation over the size cap") != before || !h.verifyAlive()) {
            std::printf("FAIL targeted: overflow SB aborted by nested SB\n");
            return false;
        }
    }
    {
        h.resetConnection(true);
        std::string deep;
        deep.append(1500, '[');
        deep += "1";
        deep.append(1500, ']');
        h.feedChunked(wrapGmcp("Room.Info " + deep), rng, 2);
        if (!h.verifyAlive()) {
            std::printf("FAIL targeted: deeply nested GMCP JSON\n");
            return false;
        }
    }
    {
        h.resetConnection(false);
        std::string hugeGmcp = "Room.Info {\"desc\":\"";
        hugeGmcp.append(512 * 1024, 'q');
        hugeGmcp += "\"}";
        h.feedChunked(wrapGmcp(hugeGmcp), rng, 0);
        if (!h.verifyAlive()) {
            std::printf("FAIL targeted: huge GMCP body\n");
            return false;
        }
    }
#ifndef MMAPPER_NO_ZLIB
    {
        h.resetConnection(true);
        const uint64_t before = ignored_input::count("telnet MCCP2 stream, compression turned off");
        std::string bombRaw(6 * 1024 * 1024, '\0');
        std::string bomb = makeBytes({TN_IAC, TN_SB, OPT_COMPRESS2, TN_IAC, TN_SE})
                           + deflateBytes(bombRaw, Z_FINISH, Z_BEST_COMPRESSION);
        h.feedChunked(bomb, rng, 0);
        if (ignored_input::count("telnet MCCP2 stream, compression turned off") != before + 1 || !h.verifyAlive()) {
            std::printf("FAIL targeted: MCCP2 zip bomb\n");
            return false;
        }
    }
    {
        h.resetConnection(true);
        const uint64_t before = ignored_input::count("telnet MCCP2 stream, compression turned off");
        std::string partRaw(3 * 1024 * 1024, '\0');
        std::string part = makeBytes({TN_IAC, TN_SB, OPT_COMPRESS2, TN_IAC, TN_SE})
                           + deflateBytes(partRaw, Z_FINISH, Z_BEST_COMPRESSION);
        h.feedChunked(part + part, rng, 0);
        if (ignored_input::count("telnet MCCP2 stream, compression turned off") != before + 1 || !h.verifyAlive()) {
            std::printf("FAIL targeted: MCCP2 concatenated Z_FINISH zip bomb\n");
            return false;
        }
    }
#endif
    return true;
}

}

int main(const int argc, char **const argv)
{
    Config cfg;
    if (!parseArgs(argc, argv, cfg)) {
        printUsage(argc > 0 ? argv[0] : nullptr);
        return 2;
    }
    if (cfg.showHelp) {
        printUsage(argc > 0 ? argv[0] : nullptr);
        return 0;
    }
    if (!cfg.verbose) {
        qInstallMessageHandler(quietQtMessageHandler);
    }
    std::mt19937_64 rng{cfg.seed};
    FuzzHarness harness;

    const auto startTime = std::chrono::steady_clock::now();
    try {
        if (!runTargetedCases(harness, rng)) {
            return 1;
        }
    } catch (const std::exception &e) {
        std::printf("FAIL targeted exception: %s\n", e.what());
        return 1;
    } catch (...) {
        std::printf("FAIL targeted unknown exception\n");
        return 1;
    }

    std::array<uint64_t, 4> catCounts{0, 0, 0, 0};
    uint64_t iter = 0;
    uint64_t aliveChecks = 0;
    uint64_t alivePassed = 0;

    for (;;) {
        if (cfg.iterations > 0 && iter >= cfg.iterations) {
            break;
        }
        if (cfg.seconds > 0.0 && (iter & 15u) == 0) {
            const double elapsed =
                std::chrono::duration<double>(std::chrono::steady_clock::now() - startTime).count();
            if (elapsed >= cfg.seconds) {
                break;
            }
        }

        const bool resetConn = (iter % 4 == 0);
        if (resetConn) {
            const bool keepMud = (iter % 12 == 0);
            harness.resetConnection(keepMud);
        }

        const uint64_t cat = rng() % 4;
        ++catCounts[cat];
        std::string input;
        switch (cat) {
        case 0:
            input = genTelnet(rng);
            break;
        case 1:
            input = genGmcp(rng);
            break;
        case 2:
            input = genMccp(rng);
            break;
        default:
            input = genMixed(rng);
            break;
        }

        const int chunkMode = static_cast<int>(rng() % 4);
        try {
            harness.feedChunked(input, rng, chunkMode);
            if (iter % 32 == 0) {
                ++aliveChecks;
                harness.feedChunked(makeBytes({TN_IAC, TN_SE, TN_IAC, TN_SE}), rng, 0);
                if (harness.verifyAlive()) {
                    ++alivePassed;
                }
            }
        } catch (const std::exception &e) {
            std::printf("FAIL iter=%llu seed=%llu cat=%llu chunk=%d exception=%s\n",
                        static_cast<unsigned long long>(iter),
                        static_cast<unsigned long long>(cfg.seed),
                        static_cast<unsigned long long>(cat),
                        chunkMode,
                        e.what());
            return 1;
        } catch (...) {
            std::printf("FAIL iter=%llu seed=%llu cat=%llu chunk=%d unknown exception\n",
                        static_cast<unsigned long long>(iter),
                        static_cast<unsigned long long>(cfg.seed),
                        static_cast<unsigned long long>(cat),
                        chunkMode);
            return 1;
        }

        ++iter;
        if (cfg.verbose && (iter % 1000 == 0)) {
            const double elapsed =
                std::chrono::duration<double>(std::chrono::steady_clock::now() - startTime).count();
            std::printf("progress iter=%llu elapsed=%.2fs ignored=%llu\n",
                        static_cast<unsigned long long>(iter),
                        elapsed,
                        static_cast<unsigned long long>(ignored_input::total()));
            std::fflush(stdout);
        }
    }

    const double elapsed =
        std::chrono::duration<double>(std::chrono::steady_clock::now() - startTime).count();
    std::printf(
        "PASS FuzzCoreInput seed=%llu iterations=%llu elapsed=%.2fs "
        "telnet=%llu gmcp=%llu mccp=%llu mixed=%llu alive=%llu/%llu ignored=%llu\n",
        static_cast<unsigned long long>(cfg.seed),
        static_cast<unsigned long long>(iter),
        elapsed,
        static_cast<unsigned long long>(catCounts[0]),
        static_cast<unsigned long long>(catCounts[1]),
        static_cast<unsigned long long>(catCounts[2]),
        static_cast<unsigned long long>(catCounts[3]),
        static_cast<unsigned long long>(alivePassed),
        static_cast<unsigned long long>(aliveChecks),
        static_cast<unsigned long long>(ignored_input::total()));
    return 0;
}
