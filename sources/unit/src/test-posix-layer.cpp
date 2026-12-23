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
 * Functional tests of the POSIX layer, written with the standard names.
 */

#if defined(OS_USE_OS_APP_CONFIG_H)
#include <cmsis-plus/os-app-config.h>
#endif

#include <cmsis-plus/rtos/os.h>

#include <cerrno>
#include <cstdio>

#include <test-unit.h>

#if defined(OS_IS_CROSS_BUILD)
// The headers of the layer define the standard names; the xcdl component of
// the test depends on the one with their folder.
#include <pthread.h>
#else
// On a host, the C library defines the standard names, so they are mapped
// to the prefixed ones, with a header which must come after all the system
// headers.
#include <cmsis-plus/posix-layer/redefinitions.h>
#endif

// ----------------------------------------------------------------------------

#if defined(__clang__)
#pragma clang diagnostic ignored "-Wc++98-compat"
#pragma clang diagnostic ignored "-Wunsafe-buffer-usage"
#if (__clang_major__ >= 20)
#pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
#endif // (__clang_major__ >= 20)
#endif

// ----------------------------------------------------------------------------

using namespace os;

// ----------------------------------------------------------------------------

namespace
{
  const char* test_name = "Unit POSIX layer";

  pthread_mutex_t static_mutex = PTHREAD_MUTEX_INITIALIZER;

  pthread_mutex_t shared_mutex;
  volatile int shared_progress = 0;

  // Check one result; return the number of failures.
  int
  check (const char* what, int res, int expected)
  {
    if (res != expected)
      {
        printf ("%s - %s: returned %d, expected %d\n", test_name, what, res,
                expected);
        return 1;
      }
    return 0;
  }

  // Locks the shared mutex, which blocks until the main thread unlocks it.
  void*
  blocked_func (void*)
  {
    shared_progress = 1;
    int res = pthread_mutex_lock (&shared_mutex);
    shared_progress = (res == 0) ? 2 : -1;
    pthread_mutex_unlock (&shared_mutex);
    return nullptr;
  }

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

  int
  test_attributes (void)
  {
    int failures = 0;
    pthread_mutexattr_t attr;
    int v = -1;

    failures += check ("attr init", pthread_mutexattr_init (&attr), 0);
    failures
        += check ("attr gettype", pthread_mutexattr_gettype (&attr, &v), 0);
    failures += check ("default type", v, PTHREAD_MUTEX_DEFAULT);
    failures += check ("attr getprotocol",
                       pthread_mutexattr_getprotocol (&attr, &v), 0);
    failures += check ("default protocol", v, PTHREAD_PRIO_NONE);

    failures += check (
        "settype recursive",
        pthread_mutexattr_settype (&attr, PTHREAD_MUTEX_RECURSIVE), 0);
    pthread_mutexattr_gettype (&attr, &v);
    failures += check ("type recursive", v, PTHREAD_MUTEX_RECURSIVE);
    failures += check ("settype invalid",
                       pthread_mutexattr_settype (&attr, 99), EINVAL);
    failures += check (
        "setprotocol inherit",
        pthread_mutexattr_setprotocol (&attr, PTHREAD_PRIO_INHERIT), 0);
    pthread_mutexattr_getprotocol (&attr, &v);
    failures += check ("protocol inherit", v, PTHREAD_PRIO_INHERIT);
    failures += check ("setprotocol invalid",
                       pthread_mutexattr_setprotocol (&attr, 99), EINVAL);
    failures += check ("attr null", pthread_mutexattr_init (nullptr), EINVAL);
    failures += check ("attr destroy", pthread_mutexattr_destroy (&attr), 0);
    return failures;
  }

  int
  test_normal (void)
  {
    int failures = 0;
    pthread_mutex_t m;

    failures += check ("init", pthread_mutex_init (&m, nullptr), 0);
    failures += check ("lock", pthread_mutex_lock (&m), 0);
    failures += check ("trylock, locked", pthread_mutex_trylock (&m), EBUSY);
    failures += check ("destroy, locked", pthread_mutex_destroy (&m), EBUSY);
    failures += check ("unlock", pthread_mutex_unlock (&m), 0);
    failures += check ("trylock", pthread_mutex_trylock (&m), 0);
    failures += check ("unlock", pthread_mutex_unlock (&m), 0);
    failures += check ("destroy", pthread_mutex_destroy (&m), 0);
    failures += check ("lock, destroyed", pthread_mutex_lock (&m), EINVAL);
    failures += check ("lock, null", pthread_mutex_lock (nullptr), EINVAL);
    return failures;
  }

  int
  test_types (void)
  {
    int failures = 0;
    pthread_mutexattr_t attr;
    pthread_mutex_t m;

    pthread_mutexattr_init (&attr);
    pthread_mutexattr_settype (&attr, PTHREAD_MUTEX_ERRORCHECK);
    pthread_mutex_init (&m, &attr);
    failures += check ("errorcheck lock", pthread_mutex_lock (&m), 0);
    failures += check ("errorcheck relock", pthread_mutex_lock (&m), EDEADLK);
    failures += check ("errorcheck unlock", pthread_mutex_unlock (&m), 0);
    failures
        += check ("errorcheck unlock again", pthread_mutex_unlock (&m), EPERM);
    pthread_mutex_destroy (&m);

    pthread_mutexattr_settype (&attr, PTHREAD_MUTEX_RECURSIVE);
    pthread_mutex_init (&m, &attr);
    failures += check ("recursive lock 1", pthread_mutex_lock (&m), 0);
    failures += check ("recursive lock 2", pthread_mutex_lock (&m), 0);
    failures += check ("recursive trylock 3", pthread_mutex_trylock (&m), 0);
    failures += check ("recursive unlock 3", pthread_mutex_unlock (&m), 0);
    failures += check ("recursive unlock 2", pthread_mutex_unlock (&m), 0);
    failures += check ("recursive destroy, locked", pthread_mutex_destroy (&m),
                       EBUSY);
    failures += check ("recursive unlock 1", pthread_mutex_unlock (&m), 0);
    failures += check ("recursive destroy", pthread_mutex_destroy (&m), 0);

    pthread_mutexattr_setprotocol (&attr, PTHREAD_PRIO_INHERIT);
    pthread_mutex_init (&m, &attr);
    failures += check ("inherit lock", pthread_mutex_lock (&m), 0);
    failures += check ("inherit unlock", pthread_mutex_unlock (&m), 0);
    pthread_mutex_destroy (&m);
    pthread_mutexattr_destroy (&attr);
    return failures;
  }

  int
  test_static (void)
  {
    int failures = 0;

    failures += check ("static lock", pthread_mutex_lock (&static_mutex), 0);
    failures += check ("static trylock", pthread_mutex_trylock (&static_mutex),
                       EBUSY);
    failures
        += check ("static unlock", pthread_mutex_unlock (&static_mutex), 0);
    failures
        += check ("static destroy", pthread_mutex_destroy (&static_mutex), 0);
    return failures;
  }

  // The difference between two times, in milliseconds.
  long
  diff_ms (const timespec& a, const timespec& b)
  {
    return static_cast<long> ((a.tv_sec - b.tv_sec) * 1000
                              + (a.tv_nsec - b.tv_nsec) / 1000000);
  }

  int
  test_clocks (void)
  {
    int failures = 0;
    timespec t1;
    timespec t2;
    timespec res;

    failures += check ("gettime monotonic",
                       clock_gettime (CLOCK_MONOTONIC, &t1), 0);
    failures += check ("getres", clock_getres (CLOCK_MONOTONIC, &res), 0);
    failures += check ("resolution is positive",
                       (res.tv_sec > 0 || res.tv_nsec > 0) ? 0 : 1, 0);
    rtos::sysclock.sleep_for (20);
    clock_gettime (CLOCK_MONOTONIC, &t2);
    long d = diff_ms (t2, t1);
    failures += check ("monotonic advances", (d >= 19 && d < 200) ? 0 : 1, 0);

    failures += check ("gettime invalid",
                       clock_gettime (static_cast<clockid_t> (99), &t1) == -1
                           && errno == EINVAL,
                       1);
    failures += check (
        "settime monotonic",
        clock_settime (CLOCK_MONOTONIC, &t1) == -1 && errno == EINVAL, 1);

    // Set the time of the day, and read it back.
    timespec set = { 1000000, 500000000 };
    failures
        += check ("settime realtime", clock_settime (CLOCK_REALTIME, &set), 0);
    clock_gettime (CLOCK_REALTIME, &t1);
    failures
        += check ("realtime seconds",
                  (t1.tv_sec == 1000000 || t1.tv_sec == 1000001) ? 0 : 1, 0);
    timespec bad = { 1, 1000000000 };
    failures += check (
        "settime invalid nsec",
        clock_settime (CLOCK_REALTIME, &bad) == -1 && errno == EINVAL, 1);
    return failures;
  }

  // Add milliseconds to a time.
  void
  add_ms (timespec& t, long ms)
  {
    t.tv_sec += ms / 1000;
    t.tv_nsec += (ms % 1000) * 1000000;
    if (t.tv_nsec >= 1000000000)
      {
        t.tv_nsec -= 1000000000;
        ++t.tv_sec;
      }
  }

  // Wait until the holder thread owns the shared mutex.
  void
  wait_holder (void)
  {
    while (shared_progress != 1)
      {
        rtos::sysclock.sleep_for (1);
      }
  }

  int
  test_timedlock (void)
  {
    int failures = 0;
    timespec now;
    timespec abstime;
    timespec after;

    pthread_mutex_init (&shared_mutex, nullptr);

    // Not locked: succeeds at once, even with a deadline in the past.
    abstime.tv_sec = 0;
    abstime.tv_nsec = 0;
    failures += check ("timedlock, free, past deadline",
                       pthread_mutex_timedlock (&shared_mutex, &abstime), 0);
    pthread_mutex_unlock (&shared_mutex);

    // Above the current thread, so that it runs at once.
    rtos::thread::attributes attr;
    attr.th_priority = rtos::thread::priority::above_normal;

    // A mutex held by another thread for 300 ms.
    shared_progress = 0;
    rtos::thread th{ "th-posix-hold", hold_func, nullptr, attr };
    wait_holder ();

    clock_gettime (CLOCK_REALTIME, &now);
    abstime = now;
    add_ms (abstime, 20);
    failures += check ("timedlock times out",
                       pthread_mutex_timedlock (&shared_mutex, &abstime),
                       ETIMEDOUT);
    clock_gettime (CLOCK_REALTIME, &after);
    failures += check ("not earlier than the deadline",
                       diff_ms (after, abstime) >= 0 ? 0 : 1, 0);
    failures += check ("not much later than the deadline",
                       diff_ms (after, abstime) < 100 ? 0 : 1, 0);

    // The holder releases the mutex before this deadline.
    clock_gettime (CLOCK_REALTIME, &now);
    abstime = now;
    add_ms (abstime, 5000);
    failures += check ("timedlock succeeds before the deadline",
                       pthread_mutex_timedlock (&shared_mutex, &abstime), 0);
    clock_gettime (CLOCK_REALTIME, &after);
    failures += check ("waited for the holder",
                       diff_ms (after, now) >= 100 ? 0 : 1, 0);
    pthread_mutex_unlock (&shared_mutex);
    th.join ();

    // An invalid deadline, with the mutex locked by another thread.
    shared_progress = 0;
    rtos::thread th2{ "th-posix-hold2", hold_func, nullptr, attr };
    wait_holder ();
    abstime.tv_sec = 1;
    abstime.tv_nsec = -1;
    failures
        += check ("timedlock, invalid deadline",
                  pthread_mutex_timedlock (&shared_mutex, &abstime), EINVAL);
    th2.join ();

    // The monotonic clock.
    shared_progress = 0;
    rtos::thread th3{ "th-posix-hold3", hold_func, nullptr, attr };
    wait_holder ();
    clock_gettime (CLOCK_MONOTONIC, &now);
    abstime = now;
    add_ms (abstime, 20);
    failures += check (
        "clocklock, monotonic, times out",
        pthread_mutex_clocklock (&shared_mutex, CLOCK_MONOTONIC, &abstime),
        ETIMEDOUT);
    th3.join ();

    pthread_mutex_destroy (&shared_mutex);
    return failures;
  }

  // Locks the shared mutex, and terminates without unlocking it.
  void*
  die_func (void*)
  {
    shared_progress = pthread_mutex_lock (&shared_mutex);
    return nullptr;
  }

  // Locks the shared mutex; the result is in shared_progress.
  void*
  lock_result_func (void*)
  {
    int res = pthread_mutex_lock (&shared_mutex);
    shared_progress = res == 0 ? 100 : res;
    if (res == 0)
      {
        pthread_mutex_unlock (&shared_mutex);
      }
    return nullptr;
  }

  int
  test_robust (void)
  {
    int failures = 0;
    pthread_mutexattr_t attr;
    int v = -1;

    pthread_mutexattr_init (&attr);
    failures += check ("attr getrobust",
                       pthread_mutexattr_getrobust (&attr, &v), 0);
    failures += check ("default robustness", v, PTHREAD_MUTEX_STALLED);
    failures += check ("attr setrobust invalid",
                       pthread_mutexattr_setrobust (&attr, 5), EINVAL);
    failures += check (
        "attr setrobust",
        pthread_mutexattr_setrobust (&attr, PTHREAD_MUTEX_ROBUST), 0);
    pthread_mutexattr_getrobust (&attr, &v);
    failures += check ("robustness set", v, PTHREAD_MUTEX_ROBUST);

    rtos::thread::attributes tattr;
    tattr.th_priority = rtos::thread::priority::above_normal;

    // The owner terminates while holding the mutex.
    pthread_mutex_init (&shared_mutex, &attr);
    failures += check ("consistent, not locked",
                       pthread_mutex_consistent (&shared_mutex), EINVAL);
    shared_progress = -1;
    {
      rtos::thread th{ "th-posix-die", die_func, nullptr, tattr };
      th.join ();
    }
    failures += check ("owner locked", shared_progress, 0);
    failures += check ("lock reports the dead owner",
                       pthread_mutex_lock (&shared_mutex), EOWNERDEAD);
    failures
        += check ("consistent", pthread_mutex_consistent (&shared_mutex), 0);
    failures += check ("unlock", pthread_mutex_unlock (&shared_mutex), 0);
    failures += check ("lock again", pthread_mutex_lock (&shared_mutex), 0);
    failures
        += check ("unlock again", pthread_mutex_unlock (&shared_mutex), 0);
    failures += check ("consistent, healthy",
                       pthread_mutex_consistent (&shared_mutex), EINVAL);
    pthread_mutex_destroy (&shared_mutex);

    // The new owner does not make the state consistent.
    pthread_mutex_init (&shared_mutex, &attr);
    {
      rtos::thread th{ "th-posix-die2", die_func, nullptr, tattr };
      th.join ();
    }
    failures += check ("lock reports the dead owner, again",
                       pthread_mutex_lock (&shared_mutex), EOWNERDEAD);
    pthread_mutex_unlock (&shared_mutex);
    failures += check ("not recoverable", pthread_mutex_lock (&shared_mutex),
                       ENOTRECOVERABLE);
    pthread_mutex_destroy (&shared_mutex);

    pthread_mutexattr_destroy (&attr);
    return failures;
  }

  int
  test_prioceiling (void)
  {
    int failures = 0;
    pthread_mutexattr_t attr;
    int v = -1;
    const int ceiling = static_cast<int> (rtos::thread::priority::high);

    pthread_mutexattr_init (&attr);
    failures += check ("attr getprioceiling",
                       pthread_mutexattr_getprioceiling (&attr, &v), 0);
    failures += check ("default ceiling", v,
                       static_cast<int> (rtos::thread::priority::highest));
    failures
        += check ("attr setprioceiling, too low",
                  pthread_mutexattr_setprioceiling (
                      &attr, static_cast<int> (rtos::thread::priority::idle)),
                  EINVAL);
    failures
        += check ("attr setprioceiling, too high",
                  pthread_mutexattr_setprioceiling (
                      &attr, static_cast<int> (rtos::thread::priority::isr)),
                  EINVAL);
    failures += check ("attr setprioceiling",
                       pthread_mutexattr_setprioceiling (&attr, ceiling), 0);
    pthread_mutexattr_getprioceiling (&attr, &v);
    failures += check ("ceiling set", v, ceiling);

    // A mutex without the protect protocol has no ceiling.
    pthread_mutex_init (&shared_mutex, &attr);
    failures
        += check ("getprioceiling, not protect",
                  pthread_mutex_getprioceiling (&shared_mutex, &v), EINVAL);
    failures += check (
        "setprioceiling, not protect",
        pthread_mutex_setprioceiling (&shared_mutex, ceiling, nullptr),
        EINVAL);
    pthread_mutex_destroy (&shared_mutex);

    pthread_mutexattr_setprotocol (&attr, PTHREAD_PRIO_PROTECT);
    pthread_mutex_init (&shared_mutex, &attr);
    failures += check ("getprioceiling",
                       pthread_mutex_getprioceiling (&shared_mutex, &v), 0);
    failures += check ("mutex ceiling", v, ceiling);

    // The owner runs at the ceiling.
    rtos::thread& crt = rtos::this_thread::thread ();
    int before = static_cast<int> (crt.priority ());
    failures += check ("lock", pthread_mutex_lock (&shared_mutex), 0);
    failures += check ("priority boosted", static_cast<int> (crt.priority ()),
                       ceiling);
    failures += check ("unlock", pthread_mutex_unlock (&shared_mutex), 0);
    failures += check ("priority restored", static_cast<int> (crt.priority ()),
                       before);

    // Change the ceiling.
    int old = -1;
    int other = static_cast<int> (rtos::thread::priority::realtime);
    failures += check (
        "setprioceiling",
        pthread_mutex_setprioceiling (&shared_mutex, other, &old), 0);
    failures += check ("previous ceiling", old, ceiling);
    pthread_mutex_getprioceiling (&shared_mutex, &v);
    failures += check ("new ceiling", v, other);
    failures
        += check ("setprioceiling invalid",
                  pthread_mutex_setprioceiling (
                      &shared_mutex,
                      static_cast<int> (rtos::thread::priority::isr), nullptr),
                  EINVAL);
    pthread_mutex_setprioceiling (&shared_mutex, ceiling, nullptr);

    // A thread above the ceiling cannot lock the mutex.
    rtos::thread::attributes tattr;
    tattr.th_priority = rtos::thread::priority::realtime;
    shared_progress = 0;
    {
      rtos::thread th{ "th-posix-above", lock_result_func, nullptr, tattr };
      th.join ();
    }
    failures += check ("lock above the ceiling", shared_progress, EINVAL);
    pthread_mutex_destroy (&shared_mutex);

    // The initialisation validates the ceiling of a protect mutex.
    pthread_mutexattr_t bad = attr;
    bad.prioceiling = 1;
    failures += check ("init with a bad ceiling",
                       pthread_mutex_init (&shared_mutex, &bad), EINVAL);

    pthread_mutexattr_destroy (&attr);
    return failures;
  }

  int
  test_blocking (void)
  {
    int failures = 0;

    pthread_mutex_init (&shared_mutex, nullptr);
    pthread_mutex_lock (&shared_mutex);
    shared_progress = 0;

    // Above the current thread, so that it runs and blocks at once.
    rtos::thread::attributes attr;
    attr.th_priority = rtos::thread::priority::above_normal;
    rtos::thread th{ "th-posix", blocked_func, nullptr, attr };

    failures += check ("thread blocked", shared_progress, 1);
    pthread_mutex_unlock (&shared_mutex);
    th.join ();
    failures += check ("thread locked", shared_progress, 2);
    failures += check ("destroy", pthread_mutex_destroy (&shared_mutex), 0);
    return failures;
  }
} // namespace

// ----------------------------------------------------------------------------

int
test_unit_posix_layer (void)
{
  printf ("\n%s - start\n", test_name);

  int failures = 0;
  failures += test_attributes ();
  failures += test_normal ();
  failures += test_types ();
  failures += test_static ();
  failures += test_blocking ();
  failures += test_clocks ();
  failures += test_timedlock ();
  failures += test_robust ();
  failures += test_prioceiling ();

  if (failures != 0)
    {
      printf ("%s - %d failure(s)\n", test_name, failures);
      return 1;
    }

  printf ("%s - ok\n", test_name);
  return 0;
}

// ----------------------------------------------------------------------------
