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
 * Functional tests of the read-write locks.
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
  // Destroyed by the test which uses it.
  pthread_rwlock_t static_rwlock = PTHREAD_RWLOCK_INITIALIZER;
  volatile int rw_progress = 0;

  // Takes the write lock of the static lock.
  void*
  rw_writer (void*)
  {
    rw_progress = 1;
    pthread_rwlock_wrlock (&static_rwlock);
    rw_progress = 2;
    pthread_rwlock_unlock (&static_rwlock);
    return nullptr;
  }

  // Tries to read from another thread, and stores the result.
  int try_read_result = -1;

  void*
  try_read_func (void*)
  {
    try_read_result = pthread_rwlock_tryrdlock (&static_rwlock);
    if (try_read_result == 0)
      {
        pthread_rwlock_unlock (&static_rwlock);
      }
    return nullptr;
  }

  // --------------------------------------------------------------------------

  void
  check_read_write_locks (mt::suite& ts)
  {
    // As for barriers, the only option of the attribute object is the sharing
    // between processes, which is not supported.
    ts.test ("Attributes", [] (auto& t)
      {
        pthread_rwlockattr_t attr;
        int v = -1;
        t.expect (mt::eq (pthread_rwlockattr_init (&attr), 0))
            << "rwlockattr_init";
        t.expect (mt::eq (pthread_rwlockattr_getpshared (&attr, &v), 0))
            << "rwlockattr_getpshared";
        t.expect (mt::eq (v, PTHREAD_PROCESS_PRIVATE)) << "pshared private";
        t.expect (mt::eq (
            pthread_rwlockattr_setpshared (&attr, PTHREAD_PROCESS_SHARED),
            ENOTSUP))
            << "pshared shared";
        pthread_rwlockattr_destroy (&attr);
      });

    // Read locks are shared: they can be taken repeatedly, exclude a writer,
    // and each of them must be released.
    ts.test ("Read", [] (auto& t)
      {
        pthread_rwlockattr_t attr;
        pthread_rwlockattr_init (&attr);
        pthread_rwlock_t rw;
        t.expect (mt::eq (pthread_rwlock_init (&rw, &attr), 0))
            << "rwlock_init";
        t.expect (mt::eq (pthread_rwlock_rdlock (&rw), 0)) << "rdlock";
        t.expect (mt::eq (pthread_rwlock_tryrdlock (&rw), 0))
            << "second rdlock";
        t.expect (mt::eq (pthread_rwlock_trywrlock (&rw), EBUSY))
            << "trywrlock while read";
        t.expect (mt::eq (pthread_rwlock_destroy (&rw), EBUSY))
            << "destroy while held";
        t.expect (mt::eq (pthread_rwlock_unlock (&rw), 0)) << "unlock 1";
        t.expect (mt::eq (pthread_rwlock_unlock (&rw), 0)) << "unlock 2";
        // All the locks were already released.
        t.expect (mt::eq (pthread_rwlock_unlock (&rw), EPERM))
            << "unlock not held";
        pthread_rwlock_destroy (&rw);
        pthread_rwlockattr_destroy (&attr);
      });

    // A write lock is exclusive, against both readers and writers; a destroyed
    // object must be rejected.
    ts.test ("Write", [] (auto& t)
      {
        pthread_rwlock_t rw;
        pthread_rwlock_init (&rw, nullptr);
        t.expect (mt::eq (pthread_rwlock_wrlock (&rw), 0)) << "wrlock";
        t.expect (mt::eq (pthread_rwlock_tryrdlock (&rw), EBUSY))
            << "tryrdlock while write";
        t.expect (mt::eq (pthread_rwlock_trywrlock (&rw), EBUSY))
            << "trywrlock while write";
        t.expect (mt::eq (pthread_rwlock_unlock (&rw), 0)) << "unlock write";
        t.expect (mt::eq (pthread_rwlock_destroy (&rw), 0))
            << "rwlock_destroy";
        t.expect (mt::eq (pthread_rwlock_rdlock (&rw), EINVAL))
            << "rdlock destroyed";
      });

    // The timed forms must give up, on both clocks, while the lock is held,
    // and succeed when it is free.
    ts.test ("Timeouts", [] (auto& t)
      {
        pthread_rwlock_t rw;
        pthread_rwlock_init (&rw, nullptr);
        pthread_rwlock_wrlock (&rw);
        timespec abstime;
        clock_gettime (CLOCK_REALTIME, &abstime);
        add_ms (abstime, 30);
        t.expect (
            mt::eq (pthread_rwlock_timedrdlock (&rw, &abstime), ETIMEDOUT))
            << "timedrdlock times out";
        clock_gettime (CLOCK_MONOTONIC, &abstime);
        add_ms (abstime, 30);
        t.expect (mt::eq (
            pthread_rwlock_clockwrlock (&rw, CLOCK_MONOTONIC, &abstime),
            ETIMEDOUT))
            << "clockwrlock times out";
        t.expect (mt::eq (pthread_rwlock_unlock (&rw), 0)) << "unlock write";

        clock_gettime (CLOCK_REALTIME, &abstime);
        add_ms (abstime, 30);
        t.expect (mt::eq (pthread_rwlock_timedwrlock (&rw, &abstime), 0))
            << "timedwrlock free";
        pthread_rwlock_unlock (&rw);
        pthread_rwlock_destroy (&rw);
      });

    // A statically initialised lock must work without pthread_rwlock_init(),
    // and a waiting writer must stop the new readers of the same priority. A
    // writer thread waits for the lock held by the test thread, and another
    // thread tries to read.
    ts.test ("Static initialiser", [] (auto& t)
      {
        t.expect (mt::eq (pthread_rwlock_rdlock (&static_rwlock), 0))
            << "static rdlock";
        rw_progress = 0;
        pthread_t th;
        pthread_create (&th, nullptr, rw_writer, nullptr);
        while (rw_progress == 0)
          {
            rtos::sysclock.sleep_for (1);
          }
        rtos::sysclock.sleep_for (20);
        // The value 1 shows that the writer did not get the lock.
        t.expect (mt::eq (rw_progress, 1)) << "writer waits";

        pthread_join (
            create_thread_at (t, current_priority (), try_read_func, nullptr),
            nullptr);
        // Writers must not be starved by new readers.
        t.expect (mt::eq (try_read_result, EBUSY))
            << "reader waits for the writer";
        pthread_rwlock_unlock (&static_rwlock);
        pthread_join (th, nullptr);
        t.expect (mt::eq (rw_progress, 2)) << "writer ran";
        t.expect (mt::eq (pthread_rwlock_destroy (&static_rwlock), 0))
            << "static destroy";
      });
  }

  mt::static_suite ts_read_write_locks{ "Read-write locks", tr,
                                        check_read_write_locks };
} // namespace

// ----------------------------------------------------------------------------
