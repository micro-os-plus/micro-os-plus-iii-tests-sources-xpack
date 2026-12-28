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
 * Functional tests of the clocks: the ticks, and the high resolution clock.
 */

// ----------------------------------------------------------------------------

#include "test-unit-cpp-api.h"

#include <cmsis-plus/rtos/os.h>

#include <algorithm>
#include <cerrno>
#include <cstdint>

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

// When non-zero, the clock monotonicity test only reports the backwards
// steps of the high resolution clock, without failing. It is 0 (strict:
// any step back fails the test) by default, for the native and the
// hardware platforms, where the clock is exact.
// QEMU raises the SysTick pending flag some time after the counter
// reloaded, so a read in between cannot detect the wrap and the clock
// steps back. The steps measured on QEMU range from a few cycles to more
// than one tick (up to 21385 cycles, with 16000 cycles per tick), so no
// tolerance can separate them from a real defect, which also steps back
// by about one tick; the platforms running on QEMU define 1.
#if !defined(OS_TEST_HRCLOCK_BACKWARDS_REPORT_ONLY)
#define OS_TEST_HRCLOCK_BACKWARDS_REPORT_ONLY 0
#endif

// ----------------------------------------------------------------------------

namespace
{
  uint32_t volatile tick_calls;
  uint32_t volatile tick_active;
  uint32_t volatile tick_nested;

  // Enable the interrupts in the tick handler, as `try_receive()` does, and
  // remain there long enough for the next tick.
  void
  nested_func (void*)
  {
    if (tick_active != 0)
      {
        tick_nested = tick_nested + 1;
        return;
      }
    tick_calls = tick_calls + 1;
    if (tick_calls > 3)
      {
        // Let the threads run.
        return;
      }
    tick_active = 1;
    {
      interrupts::uncritical_section iucs;

      // The high resolution clock may stop when the ticks are not processed,
      // so limit also the number of tests.
      clock::timestamp_t begin = hrclock.now ();
      clock::timestamp_t ticks2 = 2 * hrclock.input_clock_frequency_hz ()
                                  / clock_systick::frequency_hz;
      for (uint32_t i = 0; i < 100000 && hrclock.now () - begin < ticks2; ++i)
        {
          __asm__ volatile ("" ::: "memory");
        }
    }
    tick_active = 0;
  }

  // --------------------------------------------------------------------------

  void
  check_clocks (mt::suite& ts)
  {
    // A tick handler which enables the interrupts must not be entered again by
    // the next tick. A periodic timer, which runs in the tick interrupt, stays
    // in an uncritical section longer than two ticks.
    ts.test ("No nested ticks", [] (auto& t)
      {
        tick_calls = 0;
        tick_active = 0;
        tick_nested = 0;

        timer tm{ "nt-tm", nested_func, nullptr, timer::periodic_initializer };
        tm.start (1);
        sysclock.sleep_for (10);
        tm.stop ();
        result_t res = tm.stop ();

        // The first stop() succeeded, so the second one reports that the timer
        // is not running.
        t.expect (mt::eq (res, EAGAIN)) << "second stop()";
        t.expect (mt::eq (tick_nested, 0U)) << "nested ticks";
        // Without this, the absence of nesting would prove nothing.
        t.expect (mt::ge (tick_calls, 3U)) << "calls";
      });

    // The high resolution clock combines the tick count with the hardware
    // counter, so it can jump back if the counter wraps and the tick is not
    // yet counted. It is read continuously in critical sections which span a
    // tick boundary. Only one wrap can be detected by the hardware, so each
    // round keeps the critical section for less than one tick: a tick already
    // pending when the round starts (delayed by the interrupt latency) has
    // just wrapped, so no second wrap can follow within the round.
    ts.test ("hrclock is monotonic", [] (auto& t)
      {
        const clock::timestamp_t cycles_per_tick
            = hrclock.input_clock_frequency_hz ()
              / OS_INTEGER_SYSTICK_FREQUENCY_HZ;
        uint32_t backwards = 0;
        // The rounds in which a tick was held pending.
        uint32_t crossed = 0;
        // The largest step, in cycles.
        clock::timestamp_t largest_step = 0;
        for (int round = 0; round < 20; ++round)
          {
            clock::timestamp_t ticks_before = sysclock.now ();
            {
              // ----- Enter critical section ---------------------------------
              interrupts::critical_section ics;

              clock::timestamp_t begin = hrclock.now ();
              clock::timestamp_t prev = begin;
              // The iterations limit ends the round if the clock is broken.
              for (uint32_t i = 0; i < 2000000; ++i)
                {
                  clock::timestamp_t now = hrclock.now ();
                  if (now < prev)
                    {
                      // Keep the largest value seen, so that the steps do not
                      // add up.
                      ++backwards;
                      largest_step = std::max (largest_step, prev - now);
                    }
                  else
                    {
                      prev = now;
                    }
                  if (prev - begin >= (cycles_per_tick * 3) / 4)
                    {
                      break;
                    }
                }
              // ----- Exit critical section ----------------------------------
            }
            // The pending tick is processed here; a round exercises the case
            // only if a tick occurred while it was masked.
            if (sysclock.now () != ticks_before)
              {
                ++crossed;
              }
          }

#if OS_TEST_HRCLOCK_BACKWARDS_REPORT_ONLY
        // This always passes; the values are only reported.
        t.expect (mt::ge (backwards, 0U))
#else
        // The clock must never go backwards.
        t.expect (mt::eq (backwards, 0U))
#endif
            << "backwards steps, the largest" << largest_step << "cycles, of"
            << cycles_per_tick << "per tick, with" << crossed
            << "rounds over a tick";
      });

    // As for POSIX clock_nanosleep(), a completed sleep is a success, for all
    // the clocks; ETIMEDOUT remains the result of the timed waits.
    ts.test ("The results of the sleeps", [] (auto& t)
      {
        result_t res_for = sysclock.sleep_for (2);
        result_t res_until = sysclock.sleep_until (sysclock.now () + 2);
        // The present second, so that the test does not wait for long.
        result_t res_adjustable = rtclock.sleep_until (rtclock.now ());
        result_t res_wait = sysclock.wait_for (2);

        t.expect (mt::eq (res_for, result::ok)) << "sleep_for()";
        t.expect (mt::eq (res_until, result::ok)) << "sleep_until()";
        t.expect (mt::eq (res_adjustable, result::ok))
            << "sleep_until(), adjustable clock";
        t.expect (mt::eq (res_wait, ETIMEDOUT)) << "wait_for()";
      });

    // As for POSIX clock_nanosleep(), a sleep whose deadline already passed
    // must return at once. If each call suspended the thread until the next
    // tick, the 50 calls would last at least 49 ticks.
    ts.test ("sleep_until(), passed deadline", [] (auto& t)
      {
        clock::timestamp_t deadline = sysclock.now ();
        clock::timestamp_t begin = deadline;
        int completed = 0;
        for (int i = 0; i < 50; ++i)
          {
            completed += (sysclock.sleep_until (deadline) == result::ok);
          }
        clock::timestamp_t elapsed = sysclock.now () - begin;

        t.expect (mt::eq (completed, 50)) << "the results";
        t.expect (mt::lt (elapsed, 25U)) << "the ticks";
      });

    // As above, for the clock with an offset, which counts seconds. The second
    // of two calls which wait would last an entire second.
    ts.test ("sleep_until(), passed deadline, adjustable", [] (auto& t)
      {
        clock::timestamp_t deadline = rtclock.now ();
        clock::timestamp_t begin = sysclock.now ();
        result_t res_first = rtclock.sleep_until (deadline);
        result_t res_second = rtclock.sleep_until (deadline);
        clock::timestamp_t elapsed = sysclock.now () - begin;

        t.expect (mt::eq (res_first, result::ok)) << "the first call";
        t.expect (mt::eq (res_second, result::ok)) << "the second call";
        t.expect (mt::lt (elapsed, clock_systick::frequency_hz / 2))
            << "the ticks";
      });
  }
} // namespace

static mt::static_suite ts_clocks{ "Clocks", tr, check_clocks };

// ----------------------------------------------------------------------------
