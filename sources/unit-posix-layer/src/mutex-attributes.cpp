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
 * Functional tests of the mutex attributes.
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
  check_mutex_attributes (mt::suite& ts)
  {
    // The type and the protocol select the behaviour of a mutex. For each, the
    // default value, a change, and an invalid value are checked, together with
    // the life cycle of the attribute object.
    ts.test ("Type and protocol", [] (auto& t)
      {
        pthread_mutexattr_t attr;
        int v = -1;

        t.expect (mt::eq (pthread_mutexattr_init (&attr), 0)) << "attr init";
        t.expect (mt::eq (pthread_mutexattr_gettype (&attr, &v), 0))
            << "attr gettype";
        t.expect (mt::eq (v, PTHREAD_MUTEX_DEFAULT)) << "default type";
        t.expect (mt::eq (pthread_mutexattr_getprotocol (&attr, &v), 0))
            << "attr getprotocol";
        t.expect (mt::eq (v, PTHREAD_PRIO_NONE)) << "default protocol";

        t.expect (mt::eq (
            pthread_mutexattr_settype (&attr, PTHREAD_MUTEX_RECURSIVE), 0))
            << "settype recursive";
        pthread_mutexattr_gettype (&attr, &v);
        t.expect (mt::eq (v, PTHREAD_MUTEX_RECURSIVE)) << "type recursive";
        t.expect (mt::eq (pthread_mutexattr_settype (&attr, 99), EINVAL))
            << "settype invalid";
        t.expect (mt::eq (
            pthread_mutexattr_setprotocol (&attr, PTHREAD_PRIO_INHERIT), 0))
            << "setprotocol inherit";
        pthread_mutexattr_getprotocol (&attr, &v);
        t.expect (mt::eq (v, PTHREAD_PRIO_INHERIT)) << "protocol inherit";
        t.expect (mt::eq (pthread_mutexattr_setprotocol (&attr, 99), EINVAL))
            << "setprotocol invalid";
        t.expect (mt::eq (pthread_mutexattr_init (nullptr), EINVAL))
            << "attr null";
        t.expect (mt::eq (pthread_mutexattr_destroy (&attr), 0))
            << "attr destroy";
      });

    // As above, for the robustness, which decides what happens when the owner
    // terminates.
    ts.test ("Robustness", [] (auto& t)
      {
        pthread_mutexattr_t attr;
        int v = -1;

        pthread_mutexattr_init (&attr);
        t.expect (mt::eq (pthread_mutexattr_getrobust (&attr, &v), 0))
            << "attr getrobust";
        t.expect (mt::eq (v, PTHREAD_MUTEX_STALLED)) << "default robustness";
        t.expect (mt::eq (pthread_mutexattr_setrobust (&attr, 5), EINVAL))
            << "attr setrobust invalid";
        t.expect (mt::eq (
            pthread_mutexattr_setrobust (&attr, PTHREAD_MUTEX_ROBUST), 0))
            << "attr setrobust";
        pthread_mutexattr_getrobust (&attr, &v);
        t.expect (mt::eq (v, PTHREAD_MUTEX_ROBUST)) << "robustness set";
        pthread_mutexattr_destroy (&attr);
      });

    // The ceiling is used by the protect protocol, and must be a valid thread
    // priority; values below and above the range are refused.
    ts.test ("Priority ceiling", [] (auto& t)
      {
        pthread_mutexattr_t attr;
        int v = -1;
        const int ceiling = static_cast<int> (rtos::thread::priority::high);

        pthread_mutexattr_init (&attr);
        t.expect (mt::eq (pthread_mutexattr_getprioceiling (&attr, &v), 0))
            << "attr getprioceiling";
        t.expect (
            mt::eq (v, static_cast<int> (rtos::thread::priority::highest)))
            << "default ceiling";
        // The idle and interrupt priorities are reserved by the system.
        t.expect (mt::eq (
            pthread_mutexattr_setprioceiling (
                &attr, static_cast<int> (rtos::thread::priority::idle)),
            EINVAL))
            << "attr setprioceiling, too low";
        t.expect (
            mt::eq (pthread_mutexattr_setprioceiling (
                        &attr, static_cast<int> (rtos::thread::priority::isr)),
                    EINVAL))
            << "attr setprioceiling, too high";
        t.expect (
            mt::eq (pthread_mutexattr_setprioceiling (&attr, ceiling), 0))
            << "attr setprioceiling";
        pthread_mutexattr_getprioceiling (&attr, &v);
        t.expect (mt::eq (v, ceiling)) << "ceiling set";
        pthread_mutexattr_destroy (&attr);
      });
  }

  mt::static_suite ts_mutex_attributes{ "Mutex attributes", tr,
                                        check_mutex_attributes };
} // namespace

// ----------------------------------------------------------------------------
