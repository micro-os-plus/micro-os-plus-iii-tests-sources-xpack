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
 * Functional tests of the unnamed semaphores.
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
  sem_t shared_sem;
  volatile int sem_progress = 0;

  // Waits for the shared semaphore.
  void*
  sem_waiter (void*)
  {
    sem_progress = 1;
    int res = sem_wait (&shared_sem);
    sem_progress = (res == 0) ? 2 : -1;
    return nullptr;
  }

  // --------------------------------------------------------------------------

  void
  check_semaphores (mt::suite& ts)
  {
    // The counting behaviour of a semaphore, without any thread blocking: the
    // initial value, taking it, posting it, and the errors for an empty and
    // for a destroyed one.
    ts.test ("Count", [] (auto& t)
      {
        sem_t sem;
        int v = -1;

        t.expect (mt::eq (sem_init (&sem, 0, 1), 0)) << "sem_init";
        t.expect (mt::eq (sem_getvalue (&sem, &v), 0)) << "sem_getvalue";
        t.expect (mt::eq (v, 1)) << "initial value";
        t.expect (mt::eq (sem_trywait (&sem), 0)) << "sem_trywait";
        fails_with (t, sem_trywait (&sem) == -1, EAGAIN, "sem_trywait empty");
        t.expect (mt::eq (sem_post (&sem), 0)) << "sem_post";
        t.expect (mt::eq (sem_wait (&sem), 0)) << "sem_wait";
        t.expect (mt::eq (sem_destroy (&sem), 0)) << "sem_destroy";
        fails_with (t, sem_post (&sem) == -1, EINVAL, "sem_post destroyed");
      });

    // A wait on an empty semaphore must give up at the deadline, on both
    // clocks, and an invalid deadline must be refused.
    ts.test ("Timeout", [] (auto& t)
      {
        sem_t sem;
        sem_init (&sem, 0, 0);
        timespec abstime;
        clock_gettime (CLOCK_REALTIME, &abstime);
        add_ms (abstime, 30);
        timespec t1;
        timespec t2;
        clock_gettime (CLOCK_MONOTONIC, &t1);
        fails_with (t, sem_timedwait (&sem, &abstime) == -1, ETIMEDOUT,
                    "sem_timedwait times out");
        clock_gettime (CLOCK_MONOTONIC, &t2);
        // A little less than the 30 ms, since the two clocks are read
        // separately.
        t.expect (mt::ge (diff_ms (t2, t1), has_strict_timing ? 29 : 25))
            << "sem_timedwait waited";

        clock_gettime (CLOCK_MONOTONIC, &abstime);
        add_ms (abstime, 20);
        fails_with (t, sem_clockwait (&sem, CLOCK_MONOTONIC, &abstime) == -1,
                    ETIMEDOUT, "sem_clockwait times out");
        abstime.tv_nsec = -1;
        fails_with (t, sem_timedwait (&sem, &abstime) == -1, EINVAL,
                    "sem_timedwait invalid");
        sem_destroy (&sem);
      });

    // There is a single process, so a shared semaphore must be accepted, and
    // work as a private one.
    ts.test ("Process shared", [] (auto& t)
      {
        sem_t sem;
        t.expect (mt::eq (sem_init (&sem, 1, 1), 0)) << "sem_init pshared";
        t.expect (mt::eq (sem_trywait (&sem), 0)) << "sem_trywait pshared";
        t.expect (mt::eq (sem_destroy (&sem), 0)) << "sem_destroy pshared";
      });

    // The value of a semaphore is limited to SEM_VALUE_MAX; exceeding it must
    // be reported, both at the initialisation and when posting.
    ts.test ("Maximum value", [] (auto& t)
      {
        sem_t sem;
        fails_with (t, sem_init (&sem, 0, 40000) == -1, EINVAL,
                    "sem_init too large");

        sem_init (&sem, 0, SEM_VALUE_MAX);
        fails_with (t, sem_post (&sem) == -1, EOVERFLOW,
                    "sem_post at the maximum");
        sem_destroy (&sem);
      });

    // The main use of a semaphore: a thread which waits is blocked, and a post
    // releases it.
    ts.test ("Blocked thread", [] (auto& t)
      {
        sem_init (&shared_sem, 0, 0);
        sem_progress = 0;
        pthread_t th;
        pthread_create (&th, nullptr, sem_waiter, nullptr);
        while (sem_progress == 0)
          {
            rtos::sysclock.sleep_for (1);
          }
        rtos::sysclock.sleep_for (10);
        // The value 1 shows that the thread did not return from the wait.
        t.expect (mt::eq (sem_progress, 1)) << "waiter blocked";
        sem_post (&shared_sem);
        pthread_join (th, nullptr);
        t.expect (mt::eq (sem_progress, 2)) << "waiter woken";
        sem_destroy (&shared_sem);
      });
  }

  mt::static_suite ts_semaphores{ "Semaphores", tr, check_semaphores };
} // namespace

// ----------------------------------------------------------------------------
