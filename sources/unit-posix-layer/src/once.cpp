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
 * Functional tests of the one-time initialisation.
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
  // Used by a single test, since the routine runs only once.
  pthread_once_t once_control = PTHREAD_ONCE_INIT;
  volatile int once_count = 0;
  volatile int thread_flag = 0;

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

  // --------------------------------------------------------------------------

  void
  check_once (mt::suite& ts)
  {
    // The routine must run exactly once, and no caller may return before it
    // completed. Two threads call pthread_once() while the routine sleeps.
    ts.test ("Two threads", [] (auto& t)
      {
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

        t.expect (mt::eq (once_count, 1)) << "once ran once";
        // Each thread added the count which it saw on return.
        t.expect (mt::eq (thread_flag, 2)) << "both saw the completed routine";
        t.expect (mt::eq (pthread_once (&once_control, once_routine), 0))
            << "once again";
        t.expect (mt::eq (once_count, 1)) << "once did not run again";
      });

    // Null arguments must be reported.
    ts.test ("Null pointers", [] (auto& t)
      {
        pthread_once_t control = PTHREAD_ONCE_INIT;
        t.expect (mt::eq (pthread_once (nullptr, once_routine), EINVAL))
            << "once null";
        t.expect (mt::eq (pthread_once (&control, nullptr), EINVAL))
            << "once null routine";
      });
  }

  mt::static_suite ts_once{ "Once", tr, check_once };
} // namespace

// ----------------------------------------------------------------------------
