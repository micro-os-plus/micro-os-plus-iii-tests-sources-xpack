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
 * Functional tests of the C API of the timers.
 */

// ----------------------------------------------------------------------------

#include "test-unit-c-api.h"

#include <cmsis-plus/rtos/os-c-api.h>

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

namespace
{
  unsigned int volatile calls;

  void
  count_func (void*)
  {
    calls = calls + 1;
  }

  // Start a timer with a period of one tick, and stop it after a few ticks;
  // return the result of the stop function.
  os_result_t
  run_timer (const os_timer_attr_t* attr)
  {
    os_timer_t timer;
    os_timer_construct (&timer, "c-timer", count_func, nullptr, attr);

    calls = 0;
    os_sysclock_sleep_for (1); // Sync
    os_timer_start (&timer, 1);

    os_sysclock_sleep_for (5);

    os_result_t res = os_timer_stop (&timer);
    os_timer_destruct (&timer);
    return res;
  }

  // --------------------------------------------------------------------------

  void
  check_timers (mt::suite& ts)
  {
    // Null attributes must create a one-shot timer, as in C++. The timer is
    // started with a period of one tick and left for five ticks.
    ts.test ("Default attributes", [] (auto& t)
      {
        os_result_t res = run_timer (nullptr);

        t.expect (mt::eq (calls, 1U)) << "called once";
        // EAGAIN from the stop function shows that the timer had already
        // expired, so it was not periodic.
        t.expect (mt::eq (res, EAGAIN)) << "already expired";
      });

    // The explicit periodic attribute must repeat, unlike the default one. The
    // same scenario is used.
    ts.test ("os_timer_attr_get_periodic()", [] (auto& t)
      {
        os_result_t res = run_timer (os_timer_attr_get_periodic ());

        // At least two calls prove a repetition; an exact count would depend
        // on the tick timing.
        t.expect (mt::ge (calls, 2U)) << "called repeatedly";
        t.expect (mt::eq (res, os_ok)) << "still running";
      });
  }
} // namespace

static mt::static_suite ts_timers{ "Timers", tr, check_timers };

// ----------------------------------------------------------------------------
