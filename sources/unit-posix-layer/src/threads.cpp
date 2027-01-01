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
 * Functional tests of the threads: the creation, the identifiers, and the
 * ways to join and to detach them.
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
  volatile int thread_flag = 0;
  pthread_t thread_self_id = 0;
  int token = 1;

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
  self_func (void*)
  {
    thread_self_id = pthread_self ();
    return nullptr;
  }

  void*
  late_func (void*)
  {
    rtos::sysclock.sleep_for (20 + extra_ticks);
    thread_flag = 1;
    return nullptr;
  }

  // Wait until the detached thread has ended.
  void
  wait_late_thread (void)
  {
    while (thread_flag == 0)
      {
        rtos::sysclock.sleep_for (1);
      }
    rtos::sysclock.sleep_for (5);
  }

  // --------------------------------------------------------------------------

  void
  check_threads (mt::suite& ts)
  {
    // The basic life cycle: create a thread, and receive the value returned by
    // its function when joining it.
    ts.test ("Return value", [] (auto& t)
      {
        pthread_t th;
        void* value = nullptr;

        t.expect (
            mt::eq (pthread_create (&th, nullptr, return_func, &token), 0))
            << "create";
        t.expect (mt::eq (pthread_join (th, &value), 0)) << "join";
        t.expect (value == &token) << "return value";
      });

    // pthread_exit() is the other way to end a thread, and must deliver the
    // value in the same way.
    ts.test ("pthread_exit()", [] (auto& t)
      {
        pthread_t th;
        void* value = nullptr;

        pthread_create (&th, nullptr, exit_func, &token);
        t.expect (mt::eq (pthread_join (th, &value), 0)) << "join, exit";
        t.expect (value == &token) << "exit value";
      });

    // The identifiers must be stable, distinct, and usable for comparisons,
    // and the functions must reject the invalid ones.
    ts.test ("Identifiers", [] (auto& t)
      {
        pthread_t th;
        pthread_t me = pthread_self ();
        t.expect (mt::ne (me, 0)) << "self is not zero";
        t.expect (mt::ne (pthread_equal (me, pthread_self ()), 0))
            << "self is stable";
        t.expect (mt::eq (pthread_join (me, nullptr), EDEADLK)) << "join self";
        t.expect (mt::eq (pthread_join (0, nullptr), ESRCH)) << "join unknown";
        t.expect (mt::eq (pthread_detach (0), ESRCH)) << "detach unknown";

        pthread_create (&th, nullptr, self_func, nullptr);
        pthread_join (th, nullptr);
        t.expect (mt::ne (pthread_equal (th, thread_self_id), 0))
            << "self in the thread";
        t.expect (mt::eq (pthread_equal (me, th), 0))
            << "different identifiers";

        // No thread has this identifier.
        t.expect (mt::eq (pthread_join (PTHREAD_NULL, nullptr), ESRCH))
            << "join PTHREAD_NULL";
        t.expect (mt::eq (pthread_equal (pthread_self (), PTHREAD_NULL), 0))
            << "self is not PTHREAD_NULL";
      });

    // An application may provide the memory of the stack, for example to place
    // it in a given area.
    ts.test ("Stack of the application", [] (auto& t)
      {
        pthread_t th;
        void* value = nullptr;
        size_t stack_size = 0;
        pthread_attr_t attr2;
        pthread_attr_init (&attr2);
        pthread_attr_getstacksize (&attr2, &stack_size);
        void* stack = malloc (stack_size);
        t.expect (
            mt::eq (pthread_attr_setstack (&attr2, stack, stack_size), 0))
            << "setstack";
        void* got_stack = nullptr;
        size_t got_size = 0;
        pthread_attr_getstack (&attr2, &got_stack, &got_size);
        t.expect (mt::eq (got_stack, stack)) << "stack address set";
        t.expect (
            mt::eq (pthread_create (&th, &attr2, return_func, &token), 0))
            << "create with a stack";
        t.expect (mt::eq (pthread_join (th, &value), 0))
            << "join with a stack";
        t.expect (value == &token) << "return with a stack";
        free (stack);
        pthread_attr_destroy (&attr2);
      });

    // A detached thread releases itself; it can neither be detached again, nor
    // joined.
    ts.test ("Detached", [] (auto& t)
      {
        pthread_t th;
        thread_flag = 0;
        pthread_create (&th, nullptr, late_func, nullptr);
        // Checked later, since the thread must not end before the last call,
        // and writing the report takes time.
        int res_detach = pthread_detach (th);
        int res_again = pthread_detach (th);
        int res_join = pthread_join (th, nullptr);
        wait_late_thread ();

        t.expect (mt::eq (res_detach, 0)) << "detach";
        t.expect (mt::eq (res_again, EINVAL)) << "detach again";
        t.expect (mt::eq (res_join, EINVAL)) << "join detached";
      });

    // As above, detached at the creation. The records of the detached threads
    // which ended are released by the next call of pthread_create(),
    // pthread_join(), or pthread_detach().
    ts.test ("Detached by the attributes", [] (auto& t)
      {
        pthread_t th;
        pthread_attr_t attr;
        pthread_attr_init (&attr);
        pthread_attr_setdetachstate (&attr, PTHREAD_CREATE_DETACHED);
        thread_flag = 0;
        int res_create = pthread_create (&th, &attr, late_func, nullptr);
        int res_join = pthread_join (th, nullptr);
        wait_late_thread ();
        t.expect (mt::eq (res_create, 0)) << "create detached";
        t.expect (mt::eq (res_join, EINVAL))
            << "join, detached by the attributes";
        t.expect (
            mt::eq (pthread_create (&th, nullptr, return_func, &token), 0))
            << "create, after a detached thread";
        pthread_join (th, nullptr);
        pthread_attr_destroy (&attr);
      });

    // Detaching a thread which already ended must release it.
    ts.test ("Detach a terminated thread", [] (auto& t)
      {
        pthread_t th;
        pthread_create (&th, nullptr, return_func, &token);
        rtos::sysclock.sleep_for (5);
        t.expect (mt::eq (pthread_detach (th), 0)) << "detach, terminated";
      });

    // The concurrency level has no effect in this implementation, but the
    // value must be stored and returned.
    ts.test ("Concurrency level", [] (auto& t)
      {
        t.expect (mt::eq (pthread_getconcurrency (), 0)) << "getconcurrency";
        t.expect (mt::eq (pthread_setconcurrency (3), 0)) << "setconcurrency";
        t.expect (mt::eq (pthread_getconcurrency (), 3))
            << "concurrency is stored";
        t.expect (mt::eq (pthread_setconcurrency (-1), EINVAL))
            << "setconcurrency invalid";
        pthread_setconcurrency (0);
      });

    // There are no processes, so the handlers are accepted and never called.
    ts.test ("Handlers of fork()", [] (auto& t)
      {
        t.expect (mt::eq (pthread_atfork (nullptr, nullptr, nullptr), 0))
            << "atfork";
      });
  }

  mt::static_suite ts_threads{ "Threads", tr, check_threads };
} // namespace

// ----------------------------------------------------------------------------
