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

  if (failures != 0)
    {
      printf ("%s - %d failure(s)\n", test_name, failures);
      return 1;
    }

  printf ("%s - ok\n", test_name);
  return 0;
}

// ----------------------------------------------------------------------------
