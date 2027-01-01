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
 * Unit tests of the C++ API of the µOS++ RTOS, written with µTest++.
 *
 * There is no top suite: each of the other source files defines a static
 * suite, which registers itself with the runner below.
 */

// ----------------------------------------------------------------------------

#include "test-unit-cpp-api.h"

#include <cmsis-plus/rtos/os.h>

#include <cstdint>
#include <new>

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
// Clang 17 reports the constant indexes of `exit_threads`, which are in
// range.
#pragma clang diagnostic ignored "-Wunsafe-buffer-usage"
#endif // defined(__clang__)

// ----------------------------------------------------------------------------

mt::runner tr;

// ----------------------------------------------------------------------------

namespace
{
  using namespace os;

  // Never destroyed, so that they still wait when the application ends.
  using exit_thread = rtos::thread_inclusive<>;
  alignas (exit_thread) unsigned char exit_threads[3][sizeof (exit_thread)];
  alignas (rtos::timer) unsigned char exit_timer[sizeof (rtos::timer)];

  void*
  sleep_on_sysclock (void*)
  {
    rtos::sysclock.sleep_for (1000000);
    return nullptr;
  }

  // An absolute time of an adjustable clock is kept in another list.
  void*
  sleep_until_on_rtclock (void*)
  {
    rtos::rtclock.sleep_until (rtos::rtclock.now () + 1000000);
    return nullptr;
  }

  void*
  sleep_on_hrclock (void*)
  {
    rtos::hrclock.sleep_for (UINT32_MAX);
    return nullptr;
  }

  void
  exit_timer_func (void*)
  {
  }

  // Regression: returning from main() while a thread was asleep, or a timer
  // was armed, failed an assertion in the destructor of a system clock. It
  // is not a test case, since the failure occurs after all of them.
  void
  leave_waits_for_exit (void)
  {
    new (exit_threads[0])
        exit_thread{ "th-exit-sys", sleep_on_sysclock, nullptr };
    new (exit_threads[1])
        exit_thread{ "th-exit-rtc", sleep_until_on_rtclock, nullptr };
    new (exit_threads[2])
        exit_thread{ "th-exit-hr", sleep_on_hrclock, nullptr };
    rtos::timer* tm
        = new (exit_timer) rtos::timer{ "tm-exit", exit_timer_func, nullptr,
                                        rtos::timer::periodic_initializer };
    tm->start (1000000);

    // Let the threads start to wait.
    rtos::sysclock.sleep_for (5);
  }
} // namespace

// ----------------------------------------------------------------------------

int
os_main (int argc, char* argv[])
{
  tr.initialise (argc, argv);

  const int result = tr.run_suites ();

  leave_waits_for_exit ();

  return result;
}

// ----------------------------------------------------------------------------
