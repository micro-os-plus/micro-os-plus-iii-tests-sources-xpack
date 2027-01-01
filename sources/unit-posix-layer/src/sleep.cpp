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
 * Functional tests of the functions which suspend the thread for a time.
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

namespace
{
  // The time passed, in milliseconds, since a monotonic time.
  long
  elapsed_ms (const timespec& start)
  {
    timespec now;
    clock_gettime (CLOCK_MONOTONIC, &now);
    return diff_ms (now, start);
  }

  // --------------------------------------------------------------------------

  void
  check_sleep (mt::suite& ts)
  {
    // nanosleep() must delay the thread for at least the requested time. The
    // time is measured with the monotonic clock.
    ts.test ("nanosleep()", [] (auto& t)
      {
        timespec start;
        timespec rq = { 0, 20000000 };
        clock_gettime (CLOCK_MONOTONIC, &start);
        int res = nanosleep (&rq, nullptr);
        long d = elapsed_ms (start);
        t.expect (mt::eq (res, 0)) << "nanosleep";
        // Never shorter, nor much longer.
        t.expect (mt::ge (d, 20)) << "nanosleep duration";
        t.expect (mt::le (d, 20 + max_late_ms)) << "nanosleep duration";

        timespec zero = { 0, 0 };
        // A zero time is valid.
        t.expect (mt::eq (nanosleep (&zero, nullptr), 0)) << "nanosleep zero";
      });

    // A time with invalid fields must be refused.
    ts.test ("nanosleep(), errors", [] (auto& t)
      {
        timespec bad = { 0, 1000000000 };
        fails_with (t, nanosleep (&bad, nullptr) == -1, EINVAL,
                    "nanosleep invalid");
        bad = { -1, 0 };
        fails_with (t, nanosleep (&bad, nullptr) == -1, EINVAL,
                    "nanosleep negative");
      });

    // clock_nanosleep() is a separate function, with a choice of the clock,
    // and a relative or an absolute time.
    ts.test ("clock_nanosleep(), relative", [] (auto& t)
      {
        timespec start;
        timespec rq = { 0, 20000000 };
        clock_gettime (CLOCK_MONOTONIC, &start);
        int res = clock_nanosleep (CLOCK_MONOTONIC, 0, &rq, nullptr);
        long d = elapsed_ms (start);
        t.expect (mt::eq (res, 0)) << "clock_nanosleep relative";
        t.expect (mt::ge (d, 20)) << "relative duration";
        t.expect (mt::le (d, 20 + max_late_ms)) << "relative duration";
      });

    // As above, sleeping until a time of the monotonic clock.
    ts.test ("clock_nanosleep(), absolute", [] (auto& t)
      {
        timespec start;
        clock_gettime (CLOCK_MONOTONIC, &start);
        timespec abstime = start;
        add_ms (abstime, 20);
        int res = clock_nanosleep (CLOCK_MONOTONIC, TIMER_ABSTIME, &abstime,
                                   nullptr);
        long d = elapsed_ms (start);
        t.expect (mt::eq (res, 0)) << "clock_nanosleep absolute";
        // One millisecond less, since the start was read before the deadline
        // was computed.
        t.expect (mt::ge (d, 19)) << "absolute duration";
        t.expect (mt::le (d, 20 + max_late_ms)) << "absolute duration";
      });

    // POSIX: if the absolute time already passed, clock_nanosleep() returns
    // immediately. If each call lasted until the next tick (1 ms), the 100
    // calls would last at least 99 ms. The limit allows for the duration of
    // the calls, on a slow core.
    ts.test_each ("clock_nanosleep(), passed time, clock",
                  { __posix_to_clockid (CLOCK_MONOTONIC),
                    __posix_to_clockid (CLOCK_REALTIME) },
                  [] (auto& t, clockid_t clock_id)
      {
        timespec abstime;
        clock_gettime (clock_id, &abstime);
        timespec start;
        clock_gettime (CLOCK_MONOTONIC, &start);
        int completed = 0;
        for (int i = 0; i < 100; ++i)
          {
            completed += (clock_nanosleep (clock_id, TIMER_ABSTIME, &abstime,
                                           nullptr)
                          == 0);
          }
        long d = elapsed_ms (start);
        t.expect (mt::eq (completed, 100)) << "the results";
        t.expect (mt::le (d, has_strict_timing ? 20 : 50)) << "the duration";
      });

    // clock_nanosleep() returns the error instead of setting errno; an unknown
    // clock and unknown flags are checked.
    ts.test ("clock_nanosleep(), errors", [] (auto& t)
      {
        timespec rq = { 0, 20000000 };
        t.expect (
            mt::eq (clock_nanosleep (__posix_to_clockid (99), 0, &rq, nullptr),
                    EINVAL))
            << "clock_nanosleep clock";
        t.expect (mt::eq (clock_nanosleep (CLOCK_MONOTONIC, 99, &rq, nullptr),
                          EINVAL))
            << "clock_nanosleep flags";
      });
  }

  mt::static_suite ts_sleep{ "Sleep", tr, check_sleep };
} // namespace

// ----------------------------------------------------------------------------
