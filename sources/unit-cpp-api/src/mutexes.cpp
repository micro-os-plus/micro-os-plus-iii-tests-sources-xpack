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
 * Functional tests of the mutexes: the priority inheritance and the
 * wake-up of the waiters.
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
  // The waiters are above the current thread, so they start at once and
  // block.
  void
  check_priority_inheritance (mt::suite& ts)
  {
    // With priority inheritance, the owner takes the priority of a waiter.
    // When the only waiter gives up, after its time out, the boost must be
    // removed.
    ts.test ("The only waiter times out", [] (auto& t)
      {
        mutex::attributes mx_attr;
        mx_attr.mx_protocol = mutex::protocol::inherit;
        mutex mx{ "mx-pi", mx_attr };
        thread& crt = this_thread::thread ();
        thread::priority_t prio = crt.priority ();

        mx.lock ();
        // The timeout must not expire before the boosted priority is read.
        mutex_wait_args a{ &mx, 5 + extra_ticks, ENOTRECOVERABLE, false };
        thread::attributes attr;
        attr.th_priority = thread::priority::high;
        thread th{ "th-pi0", mutex_lock_func, &a, attr };
        thread::priority_t prio_boosted = crt.priority ();
        sysclock.sleep_for (2 * a.timeout);
        thread::priority_t prio_after = crt.priority ();
        mx.unlock ();
        th.join ();

        t.expect (mt::eq (prio_boosted, thread::priority::high))
            << "the owner is boosted";
        t.expect (mt::eq (a.res, ETIMEDOUT)) << "timed_lock()";
        t.expect (mt::eq (prio_after, prio)) << "the boost is undone";
      });

    // With two waiters, when the one of higher priority gives up, the owner
    // must keep the priority of the other one. The assigned priority of the
    // owner is not changed.
    ts.test ("One of two waiters times out", [] (auto& t)
      {
        mutex::attributes mx_attr;
        mx_attr.mx_protocol = mutex::protocol::inherit;
        mutex mx{ "mx-pi", mx_attr };
        thread& crt = this_thread::thread ();
        thread::priority_t prio = crt.priority ();

        mx.lock ();
        mutex_wait_args a1{ &mx, 5, ENOTRECOVERABLE, false };
        mutex_wait_args a2{ &mx, 100, ENOTRECOVERABLE, false };
        thread::attributes attr;
        attr.th_priority = thread::priority::high;
        thread th1{ "th-pi1", mutex_lock_func, &a1, attr };
        attr.th_priority = thread::priority::above_normal;
        thread th2{ "th-pi2", mutex_lock_func, &a2, attr };
        // The owner is boosted above th2; let th2 run and block.
        wait_until_blocked (th2);
        sysclock.sleep_for (2 * a1.timeout);
        thread::priority_t prio_remaining = crt.priority ();
        mx.unlock ();
        th1.join ();
        th2.join ();

        // The higher priority waiter gives up first.
        t.expect (mt::eq (a1.res, ETIMEDOUT)) << "first timed_lock()";
        t.expect (mt::eq (prio_remaining, thread::priority::above_normal))
            << "the priority of the remaining waiter";
        t.expect (mt::eq (a2.res, result::ok)) << "second timed_lock()";
        t.expect (mt::eq (crt.priority (), prio)) << "the boost is undone";
      });

    // As the first case, with the waiter interrupted instead of timed out; the
    // mutex has the default protocol, and its waits can be interrupted.
    ts.test ("The waiter is interrupted", [] (auto& t)
      {
        mutex::attributes mx_attr;
        mx_attr.mx_interruptible = true;
        mutex mx{ "mx-intr", mx_attr };
        thread& crt = this_thread::thread ();
        thread::priority_t prio = crt.priority ();

        mx.lock ();
        mutex_wait_args a{ &mx, 0, ENOTRECOVERABLE, false };
        thread::attributes attr;
        attr.th_priority = thread::priority::high;
        thread th{ "th-intr", mutex_lock_func, &a, attr };
        // The waiter starts at once, and blocks; this also gives time to a
        // port which starts it later.
        sysclock.sleep_for (1);
        thread::priority_t prio_boosted = crt.priority ();
        th.interrupt ();
        // Let the waiter run and leave.
        sysclock.sleep_for (1 + extra_ticks);
        bool done = a.done;
        thread::priority_t prio_after = crt.priority ();
        thread* owner = mx.owner ();
        mx.unlock ();
        th.join ();

        t.expect (mt::eq (prio_boosted, thread::priority::high))
            << "the owner is boosted";
        // The flag shows that the lock function returned.
        t.expect (done) << "the waiter left";
        t.expect (mt::eq (a.res, EINTR)) << "lock()";
        t.expect (mt::eq (prio_after, prio)) << "the boost is undone";
        t.expect (owner == &crt) << "the owner is not changed";
      });
  }

  // --------------------------------------------------------------------------

  // Waiter A (high) and waiter C (above_normal) block; unlock() wakes A, the
  // head of the waiting list, which cannot run while the scheduler is
  // locked. Meanwhile the deadline of A passes, or A is interrupted. In both
  // cases C must be woken next.
  void
  check_single_wake_up (mt::test_case& t, bool is_interrupted)
  {
    mutex::attributes mx_attr;
    mx_attr.mx_interruptible = is_interrupted;
    mutex mx{ "mx-lw", mx_attr };
    // It must not expire before the mutex is unlocked.
    const clock::duration_t timeout = is_interrupted ? 0 : 5 + extra_ticks;

    mx.lock ();
    mutex_wait_args a{ &mx, timeout, ENOTRECOVERABLE, false };
    mutex_wait_args c{ &mx, 0, ENOTRECOVERABLE, false };
    thread::attributes attr;
    attr.th_priority = thread::priority::high;
    thread tha{ "th-lwa", mutex_lock_func, &a, attr };
    attr.th_priority = thread::priority::above_normal;
    thread thc{ "th-lwc", mutex_lock_func, &c, attr };
    // The owner is boosted above thc; let thc run and block.
    wait_until_blocked (thc);

    {
      // ----- Enter critical section -----------------------------------------
      scheduler::critical_section scs;

      mx.unlock ();
      if (is_interrupted)
        {
          tha.interrupt ();
        }
      else
        {
          // Busy wait past its deadline.
          busy_wait (2 * timeout);
        }
      // ----- Exit critical section ------------------------------------------
    }

    // Let both waiters run.
    bool woken = wait_until_done (c.done);
    if (!woken)
      {
        // Release the remaining waiter.
        mx.lock ();
        mx.unlock ();
      }
    tha.join ();
    thc.join ();

    t.expect (mt::eq (a.res, is_interrupted ? EINTR : 0)) << "first waiter";
    t.expect (woken) << "the next waiter is woken";
    t.expect (mt::eq (c.res, result::ok)) << "next waiter";
  }

  void
  check_wake_ups (mt::suite& ts)
  {
    // unlock() wakes a single waiter. If that waiter times out before it runs,
    // the wake up must be passed to the next one, otherwise the mutex remains
    // free with a thread waiting for it.
    ts.test ("The deadline passes after unlock()", check_single_wake_up,
             false);
    // As above, with the woken waiter interrupted.
    ts.test ("Interrupted after unlock()", check_single_wake_up, true);
  }

  // --------------------------------------------------------------------------

  // The owner calls all the lock functions again.
  void
  check_owner_locks (mt::test_case& t, mutex& mx, result_t expected_try,
                     result_t expected_timed)
  {
    result_t res_try = mx.try_lock ();
    result_t res_timed = mx.timed_lock (2);

    t.expect (mt::eq (res_try, expected_try)) << "try_lock()";
    t.expect (mt::eq (res_timed, expected_timed)) << "timed_lock()";
  }

  void
  check_try_lock (mt::suite& ts)
  {
    // POSIX requires EBUSY from pthread_mutex_trylock() for a mutex which is
    // locked, by any thread, the calling one included. Only the functions
    // which wait report a deadlock, or, as here, a normal mutex, a timeout.
    ts.test ("Normal, locked by the caller", [] (auto& t)
      {
        mutex mx{ "mx-try" };
        mx.lock ();
        check_owner_locks (t, mx, EBUSY, ETIMEDOUT);
        mx.unlock ();
      });

    // As above, for an error-checking mutex.
    ts.test ("Error checking, locked by the caller", [] (auto& t)
      {
        mutex::attributes attr;
        attr.mx_type = mutex::type::errorcheck;
        mutex mx{ "mx-try", attr };
        mx.lock ();
        check_owner_locks (t, mx, EBUSY, EDEADLK);
        mx.unlock ();
      });

    // A recursive mutex at the limit of its count is not busy; the owner must
    // receive EAGAIN at once from all the functions, and not wait for itself.
    ts.test ("Recursive, at the limit of the count", [] (auto& t)
      {
        mutex::attributes_recursive attr;
        attr.mx_max_count = 2;
        mutex mx{ "mx-try", attr };
        mx.lock ();
        mx.lock ();
        check_owner_locks (t, mx, EAGAIN, EAGAIN);
        result_t res = mx.lock ();
        mx.unlock ();
        mx.unlock ();

        t.expect (mt::eq (res, EAGAIN)) << "lock()";
      });
  }
} // namespace

static mt::static_suite ts_try_lock{ "Mutexes - try_lock()", tr,
                                     check_try_lock };

static mt::static_suite ts_priority_inheritance{
  "Mutexes - priority inheritance", tr, check_priority_inheritance
};

static mt::static_suite ts_wake_ups{ "Mutexes - wake-ups", tr,
                                     check_wake_ups };

// ----------------------------------------------------------------------------
