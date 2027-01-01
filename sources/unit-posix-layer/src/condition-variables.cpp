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
 * Functional tests of the condition variables.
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
  // Destroyed by the test which uses it.
  pthread_cond_t static_cond = PTHREAD_COND_INITIALIZER;

#pragma GCC diagnostic push
#if defined(__clang__) // Clang only.
#pragma clang diagnostic ignored "-Wpadded"
#elif defined(__GNUC__) // GCC only, since Clang is handled above.
#pragma GCC diagnostic ignored "-Wpadded"
#endif // defined(__clang__)
  struct cond_args
  {
    pthread_mutex_t* mutex;
    pthread_cond_t* cond;
    volatile int ready;
    volatile int waiting;
    volatile int done;
    volatile int res;
  };

  // A mutex and a condition variable, and the attributes of a thread above
  // the current one, so that the waiters run at once.
  struct cond_fixture
  {
    cond_fixture ()
    {
      pthread_mutex_init (&mutex, nullptr);
      pthread_cond_init (&cond, nullptr);
      pthread_attr_init (&attr);
      pthread_attr_setinheritsched (&attr, PTHREAD_EXPLICIT_SCHED);
      sched_param param;
      param.sched_priority
          = static_cast<int> (rtos::thread::priority::above_normal);
      pthread_attr_setschedparam (&attr, &param);
    }

    cond_fixture (const cond_fixture&) = delete;
    cond_fixture (cond_fixture&&) = delete;
    cond_fixture&
    operator= (const cond_fixture&)
        = delete;
    cond_fixture&
    operator= (cond_fixture&&)
        = delete;

    ~cond_fixture ()
    {
      pthread_attr_destroy (&attr);
      pthread_cond_destroy (&cond);
      pthread_mutex_destroy (&mutex);
    }

    pthread_mutex_t mutex;
    pthread_cond_t cond;
    pthread_attr_t attr;
  };
#pragma GCC diagnostic pop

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

  // --------------------------------------------------------------------------

  void
  check_condition_variables (mt::suite& ts)
  {
    // The attributes select the clock of the timed waits. The default value, a
    // change, and the invalid cases are checked.
    ts.test ("Attributes", [] (auto& t)
      {
        pthread_condattr_t attr;
        clockid_t clk = CLOCK_MONOTONIC;

        t.expect (mt::eq (pthread_condattr_init (&attr), 0))
            << "condattr_init";
        t.expect (mt::eq (pthread_condattr_getclock (&attr, &clk), 0))
            << "condattr_getclock";
        t.expect (mt::eq (clk, CLOCK_REALTIME)) << "default clock";
        t.expect (
            mt::eq (pthread_condattr_setclock (&attr, CLOCK_MONOTONIC), 0))
            << "condattr_setclock";
        pthread_condattr_getclock (&attr, &clk);
        t.expect (mt::eq (clk, CLOCK_MONOTONIC)) << "clock set";
        t.expect (
            mt::eq (pthread_condattr_setclock (&attr, __posix_to_clockid (99)),
                    EINVAL))
            << "condattr_setclock invalid";
        t.expect (mt::eq (pthread_condattr_destroy (&attr), 0))
            << "condattr_destroy";
        t.expect (mt::eq (pthread_condattr_init (nullptr), EINVAL))
            << "condattr null";
      });

    // The basic life cycle, and the rejection of an object which was
    // destroyed.
    ts.test ("Create and destroy", [] (auto& t)
      {
        pthread_cond_t cond;
        t.expect (mt::eq (pthread_cond_init (&cond, nullptr), 0))
            << "cond_init";
        t.expect (mt::eq (pthread_cond_destroy (&cond), 0)) << "cond_destroy";
        t.expect (mt::eq (pthread_cond_signal (&cond), EINVAL))
            << "destroyed cond";
      });

    // Null pointers must be reported, rather than cause a fault.
    ts.test ("Null pointers", [] (auto& t)
      {
        cond_fixture f;
        t.expect (mt::eq (pthread_cond_signal (nullptr), EINVAL))
            << "cond null";
        t.expect (mt::eq (pthread_cond_wait (&f.cond, nullptr), EINVAL))
            << "cond_wait null mutex";
      });

    // The main use of a condition variable: a waiter of a higher priority
    // blocks, and a signal wakes it up after the predicate is set.
    ts.test ("signal()", [] (auto& t)
      {
        cond_fixture f;
        cond_args a{ &f.mutex, &f.cond, 0, 0, 0, 0 };
        pthread_t th;
        pthread_create (&th, &f.attr, cond_waiter, &a);
        wait_waiters (a, 1);
        pthread_mutex_lock (&f.mutex);
        a.ready = 1;
        int res = pthread_cond_signal (&f.cond);
        pthread_mutex_unlock (&f.mutex);
        pthread_join (th, nullptr);
        t.expect (mt::eq (res, 0)) << "signal";
        t.expect (mt::eq (a.done, 1)) << "waiter woken";
        t.expect (mt::eq (a.res, 0)) << "waiter result";
      });

    // A broadcast must wake up all the waiters, not only one; two threads
    // wait, and both must finish.
    ts.test ("broadcast()", [] (auto& t)
      {
        cond_fixture f;
        cond_args a{ &f.mutex, &f.cond, 0, 0, 0, 0 };
        pthread_t th1;
        pthread_t th2;
        pthread_create (&th1, &f.attr, cond_waiter, &a);
        pthread_create (&th2, &f.attr, cond_waiter, &a);
        wait_waiters (a, 2);
        pthread_mutex_lock (&f.mutex);
        a.ready = 1;
        int res = pthread_cond_broadcast (&f.cond);
        pthread_mutex_unlock (&f.mutex);
        pthread_join (th1, nullptr);
        pthread_join (th2, nullptr);
        t.expect (mt::eq (res, 0)) << "broadcast";
        t.expect (mt::eq (a.done, 2)) << "all waiters woken";
        t.expect (mt::eq (a.res, 0)) << "waiters result";
      });

    // A statically initialised object is created at its first use, so it must
    // be usable without pthread_cond_init(), and then be destroyed normally.
    ts.test ("Static initialiser", [] (auto& t)
      {
        cond_fixture f;
        cond_args a{ &f.mutex, &static_cond, 0, 0, 0, 0 };
        pthread_t th;
        pthread_create (&th, &f.attr, cond_waiter, &a);
        wait_waiters (a, 1);
        pthread_mutex_lock (&f.mutex);
        a.ready = 1;
        pthread_cond_signal (&static_cond);
        pthread_mutex_unlock (&f.mutex);
        pthread_join (th, nullptr);
        t.expect (mt::eq (a.done, 1)) << "static cond";
        t.expect (mt::eq (pthread_cond_destroy (&static_cond), 0))
            << "static cond destroy";
        t.expect (mt::eq (pthread_cond_signal (&static_cond), EINVAL))
            << "destroyed cond";
      });
  }

  mt::static_suite ts_condition_variables{ "Condition variables", tr,
                                           check_condition_variables };

  // --------------------------------------------------------------------------

  // The time read after a wait, and its result.
  void
  check_timeout (mt::test_case& t, int res, const timespec& abstime,
                 const timespec& after)
  {
    t.expect (mt::eq (res, ETIMEDOUT)) << "result";
    t.expect (mt::ge (diff_ms (after, abstime), 0))
        << "not earlier than the deadline";
    t.expect (mt::le (diff_ms (after, abstime), max_late_ms))
        << "not much later than the deadline";
  }

  // Signals the condition variable; the mutex is free only while the main
  // thread waits.
  void*
  signal_func (void* arg)
  {
    cond_fixture* f = static_cast<cond_fixture*> (arg);
    pthread_mutex_lock (&f->mutex);
    pthread_cond_signal (&f->cond);
    pthread_mutex_unlock (&f->mutex);
    return nullptr;
  }

  void
  check_condition_variables_timed (mt::suite& ts)
  {
    // A timed wait which is not signalled must end at the deadline, neither
    // earlier nor much later, with the mutex owned.
    ts.test ("Timeout", [] (auto& t)
      {
        cond_fixture f;
        timespec abstime;
        timespec after;

        pthread_mutex_lock (&f.mutex);
        clock_gettime (CLOCK_REALTIME, &abstime);
        add_ms (abstime, 20);
        int res = pthread_cond_timedwait (&f.cond, &f.mutex, &abstime);
        clock_gettime (CLOCK_REALTIME, &after);

        check_timeout (t, res, abstime, after);
        // Unlocking succeeds only if the thread owns the mutex. So this shows
        // that the mutex is owned again after the timeout.
        t.expect (mt::eq (pthread_mutex_unlock (&f.mutex), 0))
            << "mutex owned after the timeout";
      });

    // A signal must end a timed wait before its deadline, which is 5 s away.
    // The signalling thread can take the mutex only while the waiter waits.
    ts.test ("Signalled before the deadline", [] (auto& t)
      {
        cond_fixture f;
        timespec start;
        timespec abstime;
        timespec after;

        pthread_mutex_lock (&f.mutex);
        pthread_t th;
        pthread_create (&th, nullptr, signal_func, &f);
        clock_gettime (CLOCK_REALTIME, &start);
        abstime = start;
        add_ms (abstime, 5000);
        int res = pthread_cond_timedwait (&f.cond, &f.mutex, &abstime);
        clock_gettime (CLOCK_REALTIME, &after);
        pthread_mutex_unlock (&f.mutex);
        pthread_join (th, nullptr);

        t.expect (mt::eq (res, 0)) << "result";
        t.expect (mt::le (diff_ms (after, start),
                          has_strict_timing ? max_late_ms : 1000))
            << "woken before the deadline";
      });

    // A deadline which already passed must not block.
    ts.test ("Deadline in the past", [] (auto& t)
      {
        cond_fixture f;
        timespec abstime = { 0, 0 };
        pthread_mutex_lock (&f.mutex);
        t.expect (mt::eq (pthread_cond_timedwait (&f.cond, &f.mutex, &abstime),
                          ETIMEDOUT))
            << "timedwait, past deadline";
        pthread_mutex_unlock (&f.mutex);
      });

    // An invalid deadline must be reported, not treated as a time.
    ts.test ("Invalid deadline", [] (auto& t)
      {
        cond_fixture f;
        timespec abstime = { 1, 1000000000 };
        pthread_mutex_lock (&f.mutex);
        t.expect (mt::eq (pthread_cond_timedwait (&f.cond, &f.mutex, &abstime),
                          EINVAL))
            << "timedwait, invalid deadline";
        pthread_mutex_unlock (&f.mutex);
      });

    // pthread_cond_clockwait() selects the clock for each call. It is checked
    // with CLOCK_MONOTONIC, and with an unknown clock.
    ts.test ("Timeout, monotonic clock", [] (auto& t)
      {
        cond_fixture f;
        timespec abstime;
        pthread_mutex_lock (&f.mutex);
        clock_gettime (CLOCK_MONOTONIC, &abstime);
        add_ms (abstime, 20);
        t.expect (mt::eq (pthread_cond_clockwait (&f.cond, &f.mutex,
                                                  CLOCK_MONOTONIC, &abstime),
                          ETIMEDOUT))
            << "clockwait, monotonic";
        t.expect (
            mt::eq (pthread_cond_clockwait (&f.cond, &f.mutex,
                                            __posix_to_clockid (99), &abstime),
                    EINVAL))
            << "clockwait, invalid clock";
        pthread_mutex_unlock (&f.mutex);
      });

    // The clock set in the attributes must be used by
    // pthread_cond_timedwait(). The deadline is computed on the monotonic
    // clock; on the real time clock it would be far in the past.
    ts.test ("Timeout, clock of the attributes", [] (auto& t)
      {
        cond_fixture f;
        timespec abstime;
        timespec after;
        pthread_condattr_t cattr;
        pthread_condattr_init (&cattr);
        pthread_condattr_setclock (&cattr, CLOCK_MONOTONIC);
        pthread_cond_t cond;
        pthread_cond_init (&cond, &cattr);

        pthread_mutex_lock (&f.mutex);
        clock_gettime (CLOCK_MONOTONIC, &abstime);
        add_ms (abstime, 20);
        int res = pthread_cond_timedwait (&cond, &f.mutex, &abstime);
        clock_gettime (CLOCK_MONOTONIC, &after);
        pthread_mutex_unlock (&f.mutex);
        pthread_cond_destroy (&cond);
        pthread_condattr_destroy (&cattr);

        check_timeout (t, res, abstime, after);
      });

    // A wait which timed out must leave the waiting list. After two such
    // waits, a single signal is sent to one waiting thread.
    ts.test ("Signalled after timeouts", [] (auto& t)
      {
        cond_fixture f;
        timespec abstime = { 0, 0 };
        pthread_mutex_lock (&f.mutex);
        int res_past = pthread_cond_timedwait (&f.cond, &f.mutex, &abstime);
        clock_gettime (CLOCK_REALTIME, &abstime);
        add_ms (abstime, 20);
        int res_timeout = pthread_cond_timedwait (&f.cond, &f.mutex, &abstime);
        pthread_mutex_unlock (&f.mutex);

        cond_args a{ &f.mutex, &f.cond, 0, 0, 0, 0 };
        pthread_t th;
        pthread_create (&th, &f.attr, cond_waiter, &a);
        wait_waiters (a, 1);
        pthread_mutex_lock (&f.mutex);
        a.ready = 1;
        int res_signal = pthread_cond_signal (&f.cond);
        pthread_mutex_unlock (&f.mutex);

        for (int i = 0; i < 1000 && a.done == 0; ++i)
          {
            rtos::sysclock.sleep_for (1);
          }
        bool is_woken = a.done == 1;
        if (!is_woken)
          {
            // Release the thread, so that the test ends.
            pthread_cond_broadcast (&f.cond);
          }
        pthread_join (th, nullptr);

        t.expect (mt::eq (res_past, ETIMEDOUT)) << "deadline in the past";
        t.expect (mt::eq (res_timeout, ETIMEDOUT)) << "timeout";
        t.expect (mt::eq (res_signal, 0)) << "signal";
        // A stale entry in the list would take the signal.
        t.expect (is_woken) << "the waiting thread is woken";
        t.expect (mt::eq (a.res, 0)) << "result of the wait";
      });
  }

  mt::static_suite ts_condition_variables_timed{
    "Condition variables - timed waits", tr, check_condition_variables_timed
  };
} // namespace

// ----------------------------------------------------------------------------
