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
// After os.h, which it needs.
#include <cmsis-plus/estd/memory_resource>
#include <cmsis-plus/posix-layer/internal.h>

#include <cerrno>
#include <climits>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include <sched.h>
#include <semaphore.h>
#include <signal.h>
#if defined(OS_IS_CROSS_BUILD)
#include <mqueue.h>
#endif
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/utsname.h>
#include <time.h>

#include <test-unit.h>

#if defined(OS_IS_CROSS_BUILD)
// The headers of the layer define the standard names; the xcdl component of
// the test depends on the one with their folder.
#include <pthread.h>

#include <cmsis-plus/posix-layer/time.h>
#include <unistd.h>

#include <sys/time.h>
#else
// On a host, the C library defines the standard names, so they are mapped
// to the prefixed ones, with a header which must come after all the system
// headers.
#include <cmsis-plus/posix-layer/redefinitions.h>

#include <cmsis-plus/posix-io/char-device.h>
#include <cmsis-plus/posix-io/file-descriptors-manager.h>
#include <cmsis-plus/posix-io/types.h>
#endif

// ----------------------------------------------------------------------------

#if defined(__clang__)
#pragma clang diagnostic ignored "-Wc++98-compat"
#pragma clang diagnostic ignored "-Wunsafe-buffer-usage"
#if (__clang_major__ >= 20)
#pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
#endif // (__clang_major__ >= 20)
#endif

#if defined(__GNUC__) && !defined(__clang__) // GCC only.
// The casts are needed where the types have other sizes (32-bit targets).
#pragma GCC diagnostic ignored "-Wuseless-cast"
#endif // defined(__GNUC__) && !defined(__clang__)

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
                       clock_gettime (__posix_to_clockid (99), &t1) == -1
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
    failures += check ("unlock unrecoverable",
                       pthread_mutex_unlock (&shared_mutex), EPERM);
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
    failures += check ("fifo is reported", v, SCHED_FIFO);
    failures += check ("setschedpolicy invalid",
                       pthread_attr_setschedpolicy (&attr, 99), ENOTSUP);
    failures += check ("setschedpolicy other",
                       pthread_attr_setschedpolicy (&attr, SCHED_OTHER), 0);
    pthread_attr_getschedpolicy (&attr, &v);
    failures += check ("other is reported", v, SCHED_OTHER);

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

  pthread_t early_thread{};
  sem_t early_started;
  int early_join_result = -1;

  void*
  early_joiner (void*)
  {
    sem_wait (&early_started);
    early_join_result = pthread_join (early_thread, nullptr);
    return nullptr;
  }

  void*
  early_target (void*)
  {
    sem_post (&early_started);
    return nullptr;
  }

  // Regression: a thread which terminated, and was joined, before
  // pthread_create() returned was never released.
  int
  test_early_join (void)
  {
    int failures = 0;
    int policy = 0;
    sched_param param{};
    pthread_getschedparam (pthread_self (), &policy, &param);
    const int priority = param.sched_priority;

    sem_init (&early_started, 0, 0);
    pthread_attr_t attr;
    pthread_attr_init (&attr);
    pthread_attr_setinheritsched (&attr, PTHREAD_EXPLICIT_SCHED);

    // The joiner is above the new thread, which is above the creator.
    pthread_t joiner{};
    param.sched_priority = priority + 2;
    pthread_attr_setschedparam (&attr, &param);
    failures
        += check ("create the joiner",
                  pthread_create (&joiner, &attr, early_joiner, nullptr), 0);
    param.sched_priority = priority + 1;
    pthread_attr_setschedparam (&attr, &param);
    failures += check (
        "create the joined thread",
        pthread_create (&early_thread, &attr, early_target, nullptr), 0);
    pthread_join (joiner, nullptr);

    failures += check ("early join", early_join_result, 0);
    failures += check ("the thread joined early is released",
                       pthread_join (early_thread, nullptr), ESRCH);

    pthread_attr_destroy (&attr);
    sem_destroy (&early_started);
    return failures;
  }

  // Threads of the core, not created by the layer, one after the other in
  // the same memory.
  using native_thread = rtos::thread_inclusive<>;
  alignas (native_thread) unsigned char native_storage[sizeof (native_thread)];

  // How such a thread ends.
  enum class native_end : int
  {
    returns,
    exits,
    is_killed
  };

  struct native_call
  {
    pthread_t self{};
    pthread_key_t key{};
    native_end end = native_end::returns;
    int found = -1;
    int old_state = -1;
  };

  int native_destroyed = 0;

  void
  native_destructor (void*)
  {
    ++native_destroyed;
  }

  // Records what it finds, then leaves a value and a cancellation state.
  void*
  native_func (void* arg)
  {
    native_call* call = static_cast<native_call*> (arg);
    call->self = pthread_self ();
    call->found = pthread_getspecific (call->key) != nullptr ? 1 : 0;
    pthread_setcancelstate (PTHREAD_CANCEL_DISABLE, &call->old_state);
    pthread_setspecific (call->key, call);
    if (call->end == native_end::exits)
      {
        rtos::this_thread::exit (nullptr);
      }
    if (call->end == native_end::is_killed)
      {
        rtos::this_thread::suspend ();
      }
    return nullptr;
  }

  void*
  native_joined_func (void* arg)
  {
    *static_cast<pthread_t*> (arg) = pthread_self ();
    rtos::sysclock.sleep_for (20);
    return arg;
  }

  // Regression: a thread of the core inherited the record of an older one at
  // the same address, with its thread-specific data and cancellation state,
  // and the destructors of the keys were not called.
  int
  test_native_threads (void)
  {
    int failures = 0;
    pthread_key_t key{};
    pthread_key_create (&key, native_destructor);

    for (native_end end :
         { native_end::returns, native_end::exits, native_end::is_killed })
      {
        native_destroyed = 0;
#if defined(OS_IS_CROSS_BUILD)
        const std::size_t allocated
            = estd::pmr::get_default_resource ()->allocated_bytes ();
#endif // defined(OS_IS_CROSS_BUILD)
        for (int i = 0; i < 2; ++i)
          {
            native_call call;
            call.key = key;
            call.end = end;
            native_thread* th = new (native_storage)
                native_thread{ "th-posix-native", native_func, &call };
            if (end == native_end::is_killed)
              {
                rtos::sysclock.sleep_for (5);
                th->kill ();
              }
            else
              {
                th->join ();
              }
            th->native_thread::~native_thread ();
            failures
                += check ("native thread, inherited value", call.found, 0);
            failures += check ("native thread, cancel state", call.old_state,
                               PTHREAD_CANCEL_ENABLE);
          }
        failures += check ("native thread, destructor calls", native_destroyed,
                           end == native_end::is_killed ? 0 : 2);
#if defined(OS_IS_CROSS_BUILD)
        failures += check (
            "native thread, memory released",
            estd::pmr::get_default_resource ()->allocated_bytes () == allocated
                ? 0
                : 1,
            0);
#endif // defined(OS_IS_CROSS_BUILD)
      }

    pthread_t self{};
    native_thread* th = new (native_storage)
        native_thread{ "th-posix-native", native_joined_func, &self };
    rtos::sysclock.sleep_for (5);
    void* value = nullptr;
    failures += check ("join a native thread", pthread_join (self, &value), 0);
    failures += check ("its value", value == &self ? 0 : 1, 0);
    failures += check ("join it again", pthread_join (self, nullptr), ESRCH);
    th->native_thread::~native_thread ();

    pthread_key_delete (key);
    return failures;
  }

  // A thread of the layer which ends with the function of the core.
  void*
  core_exit_func (void* arg)
  {
    pthread_setspecific (*static_cast<pthread_key_t*> (arg), arg);
    rtos::this_thread::exit (arg);
  }

  // Regression: a thread of the layer which called this_thread::exit() did
  // not call the destructors of the keys, and never released its values.
  int
  test_core_exit (void)
  {
    int failures = 0;
    pthread_key_t key{};
    pthread_key_create (&key, native_destructor);
    native_destroyed = 0;
#if defined(OS_IS_CROSS_BUILD)
    const std::size_t allocated
        = estd::pmr::get_default_resource ()->allocated_bytes ();
#endif // defined(OS_IS_CROSS_BUILD)

    pthread_t th{};
    void* value = nullptr;
    failures += check ("create a thread which exits",
                       pthread_create (&th, nullptr, core_exit_func, &key), 0);
    failures += check ("join it", pthread_join (th, &value), 0);
    failures += check ("exit value", value == &key ? 0 : 1, 0);
    failures += check ("exit, destructor calls", native_destroyed, 1);
#if defined(OS_IS_CROSS_BUILD)
    failures += check ("exit, memory released",
                       estd::pmr::get_default_resource ()->allocated_bytes ()
                               == allocated
                           ? 0
                           : 1,
                       0);
#endif // defined(OS_IS_CROSS_BUILD)

    pthread_key_delete (key);
    return failures;
  }

  pthread_key_t killed_key{};

  // A thread of the layer which leaves a value, tells which core thread it
  // is, and waits to be killed.
  void*
  killed_func (void* arg)
  {
    pthread_setspecific (killed_key, arg);
    *static_cast<rtos::thread**> (arg) = &rtos::this_thread::thread ();
    rtos::this_thread::suspend ();
    return nullptr;
  }

  // Regression: the table of the values of a thread of the layer which was
  // killed was never released.
  int
  test_killed_thread (void)
  {
    int failures = 0;
    rtos::thread* victim = nullptr;
    pthread_key_create (&killed_key, native_destructor);
    native_destroyed = 0;
#if defined(OS_IS_CROSS_BUILD)
    const std::size_t allocated
        = estd::pmr::get_default_resource ()->allocated_bytes ();
#endif // defined(OS_IS_CROSS_BUILD)

    pthread_t th{};
    failures += check ("create a thread to kill",
                       pthread_create (&th, nullptr, killed_func, &victim), 0);
    rtos::sysclock.sleep_for (5);
    if (victim == nullptr)
      {
        return failures + check ("the thread to kill runs", 0, 1);
      }
    victim->kill ();
    failures
        += check ("join the killed thread", pthread_join (th, nullptr), 0);
    failures += check ("killed, destructor calls", native_destroyed, 0);
#if defined(OS_IS_CROSS_BUILD)
    failures += check ("killed, memory released",
                       estd::pmr::get_default_resource ()->allocated_bytes ()
                               == allocated
                           ? 0
                           : 1,
                       0);
#endif // defined(OS_IS_CROSS_BUILD)

    pthread_key_delete (killed_key);
    return failures;
  }

  // A minimum stack size for the test, which is below the default one, and
  // large enough to run a thread.
  constexpr std::size_t small_stack_bytes
      = rtos::port::stack::min_size_bytes > 1792
            ? rtos::port::stack::min_size_bytes
            : 1792;

  // With room for a misaligned address.
  alignas (8) unsigned char small_stack[small_stack_bytes + 16];

  struct stack_probe
  {
    std::uintptr_t address = 0;
    std::size_t size = 0;
  };

  void*
  stack_probe_func (void* arg)
  {
    stack_probe* probe = static_cast<stack_probe*> (arg);
    volatile int local = 0;
    probe->address = reinterpret_cast<std::uintptr_t> (&local);
    probe->size = rtos::this_thread::thread ().stack ().size ();
    return nullptr;
  }

  // Regression: a stack of exactly the minimum size was ignored, and one of
  // the default size was used.
  int
  test_minimum_stack (void)
  {
    int failures = 0;
    const std::size_t minimum
        = rtos::thread::stack::min_size (small_stack_bytes);
    const auto low = reinterpret_cast<std::uintptr_t> (small_stack);

    pthread_attr_t attr;
    pthread_attr_init (&attr);
    failures += check (
        "setstack, misaligned",
        pthread_attr_setstack (&attr, small_stack + 1, small_stack_bytes),
        EINVAL);
    failures += check (
        "setstack, misaligned, with room",
        pthread_attr_setstack (&attr, small_stack + 1, small_stack_bytes + 8),
        0);
    failures += check (
        "setstack of the minimum size",
        pthread_attr_setstack (&attr, small_stack, small_stack_bytes), 0);

    pthread_t th{};
    stack_probe probe;
    failures
        += check ("create on it",
                  pthread_create (&th, &attr, stack_probe_func, &probe), 0);
    pthread_join (th, nullptr);
    failures += check (
        "runs on it",
        probe.address >= low && probe.address < low + small_stack_bytes ? 0
                                                                        : 1,
        0);
    pthread_attr_destroy (&attr);

    // A stack of this size allocated by the system.
    pthread_attr_init (&attr);
    failures
        += check ("setstacksize, minimum",
                  pthread_attr_setstacksize (&attr, small_stack_bytes), 0);
    probe = stack_probe{};
    failures
        += check ("create with it",
                  pthread_create (&th, &attr, stack_probe_func, &probe), 0);
    pthread_join (th, nullptr);
    failures += check (
        "allocated with the minimum size",
        probe.size != 0 && probe.size <= small_stack_bytes ? 0 : 1, 0);
    pthread_attr_destroy (&attr);

    rtos::thread::stack::min_size (minimum);
    return failures;
  }

  void*
  unlock_of_another (void* arg)
  {
    const int res = pthread_mutex_unlock (static_cast<pthread_mutex_t*> (arg));
    return reinterpret_cast<void*> (static_cast<std::intptr_t> (res));
  }

  // Regressions: the errors of unlock() and of trylock(), and a recursive
  // mutex at the limit of its count.
  int
  test_mutex_errors (void)
  {
    int failures = 0;
    pthread_mutex_t m;
    pthread_mutexattr_t attr;
    pthread_mutexattr_init (&attr);

    // A normal mutex.
    pthread_mutex_init (&m, nullptr);
    failures += check ("unlock, not locked", pthread_mutex_unlock (&m), EPERM);
    pthread_mutex_lock (&m);
    pthread_t th{};
    void* value = nullptr;
    pthread_create (&th, nullptr, unlock_of_another, &m);
    pthread_join (th, &value);
    failures += check (
        "unlock, locked by another",
        static_cast<int> (reinterpret_cast<std::intptr_t> (value)), EPERM);
    pthread_mutex_unlock (&m);
    pthread_cond_t cond;
    pthread_cond_init (&cond, nullptr);
    failures += check ("wait with a mutex not locked",
                       pthread_cond_wait (&cond, &m), EPERM);
    pthread_cond_destroy (&cond);
    pthread_mutex_destroy (&m);

    pthread_mutexattr_settype (&attr, PTHREAD_MUTEX_ERRORCHECK);
    pthread_mutex_init (&m, &attr);
    pthread_mutex_lock (&m);
    failures += check ("errorcheck trylock, locked by the caller",
                       pthread_mutex_trylock (&m), EBUSY);
    pthread_mutex_unlock (&m);
    pthread_mutex_destroy (&m);

    pthread_mutexattr_settype (&attr, PTHREAD_MUTEX_RECURSIVE);
    pthread_mutex_init (&m, &attr);
    int locked = 0;
    while (locked < rtos::mutex::max_count && pthread_mutex_lock (&m) == 0)
      {
        ++locked;
      }
    failures += check ("recursive locks", locked, rtos::mutex::max_count);
    failures += check ("recursive trylock at the limit",
                       pthread_mutex_trylock (&m), EAGAIN);
    timespec abstime;
    clock_gettime (CLOCK_REALTIME, &abstime);
    add_ms (abstime, 20);
    failures += check ("recursive timedlock at the limit",
                       pthread_mutex_timedlock (&m, &abstime), EAGAIN);
    abstime.tv_nsec = -1;
    failures += check ("recursive timedlock at the limit, invalid timeout",
                       pthread_mutex_timedlock (&m, &abstime), EAGAIN);
    failures += check ("recursive lock at the limit", pthread_mutex_lock (&m),
                       EAGAIN);
    while (locked > 0 && pthread_mutex_unlock (&m) == 0)
      {
        --locked;
      }
    failures += check ("recursive unlocks", locked, 0);
    pthread_mutex_destroy (&m);

    pthread_mutexattr_destroy (&attr);
    return failures;
  }

  // Lock the mutex, keep it for a while, and end without unlocking it.
  void*
  end_owning (void* arg)
  {
    pthread_mutex_lock (static_cast<pthread_mutex_t*> (arg));
    rtos::sysclock.sleep_for (20 * rtos::clock_systick::frequency_hz / 1000);
    return nullptr;
  }

  // Regression: a mutex which is not robust was released when its owner
  // ended, and the debug builds failed an assertion.
  int
  test_abandoned_mutex (void)
  {
    int failures = 0;
    for (int type : { PTHREAD_MUTEX_NORMAL, PTHREAD_MUTEX_ERRORCHECK,
                      PTHREAD_MUTEX_RECURSIVE })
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
        rtos::sysclock.sleep_for (5 * rtos::clock_systick::frequency_hz
                                  / 1000);
        timespec abstime;
        clock_gettime (CLOCK_REALTIME, &abstime);
        add_ms (abstime, 60);
        failures += check ("wait while the owner ends",
                           pthread_mutex_timedlock (&m, &abstime), ETIMEDOUT);
        pthread_join (th, nullptr);
        failures += check ("trylock after the owner ended",
                           pthread_mutex_trylock (&m), EBUSY);
        failures += check ("unlock after the owner ended",
                           pthread_mutex_unlock (&m), EPERM);
        failures += check ("destroy after the owner ended",
                           pthread_mutex_destroy (&m), 0);
      }
    return failures;
  }

  // The order in which the threads of the scheduling test ran.
  int run_order[4];
  int run_count = 0;

  void*
  note_run (void* arg)
  {
    run_order[run_count++]
        = static_cast<int> (reinterpret_cast<std::intptr_t> (arg));
    return nullptr;
  }

  void
  create_at (pthread_t& th, int prio, int number)
  {
    pthread_attr_t attr;
    pthread_attr_init (&attr);
    pthread_attr_setinheritsched (&attr, PTHREAD_EXPLICIT_SCHED);
    sched_param param{};
    param.sched_priority = prio;
    // Without time slices, a tick cannot change the order of the threads
    // before they record it.
    pthread_attr_setschedpolicy (&attr, SCHED_FIFO);
    pthread_attr_setschedparam (&attr, &param);
    pthread_create (
        &th, &attr, note_run,
        reinterpret_cast<void*> (static_cast<std::intptr_t> (number)));
    pthread_attr_destroy (&attr);
  }

#if defined(OS_IS_CROSS_BUILD)

  // Set by the threads which use a stream locked by another thread.
  volatile int stream_try_result;
  volatile int stream_used;

  void*
  try_stream_thread (void*)
  {
    stream_try_result = ftrylockfile (stdout);
    if (stream_try_result == 0)
      {
        funlockfile (stdout);
      }
    return nullptr;
  }

  void*
  use_stream_thread (void*)
  {
    fflush (stdout); // Takes the lock of the stream.
    stream_used = 1;
    return nullptr;
  }

#endif // defined(OS_IS_CROSS_BUILD)

  // The locks of the streams, those which the C library takes.
  int
  test_stream_locks (void)
  {
    int failures = 0;

#if defined(OS_IS_CROSS_BUILD)
    pthread_t th{};
    flockfile (stdout);
    flockfile (stdout); // Recursive.
    failures += check ("ftrylockfile, owner", ftrylockfile (stdout), 0);
    funlockfile (stdout);
    funlockfile (stdout);

    // Still locked once.
    stream_try_result = -1;
    pthread_create (&th, nullptr, try_stream_thread, nullptr);
    pthread_join (th, nullptr);
    failures += check ("locked stream", stream_try_result != 0 ? 0 : 1, 0);

    // A function of the library waits for the lock.
    stream_used = 0;
    pthread_create (&th, nullptr, use_stream_thread, nullptr);
    rtos::sysclock.sleep_for (5);
    failures += check ("library waits", stream_used, 0);
    funlockfile (stdout);
    pthread_join (th, nullptr);
    failures += check ("library resumes", stream_used, 1);

    stream_try_result = -1;
    pthread_create (&th, nullptr, try_stream_thread, nullptr);
    pthread_join (th, nullptr);
    failures += check ("unlocked stream", stream_try_result, 0);
#endif // defined(OS_IS_CROSS_BUILD)

    return failures;
  }

  // The functions which are declared, but not implemented.
  int
  test_not_implemented (void)
  {
    int failures = 0;
    int memory = 0;

#if !defined(OS_IS_CROSS_BUILD)
    // Not implemented on a host.
    errno = 0;
    failures += check ("ftrylockfile", ftrylockfile (stdout), ENOSYS);
    errno = 0;
    flockfile (stdout);
    failures += check ("flockfile", errno, ENOSYS);
    errno = 0;
    funlockfile (stdout);
    failures += check ("funlockfile", errno, ENOSYS);
#endif // !defined(OS_IS_CROSS_BUILD)

    errno = 0;
    failures += check (
        "mlock", mlock (&memory, sizeof (memory)) == -1 && errno == ENOSYS, 1);
    errno = 0;
    failures += check (
        "munlock", munlock (&memory, sizeof (memory)) == -1 && errno == ENOSYS,
        1);
    errno = 0;
    failures += check (
        "mlockall",
        mlockall (MCL_CURRENT | MCL_FUTURE) == -1 && errno == ENOSYS, 1);
    errno = 0;
    failures
        += check ("munlockall", munlockall () == -1 && errno == ENOSYS, 1);

    return failures;
  }

  // Regression: pthread_setschedparam() placed a thread whose priority was
  // lowered at the head of its list, as pthread_setschedprio() does.
  int
  test_priority_order (void)
  {
    int failures = 0;
    int policy = 0;
    sched_param own{};
    pthread_getschedparam (pthread_self (), &policy, &own);
    const int low = own.sched_priority - 2;

    enum class change
    {
      param_lowered,
      param_same,
      prio_lowered
    };

    for (change c :
         { change::param_lowered, change::param_same, change::prio_lowered })
      {
        run_count = 0;
        pthread_t first{};
        pthread_t second{};
        // The threads have lower priorities, so they do not run yet. The one
        // which changes is above the other, or before it at its priority.
        create_at (first, c == change::param_same ? low : low + 1, 1);
        create_at (second, low, 2);

        sched_param param{};
        param.sched_priority = low;
        if (c == change::prio_lowered)
          {
            pthread_setschedprio (first, low);
          }
        else
          {
            pthread_setschedparam (first, SCHED_FIFO, &param);
          }
        pthread_join (first, nullptr);
        pthread_join (second, nullptr);
        failures
            += check (c == change::prio_lowered ? "setschedprio, at the head"
                                                : "setschedparam, at the tail",
                      run_order[0], c == change::prio_lowered ? 1 : 2);
      }

    // The calling thread lets the others of its priority run.
    run_count = 0;
    pthread_t peer{};
    create_at (peer, own.sched_priority, 1);
    pthread_setschedparam (pthread_self (), policy, &own);
    failures += check ("setschedparam of the caller", run_count, 1);
    pthread_join (peer, nullptr);

#if !defined(OS_IS_CROSS_BUILD)
    failures += check ("fdatasync, bad descriptor",
                       __posix_fdatasync (-1) == -1 && errno == EBADF, 1);
#elif defined(OS_USE_SEMIHOSTING_SYSCALLS)
    failures += check ("fdatasync, semihosting",
                       fdatasync (-1) == -1 && errno == ENOSYS, 1);
#else
    failures += check ("fdatasync, bad descriptor",
                       fdatasync (-1) == -1 && errno == EBADF, 1);
#endif

    return failures;
  }

  bool volatile fifo_peer_ran;
  bool volatile fifo_peer_seen;

  // Keep the processor for several ticks, without blocking or yielding.
  void*
  fifo_busy_thread (void*)
  {
    const auto end = rtos::sysclock.now () + 10;
    while (rtos::sysclock.now () < end)
      {
      }
    fifo_peer_seen = fifo_peer_ran;
    return nullptr;
  }

  void*
  fifo_peer_thread (void*)
  {
    fifo_peer_ran = true;
    return nullptr;
  }

  // Regression: SCHED_FIFO threads were time sliced, as SCHED_RR ones.
  int
  test_fifo (void)
  {
    int failures = 0;
    int own_policy = 0;
    sched_param param{};
    pthread_getschedparam (pthread_self (), &own_policy, &param);
    // Lower than the caller, so they run only while it waits.
    param.sched_priority -= 2;

    struct variant
    {
      char const* name;
      int created_as;
      int changed_to;
    };

    for (const variant& v :
         { variant{ "fifo keeps the cpu", SCHED_FIFO, SCHED_FIFO },
           variant{ "rr shares the cpu", SCHED_RR, SCHED_RR },
           variant{ "changed to fifo", SCHED_RR, SCHED_FIFO },
           variant{ "changed to rr", SCHED_FIFO, SCHED_RR } })
      {
        fifo_peer_ran = false;
        fifo_peer_seen = false;

        pthread_attr_t attr;
        pthread_attr_init (&attr);
        pthread_attr_setinheritsched (&attr, PTHREAD_EXPLICIT_SCHED);
        pthread_attr_setschedpolicy (&attr, v.created_as);
        pthread_attr_setschedparam (&attr, &param);

        pthread_t busy{};
        pthread_t peer{};
        pthread_create (&busy, &attr, fifo_busy_thread, nullptr);
        if (v.changed_to != v.created_as)
          {
            pthread_setschedparam (busy, v.changed_to, &param);
          }
        pthread_create (&peer, &attr, fifo_peer_thread, nullptr);

        // The caller preempts the busy thread, which must then continue
        // before the peer.
        rtos::sysclock.sleep_for (3);

        pthread_join (busy, nullptr);
        pthread_join (peer, nullptr);
        pthread_attr_destroy (&attr);

        failures += check (v.name, fifo_peer_seen ? 1 : 0,
                           v.changed_to == SCHED_RR ? 1 : 0);
      }

    return failures;
  }

#if defined(OS_INCLUDE_RTOS_STATISTICS_THREAD_CPU_CYCLES)

  int64_t
  microseconds (clockid_t clock_id)
  {
    timespec ts{};
    if (clock_gettime (clock_id, &ts) != 0)
      {
        return -1;
      }
    return static_cast<int64_t> (ts.tv_sec) * 1000000 + ts.tv_nsec / 1000;
  }

  constexpr int64_t tick_microseconds
      = 1000000 / rtos::clock_systick::frequency_hz;

  void
  spin_for_ticks (unsigned int ticks)
  {
    const auto end = rtos::sysclock.now () + ticks;
    while (rtos::sysclock.now () < end)
      {
      }
  }

  sem_t cpu_spun;
  sem_t cpu_release;

  void*
  cpu_time_thread (void*)
  {
    spin_for_ticks (10);
    sem_post (&cpu_spun);
    sem_wait (&cpu_release);
    return nullptr;
  }

  int
  test_cpu_time (void)
  {
    int failures = 0;

    const int64_t start = microseconds (CLOCK_THREAD_CPUTIME_ID);
    spin_for_ticks (10);
    const int64_t spun = microseconds (CLOCK_THREAD_CPUTIME_ID);
    rtos::sysclock.sleep_for (10);
    const int64_t slept = microseconds (CLOCK_THREAD_CPUTIME_ID);
    failures += check ("cpu time, readable", start >= 0, 1);
    failures += check ("cpu time, running",
                       spun - start > 5 * tick_microseconds, 1);
    failures += check ("cpu time, sleeping",
                       slept - spun < 5 * tick_microseconds, 1);

    timespec res{};
    failures += check ("cpu time, resolution",
                       clock_getres (CLOCK_THREAD_CPUTIME_ID, &res) == 0
                           && res.tv_nsec > 0,
                       1);
    failures += check ("cpu time, cannot be set",
                       clock_settime (CLOCK_THREAD_CPUTIME_ID, &res) == -1
                           && errno == EINVAL,
                       1);
    sigevent none = {};
    none.sigev_notify = SIGEV_NONE;
    timer_t id;
    failures += check ("cpu time, no timers",
                       timer_create (CLOCK_THREAD_CPUTIME_ID, &none, &id) == -1
                           && errno == ENOTSUP,
                       1);

    clockid_t own{};
    failures += check ("getcpuclockid, self",
                       pthread_getcpuclockid (pthread_self (), &own), 0);
    failures += check ("own clock", microseconds (own) >= slept, 1);
    failures
        += check ("getcpuclockid, null",
                  pthread_getcpuclockid (pthread_self (), nullptr), EINVAL);
    failures += check ("getcpuclockid, unknown",
                       pthread_getcpuclockid (0, &own), ESRCH);

    sem_init (&cpu_spun, 0, 0);
    sem_init (&cpu_release, 0, 0);
    pthread_t th{};
    pthread_create (&th, nullptr, cpu_time_thread, nullptr);
    sem_wait (&cpu_spun);
    clockid_t other{};
    failures += check ("getcpuclockid", pthread_getcpuclockid (th, &other), 0);
    failures += check ("distinct clocks", other != own, 1);
    const int64_t used = microseconds (other);
    rtos::sysclock.sleep_for (5);
    failures += check ("other thread, used", used > 5 * tick_microseconds, 1);
    failures
        += check ("other thread, blocked", microseconds (other) == used, 1);
    sem_post (&cpu_release);
    pthread_join (th, nullptr);
    failures += check ("clock of a joined thread",
                       microseconds (other) == -1 && errno == EINVAL, 1);
    sem_destroy (&cpu_spun);
    sem_destroy (&cpu_release);

    return failures;
  }

#endif // defined(OS_INCLUDE_RTOS_STATISTICS_THREAD_CPU_CYCLES)

  int
  test_system (void)
  {
    int failures = 0;

    failures
        += check ("sysconf, threads", sysconf (_SC_THREADS) == 200809L, 1);
    errno = 0;
    failures += check ("sysconf, missing option",
                       sysconf (_SC_MEMLOCK) == -1 && errno == 0, 1);
    failures += check (
        "sysconf, keys",
        sysconf (_SC_THREAD_KEYS_MAX) == OS_INTEGER_POSIX_LAYER_KEYS_MAX, 1);
    failures
        += check ("sysconf, clock ticks",
                  sysconf (_SC_CLK_TCK)
                      == static_cast<long> (rtos::clock_systick::frequency_hz),
                  1);
    errno = 0;
    failures += check ("sysconf, no fixed limit",
                       sysconf (_SC_TIMER_MAX) == -1 && errno == 0, 1);
    failures += check ("sysconf, unknown",
                       sysconf (-5) == -1 && errno == EINVAL, 1);

    char buf[8];
    errno = 0;
    failures
        += check ("confstr, no value",
                  confstr (_CS_PATH, buf, sizeof (buf)) == 0 && errno == 0, 1);
    failures
        += check ("confstr, unknown",
                  confstr (-5, buf, sizeof (buf)) == 0 && errno == EINVAL, 1);

    utsname names{};
    failures += check ("uname", uname (&names), 0);
    failures
        += check ("uname, system", strcmp (names.sysname, "micro-os-plus"), 0);
    failures += check ("uname, release", names.release[0] != '\0', 1);
    failures += check ("uname, machine", names.machine[0] != '\0', 1);
    failures
        += check ("uname, null", uname (nullptr) == -1 && errno == EFAULT, 1);

    return failures;
  }

  int
  test_named_objects (void)
  {
    int failures = 0;

    errno = 0;
    failures += check (
        "sem_open",
        sem_open ("/s", O_CREAT, 0600, 1) == SEM_FAILED && errno == ENOSYS, 1);
    errno = 0;
    failures += check ("sem_close",
                       sem_close (nullptr) == -1 && errno == ENOSYS, 1);
    errno = 0;
    failures
        += check ("sem_unlink", sem_unlink ("/s") == -1 && errno == ENOSYS, 1);

    char msg[4] = {};
    mq_attr attr{};
    timespec abstime{};
    sigevent none{};
    none.sigev_notify = SIGEV_NONE;
    const mqd_t q = static_cast<mqd_t> (-1);
    auto stub = [&failures] (char const* name, long result)
      {
        failures += check (name, result == -1 && errno == ENOSYS, 1);
        errno = 0;
      };
    errno = 0;
    stub ("mq_open", static_cast<long> (mq_open ("/q", O_CREAT, 0600, &attr)));
    stub ("mq_close", mq_close (q));
    stub ("mq_unlink", mq_unlink ("/q"));
    stub ("mq_getattr", mq_getattr (q, &attr));
    stub ("mq_setattr", mq_setattr (q, &attr, nullptr));
    stub ("mq_send", mq_send (q, msg, sizeof (msg), 0));
    stub ("mq_receive",
          static_cast<long> (mq_receive (q, msg, sizeof (msg), nullptr)));
    stub ("mq_timedsend", mq_timedsend (q, msg, sizeof (msg), 0, &abstime));
    stub ("mq_timedreceive", static_cast<long> (mq_timedreceive (
                                 q, msg, sizeof (msg), nullptr, &abstime)));
    stub ("mq_notify", mq_notify (q, &none));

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
    failures += check ("policy is fifo", policy, SCHED_FIFO);
    thread_policy = -1;
    pthread_create (&th, nullptr, self_func, nullptr);
    pthread_join (th, nullptr);
    failures += check ("fifo is inherited", thread_policy, SCHED_FIFO);
    failures += check ("setschedparam, bad policy",
                       pthread_setschedparam (me, 99, &mine), ENOTSUP);

    // SCHED_OTHER is reported as set, and inherited.
    failures += check ("setschedparam other",
                       pthread_setschedparam (me, SCHED_OTHER, &mine), 0);
    pthread_getschedparam (me, &policy, &param);
    failures += check ("policy is other", policy, SCHED_OTHER);
    thread_policy = -1;
    pthread_create (&th, nullptr, self_func, nullptr);
    pthread_join (th, nullptr);
    failures += check ("other is inherited", thread_policy, SCHED_OTHER);

    // The explicit policy of the attributes is used.
    pthread_attr_setschedpolicy (&attr, SCHED_RR);
    pthread_create (&th, &attr, self_func, nullptr);
    pthread_join (th, nullptr);
    failures += check ("explicit rr", thread_policy, SCHED_RR);
    pthread_setschedparam (me, SCHED_RR, &mine);
    pthread_attr_setschedpolicy (&attr, SCHED_OTHER);
    pthread_create (&th, &attr, self_func, nullptr);
    pthread_join (th, nullptr);
    failures += check ("explicit other", thread_policy, SCHED_OTHER);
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
        pthread_condattr_setclock (&attr, __posix_to_clockid (99)), EINVAL);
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
    failures += check ("clockwait, invalid clock",
                       pthread_cond_clockwait (
                           &cond, &mutex, __posix_to_clockid (99), &abstime),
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

  // --------------------------------------------------------------------------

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

  int
  test_semaphores (void)
  {
    int failures = 0;
    sem_t sem;
    int v = -1;

    failures += check ("sem_init", sem_init (&sem, 0, 1), 0);
    failures += check ("sem_getvalue", sem_getvalue (&sem, &v), 0);
    failures += check ("initial value", v, 1);
    failures += check ("sem_trywait", sem_trywait (&sem), 0);
    failures += check ("sem_trywait empty",
                       sem_trywait (&sem) == -1 && errno == EAGAIN, 1);
    failures += check ("sem_post", sem_post (&sem), 0);
    failures += check ("sem_wait", sem_wait (&sem), 0);

    timespec abstime;
    clock_gettime (CLOCK_REALTIME, &abstime);
    add_ms (abstime, 30);
    timespec t1;
    timespec t2;
    clock_gettime (CLOCK_MONOTONIC, &t1);
    failures += check (
        "sem_timedwait times out",
        sem_timedwait (&sem, &abstime) == -1 && errno == ETIMEDOUT, 1);
    clock_gettime (CLOCK_MONOTONIC, &t2);
    failures
        += check ("sem_timedwait waited", diff_ms (t2, t1) >= 25 ? 0 : 1, 0);

    clock_gettime (CLOCK_MONOTONIC, &abstime);
    add_ms (abstime, 20);
    failures += check ("sem_clockwait times out",
                       sem_clockwait (&sem, CLOCK_MONOTONIC, &abstime) == -1
                           && errno == ETIMEDOUT,
                       1);
    abstime.tv_nsec = -1;
    failures
        += check ("sem_timedwait invalid",
                  sem_timedwait (&sem, &abstime) == -1 && errno == EINVAL, 1);
    failures += check ("sem_destroy", sem_destroy (&sem), 0);
    failures += check ("sem_post destroyed",
                       sem_post (&sem) == -1 && errno == EINVAL, 1);

    // A single process: a shared semaphore is a plain one.
    failures += check ("sem_init pshared", sem_init (&sem, 1, 1), 0);
    failures += check ("sem_trywait pshared", sem_trywait (&sem), 0);
    failures += check ("sem_destroy pshared", sem_destroy (&sem), 0);
    failures += check ("sem_init too large",
                       sem_init (&sem, 0, 40000) == -1 && errno == EINVAL, 1);

    sem_init (&sem, 0, SEM_VALUE_MAX);
    failures += check ("sem_post at the maximum",
                       sem_post (&sem) == -1 && errno == EOVERFLOW, 1);
    sem_destroy (&sem);

    // A thread blocked in sem_wait().
    sem_init (&shared_sem, 0, 0);
    sem_progress = 0;
    pthread_t th;
    pthread_create (&th, nullptr, sem_waiter, nullptr);
    while (sem_progress == 0)
      {
        rtos::sysclock.sleep_for (1);
      }
    rtos::sysclock.sleep_for (10);
    failures += check ("waiter blocked", sem_progress, 1);
    sem_post (&shared_sem);
    pthread_join (th, nullptr);
    failures += check ("waiter woken", sem_progress, 2);
    sem_destroy (&shared_sem);
    return failures;
  }

  int
  test_sched (void)
  {
    int failures = 0;

    failures += check ("sched_yield", sched_yield (), 0);
    int max = sched_get_priority_max (SCHED_FIFO);
    int min = sched_get_priority_min (SCHED_FIFO);
    failures += check ("priority range", max > min ? 0 : 1, 0);
    failures += check ("priority range of RR",
                       sched_get_priority_max (SCHED_RR) == max ? 0 : 1, 0);
    failures
        += check ("invalid policy max",
                  sched_get_priority_max (99) == -1 && errno == EINVAL, 1);
    failures
        += check ("invalid policy min",
                  sched_get_priority_min (99) == -1 && errno == EINVAL, 1);
    failures += check ("same range for other",
                       sched_get_priority_max (SCHED_OTHER) == max
                               && sched_get_priority_min (SCHED_OTHER) == min
                           ? 0
                           : 1,
                       0);

    timespec interval;
    failures += check ("sched_rr_get_interval",
                       sched_rr_get_interval (0, &interval), 0);
    failures
        += check ("interval is positive",
                  (interval.tv_sec > 0 || interval.tv_nsec > 0) ? 0 : 1, 0);
    return failures;
  }

  int
  test_sleep (void)
  {
    int failures = 0;
    timespec t1;
    timespec t2;
    timespec rq = { 0, 20000000 };
    timespec zero = { 0, 0 };

    clock_gettime (CLOCK_MONOTONIC, &t1);
    failures += check ("nanosleep", nanosleep (&rq, nullptr), 0);
    clock_gettime (CLOCK_MONOTONIC, &t2);
    long d = diff_ms (t2, t1);
    failures += check ("nanosleep duration", (d >= 20 && d < 200) ? 0 : 1, 0);

    failures += check ("nanosleep zero", nanosleep (&zero, nullptr), 0);
    timespec bad = { 0, 1000000000 };
    failures += check ("nanosleep invalid",
                       nanosleep (&bad, nullptr) == -1 && errno == EINVAL, 1);
    bad = { -1, 0 };
    failures += check ("nanosleep negative",
                       nanosleep (&bad, nullptr) == -1 && errno == EINVAL, 1);

    clock_gettime (CLOCK_MONOTONIC, &t1);
    failures += check ("clock_nanosleep relative",
                       clock_nanosleep (CLOCK_MONOTONIC, 0, &rq, nullptr), 0);
    clock_gettime (CLOCK_MONOTONIC, &t2);
    d = diff_ms (t2, t1);
    failures += check ("relative duration", (d >= 20 && d < 200) ? 0 : 1, 0);

    clock_gettime (CLOCK_MONOTONIC, &t1);
    timespec abstime = t1;
    add_ms (abstime, 20);
    failures += check (
        "clock_nanosleep absolute",
        clock_nanosleep (CLOCK_MONOTONIC, TIMER_ABSTIME, &abstime, nullptr),
        0);
    clock_gettime (CLOCK_MONOTONIC, &t2);
    d = diff_ms (t2, t1);
    failures += check ("absolute duration", (d >= 19 && d < 200) ? 0 : 1, 0);

    failures += check (
        "clock_nanosleep clock",
        clock_nanosleep (__posix_to_clockid (99), 0, &rq, nullptr), EINVAL);
    failures
        += check ("clock_nanosleep flags",
                  clock_nanosleep (CLOCK_MONOTONIC, 99, &rq, nullptr), EINVAL);
    return failures;
  }

  // --------------------------------------------------------------------------

  volatile int timer_count = 0;
  volatile int timer_value = 0;

  // Called by the notification thread of the layer.
  void
  timer_func (sigval value)
  {
    timer_value = value.sival_int;
    timer_count = timer_count + 1;
  }

  // Wait up to 1 s for the counter to reach a value.
  bool
  wait_timer_count (int n)
  {
    for (int i = 0; i < 1000 && timer_count < n; ++i)
      {
        rtos::sysclock.sleep_for (1);
      }
    return timer_count >= n;
  }

  int
  test_timers (void)
  {
    int failures = 0;
    timer_t id;
    sigevent sev = {};
    sev.sigev_notify = SIGEV_THREAD;
    sev.sigev_notify_function = timer_func;
    sev.sigev_value.sival_int = 42;

    failures += check ("timer_create invalid clock",
                       timer_create (__posix_to_clockid (99), &sev, &id) == -1
                           && errno == EINVAL,
                       1);
    failures += check ("timer_create",
                       timer_create (CLOCK_MONOTONIC, &sev, &id), 0);

    itimerspec its;
    failures += check ("timer_gettime disarmed", timer_gettime (id, &its), 0);
    failures += check (
        "disarmed value",
        (its.it_value.tv_sec == 0 && its.it_value.tv_nsec == 0) ? 0 : 1, 0);

    // One shot, after 20 ms.
    its.it_value = { 0, 20000000 };
    its.it_interval = { 0, 0 };
    timer_count = 0;
    failures
        += check ("timer_settime", timer_settime (id, 0, &its, nullptr), 0);
    failures += check ("one shot fires", wait_timer_count (1) ? 0 : 1, 0);
    failures += check ("value passed", timer_value, 42);
    rtos::sysclock.sleep_for (50);
    failures += check ("one shot fires once", timer_count, 1);

    // Periodic, every 10 ms.
    its.it_value = { 0, 10000000 };
    its.it_interval = { 0, 10000000 };
    timer_count = 0;
    itimerspec old;
    timer_settime (id, 0, &its, nullptr);
    failures += check ("periodic fires", wait_timer_count (3) ? 0 : 1, 0);
    failures += check ("timer_gettime periodic", timer_gettime (id, &its), 0);
    failures += check (
        "interval",
        (its.it_interval.tv_sec == 0 && its.it_interval.tv_nsec >= 10000000)
            ? 0
            : 1,
        0);

    // Disarm, and get the old value.
    its.it_value = { 0, 0 };
    its.it_interval = { 0, 0 };
    failures += check ("disarm", timer_settime (id, 0, &its, &old), 0);
    failures += check ("old interval",
                       old.it_interval.tv_nsec >= 10000000 ? 0 : 1, 0);
    rtos::sysclock.sleep_for (20);
    int stopped = timer_count;
    rtos::sysclock.sleep_for (50);
    failures += check ("disarmed does not fire", timer_count, stopped);
    failures += check ("overrun", timer_getoverrun (id) >= 0 ? 0 : 1, 0);

    // Absolute time.
    timespec now;
    clock_gettime (CLOCK_MONOTONIC, &now);
    add_ms (now, 20);
    its.it_value = now;
    timer_count = 0;
    failures += check ("timer_settime absolute",
                       timer_settime (id, TIMER_ABSTIME, &its, nullptr), 0);
    failures += check ("absolute fires", wait_timer_count (1) ? 0 : 1, 0);

    its.it_value = { 0, -1 };
    failures += check (
        "timer_settime invalid",
        timer_settime (id, 0, &its, nullptr) == -1 && errno == EINVAL, 1);
    failures += check ("timer_delete", timer_delete (id), 0);
    failures += check ("timer_delete again",
                       timer_delete (id) == -1 && errno == EINVAL, 1);
    failures += check ("timer_gettime deleted",
                       timer_gettime (id, &its) == -1 && errno == EINVAL, 1);

    // A null event asks for a signal, and there are no signals.
    failures += check ("timer_create null event",
                       timer_create (CLOCK_REALTIME, nullptr, &id) == -1
                           && errno == EINVAL,
                       1);

    // Regression: the attributes of the notification thread were ignored.
    pthread_attr_t notify_attr;
    pthread_attr_init (&notify_attr);
    sigevent with_attr = sev;
    // On a host, the member has the type of the host; only its value counts.
    with_attr.sigev_notify_attributes
        = reinterpret_cast<decltype (with_attr.sigev_notify_attributes)> (
            &notify_attr);
    failures += check ("timer_create with attributes",
                       timer_create (CLOCK_MONOTONIC, &with_attr, &id) == -1
                           && errno == ENOTSUP,
                       1);
    pthread_attr_destroy (&notify_attr);

    // A timer without notification, deleted while armed.
    sigevent none = {};
    none.sigev_notify = SIGEV_NONE;
    failures += check ("timer_create none",
                       timer_create (CLOCK_REALTIME, &none, &id), 0);
    its.it_value = { 10, 0 };
    its.it_interval = { 0, 0 };
    timer_settime (id, 0, &its, nullptr);
    timer_gettime (id, &its);
    failures
        += check ("remaining time", (its.it_value.tv_sec >= 9) ? 0 : 1, 0);
    failures += check ("delete armed", timer_delete (id), 0);
    return failures;
  }

  // --------------------------------------------------------------------------

  pthread_key_t key1;
  volatile int destructor_calls = 0;
  void* volatile destructor_value = nullptr;

  void
  key_destructor (void* value)
  {
    destructor_calls = destructor_calls + 1;
    destructor_value = value;
  }

  int key_marker = 0;

  // Stores a value in the key, and checks it.
  void*
  key_thread (void*)
  {
    void* seen = pthread_getspecific (key1);
    pthread_setspecific (key1, &key_marker);
    return (seen == nullptr && pthread_getspecific (key1) == &key_marker)
               ? &key_marker
               : nullptr;
  }

  int
  test_keys (void)
  {
    int failures = 0;

    failures
        += check ("key_create", pthread_key_create (&key1, key_destructor), 0);
    failures += check ("initial value",
                       pthread_getspecific (key1) == nullptr ? 0 : 1, 0);
    failures
        += check ("setspecific", pthread_setspecific (key1, &failures), 0);
    failures += check ("getspecific",
                       pthread_getspecific (key1) == &failures ? 0 : 1, 0);

    // Each thread has its own value, and its destructor is called when it
    // terminates.
    pthread_t th;
    void* res = nullptr;
    destructor_calls = 0;
    pthread_create (&th, nullptr, key_thread, nullptr);
    pthread_join (th, &res);
    failures += check ("value private to the thread",
                       res == &key_marker ? 0 : 1, 0);
    failures += check ("destructor called once", destructor_calls, 1);
    failures += check ("destructor value",
                       destructor_value == &key_marker ? 0 : 1, 0);
    failures += check ("main value kept",
                       pthread_getspecific (key1) == &failures ? 0 : 1, 0);

    failures += check ("key_delete", pthread_key_delete (key1), 0);
    failures += check ("deleted key value",
                       pthread_getspecific (key1) == nullptr ? 0 : 1, 0);
    failures += check ("setspecific deleted",
                       pthread_setspecific (key1, &failures), EINVAL);
    failures += check ("key_delete again", pthread_key_delete (key1), EINVAL);
    failures
        += check ("destructors not called by delete", destructor_calls, 1);
    failures += check ("key_create null",
                       pthread_key_create (nullptr, nullptr), EINVAL);

    // The table is limited.
    pthread_key_t keys[OS_INTEGER_POSIX_LAYER_KEYS_MAX + 1];
    int created = 0;
    int res_create = 0;
    for (size_t i = 0; i < sizeof (keys) / sizeof (keys[0]); ++i)
      {
        res_create = pthread_key_create (&keys[i], nullptr);
        if (res_create != 0)
          {
            break;
          }
        ++created;
      }
    failures += check ("table full", res_create, EAGAIN);
    for (int i = 0; i < created; ++i)
      {
        pthread_key_delete (keys[i]);
      }
    return failures;
  }

  // --------------------------------------------------------------------------

  struct barrier_args
  {
    pthread_barrier_t* barrier;
    volatile int serial;
    volatile int done;
  };

  void*
  barrier_func (void* arg)
  {
    barrier_args* a = static_cast<barrier_args*> (arg);
    int res = pthread_barrier_wait (a->barrier);
    if (res == PTHREAD_BARRIER_SERIAL_THREAD)
      {
        a->serial = 1;
      }
    a->done = (res == 0 || res == PTHREAD_BARRIER_SERIAL_THREAD) ? 1 : -1;
    return nullptr;
  }

  int
  test_barriers (void)
  {
    int failures = 0;
    pthread_barrierattr_t attr;
    int v = -1;

    failures
        += check ("barrierattr_init", pthread_barrierattr_init (&attr), 0);
    failures += check ("barrierattr_getpshared",
                       pthread_barrierattr_getpshared (&attr, &v), 0);
    failures += check ("pshared private", v, PTHREAD_PROCESS_PRIVATE);
    failures += check (
        "pshared shared",
        pthread_barrierattr_setpshared (&attr, PTHREAD_PROCESS_SHARED),
        ENOTSUP);
    failures += check ("pshared invalid",
                       pthread_barrierattr_setpshared (&attr, 99), EINVAL);

    pthread_barrier_t barrier;
    failures += check ("barrier_init zero count",
                       pthread_barrier_init (&barrier, nullptr, 0), EINVAL);
    failures += check ("barrier_init",
                       pthread_barrier_init (&barrier, &attr, 3), 0);

    // Two threads and the main thread open the barrier.
    barrier_args a1{ &barrier, 0, 0 };
    barrier_args a2{ &barrier, 0, 0 };
    pthread_t th1;
    pthread_t th2;
    pthread_create (&th1, nullptr, barrier_func, &a1);
    pthread_create (&th2, nullptr, barrier_func, &a2);
    rtos::sysclock.sleep_for (20);
    failures += check ("threads wait", a1.done + a2.done, 0);
    failures += check ("barrier_destroy busy",
                       pthread_barrier_destroy (&barrier), EBUSY);

    int res = pthread_barrier_wait (&barrier);
    failures += check (
        "main passes",
        (res == 0 || res == PTHREAD_BARRIER_SERIAL_THREAD) ? 0 : 1, 0);
    pthread_join (th1, nullptr);
    pthread_join (th2, nullptr);
    failures += check ("threads passed", a1.done + a2.done, 2);
    int serial = a1.serial + a2.serial
                 + (res == PTHREAD_BARRIER_SERIAL_THREAD ? 1 : 0);
    failures += check ("one serial thread", serial, 1);

    failures
        += check ("barrier_destroy", pthread_barrier_destroy (&barrier), 0);
    failures += check ("barrier_wait destroyed",
                       pthread_barrier_wait (&barrier), EINVAL);
    pthread_barrierattr_destroy (&attr);
    return failures;
  }

  // --------------------------------------------------------------------------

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

  // What another thread does with a read-write lock.
  struct rw_call
  {
    pthread_rwlock_t* lock = nullptr;
    rtos::thread* thread = nullptr;
    int result = -1;
    int hold_ticks = 0;
  };

  // Release the lock, if it was acquired, after the given time.
  void*
  rw_finish (rw_call* call, int result)
  {
    if (result == 0)
      {
        if (call->hold_ticks != 0)
          {
            rtos::sysclock.sleep_for (
                static_cast<rtos::clock::duration_t> (call->hold_ticks));
          }
        pthread_rwlock_unlock (call->lock);
      }
    call->result = result;
    return nullptr;
  }

  void*
  rw_try_read (void* arg)
  {
    rw_call* call = static_cast<rw_call*> (arg);
    return rw_finish (call, pthread_rwlock_tryrdlock (call->lock));
  }

  void*
  rw_read (void* arg)
  {
    rw_call* call = static_cast<rw_call*> (arg);
    return rw_finish (call, pthread_rwlock_rdlock (call->lock));
  }

  void*
  rw_write (void* arg)
  {
    rw_call* call = static_cast<rw_call*> (arg);
    call->thread = &rtos::this_thread::thread ();
    return rw_finish (call, pthread_rwlock_wrlock (call->lock));
  }

  // Gives up after 60 ms.
  void*
  rw_timed_write (void* arg)
  {
    rw_call* call = static_cast<rw_call*> (arg);
    timespec abstime;
    clock_gettime (CLOCK_MONOTONIC, &abstime);
    add_ms (abstime, 60);
    return rw_finish (call, pthread_rwlock_clockwrlock (
                                call->lock, CLOCK_MONOTONIC, &abstime));
  }

  void*
  rw_unlock_of_another (void* arg)
  {
    rw_call* call = static_cast<rw_call*> (arg);
    call->result = pthread_rwlock_unlock (call->lock);
    return nullptr;
  }

  // Stacks for the tests with several threads at a time, which would
  // otherwise need more system memory than some platforms have.
  constexpr std::size_t rw_stack_bytes = rtos::port::stack::default_size_bytes;
  alignas (8) unsigned char rw_stacks[3][rw_stack_bytes];

  pthread_t
  create_at (int priority, void* (*func) (void*), rw_call& call,
             void* stack = nullptr)
  {
    pthread_attr_t attr;
    pthread_attr_init (&attr);
    pthread_attr_setinheritsched (&attr, PTHREAD_EXPLICIT_SCHED);
    sched_param param{};
    param.sched_priority = priority;
    pthread_attr_setschedparam (&attr, &param);
    if (stack != nullptr)
      {
        pthread_attr_setstack (&attr, stack, rw_stack_bytes);
      }
    pthread_t th{};
    check ("create at a priority", pthread_create (&th, &attr, func, &call),
           0);
    pthread_attr_destroy (&attr);
    return th;
  }

  // The result of an operation done by a thread of a given priority.
  int
  run_at (int priority, void* (*func) (void*), pthread_rwlock_t& lock)
  {
    rw_call call;
    call.lock = &lock;
    pthread_join (create_at (priority, func, call), nullptr);
    return call.result;
  }

  // Regressions: a thread which held a read lock deadlocked when it asked
  // for it again while a writer waited, and any waiting writer stopped a
  // reader, even one of higher priority.
  int
  test_rwlock_readers (void)
  {
    int failures = 0;
    int policy = 0;
    sched_param param{};
    pthread_getschedparam (pthread_self (), &policy, &param);
    const int normal = param.sched_priority;

#if defined(OS_IS_CROSS_BUILD)
    const std::size_t allocated
        = estd::pmr::get_default_resource ()->allocated_bytes ();
#endif // defined(OS_IS_CROSS_BUILD)

    pthread_rwlock_t rw;
    pthread_rwlock_init (&rw, nullptr);
    failures += check ("read", pthread_rwlock_rdlock (&rw), 0);

    // A writer of lower priority waits.
    rw_call writer;
    writer.lock = &rw;
    pthread_t writer_thread = create_at (normal - 2, rw_write, writer);
    rtos::sysclock.sleep_for (5);

    int res = pthread_rwlock_tryrdlock (&rw);
    failures += check ("nested tryrdlock", res, 0);
    if (res == 0)
      {
        pthread_rwlock_unlock (&rw);
      }
    timespec abstime;
    clock_gettime (CLOCK_REALTIME, &abstime);
    add_ms (abstime, 30);
    res = pthread_rwlock_timedrdlock (&rw, &abstime);
    failures += check ("nested timedrdlock", res, 0);
    if (res == 0)
      {
        pthread_rwlock_unlock (&rw);
      }

    failures += check ("reader below the writer",
                       run_at (normal - 3, rw_try_read, rw), EBUSY);
    failures += check ("reader equal to the writer",
                       run_at (normal - 2, rw_try_read, rw), EBUSY);
    failures += check ("reader above the writer",
                       run_at (normal - 1, rw_try_read, rw), 0);
    failures += check ("unlock of another reader",
                       run_at (normal - 1, rw_unlock_of_another, rw), EPERM);
    failures += check ("writer still waits", writer.result, -1);
    pthread_rwlock_unlock (&rw);
    pthread_join (writer_thread, nullptr);
    failures += check ("writer ran", writer.result, 0);

    // A reader blocked by a writer is woken when that writer gives up, even
    // if a writer of lower priority still waits.
    pthread_rwlock_rdlock (&rw);
    rw_call high;
    rw_call low;
    rw_call middle;
    high.lock = low.lock = middle.lock = &rw;
    pthread_t high_thread
        = create_at (normal - 1, rw_timed_write, high, rw_stacks[0]);
    pthread_t middle_thread
        = create_at (normal - 2, rw_read, middle, rw_stacks[1]);
    pthread_t low_thread = create_at (normal - 3, rw_write, low, rw_stacks[2]);
    rtos::sysclock.sleep_for (10);
    failures += check ("reader blocked by the writer", middle.result, -1);
    rtos::sysclock.sleep_for (100);
    failures += check ("high writer gave up", high.result, ETIMEDOUT);
    failures += check ("reader woken", middle.result, 0);
    pthread_rwlock_unlock (&rw);
    pthread_join (high_thread, nullptr);
    pthread_join (middle_thread, nullptr);
    pthread_join (low_thread, nullptr);
    failures += check ("low writer ran", low.result, 0);

    // Several readers at the same time.
    rw_call first;
    rw_call second;
    first.lock = second.lock = &rw;
    first.hold_ticks = second.hold_ticks = 20;
    pthread_rwlock_rdlock (&rw);
    pthread_t first_thread = create_at (normal + 1, rw_read, first);
    pthread_t second_thread = create_at (normal + 1, rw_read, second);
    pthread_rwlock_unlock (&rw);
    failures += check ("trywrlock with two readers",
                       pthread_rwlock_trywrlock (&rw), EBUSY);
    pthread_join (first_thread, nullptr);
    pthread_join (second_thread, nullptr);
    failures += check ("first reader", first.result, 0);
    failures += check ("second reader", second.result, 0);

    // A writer which is killed while it waits.
    pthread_rwlock_rdlock (&rw);
    rw_call victim;
    victim.lock = &rw;
    pthread_t victim_thread = create_at (normal - 1, rw_write, victim);
    rtos::sysclock.sleep_for (5);
    if (victim.thread == nullptr)
      {
        return failures + check ("the writer to kill runs", 0, 1);
      }
    victim.thread->kill ();
    pthread_join (victim_thread, nullptr);
    failures += check ("reader after the writer was killed",
                       run_at (normal - 2, rw_try_read, rw), 0);
    pthread_rwlock_unlock (&rw);
    failures += check ("destroy after the writer was killed",
                       pthread_rwlock_destroy (&rw), 0);

#if defined(OS_IS_CROSS_BUILD)
    failures += check ("rwlock memory released",
                       estd::pmr::get_default_resource ()->allocated_bytes ()
                               == allocated
                           ? 0
                           : 1,
                       0);
#endif // defined(OS_IS_CROSS_BUILD)

    return failures;
  }

  pthread_barrier_t leave_barrier;
  volatile int barrier_left = 0;

  // Tells which core thread it is, waits at the barrier, and counts.
  void*
  leave_waiter (void* arg)
  {
    *static_cast<rtos::thread**> (arg) = &rtos::this_thread::thread ();
    pthread_barrier_wait (&leave_barrier);
    barrier_left = barrier_left + 1;
    return nullptr;
  }

  // Regression: a barrier destroyed by the serial thread, before the other
  // ones left it, released the object which they were still using.
  int
  test_barrier_destroy (void)
  {
    int failures = 0;
    int policy = 0;
    sched_param param{};
    pthread_getschedparam (pthread_self (), &policy, &param);
    // The waiters are lower, so they do not run when the barrier opens.
    param.sched_priority -= 1;

    // The second time, one of the waiters is killed before it leaves.
    for (int killed = 0; killed < 2; ++killed)
      {
        barrier_left = 0;
        failures
            += check ("barrier_init",
                      pthread_barrier_init (&leave_barrier, nullptr, 3), 0);
        rtos::thread* core[2] = {};
        pthread_t th[2] = {};
        for (int i = 0; i < 2; ++i)
          {
            pthread_attr_t attr;
            pthread_attr_init (&attr);
            pthread_attr_setinheritsched (&attr, PTHREAD_EXPLICIT_SCHED);
            pthread_attr_setschedparam (&attr, &param);
            pthread_attr_setstack (&attr, rw_stacks[i], rw_stack_bytes);
            failures += check (
                "create a waiter",
                pthread_create (&th[i], &attr, leave_waiter, &core[i]), 0);
            pthread_attr_destroy (&attr);
          }
        rtos::sysclock.sleep_for (5);
        if (core[0] == nullptr || core[1] == nullptr)
          {
            return failures + check ("the waiters run", 0, 1);
          }
        failures += check ("destroy while they wait",
                           pthread_barrier_destroy (&leave_barrier), EBUSY);

        // Start at a tick, so that the waiters have time to finish.
        rtos::sysclock.sleep_for (1);
        failures
            += check ("serial thread", pthread_barrier_wait (&leave_barrier),
                      PTHREAD_BARRIER_SERIAL_THREAD);
        if (killed != 0)
          {
            core[0]->kill ();
          }
        failures += check ("destroy at once",
                           pthread_barrier_destroy (&leave_barrier), 0);
        failures += check ("the waiters left", barrier_left, 2 - killed);
        pthread_join (th[0], nullptr);
        pthread_join (th[1], nullptr);
      }

    return failures;
  }

  int
  test_rwlocks (void)
  {
    int failures = 0;
    pthread_rwlockattr_t attr;
    int v = -1;
    failures += check ("rwlockattr_init", pthread_rwlockattr_init (&attr), 0);
    failures += check ("rwlockattr_getpshared",
                       pthread_rwlockattr_getpshared (&attr, &v), 0);
    failures += check ("pshared private", v, PTHREAD_PROCESS_PRIVATE);
    failures += check (
        "pshared shared",
        pthread_rwlockattr_setpshared (&attr, PTHREAD_PROCESS_SHARED),
        ENOTSUP);

    pthread_rwlock_t rw;
    failures += check ("rwlock_init", pthread_rwlock_init (&rw, &attr), 0);
    failures += check ("rdlock", pthread_rwlock_rdlock (&rw), 0);
    failures += check ("second rdlock", pthread_rwlock_tryrdlock (&rw), 0);
    failures += check ("trywrlock while read", pthread_rwlock_trywrlock (&rw),
                       EBUSY);
    failures
        += check ("destroy while held", pthread_rwlock_destroy (&rw), EBUSY);
    failures += check ("unlock 1", pthread_rwlock_unlock (&rw), 0);
    failures += check ("unlock 2", pthread_rwlock_unlock (&rw), 0);
    failures += check ("unlock not held", pthread_rwlock_unlock (&rw), EPERM);

    failures += check ("wrlock", pthread_rwlock_wrlock (&rw), 0);
    failures += check ("tryrdlock while write", pthread_rwlock_tryrdlock (&rw),
                       EBUSY);
    failures += check ("trywrlock while write", pthread_rwlock_trywrlock (&rw),
                       EBUSY);

    timespec abstime;
    clock_gettime (CLOCK_REALTIME, &abstime);
    add_ms (abstime, 30);
    failures += check ("timedrdlock times out",
                       pthread_rwlock_timedrdlock (&rw, &abstime), ETIMEDOUT);
    clock_gettime (CLOCK_MONOTONIC, &abstime);
    add_ms (abstime, 30);
    failures
        += check ("clockwrlock times out",
                  pthread_rwlock_clockwrlock (&rw, CLOCK_MONOTONIC, &abstime),
                  ETIMEDOUT);
    failures += check ("unlock write", pthread_rwlock_unlock (&rw), 0);

    clock_gettime (CLOCK_REALTIME, &abstime);
    add_ms (abstime, 30);
    failures += check ("timedwrlock free",
                       pthread_rwlock_timedwrlock (&rw, &abstime), 0);
    pthread_rwlock_unlock (&rw);
    failures += check ("rwlock_destroy", pthread_rwlock_destroy (&rw), 0);
    failures
        += check ("rdlock destroyed", pthread_rwlock_rdlock (&rw), EINVAL);
    pthread_rwlockattr_destroy (&attr);

    // The static lock, with a writer that waits for the reader.
    failures
        += check ("static rdlock", pthread_rwlock_rdlock (&static_rwlock), 0);
    rw_progress = 0;
    pthread_t th;
    pthread_create (&th, nullptr, rw_writer, nullptr);
    while (rw_progress == 0)
      {
        rtos::sysclock.sleep_for (1);
      }
    rtos::sysclock.sleep_for (20);
    failures += check ("writer waits", rw_progress, 1);
    failures += check (
        "reader waits for the writer",
        run_at (static_cast<int> (rtos::this_thread::thread ().priority ()),
                rw_try_read, static_rwlock),
        EBUSY);
    pthread_rwlock_unlock (&static_rwlock);
    pthread_join (th, nullptr);
    failures += check ("writer ran", rw_progress, 2);
    failures += check ("static destroy",
                       pthread_rwlock_destroy (&static_rwlock), 0);
    return failures;
  }

  // --------------------------------------------------------------------------

  int
  test_spinlocks (void)
  {
    int failures = 0;
    pthread_spinlock_t lock;

    failures
        += check ("spin_init shared",
                  pthread_spin_init (&lock, PTHREAD_PROCESS_SHARED), ENOTSUP);
    failures += check ("spin_init",
                       pthread_spin_init (&lock, PTHREAD_PROCESS_PRIVATE), 0);
    failures += check ("spin_trylock", pthread_spin_trylock (&lock), 0);
    failures
        += check ("spin_trylock held", pthread_spin_trylock (&lock), EBUSY);
    failures
        += check ("spin_destroy held", pthread_spin_destroy (&lock), EBUSY);
    failures += check ("spin_unlock", pthread_spin_unlock (&lock), 0);
    failures += check ("spin_lock", pthread_spin_lock (&lock), 0);
    failures += check ("spin_unlock again", pthread_spin_unlock (&lock), 0);
    failures += check ("spin_destroy", pthread_spin_destroy (&lock), 0);
    failures
        += check ("spin_lock destroyed", pthread_spin_lock (&lock), EINVAL);
    return failures;
  }

  // --------------------------------------------------------------------------

  sem_t cancel_sem;
  pthread_mutex_t cancel_mutex;
  pthread_cond_t cancel_cond;
  volatile int cancel_stage = 0;
  volatile int cancel_handlers = 0;
  volatile int cancel_unlock_res = -1;
  char cancel_log[16];
  volatile int cancel_log_len = 0;

  void
  log_char (char c)
  {
    if (cancel_log_len < 15)
      {
        cancel_log[cancel_log_len] = c;
        cancel_log_len = cancel_log_len + 1;
        cancel_log[cancel_log_len] = '\0';
      }
  }

  void
  count_handler (void*)
  {
    cancel_handlers = cancel_handlers + 1;
  }

  void
  log_handler (void* arg)
  {
    log_char (static_cast<char> (reinterpret_cast<long> (arg)));
  }

  // Unlocks the mutex which the condition wait re-locked.
  void
  unlock_handler (void*)
  {
    cancel_handlers = cancel_handlers + 1;
    cancel_unlock_res = pthread_mutex_unlock (&cancel_mutex);
  }

  void
  key_log_destructor (void*)
  {
    log_char ('D');
  }

  pthread_key_t cancel_key;
  int cancel_marker = 0;

  // Waits in sem_wait(), with a handler.
  void*
  cancel_sem_thread (void*)
  {
    pthread_cleanup_push (count_handler, nullptr);
    cancel_stage = 1;
    sem_wait (&cancel_sem);
    cancel_stage = 2; // Must not be reached.
    pthread_cleanup_pop (0);
    return nullptr;
  }

  // Waits in pthread_cond_wait(), with the mutex locked.
  void*
  cancel_cond_thread (void*)
  {
    pthread_mutex_lock (&cancel_mutex);
    pthread_cleanup_push (unlock_handler, nullptr);
    cancel_stage = 1;
    pthread_cond_wait (&cancel_cond, &cancel_mutex);
    cancel_stage = 2; // Must not be reached.
    pthread_cleanup_pop (1);
    return nullptr;
  }

  // Sleeps for a long time.
  void*
  cancel_sleep_thread (void* arg)
  {
    timespec rq = { 5, 0 };
    cancel_stage = 1;
    if (arg == nullptr)
      {
        nanosleep (&rq, nullptr);
      }
    else
      {
        clock_nanosleep (CLOCK_MONOTONIC, 0, &rq, nullptr);
      }
    cancel_stage = 2; // Must not be reached.
    return nullptr;
  }

  pthread_t join_target;

  // Joins the thread which waits for the semaphore.
  void*
  cancel_join_thread (void*)
  {
    cancel_stage = 1;
    pthread_join (join_target, nullptr);
    cancel_stage = 2; // Must not be reached.
    return nullptr;
  }

  // Disables the cancellation, waits, enables it, and tests.
  void*
  cancel_disabled_thread (void*)
  {
    int old = -1;
    pthread_setcancelstate (PTHREAD_CANCEL_DISABLE, &old);
    cancel_stage = 1;
    timespec abstime;
    clock_gettime (CLOCK_REALTIME, &abstime);
    add_ms (abstime, 60);
    // Times out, since the cancellation does not interrupt it.
    int res = sem_timedwait (&cancel_sem, &abstime);
    cancel_stage = (res == -1 && errno == ETIMEDOUT) ? 2 : -1;
    pthread_testcancel ();
    cancel_stage = 3; // Disabled: reached.
    pthread_setcancelstate (PTHREAD_CANCEL_ENABLE, &old);
    pthread_testcancel ();
    cancel_stage = 4; // Must not be reached.
    return nullptr;
  }

  // Exits with handlers pushed, and a key with a destructor.
  void*
  cancel_exit_thread (void*)
  {
    pthread_setspecific (cancel_key, &cancel_marker);
    pthread_cleanup_push (log_handler, reinterpret_cast<void*> ('1'));
    pthread_cleanup_push (log_handler, reinterpret_cast<void*> ('2'));
    pthread_exit (&cancel_marker);
    pthread_cleanup_pop (0);
    pthread_cleanup_pop (0);
    return nullptr;
  }

  void
  wait_stage (int stage)
  {
    while (cancel_stage != stage)
      {
        rtos::sysclock.sleep_for (1);
      }
    // Let the thread block.
    rtos::sysclock.sleep_for (10);
  }

  // Store the identifier of a thread of the core, and wait to be killed.
  void*
  note_self (void* arg)
  {
    *static_cast<pthread_t*> (arg) = pthread_self ();
    rtos::sysclock.sleep_for (1000);
    return nullptr;
  }

  int
  test_cancellation (void)
  {
    int failures = 0;
    pthread_t th;
    void* res = nullptr;

    // The handlers, in the same thread.
    cancel_handlers = 0;
    cancel_log_len = 0;
    pthread_cleanup_push (count_handler, nullptr);
    pthread_cleanup_pop (0);
    failures += check ("popped, not executed", cancel_handlers, 0);
    pthread_cleanup_push (count_handler, nullptr);
    pthread_cleanup_pop (1);
    failures += check ("popped, executed", cancel_handlers, 1);
    pthread_cleanup_push (log_handler, reinterpret_cast<void*> ('a'));
    pthread_cleanup_push (log_handler, reinterpret_cast<void*> ('b'));
    pthread_cleanup_pop (1);
    pthread_cleanup_pop (1);
    failures += check ("nested order", strcmp (cancel_log, "ba"), 0);

    // pthread_exit() calls the handlers, then the destructors.
    cancel_log_len = 0;
    pthread_key_create (&cancel_key, key_log_destructor);
    pthread_create (&th, nullptr, cancel_exit_thread, nullptr);
    pthread_join (th, &res);
    failures += check ("exit value", res == &cancel_marker ? 0 : 1, 0);
    failures
        += check ("handlers then destructors", strcmp (cancel_log, "21D"), 0);
    pthread_key_delete (cancel_key);

    // The functions.
    int old = -1;
    failures
        += check ("setcancelstate",
                  pthread_setcancelstate (PTHREAD_CANCEL_DISABLE, &old), 0);
    failures += check ("default state", old, PTHREAD_CANCEL_ENABLE);
    pthread_setcancelstate (PTHREAD_CANCEL_ENABLE, &old);
    failures += check ("previous state", old, PTHREAD_CANCEL_DISABLE);
    failures += check ("invalid state", pthread_setcancelstate (99, nullptr),
                       EINVAL);
    failures
        += check ("setcanceltype",
                  pthread_setcanceltype (PTHREAD_CANCEL_DEFERRED, &old), 0);
    failures += check ("default type", old, PTHREAD_CANCEL_DEFERRED);
    failures += check (
        "asynchronous type",
        pthread_setcanceltype (PTHREAD_CANCEL_ASYNCHRONOUS, nullptr), ENOTSUP);
    failures
        += check ("invalid type", pthread_setcanceltype (99, nullptr), EINVAL);
    // The initial thread can be cancelled; with the cancellation disabled
    // the request remains pending, and is then discarded.
    pthread_setcancelstate (PTHREAD_CANCEL_DISABLE, nullptr);
    failures
        += check ("cancel main thread", pthread_cancel (pthread_self ()), 0);
    os::posix_layer::cancellation_reset ();
    // A thread of the core cannot.
    {
      pthread_t core_id{};
      rtos::thread_inclusive<> core{ "th-posix-self", note_self, &core_id };
      rtos::sysclock.sleep_for (2);
      failures
          += check ("cancel core thread", pthread_cancel (core_id), ENOTSUP);
      core.kill ();
    }
    failures += check ("cancel unknown thread", pthread_cancel (0), ESRCH);
    pthread_testcancel (); // Nothing pending.

    // sem_wait().
    sem_init (&cancel_sem, 0, 0);
    cancel_stage = 0;
    cancel_handlers = 0;
    pthread_create (&th, nullptr, cancel_sem_thread, nullptr);
    wait_stage (1);
    failures += check ("cancel", pthread_cancel (th), 0);
    failures += check ("join", pthread_join (th, &res), 0);
    failures += check ("cancelled value", res == PTHREAD_CANCELED ? 0 : 1, 0);
    failures += check ("sem_wait cancelled", cancel_stage, 1);
    failures += check ("handler of sem_wait", cancel_handlers, 1);
    sem_destroy (&cancel_sem);

    // pthread_cond_wait(), the handler runs with the mutex locked.
    pthread_mutex_init (&cancel_mutex, nullptr);
    pthread_cond_init (&cancel_cond, nullptr);
    cancel_stage = 0;
    cancel_handlers = 0;
    cancel_unlock_res = -1;
    pthread_create (&th, nullptr, cancel_cond_thread, nullptr);
    wait_stage (1);
    pthread_cancel (th);
    pthread_join (th, &res);
    failures += check ("cond cancelled", res == PTHREAD_CANCELED ? 0 : 1, 0);
    failures += check ("cond_wait cancelled", cancel_stage, 1);
    failures += check ("handler of cond_wait", cancel_handlers, 1);
    failures += check ("mutex locked in the handler", cancel_unlock_res, 0);
    pthread_cond_destroy (&cancel_cond);
    pthread_mutex_destroy (&cancel_mutex);

    // nanosleep() and clock_nanosleep().
    for (int k = 0; k < 2; ++k)
      {
        cancel_stage = 0;
        timespec t1;
        timespec t2;
        clock_gettime (CLOCK_MONOTONIC, &t1);
        pthread_create (&th, nullptr, cancel_sleep_thread,
                        k == 0 ? nullptr : &cancel_marker);
        wait_stage (1);
        pthread_cancel (th);
        pthread_join (th, &res);
        clock_gettime (CLOCK_MONOTONIC, &t2);
        failures
            += check ("sleep cancelled", res == PTHREAD_CANCELED ? 0 : 1, 0);
        failures += check ("sleep ended early", cancel_stage, 1);
        failures += check ("sleep took less than 2 s",
                           diff_ms (t2, t1) < 2000 ? 0 : 1, 0);
      }

    // pthread_join().
    sem_init (&cancel_sem, 0, 0);
    cancel_stage = 0;
    cancel_handlers = 0;
    pthread_create (&join_target, nullptr, cancel_sem_thread, nullptr);
    wait_stage (1);
    pthread_t joiner;
    cancel_stage = 0;
    pthread_create (&joiner, nullptr, cancel_join_thread, nullptr);
    wait_stage (1);
    pthread_cancel (joiner);
    pthread_join (joiner, &res);
    failures += check ("joiner cancelled", res == PTHREAD_CANCELED ? 0 : 1, 0);
    failures += check ("join cancelled", cancel_stage, 1);
    failures += check ("target not cancelled", cancel_handlers, 0);
    sem_post (&cancel_sem);
    failures
        += check ("target can be joined", pthread_join (join_target, &res), 0);
    sem_destroy (&cancel_sem);

    // A disabled cancellation does not interrupt, and stays pending.
    sem_init (&cancel_sem, 0, 0);
    cancel_stage = 0;
    pthread_create (&th, nullptr, cancel_disabled_thread, nullptr);
    wait_stage (1);
    pthread_cancel (th);
    pthread_join (th, &res);
    failures += check ("disabled: the wait timed out", cancel_stage, 3);
    failures += check ("disabled: cancelled when enabled",
                       res == PTHREAD_CANCELED ? 0 : 1, 0);
    sem_destroy (&cancel_sem);

    // A thread interrupted before it waits does not wait: the wait of the
    // condition variable returns at once, with the mutex locked.
    {
      pthread_mutex_t m;
      pthread_cond_t c;
      pthread_mutex_init (&m, nullptr);
      pthread_cond_init (&c, nullptr);
      pthread_mutex_lock (&m);

      timespec t0;
      timespec t1;
      clock_gettime (CLOCK_MONOTONIC, &t0);
      rtos::this_thread::thread ().interrupt (true);
      pthread_cond_wait (&c, &m);
      failures += check ("interrupted before cond_wait, mutex locked",
                         pthread_mutex_trylock (&m), EBUSY);

      timespec dl;
      clock_gettime (CLOCK_REALTIME, &dl);
      dl.tv_sec += 5;
      int res_tw = pthread_cond_timedwait (&c, &m, &dl);
      failures += check ("interrupted before cond_timedwait", res_tw, 0);
      rtos::this_thread::thread ().interrupt (false);
      clock_gettime (CLOCK_MONOTONIC, &t1);
      failures += check ("no wait", (t1.tv_sec - t0.tv_sec) < 2 ? 0 : 1, 0);

      pthread_mutex_unlock (&m);
      pthread_cond_destroy (&c);
      pthread_mutex_destroy (&m);
    }
    return failures;
  }
  // ---- Regressions: no memory. --------------------------------------------

  void*
  echo_thread (void* arg)
  {
    return arg;
  }

  // Create a thread and join it; return the number of failures.
  int
  check_create (const char* what)
  {
    pthread_t th{};
    void* res = nullptr;
    const int created = pthread_create (&th, nullptr, echo_thread, &th);
    if (created == 0)
      {
        pthread_join (th, &res);
      }
    return check (what, created, 0) + check (what, res == &th ? 0 : 1, 0);
  }

#if defined(OS_IS_CROSS_BUILD)
  // The blocks which exhaust a memory resource, the last allocated first.
  struct memory_block
  {
    memory_block* next;
    std::size_t size;
  };

  memory_block* memory_blocks = nullptr;

  // Large blocks first, then small ones, for what remains, since the records
  // of the layer are small. The handler is removed only here, so that the
  // functions under test run with it, as in an application.
  void
  exhaust_memory (rtos::memory::memory_resource* resource)
  {
    rtos::scheduler::critical_section scs;
    auto handler = resource->out_of_memory_handler (nullptr);
    for (std::size_t size : { std::size_t{ 64 }, sizeof (memory_block) })
      {
        while (void* p = resource->allocate (size))
          {
            memory_block* block = static_cast<memory_block*> (p);
            block->next = memory_blocks;
            block->size = size;
            memory_blocks = block;
          }
      }
    resource->out_of_memory_handler (handler);
  }

  bool
  release_memory_block (rtos::memory::memory_resource* resource)
  {
    memory_block* block = memory_blocks;
    if (block == nullptr)
      {
        return false;
      }
    memory_blocks = block->next;
    resource->deallocate (block, block->size);
    return true;
  }

  void
  unused_timer_func (sigval)
  {
  }

  // Release the memory of a resource block by block, so that, in turn, each
  // allocation from it fails.
  int
  check_exhaustion (rtos::memory::memory_resource* resource)
  {
    int failures = 0;
    pthread_t th{};
    void* value = nullptr;
    int count = 0;
    int res;
    auto handler = resource->out_of_memory_handler ();

    exhaust_memory (resource);
    while ((res = pthread_create (&th, nullptr, echo_thread, &th)) == EAGAIN
           && release_memory_block (resource))
      {
        ++count;
      }
    if (res == 0)
      {
        pthread_join (th, &value);
      }
    while (release_memory_block (resource))
      {
      }
    failures += check ("create with little memory", res, 0);
    failures += check ("create failed first", count > 0 ? 0 : 1, 0);

    // The same for timer_create(), which also starts the notification
    // thread, if there is none.
    sigevent sev{};
    sev.sigev_notify = SIGEV_THREAD;
    sev.sigev_notify_function = unused_timer_func;
    timer_t id{};
    exhaust_memory (resource);
    res = timer_create (CLOCK_MONOTONIC, &sev, &id);
    int error = errno;
    while (release_memory_block (resource))
      {
      }
    failures += check ("timer_create without memory", res, -1);
    failures += check ("timer_create without memory, errno", error, EAGAIN);

    // Start the notification thread while the memory is free: it exists
    // until the end, and the lifo resource of the system memory would not
    // use the memory above it, if it were allocated in the middle.
    res = timer_create (CLOCK_MONOTONIC, &sev, &id);
    failures += check ("timer_create after the failure", res, 0);
    if (res == 0)
      {
        timer_delete (id);
      }

    exhaust_memory (resource);
    count = 0;
    while ((res = timer_create (CLOCK_MONOTONIC, &sev, &id)) == -1
           && errno == EAGAIN && release_memory_block (resource))
      {
        ++count;
      }
    if (res == 0)
      {
        timer_delete (id);
      }
    while (release_memory_block (resource))
      {
      }
    failures += check ("timer_create with little memory", res, 0);
    failures += check ("timer_create failed first", count > 0 ? 0 : 1, 0);
    failures
        += check ("handler restored",
                  resource->out_of_memory_handler () == handler ? 0 : 1, 0);

    return failures;
  }
  // A thread which uses a key, and asks for its identifier, when told.
  struct specific_call
  {
    rtos::semaphore_binary start{ 0 };
    pthread_key_t key{};
    int result = -1;
    int self_is_null = 0;
    pthread_rwlock_t* read_lock = nullptr;
    int read_result = -1;
    int reserved = 0;
  };

  void*
  use_key_later (void* arg)
  {
    specific_call* call = static_cast<specific_call*> (arg);
    call->start.wait ();
    call->result = pthread_setspecific (call->key, call);
    call->self_is_null = pthread_self () == pthread_t{} ? 1 : 0;
    if (call->read_lock != nullptr)
      {
        call->read_result = pthread_rwlock_rdlock (call->read_lock);
        if (call->read_result == 0)
          {
            pthread_rwlock_unlock (call->read_lock);
          }
      }
    return nullptr;
  }

  // The other objects of the layer, all in the application memory.
  int
  check_no_memory_objects (void)
  {
    int failures = 0;
    rtos::memory::memory_resource* resource
        = estd::pmr::get_default_resource ();

    // A thread of the layer, which has no values yet, and a thread of the
    // core, which has no record in the layer.
    specific_call layer_call;
    specific_call core_call;
    pthread_key_create (&layer_call.key, nullptr);
    core_call.key = layer_call.key;
    pthread_t th{};
    pthread_create (&th, nullptr, use_key_later, &layer_call);
    rtos::thread_inclusive<> core{ "th-posix-core", use_key_later,
                                   &core_call };

    pthread_barrier_t barrier;
    pthread_rwlock_t rwlock;
    pthread_rwlock_t lazy_rwlock = PTHREAD_RWLOCK_INITIALIZER;

    // A lock which already has a reader.
    pthread_rwlock_t held_lock;
    pthread_rwlock_init (&held_lock, nullptr);
    pthread_rwlock_rdlock (&held_lock);
    core_call.read_lock = &held_lock;

    exhaust_memory (resource);
    const int barrier_result = pthread_barrier_init (&barrier, nullptr, 1);
    const int rwlock_result = pthread_rwlock_init (&rwlock, nullptr);
    const int static_result = pthread_rwlock_rdlock (&lazy_rwlock);
    layer_call.start.post ();
    core_call.start.post ();
    // The core thread first: the join of the other one frees its memory,
    // which must not happen before all the checks without memory are done.
    core.join ();
    pthread_join (th, nullptr);
    while (release_memory_block (resource))
      {
      }

    failures += check ("barrier_init without memory", barrier_result, ENOMEM);
    failures += check ("rwlock_init without memory", rwlock_result, ENOMEM);
    failures += check ("static rwlock without memory", static_result, ENOMEM);
    failures
        += check ("setspecific without memory", layer_call.result, ENOMEM);
    failures += check ("setspecific of a core thread without memory",
                       core_call.result, ENOMEM);
    failures += check ("self of a core thread without memory",
                       core_call.self_is_null, 0);

    failures += check ("further reader without memory", core_call.read_result,
                       EAGAIN);
    pthread_rwlock_unlock (&held_lock);
    pthread_rwlock_destroy (&held_lock);

    failures += check ("static rwlock after the failure",
                       pthread_rwlock_rdlock (&lazy_rwlock), 0);
    pthread_rwlock_unlock (&lazy_rwlock);
    pthread_rwlock_destroy (&lazy_rwlock);
    pthread_key_delete (layer_call.key);

    return failures;
  }
#endif // defined(OS_IS_CROSS_BUILD)

  int
  test_no_memory (void)
  {
    int failures = 0;
    pthread_t th{};

    // A stack which cannot be allocated, on any platform.
    pthread_attr_t attr;
    pthread_attr_init (&attr);
    const std::size_t huge[] = { SIZE_MAX / 4, SIZE_MAX };
    for (std::size_t size : huge)
      {
        failures += check ("huge stack size",
                           pthread_attr_setstacksize (&attr, size), 0);
        failures += check ("create without memory for the stack",
                           pthread_create (&th, &attr, echo_thread, nullptr),
                           EAGAIN);
      }
    pthread_attr_destroy (&attr);
    failures += check_create ("create after the failure");

#if defined(OS_IS_CROSS_BUILD)
    // The object and the stack of a thread are in the system memory, and
    // the record of the layer in the application memory.
    failures += check_exhaustion (rtos::memory::get_default_resource ());
    failures += check_exhaustion (estd::pmr::get_default_resource ());
    failures += check_create ("create after the exhaustion");
    failures += check_no_memory_objects ();
#endif // defined(OS_IS_CROSS_BUILD)

    return failures;
  }

  // ---- Regressions: cancellation. -----------------------------------------

  // Create a thread at a given priority.
  pthread_t
  create_at (rtos::thread::priority_t priority, void* (*function) (void*),
             void* arg)
  {
    pthread_attr_t attr;
    pthread_attr_init (&attr);
    pthread_attr_setinheritsched (&attr, PTHREAD_EXPLICIT_SCHED);
    sched_param param;
    param.sched_priority = static_cast<int> (priority);
    pthread_attr_setschedparam (&attr, &param);
    pthread_t th = 0;
    pthread_create (&th, &attr, function, arg);
    pthread_attr_destroy (&attr);
    return th;
  }

  volatile int defect_flag = 0;
  volatile int defect_res = 0;
  volatile int defect_done = 0;

  // The cancellation request arrives together with the semaphore.
  void*
  cancel_with_event_thread (void*)
  {
    cancel_stage = 1;
    sem_wait (&cancel_sem);
    pthread_setcancelstate (PTHREAD_CANCEL_DISABLE, nullptr);
    defect_flag = rtos::this_thread::thread ().interrupted () ? 1 : 0;
    timespec rq = { 0, 2000000 };
    defect_res = nanosleep (&rq, nullptr);
    pthread_setcancelstate (PTHREAD_CANCEL_ENABLE, nullptr);
    pthread_testcancel ();
    cancel_stage = 2; // Must not be reached.
    return nullptr;
  }

  pthread_barrier_t defect_barrier;
  pthread_rwlock_t defect_rwlock;
  rtos::thread* volatile defect_native = nullptr;

  // Waits with the interrupted flag set, at a barrier if the argument is
  // null, otherwise for a read lock.
  void*
  interrupted_wait_thread (void* arg)
  {
    defect_native = &rtos::this_thread::thread ();
    rtos::this_thread::thread ().interrupt (true);
    if (arg == nullptr)
      {
        pthread_barrier_wait (&defect_barrier);
      }
    else
      {
        pthread_rwlock_rdlock (&defect_rwlock);
        pthread_rwlock_unlock (&defect_rwlock);
      }
    defect_flag = rtos::this_thread::thread ().interrupted () ? 1 : 0;
    rtos::this_thread::thread ().interrupt (false);
    defect_done = 1;
    return nullptr;
  }

  // Waits once for the condition variable, and counts the wake-ups.
  void*
  cond_waiter_thread (void*)
  {
    pthread_mutex_lock (&cancel_mutex);
    pthread_cleanup_push (unlock_handler, nullptr);
    pthread_cond_wait (&cancel_cond, &cancel_mutex);
    defect_done = defect_done + 1;
    pthread_cleanup_pop (1);
    return nullptr;
  }

  // Reaches a cancellation point while the thread terminates.
  void
  sleeping_handler (void*)
  {
    timespec rq = { 0, 2000000 };
    nanosleep (&rq, nullptr);
    defect_done = defect_done + 1;
  }

  // Exits, or returns, with a cancellation request pending.
  void*
  cancel_self_thread (void* arg)
  {
    pthread_setspecific (cancel_key, &cancel_marker);
    pthread_cleanup_push (sleeping_handler, nullptr);
    pthread_cancel (pthread_self ());
    if (arg != nullptr)
      {
        pthread_exit (&cancel_marker);
      }
    pthread_cleanup_pop (0);
    return &cancel_marker;
  }

#if !defined(OS_IS_CROSS_BUILD)

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wpadded"

  // A character device whose reads wait until a character is sent.
  class waiting_impl : public posix::char_device_impl
  {
  public:
    rtos::semaphore_binary ready{ "rdy", 0 };
    bool opened = false;

    virtual bool
    do_is_opened (void) override
    {
      return opened;
    }

    virtual bool
    do_is_connected (void) override
    {
      return opened;
    }

    virtual int
    do_vopen (const char*, int, std::va_list) override
    {
      opened = true;
      return 0;
    }

    virtual int
    do_close (void) override
    {
      opened = false;
      return 0;
    }

    virtual ssize_t
    do_read (void* buf, std::size_t) override
    {
      if (ready.wait () == EINTR)
        {
          errno = EINTR;
          return -1;
        }
      *static_cast<char*> (buf) = 'x';
      return 1;
    }

    virtual ssize_t
    do_write (const void*, std::size_t nbyte) override
    {
      return static_cast<ssize_t> (nbyte);
    }

    virtual int
    do_vioctl (int, std::va_list) override
    {
      return 0;
    }

    virtual void
    do_sync (void) override
    {
    }
  };

#pragma GCC diagnostic pop

  void*
  blocked_read_thread (void* arg)
  {
    char ch = 0;
    cancel_stage = 1;
    __posix_cancellable_read (*static_cast<int*> (arg), &ch, 1);
    cancel_stage = 2;
    return nullptr;
  }

#endif // !defined(OS_IS_CROSS_BUILD)

  // The file functions, with a request pending; `arg` selects one.
  void*
  pending_file_thread (void* arg)
  {
    pthread_cancel (pthread_self ());

    // Neither stdio nor the functions used by it are cancellation points.
    printf ("%s", "");
    fflush (stdout);
    cancel_stage = 1;

#if defined(OS_IS_CROSS_BUILD)
    switch (reinterpret_cast<std::intptr_t> (arg))
      {
      case 0:
        open ("none", O_RDONLY);
        break;
      case 1:
        close (-1);
        break;
      case 2:
        read (-1, nullptr, 0);
        break;
      case 3:
        write (-1, nullptr, 0);
        break;
      case 4:
        fsync (-1);
        break;
      default:
        fdatasync (-1);
        break;
      }
#else
    switch (reinterpret_cast<std::intptr_t> (arg))
      {
      case 0:
        __posix_cancellable_open ("none", O_RDONLY);
        break;
      case 1:
        __posix_cancellable_close (-1);
        break;
      case 2:
        __posix_cancellable_read (-1, nullptr, 0);
        break;
      case 3:
        __posix_cancellable_write (-1, nullptr, 0);
        break;
      case 4:
        __posix_cancellable_fsync (-1);
        break;
      default:
        __posix_cancellable_fdatasync (-1);
        break;
      }
#endif // defined(OS_IS_CROSS_BUILD)

    cancel_stage = 2;
    return nullptr;
  }

  // The file functions which POSIX requires to be cancellation points.
  int
  test_file_cancellation (void)
  {
    int failures = 0;
    pthread_t th;
    void* res = nullptr;

    static const char* const names[]
        = { "open", "close", "read", "write", "fsync", "fdatasync" };
    for (std::intptr_t i = 0; i < 6; ++i)
      {
        cancel_stage = 0;
        pthread_create (&th, nullptr, pending_file_thread,
                        reinterpret_cast<void*> (i));
        pthread_join (th, &res);
        failures += check (
            names[i], res == PTHREAD_CANCELED && cancel_stage == 1 ? 0 : 1, 0);
      }

#if !defined(OS_IS_CROSS_BUILD)
    posix::file_descriptors_manager fdm{ 1 };
    posix::char_device_implementable<waiting_impl> dev{ "waiting" };
    int fd = __posix_cancellable_open ("/dev/waiting", O_RDONLY);
    failures += check ("open the device", fd >= 0 ? 0 : 1, 0);

    if (fd >= 0)
      {
        cancel_stage = 0;
        pthread_create (&th, nullptr, blocked_read_thread, &fd);
        wait_stage (1);
        pthread_cancel (th);
        // Without the interruption, the read remains blocked; release it, so
        // that the test ends.
        rtos::sysclock.sleep_for (2);
        dev.impl ().ready.post ();
        pthread_join (th, &res);
        failures
            += check ("blocked read cancelled",
                      res == PTHREAD_CANCELED && cancel_stage == 1 ? 0 : 1, 0);
        dev.impl ().ready.reset ();
        failures
            += check ("close the device", __posix_cancellable_close (fd), 0);
      }
#endif // !defined(OS_IS_CROSS_BUILD)

    return failures;
  }

  // The options and the limits of the layer; on a host, the headers are
  // those of the host.
  int
  test_options_and_limits (void)
  {
    int failures = 0;

#if defined(OS_IS_CROSS_BUILD)
#if !defined(_POSIX_THREADS) || !defined(_POSIX_SEMAPHORES) \
    || !defined(_POSIX_TIMERS) || !defined(_POSIX_TIMEOUTS) \
    || !defined(_POSIX_THREAD_PRIO_PROTECT) || defined(_POSIX_MEMLOCK)
    failures += check ("options", 1, 0);
#endif
    // The limits of the C library are still there.
#if !defined(PATH_MAX) || !defined(NAME_MAX)
    failures += check ("limits of the C library", 1, 0);
#endif
    failures += check ("keys max", PTHREAD_KEYS_MAX,
                       OS_INTEGER_POSIX_LAYER_KEYS_MAX);
    failures
        += check ("destructor iterations", PTHREAD_DESTRUCTOR_ITERATIONS, 4);
    failures += check ("semaphore value max", SEM_VALUE_MAX, 32767);
    failures += check ("timer overrun max", DELAYTIMER_MAX, INT_MAX);

    // A static stack of the smallest size is accepted.
    static std::uint64_t
        smallest[(PTHREAD_STACK_MIN + sizeof (std::uint64_t) - 1)
                 / sizeof (std::uint64_t)];
    pthread_attr_t attr;
    pthread_attr_init (&attr);
    failures += check (
        "smallest stack",
        pthread_attr_setstack (&attr, smallest, sizeof (smallest)), 0);
    pthread_attr_destroy (&attr);
#endif // defined(OS_IS_CROSS_BUILD)

    return failures;
  }

  int
  test_cancellation_defects (void)
  {
    int failures = 0;
    pthread_t th;
    void* res = nullptr;

    // The request and the event arrive together; the flag of the core must
    // not remain set.
    sem_init (&cancel_sem, 0, 0);
    cancel_stage = 0;
    defect_flag = -1;
    defect_res = -1;
    pthread_create (&th, nullptr, cancel_with_event_thread, nullptr);
    wait_stage (1);
    {
      rtos::scheduler::critical_section cs;
      sem_post (&cancel_sem);
      pthread_cancel (th);
    }
    pthread_join (th, &res);
    failures += check ("event and cancel: flag", defect_flag, 0);
    failures += check ("event and cancel: nanosleep", defect_res, 0);
    failures += check ("event and cancel: still pending",
                       res == PTHREAD_CANCELED ? 0 : 1, 0);
    sem_destroy (&cancel_sem);

    // The internal waits of the barriers and of the read-write locks do not
    // depend on the interrupted flag.
    pthread_barrier_init (&defect_barrier, nullptr, 2);
    pthread_rwlock_init (&defect_rwlock, nullptr);
    for (int k = 0; k < 2; ++k)
      {
        defect_native = nullptr;
        defect_flag = -1;
        defect_done = 0;
        if (k == 1)
          {
            pthread_rwlock_wrlock (&defect_rwlock);
          }
        th = create_at (rtos::thread::priority::below_normal,
                        interrupted_wait_thread,
                        k == 0 ? nullptr : &cancel_marker);
        rtos::sysclock.sleep_for (10);
        // The thread waits, with the flag held back; if it spins instead,
        // clear the flag, to rescue it.
        rtos::thread* native = defect_native;
        const int spinning = native->interrupted () ? 1 : 0;
        if (spinning != 0)
          {
            native->interrupt (false);
            rtos::sysclock.sleep_for (10);
          }
        failures += check ("interrupted wait blocks", spinning, 0);
        if (k == 0)
          {
            pthread_barrier_wait (&defect_barrier);
          }
        else
          {
            pthread_rwlock_unlock (&defect_rwlock);
          }
        pthread_join (th, nullptr);
        failures += check ("interrupted wait ended", defect_done, 1);
        failures += check ("flag restored", defect_flag, 1);
      }
    pthread_barrier_destroy (&defect_barrier);
    pthread_rwlock_destroy (&defect_rwlock);

    // A cancelled waiter does not consume a signal.
    pthread_mutex_init (&cancel_mutex, nullptr);
    pthread_cond_init (&cancel_cond, nullptr);
    defect_done = 0;
    pthread_t first = create_at (rtos::thread::priority::above_normal,
                                 cond_waiter_thread, nullptr);
    pthread_t second = create_at (rtos::thread::priority::above_normal,
                                  cond_waiter_thread, nullptr);
    {
      rtos::scheduler::critical_section cs;
      pthread_cond_signal (&cancel_cond);
      pthread_cancel (first);
    }
    rtos::sysclock.sleep_for (10);
    failures += check ("signal passed to the other waiter", defect_done, 1);
    pthread_cond_broadcast (&cancel_cond); // Rescue.
    pthread_join (first, &res);
    failures += check ("first waiter cancelled",
                       res == PTHREAD_CANCELED ? 0 : 1, 0);
    pthread_join (second, nullptr);
    pthread_cond_destroy (&cancel_cond);
    pthread_mutex_destroy (&cancel_mutex);

    // A terminating thread does not act on a pending request.
    pthread_key_create (&cancel_key, sleeping_handler);
    for (int k = 0; k < 2; ++k)
      {
        defect_done = 0;
        pthread_create (&th, nullptr, cancel_self_thread,
                        k == 0 ? nullptr : &cancel_marker);
        pthread_join (th, &res);
        failures += check ("terminating: exit value",
                           res == &cancel_marker ? 0 : 1, 0);
        // The destructor, and, for pthread_exit(), the handler.
        failures += check ("terminating: completed", defect_done, k + 1);
      }
    pthread_key_delete (cancel_key);

    return failures;
  }

  // ---- Regressions: pthread_once(). ---------------------------------------

  pthread_once_t abandoned_once = PTHREAD_ONCE_INIT;
  volatile int abandoned_runs = 0;

  // Blocks in its first run, until the thread is cancelled.
  void
  abandoned_routine (void)
  {
    abandoned_runs = abandoned_runs + 1;
    if (abandoned_runs == 1)
      {
        sem_wait (&cancel_sem);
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
    sem_post (&cancel_sem);
    return nullptr;
  }

  // Waits for a thread which uses another control.
  void
  outer_routine (void)
  {
    // A recursive call returns at once.
    defect_flag = pthread_once (&outer_once, outer_routine);
    inner_thread = create_at (rtos::thread::priority::above_normal,
                              inner_once_thread, nullptr);
    timespec abstime;
    clock_gettime (CLOCK_REALTIME, &abstime);
    add_ms (abstime, 200);
    defect_res = sem_timedwait (&cancel_sem, &abstime);
  }

  int
  test_once_defects (void)
  {
    int failures = 0;
    void* res = nullptr;

    // The routine of a cancelled thread did not run; a waiting thread runs
    // it again.
    sem_init (&cancel_sem, 0, 0);
    int res_first = -1;
    int res_second = -1;
    pthread_t first = create_at (rtos::thread::priority::above_normal,
                                 abandoned_once_thread, &res_first);
    pthread_t second = create_at (rtos::thread::priority::above_normal,
                                  abandoned_once_thread, &res_second);
    pthread_cancel (first);
    pthread_join (first, &res);
    failures
        += check ("routine cancelled", res == PTHREAD_CANCELED ? 0 : 1, 0);
    pthread_join (second, nullptr);
    failures += check ("waiter returned", res_second, 0);
    failures += check ("waiter ran the routine", abandoned_runs, 2);
    failures += check ("once again",
                       pthread_once (&abandoned_once, abandoned_routine), 0);
    failures += check ("completed once", abandoned_runs, 2);
    sem_destroy (&cancel_sem);

    // The controls are independent.
    sem_init (&cancel_sem, 0, 0);
    defect_flag = -1;
    defect_res = -1;
    failures
        += check ("outer once", pthread_once (&outer_once, outer_routine), 0);
    failures += check ("recursive once", defect_flag, 0);
    failures += check ("inner once did not wait for the outer", defect_res, 0);
    failures += check ("inner ran", inner_runs, 1);
    pthread_join (inner_thread, nullptr);
    sem_destroy (&cancel_sem);

    return failures;
  }

  // ---- Regressions: timers. -----------------------------------------------

  volatile int callback_count = 0;
  volatile int callback_started = 0;
  volatile int callback_ended = 0;
  volatile int callback_res = 0;
  volatile int callback_state = 0;
  timer_t callback_timer;

  void
  deleting_callback (sigval)
  {
    callback_res = timer_delete (callback_timer);
    callback_count = callback_count + 1;
  }

  void
  slow_callback (sigval)
  {
    callback_started = 1;
    rtos::sysclock.sleep_for (20);
    callback_ended = 1;
  }

  [[noreturn]] void
  exiting_callback (sigval)
  {
    callback_count = callback_count + 1;
    pthread_exit (nullptr);
  }

  void
  self_cancelling_callback (sigval)
  {
    callback_res = pthread_cancel (pthread_self ());
    callback_count = callback_count + 1;
    pthread_testcancel ();
    callback_ended = 1; // Must not be reached.
  }

  void
  disabling_callback (sigval)
  {
    int old = -1;
    pthread_setcancelstate (PTHREAD_CANCEL_DISABLE, &old);
    callback_state = old;
    callback_count = callback_count + 1;
  }

  [[noreturn]] void
  deleting_exiting_callback (sigval)
  {
    timer_delete (callback_timer);
    callback_count = callback_count + 1;
    pthread_exit (nullptr);
  }

  // Create a timer with a function, and arm it.
  timer_t
  start_timer (void (*function) (sigval), long first_ms, long interval_ms)
  {
    sigevent sev{};
    sev.sigev_notify = SIGEV_THREAD;
    sev.sigev_notify_function = function;
    timer_t id{};
    timer_create (CLOCK_MONOTONIC, &sev, &id);
    callback_timer = id;
    itimerspec its{};
    its.it_value.tv_nsec = first_ms * 1000000;
    its.it_interval.tv_nsec = interval_ms * 1000000;
    timer_settime (id, 0, &its, nullptr);
    return id;
  }

  // Wait for a number of notifications, at most one second.
  int
  wait_callbacks (int n)
  {
    for (int i = 0; i < 1000 && callback_count < n; ++i)
      {
        rtos::sysclock.sleep_for (1);
      }
    rtos::sysclock.sleep_for (5);
    return callback_count >= n ? 0 : 1;
  }

  // Regression: disarming did not store the new interval, and rejected an
  // invalid one.
  int
  test_timer_disarm (void)
  {
    int failures = 0;
    timer_t id;
    sigevent sev = {};
    sev.sigev_notify = SIGEV_NONE;
    failures += check ("disarm, create",
                       timer_create (CLOCK_MONOTONIC, &sev, &id), 0);

    itimerspec its{};
    its.it_value = { 10, 0 };
    its.it_interval = { 5, 0 };
    timer_settime (id, 0, &its, nullptr);

    its.it_value = { 0, 0 };
    its.it_interval = { 2, 0 };
    failures += check ("disarm", timer_settime (id, 0, &its, nullptr), 0);
    itimerspec cur{};
    timer_gettime (id, &cur);
    failures += check (
        "disarmed, value",
        (cur.it_value.tv_sec == 0 && cur.it_value.tv_nsec == 0) ? 0 : 1, 0);
    failures += check ("disarmed, interval",
                       static_cast<int> (cur.it_interval.tv_sec), 2);

    its.it_interval = { 0, -1 };
    failures += check ("disarm, invalid interval",
                       timer_settime (id, 0, &its, nullptr), 0);
    timer_gettime (id, &cur);
    failures += check ("disarm, invalid interval, stored",
                       static_cast<int> (cur.it_interval.tv_sec), 0);

    its.it_value = { 1, 0 };
    failures += check (
        "arm, invalid interval",
        timer_settime (id, 0, &its, nullptr) == -1 && errno == EINVAL, 1);
    timer_delete (id);

    // No thread has this identifier.
    failures += check ("join PTHREAD_NULL",
                       pthread_join (PTHREAD_NULL, nullptr), ESRCH);
    failures += check ("self is not PTHREAD_NULL",
                       pthread_equal (pthread_self (), PTHREAD_NULL), 0);
    return failures;
  }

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
                        int& failures)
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

    const auto ticks = rtos::sysclock.now () - start;
    pthread_join (th, nullptr);
    set_clock_by (-step);
    failures += check ("wait while the clock is set", res, expected);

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

  // Regression: the absolute waits and timers did not follow the changes of
  // CLOCK_REALTIME, and time() ignored them.
  int
  test_clock_set (void)
  {
    int failures = 0;

    // Forward, past the deadline: the wait ends at once.
    for (wait_kind kind :
         { wait_kind::semaphore, wait_kind::mutex, wait_kind::condition,
           wait_kind::rwlock, wait_kind::sleep })
      {
        const int ms = wait_while_clock_set (
            kind, 3, 1000, kind == wait_kind::sleep ? 0 : ETIMEDOUT, failures);
        failures += check ("expired when the clock was set forward",
                           ms < 1000 ? 0 : ms, 0);
      }

    // Backwards: the deadline is later.
    const int ms = wait_while_clock_set (wait_kind::semaphore, 1, -1,
                                         ETIMEDOUT, failures);
    failures += check ("delayed when the clock was set back",
                       ms > 1500 ? 0 : ms, 0);

    // The timers.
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
    failures += check ("absolute timer moved",
                       (cur.it_value.tv_sec >= 8 && cur.it_value.tv_sec <= 10)
                           ? 0
                           : static_cast<int> (cur.it_value.tv_sec),
                       0);
    timer_gettime (relative, &cur);
    failures += check ("relative timer not moved",
                       cur.it_value.tv_sec >= 98 ? 0 : 1, 0);

    set_clock_by (20);
    rtos::sysclock.sleep_for (5);
    timer_gettime (absolute, &cur);
    failures += check (
        "absolute timer expired",
        (cur.it_value.tv_sec == 0 && cur.it_value.tv_nsec == 0) ? 0 : 1, 0);
    set_clock_by (-110);
    timer_delete (absolute);
    timer_delete (relative);

#if defined(OS_IS_CROSS_BUILD)
    // The functions of the C library tell the same time.
    timespec saved{};
    clock_gettime (CLOCK_REALTIME, &saved);
    const timespec then{ 1700000000, 0 };
    clock_settime (CLOCK_REALTIME, &then);
    const time_t seconds = time (nullptr);
    failures
        += check ("time() after clock_settime()",
                  (seconds >= 1700000000 && seconds <= 1700000002) ? 0 : 1, 0);
    timeval tv{};
    gettimeofday (&tv, nullptr);
    failures += check (
        "gettimeofday() after clock_settime()",
        (tv.tv_sec >= 1700000000 && tv.tv_sec <= 1700000002) ? 0 : 1, 0);
    clock_settime (CLOCK_REALTIME, &saved);
#endif // defined(OS_IS_CROSS_BUILD)

    return failures;
  }

  int
  test_timer_defects (void)
  {
    int failures = 0;
    itimerspec its{};

    // Deleted by its own function.
    callback_count = 0;
    callback_res = -1;
    timer_t id = start_timer (deleting_callback, 2, 2);
    failures += check ("delete in callback", wait_callbacks (1), 0);
    rtos::sysclock.sleep_for (10);
    failures += check ("delete in callback, result", callback_res, 0);
    failures += check ("no more notifications", callback_count, 1);
    failures += check ("deleted",
                       timer_gettime (id, &its) == -1 && errno == EINVAL, 1);

    // timer_delete() does not wait for the function to return.
    callback_started = 0;
    callback_ended = 0;
    id = start_timer (slow_callback, 1, 0);
    while (callback_started == 0)
      {
        rtos::sysclock.sleep_for (1);
      }
    failures += check ("delete during callback", timer_delete (id), 0);
    failures += check ("delete did not wait", callback_ended, 0);
    rtos::sysclock.sleep_for (50);
    failures += check ("callback ended", callback_ended, 1);

    // pthread_exit() in the function does not stop the notifications.
    callback_count = 0;
    id = start_timer (exiting_callback, 10, 10);
    failures += check ("notified after pthread_exit()", wait_callbacks (3), 0);
    timer_delete (id);
    rtos::sysclock.sleep_for (20);

    // Neither does a cancellation of the function itself.
    callback_count = 0;
    callback_res = -1;
    callback_ended = 0;
    id = start_timer (self_cancelling_callback, 10, 10);
    failures += check ("notified after cancellation", wait_callbacks (2), 0);
    failures += check ("cancel the callback thread", callback_res, 0);
    failures += check ("cancelled in the callback", callback_ended, 0);
    timer_delete (id);
    rtos::sysclock.sleep_for (20);

    // Each function starts with the cancellation enabled.
    callback_count = 0;
    callback_state = -1;
    id = start_timer (disabling_callback, 10, 10);
    failures += check ("disabling callback", wait_callbacks (2), 0);
    failures += check ("cancellation enabled again", callback_state,
                       PTHREAD_CANCEL_ENABLE);
    timer_delete (id);

    // Deleted by a function which then ends its thread.
    callback_count = 0;
    start_timer (deleting_exiting_callback, 5, 0);
    failures += check ("delete and exit", wait_callbacks (1), 0);
    callback_count = 0;
    id = start_timer (disabling_callback, 5, 0);
    failures
        += check ("notified after delete and exit", wait_callbacks (1), 0);
    timer_delete (id);

    // A relative timer does not expire early: with the current tick partly
    // elapsed, one more is needed.
    sigevent none = {};
    none.sigev_notify = SIGEV_NONE;
    timer_create (CLOCK_MONOTONIC, &none, &id);
    its = {};
    its.it_value.tv_nsec = 5000000;
    its.it_interval.tv_nsec = 5000000;
    itimerspec left{};
    rtos::sysclock.sleep_for (1); // Start of a tick.
    timer_settime (id, 0, &its, nullptr);
    timer_gettime (id, &left);
    failures += check (
        "relative timer not early",
        (left.it_value.tv_sec == 0 && left.it_value.tv_nsec > 5000000) ? 0 : 1,
        0);
    failures += check ("interval not changed",
                       left.it_interval.tv_nsec == 5000000 ? 0 : 1, 0);
    timer_delete (id);

    return failures;
  }

  // ---- Regressions: long durations. ---------------------------------------

  constexpr uint64_t ticks_per_day
      = uint64_t{ 24 } * 60 * 60 * rtos::clock_systick::frequency_hz;
  constexpr time_t seconds_per_day = 24 * 60 * 60;

  // Advance the system clock, as after a deep sleep, so that times of months
  // can be tested. The scheduler is locked, so that the threads which are
  // woken up run only afterwards.
  void
  advance_days (unsigned int days)
  {
    uint64_t ticks = days * ticks_per_day;
    {
      rtos::scheduler::critical_section scs;
      while (ticks != 0)
        {
          const uint32_t step = ticks > (1u << 30)
                                    ? (1u << 30)
                                    : static_cast<uint32_t> (ticks);
          rtos::sysclock.update_for_slept_time (step);
          ticks -= step;
        }
    }
    // Let the woken threads run.
    rtos::sysclock.sleep_for (10);
  }

  volatile int long_count = 0;

  void
  long_callback (sigval)
  {
    long_count = long_count + 1;
  }

  // The time, rounded to days.
  int
  in_days (const timespec& ts)
  {
    return static_cast<int> ((ts.tv_sec + seconds_per_day / 2)
                             / seconds_per_day);
  }

  volatile int long_sleep_result = -1;

  void*
  long_sleeper (void*)
  {
    timespec ts{};
    ts.tv_sec = 60 * seconds_per_day;
    long_sleep_result = nanosleep (&ts, nullptr);
    return nullptr;
  }

  // Regression: the sleeps and the timers longer than the core durations,
  // about 49.7 days at 1000 Hz, were silently shortened.
  int
  test_long_durations (void)
  {
    int failures = 0;

    sigevent sev{};
    sev.sigev_notify = SIGEV_THREAD;
    sev.sigev_notify_function = long_callback;
    timer_t id{};
    failures += check ("long timer create",
                       timer_create (CLOCK_MONOTONIC, &sev, &id), 0);

    // Once, after 60 days.
    itimerspec its{};
    itimerspec left{};
    its.it_value.tv_sec = 60 * seconds_per_day;
    long_count = 0;
    timer_settime (id, 0, &its, nullptr);
    timer_gettime (id, &left);
    failures += check ("long timer armed", in_days (left.it_value), 60);
    advance_days (50);
    timer_gettime (id, &left);
    failures += check ("long timer after 50 days", long_count, 0);
    failures += check ("long timer remaining", in_days (left.it_value), 10);
    advance_days (11);
    failures += check ("long timer expired", long_count, 1);
    advance_days (100);
    failures += check ("long timer expired once", long_count, 1);

    // A long interval, after a long first time.
    its.it_interval.tv_sec = 100 * seconds_per_day;
    long_count = 0;
    timer_settime (id, 0, &its, nullptr);
    timer_gettime (id, &left);
    failures += check ("long interval", in_days (left.it_interval), 100);
    advance_days (59);
    failures += check ("long periodic, before the first", long_count, 0);
    advance_days (2);
    failures += check ("long periodic, first", long_count, 1);
    advance_days (98);
    failures += check ("long periodic, before the second", long_count, 1);
    advance_days (2);
    failures += check ("long periodic, second", long_count, 2);

    // A short interval, after a long first time.
    its.it_interval.tv_sec = seconds_per_day;
    long_count = 0;
    timer_settime (id, 0, &its, nullptr);
    advance_days (59);
    failures += check ("long first, before it", long_count, 0);
    advance_days (1);
    failures += check ("long first", long_count, 1);
    advance_days (1);
    failures += check ("long first, then the interval", long_count, 2);
    timer_delete (id);

    // A sleep of 60 days.
    pthread_t th{};
    long_sleep_result = -1;
    pthread_create (&th, nullptr, long_sleeper, nullptr);
    rtos::sysclock.sleep_for (10);
    advance_days (50);
    failures += check ("long sleep after 50 days", long_sleep_result, -1);
    advance_days (11);
    failures += check ("long sleep ended", long_sleep_result, 0);
    pthread_join (th, nullptr);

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
  failures += test_mutex_errors ();
  failures += test_abandoned_mutex ();
  failures += test_priority_order ();
  failures += test_fifo ();
  failures += test_system ();
  failures += test_named_objects ();
#if defined(OS_INCLUDE_RTOS_STATISTICS_THREAD_CPU_CYCLES)
  failures += test_cpu_time ();
#endif
  failures += test_not_implemented ();
  failures += test_stream_locks ();
  failures += test_prioceiling ();
  failures += test_thread_attributes ();
  failures += test_threads ();
  failures += test_early_join ();
  failures += test_native_threads ();
  failures += test_core_exit ();
  failures += test_killed_thread ();
  failures += test_minimum_stack ();
  failures += test_once ();
  failures += test_cond_attributes ();
  failures += test_cond ();
  failures += test_semaphores ();
  failures += test_sched ();
  failures += test_sleep ();
  // Before test_timers(), so that the notification thread is not started yet.
  failures += test_no_memory ();
  failures += test_timers ();
  failures += test_timer_disarm ();
  failures += test_clock_set ();
  failures += test_keys ();
  failures += test_barriers ();
  failures += test_rwlocks ();
  failures += test_rwlock_readers ();
  failures += test_barrier_destroy ();
  failures += test_spinlocks ();
  failures += test_cancellation ();
  failures += test_cancellation_defects ();
  failures += test_file_cancellation ();
  failures += test_options_and_limits ();
  failures += test_once_defects ();
  failures += test_timer_defects ();
  // Last, since it moves the system clock by months.
  failures += test_long_durations ();

  if (failures != 0)
    {
      printf ("%s - %d failure(s)\n", test_name, failures);
      return 1;
    }

  printf ("%s - ok\n", test_name);
  return 0;
}

// ----------------------------------------------------------------------------
