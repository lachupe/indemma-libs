#pragma once
// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2019 The MMapper Authors
// Author: Nils Schimmelmann <nschimme@gmail.com> (Jahara)

#include "../global/RuleOf5.h"
#include "../global/StringView.h"

#include <functional>
#include <memory>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

using ActionCallback = std::function<void(StringView)>;

struct NODISCARD IAction
{
public:
    virtual ~IAction();
    IAction() = default;
    DEFAULT_CTORS_AND_ASSIGN_OPS(IAction);

private:
    virtual void virt_match(StringView input) const = 0;

public:
    void match(StringView input) const;
};

class NODISCARD StartsWithAction : public IAction
{
private:
    const std::string m_match;
    const ActionCallback m_callback;

public:
    explicit StartsWithAction(std::string moved_str, ActionCallback moved_callback)
        : m_match{std::move(moved_str)}
        , m_callback{std::move(moved_callback)}
    {}

private:
    void virt_match(StringView input) const override;
};

class NODISCARD EndsWithAction : public IAction
{
private:
    const std::string m_match;
    const ActionCallback m_callback;

public:
    explicit EndsWithAction(std::string moved_str, ActionCallback moved_callback)
        : m_match{std::move(moved_str)}
        , m_callback{std::move(moved_callback)}
    {}

private:
    void virt_match(StringView input) const override;
};

/// A line that starts with `prefix`, ends with one of `suffixes`, and has at least one character
/// between them. A plain test where a std::regex used to run on MUME's lines: libstdc++'s regex
/// recurses once per character, so one very long line could overflow the stack (Indemma FIX.823).
class NODISCARD PrefixSuffixAction : public IAction
{
private:
    const std::string m_prefix;
    const std::vector<std::string> m_suffixes;
    const ActionCallback m_callback;

public:
    explicit PrefixSuffixAction(std::string moved_prefix,
                                std::vector<std::string> moved_suffixes,
                                ActionCallback moved_callback)
        : m_prefix{std::move(moved_prefix)}
        , m_suffixes{std::move(moved_suffixes)}
        , m_callback{std::move(moved_callback)}
    {}

private:
    void virt_match(StringView input) const override;
};

using ActionHint = char;
struct NODISCARD ActionHolder final
{
private:
    std::unique_ptr<IAction> m_ptr;

public:
    ActionHolder() noexcept = default;
    ~ActionHolder() = default;
    DEFAULT_MOVES_DELETE_COPIES(ActionHolder);
    explicit ActionHolder(std::unique_ptr<IAction> ptr) CAN_THROW : m_ptr{std::move(ptr)}
    {
        std::ignore = deref(m_ptr); // called for side effect
    }

public:
    void match(const StringView line) const { deref(m_ptr).match(line); }
};
using ActionRecordMap = std::unordered_multimap<ActionHint, ActionHolder>;
