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
 * Functional tests of the C API of the clocks.
 */

// ----------------------------------------------------------------------------

#include "test-unit-c-api.h"

#include <cmsis-plus/rtos/os-c-api.h>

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
  void
  check_clocks (mt::suite& ts)
  {
    // The C API has a shortcut for the system clock, which is a separate
    // function and can diverge from the generic one. The generic read is
    // bracketed by two shortcut reads, so it must fall between them, even if a
    // tick occurs; a sleep then shows that the shortcut counts.
    ts.test ("os_sysclock_steady_now()", [] (auto& t)
      {
        os_clock_timestamp_t before = os_sysclock_steady_now ();
        os_clock_timestamp_t generic
            = os_clock_steady_now (os_clock_get_sysclock ());
        os_clock_timestamp_t after = os_sysclock_steady_now ();

        t.expect (mt::ge (generic, before)) << "not before the first read";
        t.expect (mt::le (generic, after)) << "not after the second read";

        os_sysclock_sleep_for (2);
        t.expect (mt::ge (os_sysclock_steady_now (), before + 2))
            << "advances";
      });

    // After a deep sleep, the ticks which were not counted are added to the
    // clock. The interrupts are disabled, so that no tick is counted
    // meanwhile, and the adjustment is the only change.
    ts.test ("os_clock_update_for_slept_time()", [] (auto& t)
      {
        // No ticks are counted in the critical section.
        os_irq_state_t state = os_irq_critical_enter ();
        os_clock_timestamp_t before = os_sysclock_steady_now ();
        os_clock_timestamp_t updated
            = os_clock_update_for_slept_time (os_clock_get_sysclock (), 10);
        os_clock_timestamp_t after = os_sysclock_steady_now ();
        os_irq_critical_exit (state);

        // The function returns the adjusted time.
        t.expect (mt::eq (updated, before + 10)) << "the returned time";
        t.expect (mt::eq (after, before + 10)) << "the steady count";
      });

    // The high resolution clock is used to measure intervals shorter than a
    // tick, so its input clock cannot be slower than the tick. Only this bound
    // can be checked portably.
    ts.test ("os_hrclock_get_input_clock_frequency_hz()", [] (auto& t)
      {
        t.expect (mt::ge (os_hrclock_get_input_clock_frequency_hz (),
                          OS_INTEGER_SYSTICK_FREQUENCY_HZ))
            << "not lower than the frequency of the ticks";
      });
  }
} // namespace

static mt::static_suite ts_clocks{ "Clocks", tr, check_clocks };

// ----------------------------------------------------------------------------
