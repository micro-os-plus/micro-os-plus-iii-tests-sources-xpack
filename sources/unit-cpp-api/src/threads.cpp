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
 * Functional tests of the threads.
 */

// ----------------------------------------------------------------------------

#include "test-unit-cpp-api.h"

#include <cmsis-plus/rtos/os.h>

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
  bool volatile static_thread_ran;
  bool volatile static_thread_ran_started;

  void*
  static_thread_func (void*)
  {
    static_thread_ran_started = scheduler::started ();
    static_thread_ran = true;
    return nullptr;
  }

  // A thread created by a static constructor, before the scheduler is
  // started; it must only become ready, and run after the scheduler is
  // started. Its stack is inside the object, so it does not use the heap
  // for the whole program.
  thread_inclusive<OS_INTEGER_RTOS_DEFAULT_STACK_SIZE_BYTES> static_thread{
    "th-static", static_thread_func, nullptr
  };

  // A static constructor which, like many others could, wakes the thread
  // (resume() requests a context switch outside a scheduler critical
  // section), still before the scheduler is started.
  struct static_thread_waker
  {
    static_thread_waker ()
    {
      static_thread.flags_raise (0x1);
    }
  };
  static_thread_waker static_waker;

  // --------------------------------------------------------------------------

  void*
  quick_func (void*)
  {
    return nullptr;
  }

  void*
  sleeper_func (void*)
  {
    sysclock.sleep_for (100);
    return nullptr;
  }

  // The number of ticks seen by a thread that busy-waits for 5 ticks, at
  // most 1 second. The elapsed high resolution cycles are not computed when
  // the clock is read below the start value, since the unsigned difference
  // would wrap and end the wait at once.
  void*
  count_ticks_func (void* args)
  {
    clock::timestamp_t t0 = sysclock.now ();
    clock::timestamp_t h0 = hrclock.now ();
    clock::timestamp_t limit = hrclock.input_clock_frequency_hz ();
    while (sysclock.now () - t0 < 5)
      {
        clock::timestamp_t h = hrclock.now ();
        if (h > h0 && (h - h0) >= limit)
          {
            break;
          }
      }
    *static_cast<clock::timestamp_t*> (args) = sysclock.now () - t0;
    return nullptr;
  }

  // --------------------------------------------------------------------------

  void
  check_threads (mt::suite& ts)
  {
    // Objects of static duration may create threads and raise their flags
    // before the scheduler is started; the thread must run only afterwards.
    ts.test ("Created by a static constructor", [] (auto& t)
      {
        static_thread.join ();
        t.expect (static_thread_ran) << "the thread ran";
        t.expect (static_thread_ran_started)
            << "it ran after the scheduler was started";
      });

    // Twice the minimum stack size must be accepted, and be enough to run a
    // thread. It is 512 bytes on Cortex-M, where debug builds used to reject
    // any stack up to 548 bytes.
    ts.test ("With a small stack", [] (auto& t)
      {
        thread::attributes attr;
        attr.th_stack_size_bytes = thread::stack::min_size () * 2;
#if defined(TRACE) \
    && (defined(OS_TRACE_RTOS_THREAD) \
        || defined(OS_TRACE_RTOS_THREAD_CONTEXT) \
        || defined(OS_TRACE_RTOS_THREAD_FLAGS) \
        || defined(OS_TRACE_RTOS_SCHEDULER) || defined(OS_TRACE_RTOS_LISTS))
        // The minimum does not include the RTOS trace: with these options
        // the thread calls trace::printf() on its own stack while starting
        // and exiting (about 800 bytes in debug builds); allow 1 KB more
        // (the 548 bytes check is then not exercised).
        attr.th_stack_size_bytes += 1024;
#endif
        thread th{ "th-small-stack", quick_func, nullptr, attr };
        t.expect (mt::eq (th.join (), result::ok)) << "join()";
      });

    // A thread must run with the interrupts (the clock) enabled, once the
    // critical section in which it was created is left. It counts the ticks
    // which it sees while it busy waits. On POSIX the context used to inherit
    // the blocked clock signal from its creator
    // (micro-os-plus/micro-os-plus-iii-posix-arch#4).
    ts.test ("Created in an interrupts critical section", [] (auto& t)
      {
        clock::timestamp_t ticks = 0;
        thread* th;
        {
          interrupts::critical_section ics;
          th = new thread{ "th-created-in-ics", count_ticks_func, &ticks };
        }
        th->join ();
        delete th;

        t.expect (mt::ge (ticks, 5U)) << "the clock advances";
      });

    // kill() of a thread blocked in a sleep must remove it from the waiting
    // lists and destroy it.
    ts.test ("kill() while waiting", [] (auto& t)
      {
        thread th{ "th-kill1", sleeper_func, nullptr };
        // Let it start and block in sleep_for().
        wait_until_blocked (th);

        t.expect (mt::eq (th.kill (), result::ok)) << "kill()";
        t.expect (mt::eq (th.state (), thread::state::destroyed)) << "state";
      });

    // kill() of a thread which already ended, before and after the idle thread
    // destroys it, must be harmless. The thread is above the current one, so
    // it runs to completion at once, and idle cannot run meanwhile.
    ts.test ("kill() after termination", [] (auto& t)
      {
        thread::attributes attr;
        attr.th_priority = thread::priority::above_normal;
        thread th{ "th-kill2", quick_func, nullptr, attr };

        thread::state_t state_before = th.state ();
        result_t res_first = th.kill ();
        thread::state_t state_after = th.state ();
        result_t res_second = th.kill ();
        // Let idle run; the thread is no longer on the terminated list, so
        // it must not be destroyed again.
        sysclock.sleep_for (2);

        t.expect (mt::eq (state_before, thread::state::terminated))
            << "state before kill()";
        t.expect (mt::eq (res_first, result::ok)) << "first kill()";
        t.expect (mt::eq (state_after, thread::state::destroyed))
            << "state after kill()";
        t.expect (mt::eq (res_second, result::ok))
            << "kill() of a destroyed thread";
      });

    // A thread which joins itself would wait for ever; as for POSIX
    // pthread_join(), it must receive EDEADLK, in all the builds.
    ts.test ("join() of the current thread", [] (auto& t)
      {
        thread& crt = this_thread::thread ();

        result_t res_join = crt.join ();
        result_t res_interruptible = crt.join_interruptible ();

        t.expect (mt::eq (res_join, EDEADLK)) << "join()";
        t.expect (mt::eq (res_interruptible, EDEADLK))
            << "join_interruptible()";
        t.expect (mt::eq (crt.state (), thread::state::running))
            << "still running";
      });
  }
} // namespace

static mt::static_suite ts_threads{ "Threads", tr, check_threads };

// ----------------------------------------------------------------------------
