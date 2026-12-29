#pragma once
// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 The MMapper Authors

#include "../src/core/MumeCore.h"

#include <cstdint>
#include <cstdio>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

inline int g_failures = 0;
inline int g_checks = 0;

inline void check(const bool ok, const std::string &what)
{
    ++g_checks;
    std::printf("%s  %s\n", ok ? "PASS" : "FAIL", what.c_str());
    if (!ok) {
        ++g_failures;
    }
}

inline std::string gmcp(const std::string &text)
{
    return "\xff\xfa\xc9" + text + "\xff\xf0";
}

inline const std::string PROMPT = "<prompt>* HP:Fine&gt;</prompt>\xff\xf9";
inline const std::string PAGER
    = "*** Return: continue, b: back one page, r: redisplay, q: quit (96%) *** "
      "\xff\xf9";

inline int64_t g_now = 50000;

class Game final
{
private:
    mmapper::MumeCore m_core;
    std::vector<mmapper::MumeCore::Package> m_packages;

public:
    Game()
    {
        m_core.tick(g_now);
        m_core.sendFromFrontend("Core.Hello", R"({"client":"CoreGame","version":"1"})");
        subscribe();
        m_core.connected();
        std::ignore = m_core.takeToMud();
        feed("\xff\xfb\xc9");
        enter();
    }

    void subscribe()
    {
        m_core.sendFromFrontend(
            "Core.Supports.Set",
            R"(["MMapper.Session 1","MMapper.Terminal 1","MMapper.Map 1","MMapper.Log 1",)"
            R"("MMapper.Weather 1","MMapper.Comm 1","MMapper.Room 1","MMapper.Char 1",)"
            R"("MMapper.Time 1","MMapper.Combat 1","MMapper.Xml 1","MMapper.Shop 1",)"
            R"("MMapper.Inn 1","MMapper.Guild 1","MMapper.Trade 1","MMapper.Input 1",)"
            R"("MMapper.Question 1","Room 1","Char 1"])");
    }

    void attach()
    {
        std::ignore = m_core.takePackages();
        clear();
        subscribe();
        for (auto &package : m_core.takePackages()) {
            m_packages.push_back(std::move(package));
        }
    }

    void enter()
    {
        feed(gmcp(R"(Char.Name {"name":"Tester","fullname":"Tester the Hobbit"})")
             + gmcp(R"(Room.Info {"id":12345,"name":"A Shop","area":"Bree",)"
                    R"("environment":"building","exits":{"n":{"id":12346,"name":"gate",)"
                    R"("flags":["door","closed"]}}})")
             + gmcp(R"(Room.Chars.Set [{"id":1,"name":"innkeeper","type":"npc"},)"
                    R"({"id":2,"name":"armourer","type":"npc"},)"
                    R"({"id":3,"name":"Dori the armourer","type":"npc"},)"
                    R"({"id":4,"name":"Erienal","type":"npc"},)"
                    R"({"id":5,"name":"ranger","type":"npc"},)"
                    R"({"id":6,"name":"Bob","type":"ally"}])")
             + PROMPT);
        m_packages.clear();
    }

    void feed(const std::string &bytes)
    {
        m_core.feedFromMud(bytes);
        g_now += 1100;
        m_core.tick(g_now);
        std::ignore = m_core.takeToMud();
        for (auto &package : m_core.takePackages()) {
            m_packages.push_back(std::move(package));
        }
    }
    void type(const std::string &line)
    {
        m_core.typeLine(line);
        std::ignore = m_core.takeToMud();
    }
    void connect()
    {
        m_core.connected();
        takePackages();
    }
    void lose()
    {
        m_core.disconnected();
        takePackages();
    }
    [[nodiscard]] std::string wait(const int64_t ms)
    {
        std::string sent;
        for (int64_t passed = 0; passed < ms; passed += 250) {
            g_now += 250;
            m_core.tick(g_now);
            sent += m_core.takeToMud();
        }
        takePackages();
        return sent;
    }
    [[nodiscard]] std::string request(const std::string &name, const std::string &json)
    {
        m_core.sendFromFrontend(name, json);
        return m_core.takeToMud();
    }
    void clear() { m_packages.clear(); }
    void takePackages()
    {
        for (auto &package : m_core.takePackages()) {
            m_packages.push_back(std::move(package));
        }
    }

    [[nodiscard]] int count(const std::string_view name, const std::string_view needle = {}) const
    {
        int found = 0;
        for (const auto &package : m_packages) {
            if (package.name == name && package.json.find(needle) != std::string::npos) {
                ++found;
            }
        }
        return found;
    }
    [[nodiscard]] std::vector<std::string> all(const std::string_view name) const
    {
        std::vector<std::string> found;
        for (const auto &package : m_packages) {
            if (package.name == name) {
                found.push_back(package.json);
            }
        }
        return found;
    }
    [[nodiscard]] int find(const std::string_view name, const std::string_view needle) const
    {
        for (size_t at = 0; at < m_packages.size(); ++at) {
            if (m_packages[at].name == name
                && m_packages[at].json.find(needle) != std::string::npos) {
                return static_cast<int>(at);
            }
        }
        return -1;
    }
    [[nodiscard]] bool has(const std::string_view name, const std::string_view needle = {}) const
    {
        return count(name, needle) > 0;
    }
};
