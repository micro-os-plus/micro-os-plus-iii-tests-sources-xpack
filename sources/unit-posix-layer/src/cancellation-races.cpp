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
 * Functional tests of the cancellation requests which arrive together with
 * other events, or while the thread terminates.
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
  sem_t cancel_sem;
  pthread_mutex_t cancel_mutex;
  pthread_cond_t cancel_cond;
  volatile int cancel_stage = 0;
  pthread_key_t cancel_key;
  int cancel_marker = 0;
  volatile int defect_flag = 0;
  volatile int defect_res = 0;
  volatile int defect_done = 0;
  pthread_barrier_t defect_barrier;
  pthread_rwlock_t defect_rwlock;

  rtos::thread* volatile defect_native = nullptr;

  void
  wait_stage (int stage)
  {
    while (cancel_stage != stage)
      {
        rtos::sysclock.sleep_for (1);
      }
    // Let the thread block.
    rtos::sysclock.sleep_for (10 + extra_ticks);
  }

  // Unlocks the mutex which the condition wait re-locked.
  void
  unlock_handler (void*)
  {
    pthread_mutex_unlock (&cancel_mutex);
  }

  // The cancellation request arrives together with the semaphore.
  void*
  cancel_with_event_thread (void*)
  {
    cancel_stage = 1;
    sem_wait (&cancel_sem);
    pthread_setcancelstate (PTHREAD_CANCEL_DISABLE, nullptr);
    defect_flag = rtos::this_thread::thread ().interrupted () ? 1 : 0;
    timespec rq = { 0, 2000000 };
    defect_res = nanosleep (&rq, nullptr);
    pthread_setcancelstate (PTHREAD_CANCEL_ENABLE, nullptr);
    pthread_testcancel ();
    cancel_stage = 2; // Must not be reached.
    return nullptr;
  }

  // Waits with the interrupted flag set, at a barrier if the argument is
  // null, otherwise for a read lock.
  void*
  interrupted_wait_thread (void* arg)
  {
    defect_native = &rtos::this_thread::thread ();
    rtos::this_thread::thread ().interrupt (true);
    if (arg == nullptr)
      {
        pthread_barrier_wait (&defect_barrier);
      }
    else
      {
        pthread_rwlock_rdlock (&defect_rwlock);
        pthread_rwlock_unlock (&defect_rwlock);
      }
    defect_flag = rtos::this_thread::thread ().interrupted () ? 1 : 0;
    rtos::this_thread::thread ().interrupt (false);
    defect_done = 1;
    return nullptr;
  }

  // Waits once for the condition variable, and counts the wake-ups.
  void*
  cond_waiter_thread (void*)
  {
    pthread_mutex_lock (&cancel_mutex);
    pthread_cleanup_push (unlock_handler, nullptr);
    pthread_cond_wait (&cancel_cond, &cancel_mutex);
    defect_done = defect_done + 1;
    pthread_cleanup_pop (1);
    return nullptr;
  }

  // Reaches a cancellation point while the thread terminates.
  void
  sleeping_handler (void*)
  {
    timespec rq = { 0, 2000000 };
    nanosleep (&rq, nullptr);
    defect_done = defect_done + 1;
  }

  // Exits, or returns, with a cancellation request pending.
  void*
  cancel_self_thread (void* arg)
  {
    pthread_setspecific (cancel_key, &cancel_marker);
    pthread_cleanup_push (sleeping_handler, nullptr);
    pthread_cancel (pthread_self ());
    if (arg != nullptr)
      {
        pthread_exit (&cancel_marker);
      }
    pthread_cleanup_pop (0);
    return &cancel_marker;
  }

  // --------------------------------------------------------------------------

  // The internal waits of the barriers and of the read-write locks do not
  // depend on the interrupted flag.
  void
  check_interrupted_wait (mt::test_case& t, bool is_barrier)
  {
    pthread_barrier_init (&defect_barrier, nullptr, 2);
    pthread_rwlock_init (&defect_rwlock, nullptr);
    defect_native = nullptr;
    defect_flag = -1;
    defect_done = 0;
    if (!is_barrier)
      {
        pthread_rwlock_wrlock (&defect_rwlock);
      }
    pthread_t th = create_thread_at (
        t, static_cast<int> (rtos::thread::priority::below_normal),
        interrupted_wait_thread, is_barrier ? nullptr : &cancel_marker);
    rtos::sysclock.sleep_for (10 + extra_ticks);
    // The thread waits, with the flag held back; if it spins instead,
    // clear the flag, to rescue it.
    rtos::thread* native = defect_native;
    t.require (native != nullptr) << "the thread runs";
    const bool is_spinning = native->interrupted ();
    if (is_spinning)
      {
        native->interrupt (false);
        rtos::sysclock.sleep_for (10);
      }
    if (is_barrier)
      {
        pthread_barrier_wait (&defect_barrier);
      }
    else
      {
        pthread_rwlock_unlock (&defect_rwlock);
      }
    pthread_join (th, nullptr);
    pthread_barrier_destroy (&defect_barrier);
    pthread_rwlock_destroy (&defect_rwlock);

    // A thread which spins with the flag set would never let lower priority
    // threads run.
    t.expect (!is_spinning) << "interrupted wait blocks";
    t.expect (mt::eq (defect_done, 1)) << "interrupted wait ended";
    // The flag, set before the wait, must still be set after it, since the
    // wait is not a cancellation point and must not consume it.
    t.expect (mt::eq (defect_flag, 1)) << "flag restored";
  }

  // A terminating thread does not act on a pending request.
  void
  check_terminating (mt::test_case& t, void* arg, int completed)
  {
    pthread_t th;
    void* res = nullptr;
    pthread_key_create (&cancel_key, sleeping_handler);
    defect_done = 0;
    pthread_create (&th, nullptr, cancel_self_thread, arg);
    pthread_join (th, &res);
    pthread_key_delete (cancel_key);

    // The value passed to pthread_exit(), or returned, must not be replaced by
    // PTHREAD_CANCELED.
    t.expect (res == &cancel_marker) << "exit value";
    // The number of functions which ran past their call to nanosleep(): the
    // destructor, and, for pthread_exit(), also the clean-up handler.
    t.expect (mt::eq (defect_done, completed)) << "completed";
  }

  // --------------------------------------------------------------------------

  void
  check_cancellation_races (mt::suite& ts)
  {
    // An event and a cancellation request can arrive before the thread runs
    // again. Both are generated in a critical section, and the thread then
    // checks that the interrupted flag of the core does not remain set, which
    // would break the next wait.
    ts.test ("Together with an event", [] (auto& t)
      {
        pthread_t th;
        void* res = nullptr;
        sem_init (&cancel_sem, 0, 0);
        cancel_stage = 0;
        defect_flag = -1;
        defect_res = -1;
        pthread_create (&th, nullptr, cancel_with_event_thread, nullptr);
        wait_stage (1);
        {
          rtos::scheduler::critical_section cs;
          sem_post (&cancel_sem);
          pthread_cancel (th);
        }
        pthread_join (th, &res);
        // The interrupted flag was cleared.
        t.expect (mt::eq (defect_flag, 0)) << "event and cancel: flag";
        // A flag left set would make this unrelated sleep fail.
        t.expect (mt::eq (defect_res, 0)) << "event and cancel: nanosleep";
        // The event won, but the request is not lost; it is acted upon by
        // pthread_testcancel().
        t.expect (res == PTHREAD_CANCELED)
            << "event and cancel: still pending";
        sem_destroy (&cancel_sem);
      });

    // The waits of a barrier are not cancellation points, so a set interrupted
    // flag must neither end them, nor make them poll. A thread of a lower
    // priority sets its own flag, and waits at a barrier.
    ts.test ("Interrupted wait at a barrier", check_interrupted_wait, true);
    // As above, for the wait of a read lock, held back by a writer.
    ts.test ("Interrupted wait for a read lock", check_interrupted_wait,
             false);

    // POSIX requires that a cancelled waiter does not consume a signal which
    // other waiters could receive. Two threads wait, and one signal and the
    // cancellation of the first are issued together; the second one must wake
    // up.
    ts.test ("Together with a signal", [] (auto& t)
      {
        const int above
            = static_cast<int> (rtos::thread::priority::above_normal);
        void* res = nullptr;
        pthread_mutex_init (&cancel_mutex, nullptr);
        pthread_cond_init (&cancel_cond, nullptr);
        defect_done = 0;
        pthread_t first
            = create_thread_at (t, above, cond_waiter_thread, nullptr);
        pthread_t second
            = create_thread_at (t, above, cond_waiter_thread, nullptr);
        {
          rtos::scheduler::critical_section cs;
          pthread_cond_signal (&cancel_cond);
          pthread_cancel (first);
        }
        rtos::sysclock.sleep_for (10);
        const int signalled = defect_done;
        pthread_cond_broadcast (&cancel_cond); // Rescue.
        pthread_join (first, &res);
        pthread_join (second, nullptr);
        pthread_cond_destroy (&cancel_cond);
        pthread_mutex_destroy (&cancel_mutex);

        // The number of waits which returned normally, sampled before the
        // broadcast which releases any waiter left.
        t.expect (mt::eq (signalled, 1))
            << "signal passed to the other waiter";
        t.expect (res == PTHREAD_CANCELED) << "first waiter cancelled";
      });

    // A thread which already terminates must not act on a pending request,
    // even if its destructors reach cancellation points. It requests its own
    // cancellation, and then returns.
    ts.test ("While the thread returns", check_terminating,
             static_cast<void*> (nullptr), 1);
    // As above, but it terminates with pthread_exit(), with a clean-up handler
    // which also reaches a cancellation point.
    ts.test ("While the thread exits", check_terminating,
             static_cast<void*> (&cancel_marker), 2);
  }

  mt::static_suite ts_cancellation_races{ "Cancellation - races", tr,
                                          check_cancellation_races };
} // namespace

// ----------------------------------------------------------------------------
