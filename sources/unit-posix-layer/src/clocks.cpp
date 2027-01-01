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
 * Functional tests of the clocks.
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
  void
  check_clocks (mt::suite& ts)
  {
    // Applications use the resolution to plan their delays, so clock_getres()
    // must return a value.
    ts.test ("Resolution", [] (auto& t)
      {
        timespec res;
        t.expect (mt::eq (clock_getres (CLOCK_MONOTONIC, &res), 0))
            << "getres";
        t.expect (res.tv_sec > 0 || res.tv_nsec > 0)
            << "resolution is positive";
      });

    // The monotonic clock is the base of all intervals: it must advance with
    // the time, and must not be settable. It is read around a sleep of 20
    // ticks.
    ts.test ("Monotonic clock", [] (auto& t)
      {
        timespec t1;
        timespec t2;

        // Checked later, since writing the report takes time.
        int res = clock_gettime (CLOCK_MONOTONIC, &t1);
        rtos::sysclock.sleep_for (20);
        clock_gettime (CLOCK_MONOTONIC, &t2);
        long d = diff_ms (t2, t1);
        t.expect (mt::eq (res, 0)) << "gettime monotonic";
        t.expect (mt::ge (d, 19)) << "monotonic advances";
        t.expect (mt::le (d, 20 + max_late_ms)) << "monotonic advances";
        fails_with (t, clock_settime (CLOCK_MONOTONIC, &t1) == -1, EINVAL,
                    "settime monotonic");
      });

    // An invalid clock identifier must be rejected.
    ts.test ("Unknown clock", [] (auto& t)
      {
        timespec t1;
        fails_with (t, clock_gettime (__posix_to_clockid (99), &t1) == -1,
                    EINVAL, "gettime invalid");
      });

    // CLOCK_REALTIME, unlike the monotonic clock, must accept a new time. The
    // previous time is restored at the end.
    ts.test ("Realtime clock", [] (auto& t)
      {
        saved_realtime saved;
        timespec t1;
        timespec set = { 1000000, 500000000 };
        t.expect (mt::eq (clock_settime (CLOCK_REALTIME, &set), 0))
            << "settime realtime";
        clock_gettime (CLOCK_REALTIME, &t1);
        // One second may pass between the two calls.
        t.expect (t1.tv_sec == 1000000 || t1.tv_sec == 1000001)
            << "realtime seconds";
      });

    // A time with 1,000,000,000 nanoseconds or more is not valid.
    ts.test ("Realtime clock, invalid time", [] (auto& t)
      {
        timespec bad = { 1, 1000000000 };
        fails_with (t, clock_settime (CLOCK_REALTIME, &bad) == -1, EINVAL,
                    "settime invalid nsec");
      });
  }

  mt::static_suite ts_clocks{ "Clocks", tr, check_clocks };
} // namespace

// ----------------------------------------------------------------------------
