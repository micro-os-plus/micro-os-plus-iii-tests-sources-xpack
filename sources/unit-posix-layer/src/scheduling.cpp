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
 * Functional tests of the functions of the scheduler.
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
  check_scheduling (mt::suite& ts)
  {
    // Portable code uses sched_yield() to let other threads run; it must be
    // present and report success.
    ts.test ("sched_yield()", [] (auto& t)
      { t.expect (mt::eq (sched_yield (), 0)) << "sched_yield"; });

    // Applications derive their priorities from this range, so it must be
    // consistent for all the policies, and invalid policies must be refused.
    ts.test ("Priority ranges", [] (auto& t)
      {
        int max = sched_get_priority_max (SCHED_FIFO);
        int min = sched_get_priority_min (SCHED_FIFO);
        t.expect (mt::gt (max, min)) << "priority range";
        t.expect (mt::eq (sched_get_priority_max (SCHED_RR), max))
            << "priority range of RR";
        fails_with (t, sched_get_priority_max (99) == -1, EINVAL,
                    "invalid policy max");
        fails_with (t, sched_get_priority_min (99) == -1, EINVAL,
                    "invalid policy min");
        t.expect (mt::eq (sched_get_priority_max (SCHED_OTHER), max))
            << "same range for other";
        t.expect (mt::eq (sched_get_priority_min (SCHED_OTHER), min))
            << "same range for other";
      });

    // The interval of the round robin policy must be reported; 0 designates
    // the calling process.
    ts.test ("sched_rr_get_interval()", [] (auto& t)
      {
        timespec interval;
        t.expect (mt::eq (sched_rr_get_interval (0, &interval), 0))
            << "sched_rr_get_interval";
        t.expect (interval.tv_sec > 0 || interval.tv_nsec > 0)
            << "interval is positive";
      });
  }

  mt::static_suite ts_scheduling{ "Scheduling", tr, check_scheduling };
} // namespace

// ----------------------------------------------------------------------------
