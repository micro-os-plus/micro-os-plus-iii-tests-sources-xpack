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
 * Functional tests of the barriers.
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

  // --------------------------------------------------------------------------

  // Regression: a barrier destroyed by the serial thread, before the other
  // ones left it, released the object which they were still using.
  void
  check_destroy_at_once (mt::test_case& t, bool is_killed)
  {
    barrier_left = 0;
    // A barrier for three threads, two waiters and the main one, so that the
    // main thread completes it and is expected to be the serial thread.
    t.expect (mt::eq (pthread_barrier_init (&leave_barrier, nullptr, 3), 0))
        << "barrier_init";
    rtos::thread* core[2] = {};
    pthread_t th[2] = {};
    for (int i = 0; i < 2; ++i)
      {
        // The waiters are lower, so they do not run when the barrier opens.
        th[i] = create_thread_at (t, current_priority () - 1, leave_waiter,
                                  &core[i], test_stacks[i]);
      }
    rtos::sysclock.sleep_for (5 + extra_ticks);
    // The identifiers, stored by the waiters, show that both of them reached
    // the barrier.
    t.require (core[0] != nullptr && core[1] != nullptr) << "the waiters run";
    t.expect (mt::eq (pthread_barrier_destroy (&leave_barrier), EBUSY))
        << "destroy while they wait";

    // Start at a tick, so that the waiters have time to finish.
    rtos::sysclock.sleep_for (1);
    int res_wait = pthread_barrier_wait (&leave_barrier);
    if (is_killed)
      {
        // One of the waiters is killed before it leaves.
        core[0]->kill ();
      }
    int res_destroy = pthread_barrier_destroy (&leave_barrier);
    int left = barrier_left;
    pthread_join (th[0], nullptr);
    pthread_join (th[1], nullptr);

    t.expect (mt::eq (res_wait, PTHREAD_BARRIER_SERIAL_THREAD))
        << "serial thread";
    // POSIX permits the destruction as soon as the barrier opens, while the
    // released threads are still inside pthread_barrier_wait(). The
    // destruction must wait for them.
    t.expect (mt::eq (res_destroy, 0)) << "destroy at once";
    // The counter, sampled when pthread_barrier_destroy() returned, shows how
    // many waiters had left by then; a killed one never counts. On QEMU, and
    // on a host, a delayed tick may resume this thread after the last waiter
    // left the barrier, but before it was counted.
    const int expected = is_killed ? 1 : 2;
    t.expect (
        mt::all_of (mt::ge (left, has_strict_timing ? expected : expected - 1),
                    mt::le (left, expected)))
        << "the waiters left";
  }

  void
  check_barriers (mt::suite& ts)
  {
    // The attribute object is the only way to request a shared barrier. The
    // sharing is read, and then set to an unsupported and to an invalid value.
    ts.test ("Attributes", [] (auto& t)
      {
        pthread_barrierattr_t attr;
        int v = -1;

        t.expect (mt::eq (pthread_barrierattr_init (&attr), 0))
            << "barrierattr_init";
        t.expect (mt::eq (pthread_barrierattr_getpshared (&attr, &v), 0))
            << "barrierattr_getpshared";
        t.expect (mt::eq (v, PTHREAD_PROCESS_PRIVATE)) << "pshared private";
        // Only one process exists, so a shared barrier is valid in POSIX, but
        // not supported (ENOTSUP), unlike an unknown value (EINVAL).
        t.expect (mt::eq (
            pthread_barrierattr_setpshared (&attr, PTHREAD_PROCESS_SHARED),
            ENOTSUP))
            << "pshared shared";
        t.expect (mt::eq (pthread_barrierattr_setpshared (&attr, 99), EINVAL))
            << "pshared invalid";
        pthread_barrierattr_destroy (&attr);
      });

    // The basic contract of a barrier: no thread passes before the last one
    // arrives, and exactly one of them is told that it is the serial thread.
    // Two threads are created, and the main thread is the third one, after
    // checking that the others are blocked.
    ts.test ("Three threads", [] (auto& t)
      {
        pthread_barrierattr_t attr;
        pthread_barrierattr_init (&attr);
        pthread_barrier_t barrier;
        t.expect (mt::eq (pthread_barrier_init (&barrier, nullptr, 0), EINVAL))
            << "barrier_init zero count";
        t.expect (mt::eq (pthread_barrier_init (&barrier, &attr, 3), 0))
            << "barrier_init";

        // Two threads and the main thread open the barrier.
        barrier_args a1{ &barrier, 0, 0 };
        barrier_args a2{ &barrier, 0, 0 };
        pthread_t th1;
        pthread_t th2;
        pthread_create (&th1, nullptr, barrier_func, &a1);
        pthread_create (&th2, nullptr, barrier_func, &a2);
        rtos::sysclock.sleep_for (20);
        // After 20 ticks neither thread has passed, since only two of the
        // three arrived.
        t.expect (mt::eq (a1.done + a2.done, 0)) << "threads wait";
        t.expect (mt::eq (pthread_barrier_destroy (&barrier), EBUSY))
            << "barrier_destroy busy";

        int res = pthread_barrier_wait (&barrier);
        t.expect (res == 0 || res == PTHREAD_BARRIER_SERIAL_THREAD)
            << "main passes";
        pthread_join (th1, nullptr);
        pthread_join (th2, nullptr);
        // Each thread stores 1 if the wait succeeded, and -1 if it failed.
        t.expect (mt::eq (a1.done + a2.done, 2)) << "threads passed";
        int serial = a1.serial + a2.serial
                     + (res == PTHREAD_BARRIER_SERIAL_THREAD ? 1 : 0);
        t.expect (mt::eq (serial, 1)) << "one serial thread";

        t.expect (mt::eq (pthread_barrier_destroy (&barrier), 0))
            << "barrier_destroy";
        // A destroyed barrier must be rejected, not waited on.
        t.expect (mt::eq (pthread_barrier_wait (&barrier), EINVAL))
            << "barrier_wait destroyed";
        pthread_barrierattr_destroy (&attr);
      });

    // The serial thread destroys the barrier immediately, which is permitted
    // by POSIX, but dangerous, as the other threads still use the object.
    // Waiters of a lower priority make sure that they are still inside the
    // barrier at that moment.
    ts.test ("Destroyed by the serial thread", check_destroy_at_once, false);
    // As above, but one waiter is killed before it leaves, so it never reports
    // that it left; the destruction must not wait for it for ever.
    ts.test ("Destroyed by the serial thread, a waiter is killed",
             check_destroy_at_once, true);
  }

  mt::static_suite ts_barriers{ "Barriers", tr, check_barriers };
} // namespace

// ----------------------------------------------------------------------------
