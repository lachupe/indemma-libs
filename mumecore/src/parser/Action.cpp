// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2019 The MMapper Authors
// Author: Nils Schimmelmann <nschimme@gmail.com> (Jahara)

#include "Action.h"

IAction::~IAction() = default;

void IAction::match(const StringView input) const
{
    return virt_match(input);
}

void StartsWithAction::virt_match(const StringView input) const
{
    if (input.startsWith(m_match)) {
        m_callback(input);
    }
}

void EndsWithAction::virt_match(const StringView input) const
{
    if (input.endsWith(m_match)) {
        m_callback(input);
    }
}

void PrefixSuffixAction::virt_match(const StringView input) const
{
    if (!input.startsWith(m_prefix)) {
        return;
    }
    for (const std::string &suffix : m_suffixes) {
        if (input.length() > m_prefix.length() + suffix.length() && input.endsWith(suffix)) {
            m_callback(input);
            return;
        }
    }
}
