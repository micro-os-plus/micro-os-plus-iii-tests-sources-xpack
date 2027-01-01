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
 * Functional tests of the timers.
 */

// ----------------------------------------------------------------------------

#include "test-unit-cpp-api.h"

#include <cmsis-plus/rtos/os.h>

#include <cerrno>

namespace mt = micro_os_plus::micro_test_plus;

// ----------------------------------------------------------------------------

#if defined(__GNUC__) // Both GCC and Clang, since Clang defines it too.
#pragma GCC diagnostic ignored "-Waggregate-return"
#endif // defined(__GNUC__)

#if defined(__clang__) // Clang only.
#pragma clang diagnostic ignored "-Wc++98-compat"
#pragma clang diagnostic ignored "-Wc++98-compat-bind-to-temporary-copy"
#pragma clang diagnostic ignored "-Wexit-time-destructors"
#pragma clang diagnostic ignored "-Wglobal-constructors"
#endif // defined(__clang__)

// ----------------------------------------------------------------------------

using namespace os;
using namespace os::rtos;

// ----------------------------------------------------------------------------

namespace
{
  uint32_t volatile calls;

  void
  count_func (void*)
  {
    calls = calls + 1;
  }

  // Clear the counter, and wait for the beginning of a tick.
  void
  reset_and_sync (void)
  {
    calls = 0;
    sysclock.sleep_for (1);
  }

  // --------------------------------------------------------------------------

  void
  check_timers (mt::suite& ts)
  {
    // A periodic timer must call its function at each period, and stop calling
    // it when stopped.
    ts.test ("Periodic", [] (auto& t)
      {
        timer tm{ "tm-per", count_func, nullptr, timer::periodic_initializer };
        reset_and_sync ();
        tm.start (2);
        sysclock.sleep_for (11);
        result_t res = tm.stop ();
        // Read after stop(), since a tick may occur between the two.
        uint32_t count = calls;

        t.expect (mt::ge (count, 4U)) << "called on each period";
        t.expect (mt::eq (res, result::ok)) << "stop()";

        sysclock.sleep_for (10);
        t.expect (mt::eq (calls, count)) << "not called after stop()";
        t.expect (mt::eq (tm.stop (), EAGAIN)) << "second stop()";
      });

    // A one-shot timer must call its function once, and then report that it is
    // not running.
    ts.test ("One-shot", [] (auto& t)
      {
        timer tm{ "tm-once", count_func, nullptr };
        reset_and_sync ();
        tm.start (2);
        sysclock.sleep_for (10);

        t.expect (mt::eq (calls, 1U)) << "called once";
        t.expect (mt::eq (tm.stop (), EAGAIN)) << "completed";
      });

    // A periodic timer can have a first expiration different from its period.
    // The calls are counted before the first expiration, after it, and after
    // more periods. Nothing may happen before the first expiration (a plain
    // period of 3 would have fired), then every 3 ticks. Where this thread may
    // be delayed, the first expiration is later, and more calls are accepted
    // after it.
    ts.test ("Periodic, with a first expiration", [] (auto& t)
      {
        timer tm{ "tm-first", count_func, nullptr,
                  timer::periodic_initializer };
        reset_and_sync ();
        tm.start (8 + extra_ticks, 3);
        sysclock.sleep_for (5);
        uint32_t count_before = calls;
        sysclock.sleep_for (5 + extra_ticks);
        uint32_t count_first = calls;
        sysclock.sleep_for (8);
        uint32_t count_later = calls;
        result_t res = tm.stop ();

        t.expect (mt::eq (count_before, 0U)) << "before the first expiration";
        t.expect (mt::all_of (mt::ge (count_first, 1U),
                              mt::le (count_first, 2U + extra_ticks / 3)))
            << "after the first expiration";
        t.expect (mt::ge (count_later, 3U)) << "after more periods";
        t.expect (mt::eq (res, result::ok)) << "stop()";
      });

    // A zero interval means a single expiration, after which the timer can be
    // started again.
    ts.test ("Periodic, with a zero interval", [] (auto& t)
      {
        timer tm{ "tm-zero", count_func, nullptr,
                  timer::periodic_initializer };
        reset_and_sync ();
        tm.start (3, 0);
        sysclock.sleep_for (10);
        t.expect (mt::eq (calls, 1U)) << "called once";
        t.expect (mt::eq (tm.stop (), EAGAIN)) << "completed";

        tm.start (2, 0);
        sysclock.sleep_for (8);
        t.expect (mt::eq (calls, 2U)) << "called once more";
      });

    // A one-shot timer must ignore the interval.
    ts.test ("One-shot, the interval is ignored", [] (auto& t)
      {
        timer tm{ "tm-first-once", count_func, nullptr };
        reset_and_sync ();
        tm.start (3, 2);
        sysclock.sleep_for (10);
        t.expect (mt::eq (calls, 1U)) << "called once";
      });
  }
} // namespace

static mt::static_suite ts_timers{ "Timers", tr, check_timers };

// ----------------------------------------------------------------------------
