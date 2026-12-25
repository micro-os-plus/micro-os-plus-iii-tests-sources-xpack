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
 * Functional tests of the one-time initialisation, when the routine is
 * cancelled, and when it uses another control.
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
  // The controls are used by a single test, since the routines complete only
  // once.
  sem_t once_sem;
  volatile int recursive_result = 0;
  volatile int inner_wait_result = 0;
  pthread_once_t abandoned_once = PTHREAD_ONCE_INIT;
  volatile int abandoned_runs = 0;

  // Blocks in its first run, until the thread is cancelled.
  void
  abandoned_routine (void)
  {
    abandoned_runs = abandoned_runs + 1;
    if (abandoned_runs == 1)
      {
        sem_wait (&once_sem);
      }
  }

  void*
  abandoned_once_thread (void* arg)
  {
    *static_cast<int*> (arg)
        = pthread_once (&abandoned_once, abandoned_routine);
    return nullptr;
  }

  pthread_once_t outer_once = PTHREAD_ONCE_INIT;
  pthread_once_t inner_once = PTHREAD_ONCE_INIT;
  volatile int inner_runs = 0;
  pthread_t inner_thread;

  void
  inner_routine (void)
  {
    inner_runs = inner_runs + 1;
  }

  void*
  inner_once_thread (void*)
  {
    pthread_once (&inner_once, inner_routine);
    sem_post (&once_sem);
    return nullptr;
  }

  // Create a thread which runs at once.
  pthread_t
  create_above (void* (*func) (void*), void* arg)
  {
    pthread_attr_t attr;
    pthread_attr_init (&attr);
    pthread_attr_setinheritsched (&attr, PTHREAD_EXPLICIT_SCHED);
    sched_param param{};
    param.sched_priority
        = static_cast<int> (rtos::thread::priority::above_normal);
    pthread_attr_setschedparam (&attr, &param);
    pthread_t th{};
    pthread_create (&th, &attr, func, arg);
    pthread_attr_destroy (&attr);
    return th;
  }

  // Waits for a thread which uses another control.
  void
  outer_routine (void)
  {
    // A recursive call returns at once.
    recursive_result = pthread_once (&outer_once, outer_routine);
    inner_thread = create_above (inner_once_thread, nullptr);
    timespec abstime;
    clock_gettime (CLOCK_REALTIME, &abstime);
    add_ms (abstime, 200);
    inner_wait_result = sem_timedwait (&once_sem, &abstime);
  }

  // --------------------------------------------------------------------------

  void
  check_once_nested (mt::suite& ts)
  {
    // If the thread which runs the routine is cancelled, POSIX requires the
    // control to remain as if pthread_once() was never called. The first of
    // two threads is cancelled inside the routine, and the second one, already
    // waiting, must run it again.
    ts.test ("Cancelled routine", [] (auto& t)
      {
        void* res = nullptr;
        sem_init (&once_sem, 0, 0);
        int res_first = -1;
        int res_second = -1;
        pthread_t first = create_above (abandoned_once_thread, &res_first);
        pthread_t second = create_above (abandoned_once_thread, &res_second);
        pthread_cancel (first);
        pthread_join (first, &res);
        t.expect (res == PTHREAD_CANCELED) << "routine cancelled";
        pthread_join (second, nullptr);
        t.expect (mt::eq (res_second, 0)) << "waiter returned";
        t.expect (mt::eq (abandoned_runs, 2)) << "waiter ran the routine";
        t.expect (
            mt::eq (pthread_once (&abandoned_once, abandoned_routine), 0))
            << "once again";
        // After a normal completion the routine does not run any more.
        t.expect (mt::eq (abandoned_runs, 2)) << "completed once";
        sem_destroy (&once_sem);
      });

    // The routine may use other controls, and even wait for other threads
    // which use them, so controls must not share a lock held while the
    // routines run. A recursive call on the same control is also made.
    ts.test ("Nested controls", [] (auto& t)
      {
        sem_init (&once_sem, 0, 0);
        recursive_result = -1;
        inner_wait_result = -1;
        t.expect (mt::eq (pthread_once (&outer_once, outer_routine), 0))
            << "outer once";
        t.expect (mt::eq (recursive_result, 0)) << "recursive once";
        // A time out would show that the inner call was blocked by the outer
        // one.
        t.expect (mt::eq (inner_wait_result, 0))
            << "inner once did not wait for the outer";
        t.expect (mt::eq (inner_runs, 1)) << "inner ran";
        pthread_join (inner_thread, nullptr);
        sem_destroy (&once_sem);
      });
  }

  mt::static_suite ts_once_nested{ "Once - nested and cancelled", tr,
                                   check_once_nested };
} // namespace

// ----------------------------------------------------------------------------
