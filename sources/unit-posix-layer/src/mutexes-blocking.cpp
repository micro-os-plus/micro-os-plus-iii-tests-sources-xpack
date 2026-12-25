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
 * Functional tests of the threads blocked by a mutex.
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

  // --------------------------------------------------------------------------

  void
  check_mutexes_blocking (mt::suite& ts)
  {
    // A locked mutex must block the other threads, and unlocking it must give
    // it to the one waiting. A thread of a higher priority tries to lock it,
    // and records its progress.
    ts.test ("Resumed by the owner", [] (auto& t)
      {
        pthread_mutex_init (&shared_mutex, nullptr);
        pthread_mutex_lock (&shared_mutex);
        shared_progress = 0;

        // Above the current thread, so that it runs and blocks at once.
        rtos::thread::attributes attr;
        attr.th_priority = rtos::thread::priority::above_normal;
        rtos::thread th{ "th-posix", blocked_func, nullptr, attr };

        // The value 1 shows that the thread started, and did not return from
        // the lock.
        t.expect (mt::eq (shared_progress, 1)) << "thread blocked";
        pthread_mutex_unlock (&shared_mutex);
        th.join ();
        t.expect (mt::eq (shared_progress, 2)) << "thread locked";
        t.expect (mt::eq (pthread_mutex_destroy (&shared_mutex), 0))
            << "destroy";
      });
  }

  mt::static_suite ts_mutexes_blocking{ "Mutexes - blocking", tr,
                                        check_mutexes_blocking };
} // namespace

// ----------------------------------------------------------------------------
