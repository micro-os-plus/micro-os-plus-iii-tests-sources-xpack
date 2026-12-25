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
 * Functional tests of the timed locks of the mutexes.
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

  // Locks the shared mutex, and releases it after 300 ms.
  void*
  hold_func (void*)
  {
    pthread_mutex_lock (&shared_mutex);
    shared_progress = 1;
    rtos::sysclock.sleep_for (300);
    pthread_mutex_unlock (&shared_mutex);
    return nullptr;
  }

#pragma GCC diagnostic push
#if defined(__clang__) // Clang only.
#pragma clang diagnostic ignored "-Wpadded"
#elif defined(__GNUC__) // GCC only, since Clang is handled above.
#pragma GCC diagnostic ignored "-Wpadded"
#endif // defined(__clang__)
  // The shared mutex, held for 300 ms by a thread above the current one,
  // which runs at once.
  struct held_mutex
  {
    held_mutex ()
    {
      pthread_mutex_init (&shared_mutex, nullptr);
      shared_progress = 0;
      rtos::thread::attributes attr;
      attr.th_priority = rtos::thread::priority::above_normal;
      th = new (storage)
          rtos::thread{ "th-posix-hold", hold_func, nullptr, attr };
      while (shared_progress != 1)
        {
          rtos::sysclock.sleep_for (1);
        }
    }

    held_mutex (const held_mutex&) = delete;
    held_mutex (held_mutex&&) = delete;
    held_mutex&
    operator= (const held_mutex&)
        = delete;
    held_mutex&
    operator= (held_mutex&&)
        = delete;

    ~held_mutex ()
    {
      th->join ();
      th->~thread ();
      pthread_mutex_destroy (&shared_mutex);
    }

    alignas (rtos::thread) unsigned char storage[sizeof (rtos::thread)];
    rtos::thread* th;
  };
#pragma GCC diagnostic pop

  // --------------------------------------------------------------------------

  void
  check_mutexes_timed (mt::suite& ts)
  {
    // POSIX requires a timed lock of a free mutex to succeed without looking
    // at the deadline.
    ts.test ("Not locked, deadline in the past", [] (auto& t)
      {
        timespec abstime;
        pthread_mutex_init (&shared_mutex, nullptr);

        // Not locked: succeeds at once, even with a deadline in the past.
        abstime.tv_sec = 0;
        abstime.tv_nsec = 0;
        t.expect (
            mt::eq (pthread_mutex_timedlock (&shared_mutex, &abstime), 0))
            << "timedlock, free, past deadline";
        pthread_mutex_unlock (&shared_mutex);
        pthread_mutex_destroy (&shared_mutex);
      });

    // A timed lock of a mutex held by another thread must give up at the
    // deadline, neither earlier nor much later.
    ts.test ("Timeout", [] (auto& t)
      {
        held_mutex held;
        timespec abstime;
        timespec after;

        clock_gettime (CLOCK_REALTIME, &abstime);
        add_ms (abstime, 20);
        int res = pthread_mutex_timedlock (&shared_mutex, &abstime);
        clock_gettime (CLOCK_REALTIME, &after);

        t.expect (mt::eq (res, ETIMEDOUT)) << "result";
        t.expect (mt::ge (diff_ms (after, abstime), 0))
            << "not earlier than the deadline";
        // The upper limit allows for a loaded host.
        t.expect (mt::lt (diff_ms (after, abstime), 100))
            << "not much later than the deadline";
      });

    // A timed lock must return as soon as the mutex is released; the holder
    // keeps it for 300 ms, and the deadline is 5 s away.
    ts.test ("Released before the deadline", [] (auto& t)
      {
        held_mutex held;
        timespec now;
        timespec abstime;
        timespec after;

        clock_gettime (CLOCK_REALTIME, &now);
        abstime = now;
        add_ms (abstime, 5000);
        int res = pthread_mutex_timedlock (&shared_mutex, &abstime);
        clock_gettime (CLOCK_REALTIME, &after);
        pthread_mutex_unlock (&shared_mutex);

        t.expect (mt::eq (res, 0)) << "result";
        // A shorter time would show that the lock succeeded while the mutex
        // was still held.
        t.expect (mt::ge (diff_ms (after, now), 100))
            << "waited for the holder";
      });

    // A negative number of nanoseconds is invalid, and must be reported if the
    // function would have to wait. Here another thread holds the mutex.
    ts.test ("Invalid deadline", [] (auto& t)
      {
        held_mutex held;
        timespec abstime = { 1, -1 };
        t.expect (
            mt::eq (pthread_mutex_timedlock (&shared_mutex, &abstime), EINVAL))
            << "result";
      });

    // pthread_mutex_clocklock() accepts a deadline on the monotonic clock,
    // which needs a separate conversion.
    ts.test ("Timeout, monotonic clock", [] (auto& t)
      {
        held_mutex held;
        timespec abstime;
        clock_gettime (CLOCK_MONOTONIC, &abstime);
        add_ms (abstime, 20);
        t.expect (mt::eq (
            pthread_mutex_clocklock (&shared_mutex, CLOCK_MONOTONIC, &abstime),
            ETIMEDOUT))
            << "result";
      });
  }

  mt::static_suite ts_mutexes_timed{ "Mutexes - timed locks", tr,
                                     check_mutexes_timed };
} // namespace

// ----------------------------------------------------------------------------
