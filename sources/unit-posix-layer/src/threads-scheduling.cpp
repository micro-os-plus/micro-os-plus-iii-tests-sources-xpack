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
 * Functional tests of the priorities and of the policies of the threads.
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
  volatile int thread_priority = 0;
  volatile int thread_policy = 0;

  // Records its own priority and policy.
  void*
  self_func (void*)
  {
    sched_param param;
    int policy = 0;
    pthread_getschedparam (pthread_self (), &policy, &param);
    thread_policy = policy;
    thread_priority = param.sched_priority;
    return nullptr;
  }

  // Run a thread which records its priority and its policy.
  void
  run_self_thread (const pthread_attr_t* attr)
  {
    pthread_t th;
    thread_policy = -1;
    thread_priority = -1;
    pthread_create (&th, attr, self_func, nullptr);
    pthread_join (th, nullptr);
  }

#pragma GCC diagnostic push
#if defined(__clang__) // Clang only.
#pragma clang diagnostic ignored "-Wpadded"
#elif defined(__GNUC__) // GCC only, since Clang is handled above.
#pragma GCC diagnostic ignored "-Wpadded"
#endif // defined(__clang__)
  // Restores the priority and the policy of the current thread.
  struct saved_scheduling
  {
    saved_scheduling ()
    {
      pthread_getschedparam (me, &policy, &param);
    }

    saved_scheduling (const saved_scheduling&) = delete;
    saved_scheduling (saved_scheduling&&) = delete;
    saved_scheduling&
    operator= (const saved_scheduling&)
        = delete;
    saved_scheduling&
    operator= (saved_scheduling&&)
        = delete;

    ~saved_scheduling ()
    {
      pthread_setschedparam (me, policy, &param);
    }

    pthread_t me = pthread_self ();
    int policy = 0;
    sched_param param{};
  };
#pragma GCC diagnostic pop

  // --------------------------------------------------------------------------

  void
  check_threads_scheduling (mt::suite& ts)
  {
    // With default attributes, a new thread must take the priority and the
    // policy of its creator.
    ts.test ("Inherited", [] (auto& t)
      {
        sched_param mine;
        int policy = 0;
        t.expect (mt::eq (
            pthread_getschedparam (pthread_self (), &policy, &mine), 0))
            << "getschedparam, main";
        t.expect (mt::eq (policy, SCHED_RR)) << "policy, main";
        run_self_thread (nullptr);
        t.expect (mt::eq (thread_priority, mine.sched_priority))
            << "priority is inherited";
        t.expect (mt::eq (thread_policy, SCHED_RR)) << "policy of the thread";
      });

    // With PTHREAD_EXPLICIT_SCHED, the priority of the attributes must be
    // used.
    ts.test ("Explicit priority", [] (auto& t)
      {
        pthread_attr_t attr;
        pthread_attr_init (&attr);
        pthread_attr_setinheritsched (&attr, PTHREAD_EXPLICIT_SCHED);
        sched_param param;
        param.sched_priority = static_cast<int> (rtos::thread::priority::high);
        pthread_attr_setschedparam (&attr, &param);
        run_self_thread (&attr);
        pthread_attr_destroy (&attr);

        t.expect (mt::eq (thread_priority,
                          static_cast<int> (rtos::thread::priority::high)))
            << "explicit priority";
      });

    // As above, for the policy, which is made different from that of the
    // creator, so that inheritance cannot satisfy the test.
    ts.test ("Explicit policy", [] (auto& t)
      {
        saved_scheduling saved;
        pthread_attr_t attr;
        pthread_attr_init (&attr);
        pthread_attr_setinheritsched (&attr, PTHREAD_EXPLICIT_SCHED);
        sched_param param;
        param.sched_priority = static_cast<int> (rtos::thread::priority::high);
        pthread_attr_setschedparam (&attr, &param);

        pthread_setschedparam (saved.me, SCHED_OTHER, &saved.param);
        pthread_attr_setschedpolicy (&attr, SCHED_RR);
        run_self_thread (&attr);
        t.expect (mt::eq (thread_policy, SCHED_RR)) << "explicit rr";

        pthread_setschedparam (saved.me, SCHED_RR, &saved.param);
        pthread_attr_setschedpolicy (&attr, SCHED_OTHER);
        run_self_thread (&attr);
        t.expect (mt::eq (thread_policy, SCHED_OTHER)) << "explicit other";
        pthread_attr_destroy (&attr);
      });

    // A running thread can change its own priority and policy; the values are
    // read back. The original ones are restored by the helper object.
    ts.test ("Change the priority", [] (auto& t)
      {
        saved_scheduling saved;
        int policy = 0;
        sched_param param;

        t.expect (mt::eq (
            pthread_setschedprio (
                saved.me, static_cast<int> (rtos::thread::priority::high)),
            0))
            << "setschedprio";
        pthread_getschedparam (saved.me, &policy, &param);
        t.expect (mt::eq (param.sched_priority,
                          static_cast<int> (rtos::thread::priority::high)))
            << "priority changed";
        t.expect (mt::eq (
            pthread_setschedparam (saved.me, SCHED_FIFO, &saved.param), 0))
            << "setschedparam";
        pthread_getschedparam (saved.me, &policy, &param);
        t.expect (mt::eq (param.sched_priority, saved.param.sched_priority))
            << "priority restored";
        t.expect (mt::eq (policy, SCHED_FIFO)) << "policy is fifo";
      });

    // Each policy must be reported as set, and be inherited by the threads
    // created afterwards. The test is repeated for two policies.
    ts.test_each ("Change the policy", { SCHED_FIFO, SCHED_OTHER },
                  [] (auto& t, int expected)
      {
        saved_scheduling saved;
        int policy = 0;
        sched_param param;

        t.expect (mt::eq (
            pthread_setschedparam (saved.me, expected, &saved.param), 0))
            << "setschedparam";
        pthread_getschedparam (saved.me, &policy, &param);
        t.expect (mt::eq (policy, expected)) << "policy";
        run_self_thread (nullptr);
        t.expect (mt::eq (thread_policy, expected))
            << "the policy is inherited";
      });

    // Unknown policies, priorities and threads must be reported.
    ts.test ("Errors", [] (auto& t)
      {
        saved_scheduling saved;
        int policy = 0;
        sched_param param;

        t.expect (mt::eq (pthread_setschedparam (saved.me, 99, &saved.param),
                          ENOTSUP))
            << "setschedparam, bad policy";
        // The priority 1 is below the range of the user threads, which starts
        // at rtos::thread::priority::lowest.
        t.expect (mt::eq (pthread_setschedprio (saved.me, 1), EINVAL))
            << "setschedprio, bad priority";
        t.expect (mt::eq (pthread_setschedprio (0, 100), ESRCH))
            << "setschedprio, unknown";
        t.expect (mt::eq (pthread_getschedparam (0, &policy, &param), ESRCH))
            << "getschedparam, unknown";
      });
  }

  mt::static_suite ts_threads_scheduling{ "Threads - scheduling", tr,
                                          check_threads_scheduling };
} // namespace

// ----------------------------------------------------------------------------
