#pragma once
// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2019 The MMapper Authors

// MMapper's attribute macros (src/global/macros.h), which every mumetext header uses. MMapper
// defines the same ones; the guards let a file include both.

#ifndef ALLOW_DISCARD
#define ALLOW_DISCARD
#endif
#ifndef CAN_THROW
#define CAN_THROW noexcept(false)
#endif
#ifndef DEPRECATED
#define DEPRECATED [[deprecated]]
#endif
#ifndef DEPRECATED_MSG
#define DEPRECATED_MSG(_msg) [[deprecated(_msg)]]
#endif
#ifndef FALLTHROUGH
#define FALLTHROUGH [[fallthrough]]
#endif
#ifndef IMPLICIT
#if __cplusplus >= 202000L
#define IMPLICIT explicit(false)
#else
#define IMPLICIT
#endif
#endif
#ifndef MAYBE_UNUSED
#define MAYBE_UNUSED [[maybe_unused]]
#endif
#ifndef NODISCARD
#define NODISCARD [[nodiscard]]
#endif
#ifndef NORETURN
#define NORETURN [[noreturn]]
#endif
#ifndef NODISCARD_QOBJECT
#if defined(__clang__) && !defined(Q_MOC_RUN)
// NODISCARD for the compiler, left out for moc, which cannot read the attribute.
#define NODISCARD_QOBJECT NODISCARD
#else
#define NODISCARD_QOBJECT
#endif
#endif
