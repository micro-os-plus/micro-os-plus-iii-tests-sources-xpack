/*
 * This file is part of the µOS++ project (https://micro-os-plus.github.io/).
 * Copyright (c) 2026 Liviu Ionescu. All rights reserved.
 *
 * Permission to use, copy, modify, and/or distribute this software for any
 * purpose is hereby granted, under the terms of the MIT license.
 *
 * If a copy of the license was not distributed with this file, it can be
 * obtained from https://opensource.org/licenses/mit.
 */

/*
 * Functional tests of the options and of the limits of the layer; on a
 * host, the headers are those of the host, so there is nothing to test.
 */

// ----------------------------------------------------------------------------

#include "test-unit-posix-layer.h"

namespace mt = micro_os_plus::micro_test_plus;

// ----------------------------------------------------------------------------

#if defined(__GNUC__) // Both GCC and Clang, since Clang defines it too.
#pragma GCC diagnostic ignored "-Waggregate-return"
#if !defined(__clang__) // GCC only.
// The casts are needed where the types have other sizes (32-bit targets).
#pragma GCC diagnostic ignored "-Wuseless-cast"
#endif // !defined(__clang__)
#endif // defined(__GNUC__)

#if defined(__clang__) // Clang only.
#pragma clang diagnostic ignored "-Wc++98-compat"
#pragma clang diagnostic ignored "-Wc++98-compat-bind-to-temporary-copy"
#pragma clang diagnostic ignored "-Wexit-time-destructors"
#pragma clang diagnostic ignored "-Wglobal-constructors"
#pragma clang diagnostic ignored "-Wunsafe-buffer-usage"
#if (__clang_major__ >= 20)
#pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
#endif // (__clang_major__ >= 20)
#endif // defined(__clang__)

// ----------------------------------------------------------------------------

using namespace os;

// ----------------------------------------------------------------------------

#if defined(OS_IS_CROSS_BUILD)

namespace
{
  void
  check_limits (mt::suite& ts)
  {
    // Portable applications decide at compile time what to use, from the
    // macros of <unistd.h> and <limits.h>. They are checked with the
    // preprocessor, and the result is reported by the test.
    ts.test ("Options", [] (auto& t)
      {
#if defined(_POSIX_THREADS) && defined(_POSIX_SEMAPHORES) \
    && defined(_POSIX_TIMERS) && defined(_POSIX_TIMEOUTS) \
    && defined(_POSIX_THREAD_PRIO_PROTECT) && !defined(_POSIX_MEMLOCK)
        const bool has_options = true;
#else
        const bool has_options = false;
#endif
        // The options which are implemented are defined, and memory locking is
        // not.
        t.expect (has_options) << "options of the layer";

      // The limits of the C library are still there.
#if defined(PATH_MAX) && defined(NAME_MAX)
        const bool has_limits = true;
#else
        const bool has_limits = false;
#endif
        t.expect (has_limits) << "limits of the C library";
      });

    // The values of the limits must match the implementation, since
    // applications size their tables with them.
    ts.test ("Values", [] (auto& t)
      {
        t.expect (mt::eq (PTHREAD_KEYS_MAX, OS_INTEGER_POSIX_LAYER_KEYS_MAX))
            << "keys max";
        t.expect (mt::eq (PTHREAD_DESTRUCTOR_ITERATIONS, 4))
            << "destructor iterations";
        t.expect (mt::eq (SEM_VALUE_MAX, 32767)) << "semaphore value max";
        t.expect (mt::eq (DELAYTIMER_MAX, INT_MAX)) << "timer overrun max";
      });

    // PTHREAD_STACK_MIN is a promise that a stack of this size is accepted. It
    // is given to pthread_attr_setstack().
    ts.test ("Smallest stack", [] (auto& t)
      {
        static std::uint64_t
            smallest[(PTHREAD_STACK_MIN + sizeof (std::uint64_t) - 1)
                     / sizeof (std::uint64_t)];
        pthread_attr_t attr;
        pthread_attr_init (&attr);
        t.expect (mt::eq (
            pthread_attr_setstack (&attr, smallest, sizeof (smallest)), 0))
            << "smallest stack";
        pthread_attr_destroy (&attr);
      });
  }

  mt::static_suite ts_limits{ "Limits", tr, check_limits };
} // namespace

#endif // defined(OS_IS_CROSS_BUILD)

// ----------------------------------------------------------------------------
