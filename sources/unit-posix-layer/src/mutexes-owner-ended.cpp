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
 * Functional tests of the mutexes whose owner ended without unlocking
 * them: the robust ones, and those which remain locked.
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
  pthread_mutex_t shared_mutex;
  volatile int shared_progress = 0;

  // Locks the shared mutex, and terminates without unlocking it.
  void*
  die_func (void*)
  {
    shared_progress = pthread_mutex_lock (&shared_mutex);
    return nullptr;
  }

  // Lock the mutex, keep it for a while, and end without unlocking it.
  void*
  end_owning (void* arg)
  {
    pthread_mutex_lock (static_cast<pthread_mutex_t*> (arg));
    rtos::sysclock.sleep_for (20 * rtos::clock_systick::frequency_hz / 1000);
    return nullptr;
  }

  // The shared mutex, robust, whose owner terminated while holding it.
  void
  create_abandoned_robust_mutex (void)
  {
    pthread_mutexattr_t attr;
    pthread_mutexattr_init (&attr);
    pthread_mutexattr_setrobust (&attr, PTHREAD_MUTEX_ROBUST);
    pthread_mutex_init (&shared_mutex, &attr);
    pthread_mutexattr_destroy (&attr);

    shared_progress = -1;
    rtos::thread::attributes tattr;
    tattr.th_priority = rtos::thread::priority::above_normal;
    rtos::thread th{ "th-posix-die", die_func, nullptr, tattr };
    th.join ();
  }

  // --------------------------------------------------------------------------

  // Regression: a mutex which is not robust was unlocked when its owner was
  // killed, or, in the release builds, ended while holding it, and the debug
  // builds failed an assertion.
  void
  check_stalled (mt::test_case& t, int type)
  {
    pthread_mutex_t m;
    pthread_mutexattr_t attr;
    pthread_mutexattr_init (&attr);
    pthread_mutexattr_settype (&attr, type);
    pthread_mutex_init (&m, &attr);
    pthread_mutexattr_destroy (&attr);

    pthread_t th{};
    pthread_create (&th, nullptr, end_owning, &m);
    // Wait until the thread owns the mutex, then wait for the mutex
    // while the owner ends.
    rtos::sysclock.sleep_for (5 * rtos::clock_systick::frequency_hz / 1000);
    timespec abstime;
    clock_gettime (CLOCK_REALTIME, &abstime);
    add_ms (abstime, 60);
    // The main thread is waiting when the owner ends; the mutex must not be
    // handed over to it, so the timed lock expires.
    t.expect (mt::eq (pthread_mutex_timedlock (&m, &abstime), ETIMEDOUT))
        << "wait while the owner ends";
    pthread_join (th, nullptr);
    // A mutex which is not robust remains locked for ever, by a thread which
    // no longer exists.
    t.expect (mt::eq (pthread_mutex_trylock (&m), EBUSY))
        << "trylock after the owner ended";
    t.expect (mt::eq (pthread_mutex_unlock (&m), EPERM))
        << "unlock after the owner ended";
    t.expect (mt::eq (pthread_mutex_destroy (&m), 0))
        << "destroy after the owner ended";
  }

  // --------------------------------------------------------------------------

  void
  check_mutexes_owner_ended (mt::suite& ts)
  {
    // pthread_mutex_consistent() is meaningful only for the owner of a robust
    // mutex whose previous owner terminated; otherwise it must fail.
    ts.test ("Robust, consistent() without a dead owner", [] (auto& t)
      {
        pthread_mutexattr_t attr;
        pthread_mutexattr_init (&attr);
        pthread_mutexattr_setrobust (&attr, PTHREAD_MUTEX_ROBUST);
        pthread_mutex_init (&shared_mutex, &attr);
        t.expect (mt::eq (pthread_mutex_consistent (&shared_mutex), EINVAL))
            << "consistent, not locked";
        pthread_mutex_destroy (&shared_mutex);
        pthread_mutexattr_destroy (&attr);
      });

    // The recovery of a robust mutex: the next thread which locks it is told
    // that the owner died, and, after pthread_mutex_consistent(), the mutex
    // works normally again. A thread is used to abandon it.
    ts.test ("Robust, made consistent", [] (auto& t)
      {
        create_abandoned_robust_mutex ();
        t.expect (mt::eq (shared_progress, 0)) << "owner locked";
        t.expect (mt::eq (pthread_mutex_lock (&shared_mutex), EOWNERDEAD))
            << "lock reports the dead owner";
        t.expect (mt::eq (pthread_mutex_consistent (&shared_mutex), 0))
            << "consistent";
        t.expect (mt::eq (pthread_mutex_unlock (&shared_mutex), 0))
            << "unlock";
        t.expect (mt::eq (pthread_mutex_lock (&shared_mutex), 0))
            << "lock again";
        t.expect (mt::eq (pthread_mutex_unlock (&shared_mutex), 0))
            << "unlock again";
        t.expect (mt::eq (pthread_mutex_consistent (&shared_mutex), EINVAL))
            << "consistent, healthy";
        pthread_mutex_destroy (&shared_mutex);
      });

    // If the new owner unlocks without making the state consistent, the
    // protected data cannot be trusted, and the mutex must become unusable.
    ts.test ("Robust, not recoverable", [] (auto& t)
      {
        create_abandoned_robust_mutex ();
        t.expect (mt::eq (pthread_mutex_lock (&shared_mutex), EOWNERDEAD))
            << "lock reports the dead owner, again";
        // The error is reported only by the next functions.
        t.expect (mt::eq (pthread_mutex_unlock (&shared_mutex), 0))
            << "unlock, not consistent";
        t.expect (mt::eq (pthread_mutex_lock (&shared_mutex), ENOTRECOVERABLE))
            << "not recoverable";
        t.expect (mt::eq (pthread_mutex_unlock (&shared_mutex), EPERM))
            << "unlock unrecoverable";
        pthread_mutex_destroy (&shared_mutex);
      });

    // A mutex which is not robust must remain locked when its owner ends. A
    // thread ends while it owns the mutex, and while another one waits for it.
    // The test is repeated for the three types.
    ts.test ("Stalled, normal", check_stalled, PTHREAD_MUTEX_NORMAL);
    // As above, for an error checking mutex.
    ts.test ("Stalled, error checking", check_stalled,
             PTHREAD_MUTEX_ERRORCHECK);
    // As above, for a recursive mutex.
    ts.test ("Stalled, recursive", check_stalled, PTHREAD_MUTEX_RECURSIVE);
  }

  mt::static_suite ts_mutexes_owner_ended{ "Mutexes - owner ended", tr,
                                           check_mutexes_owner_ended };
} // namespace

// ----------------------------------------------------------------------------
