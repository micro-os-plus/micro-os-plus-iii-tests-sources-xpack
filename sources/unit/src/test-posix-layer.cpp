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
#include <cstdlib>

#include <sched.h>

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

  // ---- Threads. ---------------------------------------------------------

  volatile int thread_flag = 0;
  volatile int thread_priority = 0;
  volatile int thread_policy = 0;
  pthread_t thread_self_id = 0;

  void*
  return_func (void* arg)
  {
    return arg;
  }

  void*
  exit_func (void* arg)
  {
    pthread_exit (arg);
  }

  void*
  self_func (void* arg)
  {
    thread_self_id = pthread_self ();
    sched_param param;
    int policy = 0;
    pthread_getschedparam (thread_self_id, &policy, &param);
    thread_policy = policy;
    thread_priority = param.sched_priority;
    return arg;
  }

  void*
  late_func (void*)
  {
    rtos::sysclock.sleep_for (20);
    thread_flag = 1;
    return nullptr;
  }

  int
  test_thread_attributes (void)
  {
    int failures = 0;
    pthread_attr_t attr;
    int v = -1;
    size_t sz = 0;
    sched_param param;

    failures += check ("attr_init", pthread_attr_init (&attr), 0);
    failures += check ("attr_init null", pthread_attr_init (nullptr), EINVAL);
    pthread_attr_getdetachstate (&attr, &v);
    failures += check ("default detach state", v, PTHREAD_CREATE_JOINABLE);
    failures += check (
        "setdetachstate",
        pthread_attr_setdetachstate (&attr, PTHREAD_CREATE_DETACHED), 0);
    pthread_attr_getdetachstate (&attr, &v);
    failures += check ("detach state set", v, PTHREAD_CREATE_DETACHED);
    failures += check ("setdetachstate invalid",
                       pthread_attr_setdetachstate (&attr, 7), EINVAL);

    pthread_attr_getinheritsched (&attr, &v);
    failures += check ("default inheritsched", v, PTHREAD_INHERIT_SCHED);
    failures += check (
        "setinheritsched",
        pthread_attr_setinheritsched (&attr, PTHREAD_EXPLICIT_SCHED), 0);
    failures += check ("setinheritsched invalid",
                       pthread_attr_setinheritsched (&attr, 9), EINVAL);

    pthread_attr_getschedpolicy (&attr, &v);
    failures += check ("default policy", v, SCHED_RR);
    failures += check ("setschedpolicy fifo",
                       pthread_attr_setschedpolicy (&attr, SCHED_FIFO), 0);
    pthread_attr_getschedpolicy (&attr, &v);
    failures += check ("fifo runs as rr", v, SCHED_RR);
    failures += check ("setschedpolicy invalid",
                       pthread_attr_setschedpolicy (&attr, 99), EINVAL);

    pthread_attr_getscope (&attr, &v);
    failures += check ("default scope", v, PTHREAD_SCOPE_SYSTEM);
    failures += check ("setscope process",
                       pthread_attr_setscope (&attr, PTHREAD_SCOPE_PROCESS),
                       ENOTSUP);
    failures += check ("setscope invalid", pthread_attr_setscope (&attr, 5),
                       EINVAL);

    param.sched_priority = static_cast<int> (rtos::thread::priority::high);
    failures += check ("setschedparam",
                       pthread_attr_setschedparam (&attr, &param), 0);
    param.sched_priority = 0;
    pthread_attr_getschedparam (&attr, &param);
    failures += check ("schedparam set", param.sched_priority,
                       static_cast<int> (rtos::thread::priority::high));
    param.sched_priority = static_cast<int> (rtos::thread::priority::idle);
    failures += check ("setschedparam invalid",
                       pthread_attr_setschedparam (&attr, &param), EINVAL);

    failures
        += check ("getstacksize", pthread_attr_getstacksize (&attr, &sz), 0);
    failures += check ("default stack size is positive", sz > 0 ? 0 : 1, 0);
    failures += check ("setstacksize too small",
                       pthread_attr_setstacksize (&attr, 1), EINVAL);
    failures += check ("setstacksize",
                       pthread_attr_setstacksize (&attr, sz + 256), 0);
    size_t sz2 = 0;
    pthread_attr_getstacksize (&attr, &sz2);
    failures += check ("stack size set", sz2 == sz + 256 ? 0 : 1, 0);

    size_t guard = 99;
    failures += check ("getguardsize",
                       pthread_attr_getguardsize (&attr, &guard), 0);
    failures += check ("no guard", static_cast<int> (guard), 0);
    failures += check ("setguardsize zero",
                       pthread_attr_setguardsize (&attr, 0), 0);
    failures += check ("setguardsize non-zero",
                       pthread_attr_setguardsize (&attr, 4096), EINVAL);

    failures += check ("attr_destroy", pthread_attr_destroy (&attr), 0);
    return failures;
  }

  int
  test_threads (void)
  {
    int failures = 0;
    pthread_t th;
    void* value = nullptr;
    static int token = 1;

    // Joinable thread with a return value.
    failures += check ("create",
                       pthread_create (&th, nullptr, return_func, &token), 0);
    failures += check ("join", pthread_join (th, &value), 0);
    failures += check ("return value", value == &token ? 0 : 1, 0);

    // pthread_exit().
    value = nullptr;
    pthread_create (&th, nullptr, exit_func, &token);
    failures += check ("join, exit", pthread_join (th, &value), 0);
    failures += check ("exit value", value == &token ? 0 : 1, 0);

    // Identifiers.
    pthread_t me = pthread_self ();
    failures += check ("self is not zero", me != 0 ? 0 : 1, 0);
    failures += check ("self is stable",
                       pthread_equal (me, pthread_self ()) != 0 ? 0 : 1, 0);
    failures += check ("join self", pthread_join (me, nullptr), EDEADLK);
    failures += check ("join unknown", pthread_join (0, nullptr), ESRCH);
    failures += check ("detach unknown", pthread_detach (0), ESRCH);

    // The thread runs at the priority of its creator, with the default
    // attributes.
    sched_param mine;
    int policy = 0;
    failures += check ("getschedparam, main",
                       pthread_getschedparam (me, &policy, &mine), 0);
    failures += check ("policy, main", policy, SCHED_RR);
    pthread_create (&th, nullptr, self_func, nullptr);
    pthread_join (th, nullptr);
    failures += check ("self in the thread",
                       pthread_equal (th, thread_self_id) != 0 ? 0 : 1, 0);
    failures += check ("priority is inherited", thread_priority,
                       mine.sched_priority);
    failures += check ("policy of the thread", thread_policy, SCHED_RR);
    failures += check ("different identifiers",
                       pthread_equal (me, th) == 0 ? 0 : 1, 0);

    // Explicit scheduling.
    pthread_attr_t attr;
    pthread_attr_init (&attr);
    pthread_attr_setinheritsched (&attr, PTHREAD_EXPLICIT_SCHED);
    sched_param param;
    param.sched_priority = static_cast<int> (rtos::thread::priority::high);
    pthread_attr_setschedparam (&attr, &param);
    pthread_create (&th, &attr, self_func, nullptr);
    pthread_join (th, nullptr);
    failures += check ("explicit priority", thread_priority,
                       static_cast<int> (rtos::thread::priority::high));

    // A stack of the application.
    size_t stack_size = 0;
    pthread_attr_t attr2;
    pthread_attr_init (&attr2);
    pthread_attr_getstacksize (&attr2, &stack_size);
    void* stack = malloc (stack_size);
    failures += check ("setstack",
                       pthread_attr_setstack (&attr2, stack, stack_size), 0);
    void* got_stack = nullptr;
    size_t got_size = 0;
    pthread_attr_getstack (&attr2, &got_stack, &got_size);
    failures += check ("stack address set", got_stack == stack ? 0 : 1, 0);
    failures += check ("create with a stack",
                       pthread_create (&th, &attr2, return_func, &token), 0);
    failures += check ("join with a stack", pthread_join (th, &value), 0);
    failures += check ("return with a stack", value == &token ? 0 : 1, 0);
    free (stack);
    pthread_attr_destroy (&attr2);

    // Scheduling of an existing thread.
    failures
        += check ("setschedprio",
                  pthread_setschedprio (
                      me, static_cast<int> (rtos::thread::priority::high)),
                  0);
    pthread_getschedparam (me, &policy, &param);
    failures += check ("priority changed", param.sched_priority,
                       static_cast<int> (rtos::thread::priority::high));
    failures += check ("setschedparam",
                       pthread_setschedparam (me, SCHED_FIFO, &mine), 0);
    pthread_getschedparam (me, &policy, &param);
    failures += check ("priority restored", param.sched_priority,
                       mine.sched_priority);
    failures += check ("policy is reported as rr", policy, SCHED_RR);
    failures += check ("setschedparam, bad policy",
                       pthread_setschedparam (me, 99, &mine), EINVAL);
    failures += check ("setschedprio, bad priority",
                       pthread_setschedprio (me, 1), EINVAL);
    failures += check ("setschedprio, unknown", pthread_setschedprio (0, 100),
                       ESRCH);
    failures += check ("getschedparam, unknown",
                       pthread_getschedparam (0, &policy, &param), ESRCH);

    // A detached thread.
    thread_flag = 0;
    pthread_create (&th, nullptr, late_func, nullptr);
    failures += check ("detach", pthread_detach (th), 0);
    failures += check ("detach again", pthread_detach (th), EINVAL);
    failures += check ("join detached", pthread_join (th, nullptr), EINVAL);
    while (thread_flag == 0)
      {
        rtos::sysclock.sleep_for (1);
      }
    rtos::sysclock.sleep_for (5);

    // Detached by the attributes; the records of the detached threads
    // which ended are released by the next call.
    pthread_attr_setdetachstate (&attr, PTHREAD_CREATE_DETACHED);
    thread_flag = 0;
    failures += check ("create detached",
                       pthread_create (&th, &attr, late_func, nullptr), 0);
    failures += check ("join, detached by the attributes",
                       pthread_join (th, nullptr), EINVAL);
    while (thread_flag == 0)
      {
        rtos::sysclock.sleep_for (1);
      }
    rtos::sysclock.sleep_for (5);
    failures += check ("create, after a detached thread",
                       pthread_create (&th, nullptr, return_func, &token), 0);
    pthread_join (th, nullptr);
    pthread_attr_destroy (&attr);

    // Detaching a thread which already terminated.
    pthread_create (&th, nullptr, return_func, &token);
    rtos::sysclock.sleep_for (5);
    failures += check ("detach, terminated", pthread_detach (th), 0);

    // The concurrency level and the handlers of fork().
    failures += check ("getconcurrency", pthread_getconcurrency (), 0);
    failures += check ("setconcurrency", pthread_setconcurrency (3), 0);
    failures += check ("concurrency is stored", pthread_getconcurrency (), 3);
    failures += check ("setconcurrency invalid", pthread_setconcurrency (-1),
                       EINVAL);
    pthread_setconcurrency (0);
    failures
        += check ("atfork", pthread_atfork (nullptr, nullptr, nullptr), 0);
    return failures;
  }

  // ---- Once. -------------------------------------------------------------

  pthread_once_t once_control = PTHREAD_ONCE_INIT;
  volatile int once_count = 0;

  void
  once_routine (void)
  {
    rtos::sysclock.sleep_for (10);
    once_count = once_count + 1;
  }

  void*
  once_func (void*)
  {
    pthread_once (&once_control, once_routine);
    // The routine has completed when the call returns.
    thread_flag = thread_flag + once_count;
    return nullptr;
  }

  int
  test_once (void)
  {
    int failures = 0;
    pthread_t th1;
    pthread_t th2;
    thread_flag = 0;

    // Above the current thread, so that both run at once; the second one
    // calls while the routine of the first one runs.
    pthread_attr_t attr;
    pthread_attr_init (&attr);
    pthread_attr_setinheritsched (&attr, PTHREAD_EXPLICIT_SCHED);
    sched_param param;
    param.sched_priority
        = static_cast<int> (rtos::thread::priority::above_normal);
    pthread_attr_setschedparam (&attr, &param);
    pthread_create (&th1, &attr, once_func, nullptr);
    pthread_create (&th2, &attr, once_func, nullptr);
    pthread_join (th1, nullptr);
    pthread_join (th2, nullptr);
    pthread_attr_destroy (&attr);

    failures += check ("once ran once", once_count, 1);
    failures += check ("both saw the completed routine", thread_flag, 2);
    failures
        += check ("once again", pthread_once (&once_control, once_routine), 0);
    failures += check ("once did not run again", once_count, 1);
    failures
        += check ("once null", pthread_once (nullptr, once_routine), EINVAL);
    failures += check ("once null routine",
                       pthread_once (&once_control, nullptr), EINVAL);
    return failures;
  }

  // ---- Condition variables. ----------------------------------------------

  pthread_cond_t static_cond = PTHREAD_COND_INITIALIZER;

  struct cond_args
  {
    pthread_mutex_t* mutex;
    pthread_cond_t* cond;
    volatile int ready;
    volatile int waiting;
    volatile int done;
    volatile int res;
  };

  void*
  cond_waiter (void* arg)
  {
    cond_args* p = static_cast<cond_args*> (arg);
    pthread_mutex_lock (p->mutex);
    p->waiting = p->waiting + 1;
    while (!p->ready)
      {
        int r = pthread_cond_wait (p->cond, p->mutex);
        if (r != 0)
          {
            p->res = r;
            break;
          }
      }
    p->done = p->done + 1;
    pthread_mutex_unlock (p->mutex);
    return nullptr;
  }

  // Wait until the threads wait for the condition variable; they hold the
  // mutex until then.
  void
  wait_waiters (cond_args& a, int n)
  {
    while (a.waiting != n)
      {
        rtos::sysclock.sleep_for (1);
      }
  }

  int
  test_cond_attributes (void)
  {
    int failures = 0;
    pthread_condattr_t attr;
    clockid_t clk = CLOCK_MONOTONIC;

    failures += check ("condattr_init", pthread_condattr_init (&attr), 0);
    failures += check ("condattr_getclock",
                       pthread_condattr_getclock (&attr, &clk), 0);
    failures += check ("default clock", clk == CLOCK_REALTIME ? 0 : 1, 0);
    failures += check ("condattr_setclock",
                       pthread_condattr_setclock (&attr, CLOCK_MONOTONIC), 0);
    pthread_condattr_getclock (&attr, &clk);
    failures += check ("clock set", clk == CLOCK_MONOTONIC ? 0 : 1, 0);
    failures += check (
        "condattr_setclock invalid",
        pthread_condattr_setclock (&attr, static_cast<clockid_t> (99)),
        EINVAL);
    failures
        += check ("condattr_destroy", pthread_condattr_destroy (&attr), 0);
    failures
        += check ("condattr null", pthread_condattr_init (nullptr), EINVAL);
    return failures;
  }

  int
  test_cond (void)
  {
    int failures = 0;
    pthread_mutex_t mutex;
    pthread_cond_t cond;
    pthread_mutex_init (&mutex, nullptr);
    failures += check ("cond_init", pthread_cond_init (&cond, nullptr), 0);

    // Above the current thread, so that the waiters run at once.
    pthread_attr_t attr;
    pthread_attr_init (&attr);
    pthread_attr_setinheritsched (&attr, PTHREAD_EXPLICIT_SCHED);
    sched_param param;
    param.sched_priority
        = static_cast<int> (rtos::thread::priority::above_normal);
    pthread_attr_setschedparam (&attr, &param);

    // signal(): wakes the waiter.
    {
      cond_args a{ &mutex, &cond, 0, 0, 0, 0 };
      pthread_t th;
      pthread_create (&th, &attr, cond_waiter, &a);
      wait_waiters (a, 1);
      pthread_mutex_lock (&mutex);
      a.ready = 1;
      failures += check ("signal", pthread_cond_signal (&cond), 0);
      pthread_mutex_unlock (&mutex);
      pthread_join (th, nullptr);
      failures += check ("waiter woken", a.done, 1);
      failures += check ("waiter result", a.res, 0);
    }

    // broadcast(): wakes all the waiters.
    {
      cond_args a{ &mutex, &cond, 0, 0, 0, 0 };
      pthread_t th1;
      pthread_t th2;
      pthread_create (&th1, &attr, cond_waiter, &a);
      pthread_create (&th2, &attr, cond_waiter, &a);
      wait_waiters (a, 2);
      pthread_mutex_lock (&mutex);
      a.ready = 1;
      failures += check ("broadcast", pthread_cond_broadcast (&cond), 0);
      pthread_mutex_unlock (&mutex);
      pthread_join (th1, nullptr);
      pthread_join (th2, nullptr);
      failures += check ("all waiters woken", a.done, 2);
    }

    // The static initialiser.
    {
      cond_args a{ &mutex, &static_cond, 0, 0, 0, 0 };
      pthread_t th;
      pthread_create (&th, &attr, cond_waiter, &a);
      wait_waiters (a, 1);
      pthread_mutex_lock (&mutex);
      a.ready = 1;
      pthread_cond_signal (&static_cond);
      pthread_mutex_unlock (&mutex);
      pthread_join (th, nullptr);
      failures += check ("static cond", a.done, 1);
      failures += check ("static cond destroy",
                         pthread_cond_destroy (&static_cond), 0);
      failures += check ("destroyed cond", pthread_cond_signal (&static_cond),
                         EINVAL);
    }

    // Timed waits.
    timespec now;
    timespec abstime;
    timespec after;

    pthread_mutex_lock (&mutex);
    clock_gettime (CLOCK_REALTIME, &now);
    abstime = now;
    add_ms (abstime, 20);
    failures
        += check ("timedwait times out",
                  pthread_cond_timedwait (&cond, &mutex, &abstime), ETIMEDOUT);
    clock_gettime (CLOCK_REALTIME, &after);
    failures += check ("not earlier than the deadline",
                       diff_ms (after, abstime) >= 0 ? 0 : 1, 0);
    failures += check ("not much later than the deadline",
                       diff_ms (after, abstime) < 100 ? 0 : 1, 0);

    // The mutex is owned again after the timeout.
    failures += check ("mutex owned after the timeout",
                       pthread_mutex_unlock (&mutex), 0);
    pthread_mutex_lock (&mutex);

    // A deadline in the past times out at once.
    abstime.tv_sec = 0;
    abstime.tv_nsec = 0;
    failures
        += check ("timedwait, past deadline",
                  pthread_cond_timedwait (&cond, &mutex, &abstime), ETIMEDOUT);

    abstime.tv_sec = 1;
    abstime.tv_nsec = 1000000000;
    failures
        += check ("timedwait, invalid deadline",
                  pthread_cond_timedwait (&cond, &mutex, &abstime), EINVAL);

    clock_gettime (CLOCK_MONOTONIC, &now);
    abstime = now;
    add_ms (abstime, 20);
    failures += check (
        "clockwait, monotonic",
        pthread_cond_clockwait (&cond, &mutex, CLOCK_MONOTONIC, &abstime),
        ETIMEDOUT);
    failures
        += check ("clockwait, invalid clock",
                  pthread_cond_clockwait (
                      &cond, &mutex, static_cast<clockid_t> (99), &abstime),
                  EINVAL);
    pthread_mutex_unlock (&mutex);

    // The clock of the attributes.
    pthread_condattr_t cattr;
    pthread_condattr_init (&cattr);
    pthread_condattr_setclock (&cattr, CLOCK_MONOTONIC);
    pthread_cond_t cond2;
    pthread_cond_init (&cond2, &cattr);
    pthread_mutex_lock (&mutex);
    clock_gettime (CLOCK_MONOTONIC, &now);
    abstime = now;
    add_ms (abstime, 20);
    failures += check ("timedwait with the clock of the attributes",
                       pthread_cond_timedwait (&cond2, &mutex, &abstime),
                       ETIMEDOUT);
    clock_gettime (CLOCK_MONOTONIC, &after);
    failures += check ("waited until the monotonic deadline",
                       diff_ms (after, abstime) >= 0 ? 0 : 1, 0);
    pthread_mutex_unlock (&mutex);
    pthread_cond_destroy (&cond2);
    pthread_condattr_destroy (&cattr);

    // A timed wait that is signalled before the deadline.
    {
      cond_args a{ &mutex, &cond, 0, 0, 0, 0 };
      pthread_t th;
      pthread_create (&th, &attr, cond_waiter, &a);
      wait_waiters (a, 1);
      pthread_mutex_lock (&mutex);
      a.ready = 1;
      pthread_cond_signal (&cond);
      pthread_mutex_unlock (&mutex);
      pthread_join (th, nullptr);
      failures += check ("woken before the deadline", a.done, 1);
    }

    failures += check ("cond_destroy", pthread_cond_destroy (&cond), 0);
    failures += check ("cond null", pthread_cond_signal (nullptr), EINVAL);
    failures += check ("cond_wait null mutex",
                       pthread_cond_wait (&cond, nullptr), EINVAL);
    pthread_mutex_destroy (&mutex);
    pthread_attr_destroy (&attr);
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
  failures += test_thread_attributes ();
  failures += test_threads ();
  failures += test_once ();
  failures += test_cond_attributes ();
  failures += test_cond ();

  if (failures != 0)
    {
      printf ("%s - %d failure(s)\n", test_name, failures);
      return 1;
    }

  printf ("%s - ok\n", test_name);
  return 0;
}

// ----------------------------------------------------------------------------
