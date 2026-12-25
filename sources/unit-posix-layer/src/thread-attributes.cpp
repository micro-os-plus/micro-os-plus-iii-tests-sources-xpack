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
 * Functional tests of the thread attributes.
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
  void
  check_thread_attributes (mt::suite& ts)
  {
    // The basic life cycle of an attribute object. The following tests check
    // each attribute: its default value, a valid change read back, and an
    // invalid value.
    ts.test ("Initialise", [] (auto& t)
      {
        pthread_attr_t attr;
        t.expect (mt::eq (pthread_attr_init (&attr), 0)) << "attr_init";
        t.expect (mt::eq (pthread_attr_init (nullptr), EINVAL))
            << "attr_init null";
        t.expect (mt::eq (pthread_attr_destroy (&attr), 0)) << "attr_destroy";
      });

    // The detach state decides whether the thread must be joined.
    ts.test ("Detach state", [] (auto& t)
      {
        pthread_attr_t attr;
        int v = -1;
        pthread_attr_init (&attr);
        pthread_attr_getdetachstate (&attr, &v);
        t.expect (mt::eq (v, PTHREAD_CREATE_JOINABLE))
            << "default detach state";
        t.expect (mt::eq (
            pthread_attr_setdetachstate (&attr, PTHREAD_CREATE_DETACHED), 0))
            << "setdetachstate";
        pthread_attr_getdetachstate (&attr, &v);
        t.expect (mt::eq (v, PTHREAD_CREATE_DETACHED)) << "detach state set";
        t.expect (mt::eq (pthread_attr_setdetachstate (&attr, 7), EINVAL))
            << "setdetachstate invalid";
        pthread_attr_destroy (&attr);
      });

    // By default the scheduling attributes of the creator are used, and those
    // of the object are ignored.
    ts.test ("Inherit scheduling", [] (auto& t)
      {
        pthread_attr_t attr;
        int v = -1;
        pthread_attr_init (&attr);
        pthread_attr_getinheritsched (&attr, &v);
        t.expect (mt::eq (v, PTHREAD_INHERIT_SCHED)) << "default inheritsched";
        t.expect (mt::eq (
            pthread_attr_setinheritsched (&attr, PTHREAD_EXPLICIT_SCHED), 0))
            << "setinheritsched";
        t.expect (mt::eq (pthread_attr_setinheritsched (&attr, 9), EINVAL))
            << "setinheritsched invalid";
        pthread_attr_destroy (&attr);
      });

    // The policy selects how threads of equal priority share the processor.
    ts.test ("Scheduling policy", [] (auto& t)
      {
        pthread_attr_t attr;
        int v = -1;
        pthread_attr_init (&attr);
        pthread_attr_getschedpolicy (&attr, &v);
        t.expect (mt::eq (v, SCHED_RR)) << "default policy";
        t.expect (mt::eq (pthread_attr_setschedpolicy (&attr, SCHED_FIFO), 0))
            << "setschedpolicy fifo";
        pthread_attr_getschedpolicy (&attr, &v);
        t.expect (mt::eq (v, SCHED_FIFO)) << "fifo is reported";
        // An unknown policy is not supported.
        t.expect (mt::eq (pthread_attr_setschedpolicy (&attr, 99), ENOTSUP))
            << "setschedpolicy invalid";
        t.expect (mt::eq (pthread_attr_setschedpolicy (&attr, SCHED_OTHER), 0))
            << "setschedpolicy other";
        pthread_attr_getschedpolicy (&attr, &v);
        t.expect (mt::eq (v, SCHED_OTHER)) << "other is reported";
        pthread_attr_destroy (&attr);
      });

    // All the threads compete in the whole system; the process scope is not
    // supported.
    ts.test ("Contention scope", [] (auto& t)
      {
        pthread_attr_t attr;
        int v = -1;
        pthread_attr_init (&attr);
        pthread_attr_getscope (&attr, &v);
        t.expect (mt::eq (v, PTHREAD_SCOPE_SYSTEM)) << "default scope";
        t.expect (mt::eq (pthread_attr_setscope (&attr, PTHREAD_SCOPE_PROCESS),
                          ENOTSUP))
            << "setscope process";
        t.expect (mt::eq (pthread_attr_setscope (&attr, 5), EINVAL))
            << "setscope invalid";
        pthread_attr_destroy (&attr);
      });

    // The priority must be kept by the object, and a priority reserved by the
    // system must be refused.
    ts.test ("Priority", [] (auto& t)
      {
        pthread_attr_t attr;
        sched_param param;
        pthread_attr_init (&attr);
        param.sched_priority = static_cast<int> (rtos::thread::priority::high);
        t.expect (mt::eq (pthread_attr_setschedparam (&attr, &param), 0))
            << "setschedparam";
        param.sched_priority = 0;
        pthread_attr_getschedparam (&attr, &param);
        t.expect (mt::eq (param.sched_priority,
                          static_cast<int> (rtos::thread::priority::high)))
            << "schedparam set";
        param.sched_priority = static_cast<int> (rtos::thread::priority::idle);
        t.expect (mt::eq (pthread_attr_setschedparam (&attr, &param), EINVAL))
            << "setschedparam invalid";
        pthread_attr_destroy (&attr);
      });

    // The stack size of the new thread is set by this attribute; a size which
    // is too small must be refused.
    ts.test ("Stack size", [] (auto& t)
      {
        pthread_attr_t attr;
        size_t sz = 0;
        pthread_attr_init (&attr);
        t.expect (mt::eq (pthread_attr_getstacksize (&attr, &sz), 0))
            << "getstacksize";
        t.expect (mt::gt (sz, 0)) << "default stack size is positive";
        t.expect (mt::eq (pthread_attr_setstacksize (&attr, 1), EINVAL))
            << "setstacksize too small";
        t.expect (mt::eq (pthread_attr_setstacksize (&attr, sz + 256), 0))
            << "setstacksize";
        size_t sz2 = 0;
        pthread_attr_getstacksize (&attr, &sz2);
        t.expect (mt::eq (sz2, sz + 256)) << "stack size set";
        pthread_attr_destroy (&attr);
      });

    // There is no memory protection, so only a guard of size zero can be
    // provided.
    ts.test ("Guard size", [] (auto& t)
      {
        pthread_attr_t attr;
        pthread_attr_init (&attr);
        size_t guard = 99;
        t.expect (mt::eq (pthread_attr_getguardsize (&attr, &guard), 0))
            << "getguardsize";
        t.expect (mt::eq (static_cast<int> (guard), 0)) << "no guard";
        t.expect (mt::eq (pthread_attr_setguardsize (&attr, 0), 0))
            << "setguardsize zero";
        t.expect (mt::eq (pthread_attr_setguardsize (&attr, 4096), EINVAL))
            << "setguardsize non-zero";
        pthread_attr_destroy (&attr);
      });
  }

  mt::static_suite ts_thread_attributes{ "Thread attributes", tr,
                                         check_thread_attributes };
} // namespace

// ----------------------------------------------------------------------------
