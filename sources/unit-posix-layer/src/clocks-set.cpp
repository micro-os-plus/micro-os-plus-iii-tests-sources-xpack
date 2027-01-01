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
 * Functional tests of the waits and of the timers while the realtime clock
 * is set.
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
  // The seconds by which the helper thread moves CLOCK_REALTIME.
  int clock_step = 0;

  void
  set_clock_by (int seconds)
  {
    timespec ts{};
    clock_gettime (CLOCK_REALTIME, &ts);
    ts.tv_sec += seconds;
    clock_settime (CLOCK_REALTIME, &ts);
  }

  void*
  step_clock (void*)
  {
    rtos::sysclock.sleep_for (30 * rtos::clock_systick::frequency_hz / 1000);
    set_clock_by (clock_step);
    return nullptr;
  }

  enum class wait_kind
  {
    semaphore,
    mutex,
    condition,
    rwlock,
    sleep
  };

  // Wait until `seconds` from now, on CLOCK_REALTIME, while the clock is
  // moved by `step` seconds; return the milliseconds which the wait took.
  int
  wait_while_clock_set (wait_kind kind, int seconds, int step, int expected,
                        mt::test_case& t)
  {
    sem_t sem;
    sem_init (&sem, 0, 0);
    pthread_mutex_t mutex = PTHREAD_MUTEX_INITIALIZER;
    pthread_cond_t cond = PTHREAD_COND_INITIALIZER;
    pthread_rwlock_t rw = PTHREAD_RWLOCK_INITIALIZER;
    if (kind == wait_kind::mutex || kind == wait_kind::condition)
      {
        pthread_mutex_lock (&mutex);
      }
    if (kind == wait_kind::rwlock)
      {
        pthread_rwlock_rdlock (&rw);
      }

    clock_step = step;
    pthread_t th{};
    pthread_create (&th, nullptr, step_clock, nullptr);
    timespec abstime{};
    clock_gettime (CLOCK_REALTIME, &abstime);
    abstime.tv_sec += seconds;
    const auto start = rtos::sysclock.now ();

    int res = 0;
    if (kind == wait_kind::semaphore)
      {
        res = sem_timedwait (&sem, &abstime) == 0 ? 0 : errno;
      }
    else if (kind == wait_kind::mutex)
      {
        // A mutex which is not recursive, locked by the caller.
        res = pthread_mutex_timedlock (&mutex, &abstime);
      }
    else if (kind == wait_kind::condition)
      {
        res = pthread_cond_timedwait (&cond, &mutex, &abstime);
      }
    else if (kind == wait_kind::rwlock)
      {
        res = pthread_rwlock_timedwrlock (&rw, &abstime);
      }
    else
      {
        // Returns zero when the time is reached.
        res = clock_nanosleep (CLOCK_REALTIME, TIMER_ABSTIME, &abstime,
                               nullptr);
      }

    const std::uint64_t ticks = rtos::sysclock.now () - start;
    pthread_join (th, nullptr);
    set_clock_by (-step);
    // A forward step ends the absolute waits with ETIMEDOUT, except
    // clock_nanosleep(), for which reaching the time is success.
    t.expect (mt::eq (res, expected)) << "wait while the clock is set";

    if (kind == wait_kind::mutex || kind == wait_kind::condition)
      {
        pthread_mutex_unlock (&mutex);
      }
    if (kind == wait_kind::rwlock)
      {
        pthread_rwlock_unlock (&rw);
      }
    pthread_rwlock_destroy (&rw);
    pthread_cond_destroy (&cond);
    pthread_mutex_destroy (&mutex);
    sem_destroy (&sem);
    return static_cast<int> (ticks * 1000 / rtos::clock_systick::frequency_hz);
  }

  // --------------------------------------------------------------------------

  // Regression: the absolute waits and timers did not follow the changes of
  // CLOCK_REALTIME, and time() ignored them.

  // Forward, past the deadline: the wait ends at once.
  void
  check_set_forward (mt::test_case& t, wait_kind kind)
  {
    saved_realtime saved;
    const int ms = wait_while_clock_set (
        kind, 3, 1000, kind == wait_kind::sleep ? 0 : ETIMEDOUT, t);
    // The deadline is 3 s away, and the clock is moved past it after 30 ms.
    t.expect (mt::le (ms, has_strict_timing ? 30 + max_late_ms : 1000))
        << "expired when the clock was set forward";
  }

  // Backwards: the deadline is later.
  void
  check_set_back (mt::test_case& t)
  {
    saved_realtime saved;
    const int ms
        = wait_while_clock_set (wait_kind::semaphore, 1, -1, ETIMEDOUT, t);
    // The deadline, 1 s away, is moved 1 s further.
    t.expect (mt::ge (ms, has_strict_timing ? 1990 : 1500))
        << "delayed when the clock was set back";
  }

  void
  check_clocks_set (mt::suite& ts)
  {
    // POSIX requires an absolute wait on CLOCK_REALTIME to expire when the
    // clock reaches the deadline, also when the clock is set. Each of the
    // following cases blocks in one function, while another thread moves the
    // clock forward.
    ts.test ("Forward, semaphore", check_set_forward, wait_kind::semaphore);
    // As above, for pthread_mutex_timedlock().
    ts.test ("Forward, mutex", check_set_forward, wait_kind::mutex);
    // As above, for pthread_cond_timedwait().
    ts.test ("Forward, condition variable", check_set_forward,
             wait_kind::condition);
    // As above, for pthread_rwlock_timedwrlock().
    ts.test ("Forward, read-write lock", check_set_forward, wait_kind::rwlock);
    // As above, for an absolute clock_nanosleep().
    ts.test ("Forward, sleep", check_set_forward, wait_kind::sleep);
    // The opposite direction: with the clock moved backwards, the wait must
    // not end at the original time.
    ts.test ("Back, semaphore", check_set_back);

    // Absolute timers must follow the changes of the clock, and relative ones
    // must not. One of each is armed for 100 s, and the clock is then moved by
    // 90 s, and by 20 s more.
    ts.test ("Timers", [] (auto& t)
      {
        saved_realtime saved;
        sigevent sev = {};
        sev.sigev_notify = SIGEV_NONE;
        timer_t absolute;
        timer_t relative;
        timer_create (CLOCK_REALTIME, &sev, &absolute);
        timer_create (CLOCK_REALTIME, &sev, &relative);
        itimerspec its{};
        clock_gettime (CLOCK_REALTIME, &its.it_value);
        its.it_value.tv_sec += 100;
        timer_settime (absolute, TIMER_ABSTIME, &its, nullptr);
        its.it_value = { 100, 0 };
        timer_settime (relative, 0, &its, nullptr);

        set_clock_by (90);
        itimerspec cur{};
        timer_gettime (absolute, &cur);
        // The 100 s deadline is 10 s away. The expression reports the actual
        // value if it is out of range.
        t.expect (
            mt::eq ((cur.it_value.tv_sec >= 8 && cur.it_value.tv_sec <= 10)
                        ? 0
                        : static_cast<int> (cur.it_value.tv_sec),
                    0))
            << "absolute timer moved";
        timer_gettime (relative, &cur);
        // The interval is still almost entirely pending.
        t.expect (mt::ge (cur.it_value.tv_sec, 98))
            << "relative timer not moved";

        set_clock_by (20);
        rtos::sysclock.sleep_for (5);
        timer_gettime (absolute, &cur);
        // The clock passed the deadline, so both fields read zero.
        t.expect (mt::eq (cur.it_value.tv_sec, 0)) << "absolute timer expired";
        t.expect (mt::eq (cur.it_value.tv_nsec, 0))
            << "absolute timer expired";
        set_clock_by (-110);
        timer_delete (absolute);
        timer_delete (relative);
      });

#if defined(OS_IS_CROSS_BUILD)
    // time() and gettimeofday() must report the same time as CLOCK_REALTIME,
    // after it is set.
    ts.test ("Functions of the C library", [] (auto& t)
      {
        saved_realtime saved;
        const timespec then{ 1700000000, 0 };
        clock_settime (CLOCK_REALTIME, &then);
        const time_t seconds = time (nullptr);
        // A margin of 2 s is allowed for the time elapsed since the clock was
        // set.
        t.expect (mt::ge (seconds, 1700000000))
            << "time() after clock_settime()";
        t.expect (mt::le (seconds, 1700000002))
            << "time() after clock_settime()";
        timeval tv{};
        gettimeofday (&tv, nullptr);
        t.expect (mt::ge (tv.tv_sec, 1700000000))
            << "gettimeofday() after clock_settime()";
        t.expect (mt::le (tv.tv_sec, 1700000002))
            << "gettimeofday() after clock_settime()";
      });
#endif // defined(OS_IS_CROSS_BUILD)
  }

  mt::static_suite ts_clocks_set{ "Clocks - set while waiting", tr,
                                  check_clocks_set };
} // namespace

// ----------------------------------------------------------------------------
