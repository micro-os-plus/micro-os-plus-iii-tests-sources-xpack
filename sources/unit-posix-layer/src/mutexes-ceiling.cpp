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
 * Functional tests of the priority ceilings of the mutexes.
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
  constexpr int ceiling = static_cast<int> (rtos::thread::priority::high);

  pthread_mutex_t shared_mutex;
  volatile int shared_progress = 0;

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

  // The shared mutex, with the protect protocol and the ceiling above.
  void
  create_protect_mutex (void)
  {
    pthread_mutexattr_t attr;
    pthread_mutexattr_init (&attr);
    pthread_mutexattr_setprotocol (&attr, PTHREAD_PRIO_PROTECT);
    pthread_mutexattr_setprioceiling (&attr, ceiling);
    pthread_mutex_init (&shared_mutex, &attr);
    pthread_mutexattr_destroy (&attr);
  }

  // --------------------------------------------------------------------------

  void
  check_mutexes_ceiling (mt::suite& ts)
  {
    // The ceiling is meaningful only with the protect protocol; the mutex
    // functions must refuse to read or change it for other mutexes.
    ts.test ("Without the protect protocol", [] (auto& t)
      {
        int v = -1;
        pthread_mutexattr_t attr;
        pthread_mutexattr_init (&attr);
        pthread_mutexattr_setprioceiling (&attr, ceiling);
        pthread_mutex_init (&shared_mutex, &attr);
        t.expect (
            mt::eq (pthread_mutex_getprioceiling (&shared_mutex, &v), EINVAL))
            << "getprioceiling, not protect";
        t.expect (mt::eq (
            pthread_mutex_setprioceiling (&shared_mutex, ceiling, nullptr),
            EINVAL))
            << "setprioceiling, not protect";
        pthread_mutex_destroy (&shared_mutex);
        pthread_mutexattr_destroy (&attr);
      });

    // The priority protect protocol avoids priority inversion by raising the
    // owner to the ceiling. The priority of the test thread is read before,
    // while, and after it owns the mutex.
    ts.test ("Priority of the owner", [] (auto& t)
      {
        create_protect_mutex ();
        int v = -1;
        t.expect (mt::eq (pthread_mutex_getprioceiling (&shared_mutex, &v), 0))
            << "getprioceiling";
        t.expect (mt::eq (v, ceiling)) << "mutex ceiling";

        // The owner runs at the ceiling.
        rtos::thread& crt = rtos::this_thread::thread ();
        int before = static_cast<int> (crt.priority ());
        t.expect (mt::eq (pthread_mutex_lock (&shared_mutex), 0)) << "lock";
        t.expect (mt::eq (static_cast<int> (crt.priority ()), ceiling))
            << "priority boosted";
        t.expect (mt::eq (pthread_mutex_unlock (&shared_mutex), 0))
            << "unlock";
        t.expect (mt::eq (static_cast<int> (crt.priority ()), before))
            << "priority restored";
        pthread_mutex_destroy (&shared_mutex);
      });

    // The ceiling of an existing mutex can be changed; the previous value must
    // be returned, and an invalid one refused.
    ts.test ("Change the ceiling", [] (auto& t)
      {
        create_protect_mutex ();
        int v = -1;
        int old = -1;
        int other = static_cast<int> (rtos::thread::priority::realtime);
        t.expect (mt::eq (
            pthread_mutex_setprioceiling (&shared_mutex, other, &old), 0))
            << "setprioceiling";
        t.expect (mt::eq (old, ceiling)) << "previous ceiling";
        pthread_mutex_getprioceiling (&shared_mutex, &v);
        t.expect (mt::eq (v, other)) << "new ceiling";
        t.expect (mt::eq (pthread_mutex_setprioceiling (
                              &shared_mutex,
                              static_cast<int> (rtos::thread::priority::isr),
                              nullptr),
                          EINVAL))
            << "setprioceiling invalid";
        pthread_mutex_destroy (&shared_mutex);
      });

    // A thread with a priority above the ceiling would break the protocol, so
    // it must not get the mutex. A realtime thread tries to lock it.
    ts.test ("Lock above the ceiling", [] (auto& t)
      {
        create_protect_mutex ();
        rtos::thread::attributes tattr;
        tattr.th_priority = rtos::thread::priority::realtime;
        shared_progress = 0;
        {
          rtos::thread th{ "th-posix-above", lock_result_func, nullptr,
                           tattr };
          th.join ();
        }
        t.expect (mt::eq (shared_progress, EINVAL))
            << "lock above the ceiling";
        pthread_mutex_destroy (&shared_mutex);
      });

    // pthread_mutex_init() must not trust the attribute object. The ceiling is
    // corrupted directly, since the setter refuses invalid values.
    ts.test ("Initialise with a bad ceiling", [] (auto& t)
      {
        pthread_mutexattr_t bad;
        pthread_mutexattr_init (&bad);
        pthread_mutexattr_setprotocol (&bad, PTHREAD_PRIO_PROTECT);
        bad.prioceiling = 1;
        t.expect (mt::eq (pthread_mutex_init (&shared_mutex, &bad), EINVAL))
            << "init with a bad ceiling";
        pthread_mutexattr_destroy (&bad);
      });
  }

  mt::static_suite ts_mutexes_ceiling{ "Mutexes - priority ceilings", tr,
                                       check_mutexes_ceiling };
} // namespace

// ----------------------------------------------------------------------------
