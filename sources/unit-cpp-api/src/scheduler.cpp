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
 * Functional tests of the scheduler: the cooperative mode, the current
 * thread, and the context switches deferred by a critical section.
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
  // The thread interrupted by the timer callback, and the result of the
  // check that the callback runs in an interrupt handler.
  thread* volatile interrupted_thread;
  bool volatile interrupted_in_handler;

  void
  interrupted_thread_func (void*)
  {
    interrupted_in_handler = interrupts::in_handler_mode ();
    interrupted_thread = scheduler::current_thread ();
  }

  // --------------------------------------------------------------------------

  void
  check_scheduler (mt::suite& ts)
  {
    // While this thread sleeps, idle runs; the tick interrupt that ends the
    // sleep cannot switch context, so only idle's yield() can bring this
    // thread back. If idle does not yield when exactly one thread is ready,
    // this hangs.
    ts.test ("Cooperative sleep_for()", [] (auto& t)
      {
        bool was_preemptive = scheduler::preemptive (false);
        clock::timestamp_t begin = sysclock.now ();
        sysclock.sleep_for (2);
        clock::timestamp_t end = sysclock.now ();
        scheduler::preemptive (was_preemptive);

        t.expect (mt::ge (end - begin, 2U)) << "elapsed ticks";
      });

    // It must return this thread when called from it, and the interrupted
    // thread when called from an interrupt.
    ts.test ("current_thread()", [] (auto& t)
      {
        thread* self = &this_thread::thread ();
        t.expect (scheduler::current_thread () == self) << "in a thread";

        timer tm{ "tm-crt", interrupted_thread_func, nullptr };

        // This thread runs until the callback is called.
        interrupted_thread = nullptr;
        tm.start (2);
        clock::timestamp_t begin = sysclock.now ();
        while (interrupted_thread == nullptr && sysclock.now () - begin < 100)
          {
            // Busy wait, to be interrupted.
          }
        t.expect (interrupted_thread == self) << "in a handler";
        t.expect (interrupted_in_handler) << "in_handler_mode()";

        // Another thread (idle) runs, while this thread sleeps.
        interrupted_thread = nullptr;
        tm.start (2);
        sysclock.sleep_for (10);
        t.expect (interrupted_thread != nullptr) << "the callback was called";
        t.expect (interrupted_thread != self) << "while this thread sleeps";
      });

    // A higher priority thread woken while the scheduler is locked, as
    // inside unlock(), must run as soon as the scheduler is unlocked, not at
    // the next tick.
    ts.test ("Deferred switch in mutex::unlock()", [] (auto& t)
      {
        mutex::attributes mx_attr;
        mx_attr.mx_protocol = mutex::protocol::none;
        mutex mx{ "mx-sl", mx_attr };
        mx.lock ();
        mutex_wait_args a{ &mx, 0, ENOTRECOVERABLE, false };
        thread::attributes attr;
        attr.th_priority = thread::priority::high;
        thread th{ "th-sl", mutex_lock_func, &a, attr };

        mx.unlock ();
        bool at_once = a.done;
        th.join ();

        t.expect (at_once) << "the waiter runs at once";
      });

    // As above, for a post() done inside a critical section.
    ts.test ("Deferred switch in a critical section", [] (auto& t)
      {
        semaphore sem{ "sem-sl" };
        semaphore_wait_args a{ &sem, ENOTRECOVERABLE, false };
        thread::attributes attr;
        attr.th_priority = thread::priority::high;
        thread th{ "th-sl2", semaphore_wait_func, &a, attr };

        {
          // ----- Enter critical section -------------------------------------
          scheduler::critical_section scs;

          sem.post ();
          // ----- Exit critical section --------------------------------------
        }
        bool at_once = a.done;
        th.join ();

        t.expect (at_once) << "the waiter runs at once";
        t.expect (mt::eq (a.res, result::ok)) << "wait()";
      });
  }
} // namespace

static mt::static_suite ts_scheduler{ "Scheduler", tr, check_scheduler };

// ----------------------------------------------------------------------------
