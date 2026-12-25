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
 * Functional tests of the thread event flags, raised from interrupts.
 */

// ----------------------------------------------------------------------------

#include "test-unit-cpp-api.h"

#include <cmsis-plus/rtos/os.h>

#include <algorithm>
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

namespace
{
  // Lost wake-up stress test: a flag raised from a timer callback (an
  // interrupt context) must wake a thread which is entering flags_wait(),
  // even if the interrupt arrives between the flags test and the suspend.
  // The window is a few instructions wide, so the test cannot hit it
  // deterministically; it varies the moment the waiter enters flags_wait()
  // around the timer tick, to make the race likely to show if the
  // implementation has it.

  constexpr flags::mask_t wake_up_flag = 0x1;
  constexpr uint32_t iterations = 2000;
  // The waiter enters flags_wait() up to this many calibration loops
  // before the tick.
  constexpr uint32_t max_offsets = 16;

  uint32_t volatile progress;
  bool volatile is_done;

  void
  raise_func (void* args)
  {
    static_cast<thread*> (args)->flags_raise (wake_up_flag);
  }

  // Busy wait for the next tick; return the number of loops.
  uint32_t
  wait_tick (void)
  {
    clock::timestamp_t begin = sysclock.now ();
    uint32_t loops = 0;
    while (sysclock.now () == begin)
      {
        ++loops;
      }
    return loops;
  }

  // Busy wait for the given number of loops, each the same as one in
  // wait_tick().
  void
  spin (uint32_t loops)
  {
    clock::timestamp_t begin = sysclock.now ();
    for (uint32_t i = 0; i < loops; ++i)
      {
        if (sysclock.now () != begin)
          {
            break;
          }
      }
  }

  void*
  waiter_func (void*)
  {
    timer tm{ "tm-lw", raise_func, &this_thread::thread () };

    // Calibrate: the number of loops in one tick.
    wait_tick ();
    uint32_t loops_per_tick = wait_tick ();
    for (int i = 0; i < 3; ++i)
      {
        loops_per_tick = std::min (loops_per_tick, wait_tick ());
      }
    uint32_t offsets = std::min (max_offsets, loops_per_tick);

    for (uint32_t i = 0; i < iterations; ++i)
      {
        this_thread::flags_clear (wake_up_flag);

        // The waiter is normally just past a tick, either at the end of the
        // calibration or woken by the previous timer callback. Raise the
        // flag on the next tick, from the timer callback.
        tm.start (1);
        spin (loops_per_tick - (i % offsets));

        this_thread::flags_wait (wake_up_flag);
        progress = progress + 1;
      }

    tm.stop ();
    is_done = true;

    return nullptr;
  }

  // --------------------------------------------------------------------------
  void
  check_thread_flags (mt::suite& ts)
  {
    // A flag raised from an interrupt must wake up a thread even if it arrives
    // between the test of the flags and the suspend. The window is a few
    // instructions wide, so a waiter enters flags_wait() 2000 times, at
    // varying moments before the tick in which a timer raises the flag.
    ts.test ("Raised from interrupts, no lost wake-ups", [] (auto& t)
      {
        progress = 0;
        is_done = false;

        // Above the current thread, so that it is not delayed by it.
        thread::attributes attr;
        attr.th_priority = thread::priority::above_normal;
        thread th{ "th-lw", waiter_func, nullptr, attr };

        uint32_t lost = 0;
        while (!is_done)
          {
            uint32_t before = progress;
            sysclock.sleep_for (20);
            if (!is_done && progress == before
                && th.state () == thread::state::suspended)
              {
                // The flag was raised long ago, but the waiter sleeps.
                ++lost;
                th.flags_raise (wake_up_flag);
              }
          }
        th.join ();

        // A waiter found asleep long after the flag was raised lost the
        // wake-up.
        t.expect (mt::eq (lost, 0U)) << "lost wake-ups";
        t.expect (mt::eq (progress, iterations)) << "iterations";
      });
  }
} // namespace

static mt::static_suite ts_thread_flags{ "Thread flags", tr,
                                         check_thread_flags };

// ----------------------------------------------------------------------------
