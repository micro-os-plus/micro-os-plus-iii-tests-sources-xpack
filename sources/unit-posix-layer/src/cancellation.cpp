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
 * Functional tests of the cancellation, and of the clean-up handlers.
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
  volatile int cancel_handlers = 0;
  volatile int cancel_unlock_res = -1;
  char cancel_log[16];
  volatile int cancel_log_len = 0;
  pthread_key_t cancel_key;
  int cancel_marker = 0;
  pthread_t join_target;

  void
  log_char (char c)
  {
    if (cancel_log_len < 15)
      {
        cancel_log[cancel_log_len] = c;
        cancel_log_len = cancel_log_len + 1;
        cancel_log[cancel_log_len] = '\0';
      }
  }

  void
  count_handler (void*)
  {
    cancel_handlers = cancel_handlers + 1;
  }

  void
  log_handler (void* arg)
  {
    log_char (static_cast<char> (reinterpret_cast<long> (arg)));
  }

  // Unlocks the mutex which the condition wait re-locked.
  void
  unlock_handler (void*)
  {
    cancel_handlers = cancel_handlers + 1;
    cancel_unlock_res = pthread_mutex_unlock (&cancel_mutex);
  }

  void
  key_log_destructor (void*)
  {
    log_char ('D');
  }

  // Waits in sem_wait(), with a handler.
  void*
  cancel_sem_thread (void*)
  {
    pthread_cleanup_push (count_handler, nullptr);
    cancel_stage = 1;
    sem_wait (&cancel_sem);
    cancel_stage = 2; // Must not be reached.
    pthread_cleanup_pop (0);
    return nullptr;
  }

  // Waits in pthread_cond_wait(), with the mutex locked.
  void*
  cancel_cond_thread (void*)
  {
    pthread_mutex_lock (&cancel_mutex);
    pthread_cleanup_push (unlock_handler, nullptr);
    cancel_stage = 1;
    pthread_cond_wait (&cancel_cond, &cancel_mutex);
    cancel_stage = 2; // Must not be reached.
    pthread_cleanup_pop (1);
    return nullptr;
  }

  // Sleeps for a long time.
  void*
  cancel_sleep_thread (void* arg)
  {
    timespec rq = { 5, 0 };
    cancel_stage = 1;
    if (arg == nullptr)
      {
        nanosleep (&rq, nullptr);
      }
    else
      {
        clock_nanosleep (CLOCK_MONOTONIC, 0, &rq, nullptr);
      }
    cancel_stage = 2; // Must not be reached.
    return nullptr;
  }

  // Joins the thread which waits for the semaphore.
  void*
  cancel_join_thread (void*)
  {
    cancel_stage = 1;
    pthread_join (join_target, nullptr);
    cancel_stage = 2; // Must not be reached.
    return nullptr;
  }

  // Disables the cancellation, waits, enables it, and tests.
  void*
  cancel_disabled_thread (void*)
  {
    int old = -1;
    pthread_setcancelstate (PTHREAD_CANCEL_DISABLE, &old);
    cancel_stage = 1;
    timespec abstime;
    clock_gettime (CLOCK_REALTIME, &abstime);
    add_ms (abstime, 60);
    // Times out, since the cancellation does not interrupt it.
    int res = sem_timedwait (&cancel_sem, &abstime);
    cancel_stage = (res == -1 && errno == ETIMEDOUT) ? 2 : -1;
    pthread_testcancel ();
    cancel_stage = 3; // Disabled: reached.
    pthread_setcancelstate (PTHREAD_CANCEL_ENABLE, &old);
    pthread_testcancel ();
    cancel_stage = 4; // Must not be reached.
    return nullptr;
  }

  // Exits with handlers pushed, and a key with a destructor.
  void*
  cancel_exit_thread (void*)
  {
    pthread_setspecific (cancel_key, &cancel_marker);
    pthread_cleanup_push (log_handler, reinterpret_cast<void*> ('1'));
    pthread_cleanup_push (log_handler, reinterpret_cast<void*> ('2'));
    pthread_exit (&cancel_marker);
    pthread_cleanup_pop (0);
    pthread_cleanup_pop (0);
    return nullptr;
  }

  void
  wait_stage (int stage)
  {
    while (cancel_stage != stage)
      {
        rtos::sysclock.sleep_for (1);
      }
    // Let the thread block.
    rtos::sysclock.sleep_for (10);
  }

  // Store the identifier of a thread of the core, and wait to be killed.
  void*
  note_self (void* arg)
  {
    *static_cast<pthread_t*> (arg) = pthread_self ();
    rtos::sysclock.sleep_for (1000);
    return nullptr;
  }

  // Static, since the stack of the main thread is small on some platforms.
  using core_thread = rtos::thread_inclusive<>;
  alignas (core_thread) unsigned char core_storage[sizeof (core_thread)];

  // --------------------------------------------------------------------------

  void
  check_cleanup_handlers (mt::suite& ts)
  {
    // The macros must run the handlers only when asked to, and in the reverse
    // order of their registration. They are pushed and popped in the test
    // thread, with no cancellation involved.
    ts.test ("Popped in the same thread", [] (auto& t)
      {
        cancel_handlers = 0;
        cancel_log_len = 0;
        pthread_cleanup_push (count_handler, nullptr);
        pthread_cleanup_pop (0);
        t.expect (mt::eq (cancel_handlers, 0)) << "popped, not executed";
        pthread_cleanup_push (count_handler, nullptr);
        pthread_cleanup_pop (1);
        t.expect (mt::eq (cancel_handlers, 1)) << "popped, executed";
        pthread_cleanup_push (log_handler, reinterpret_cast<void*> ('a'));
        pthread_cleanup_push (log_handler, reinterpret_cast<void*> ('b'));
        pthread_cleanup_pop (1);
        pthread_cleanup_pop (1);
        // The handlers append their letters to a log.
        t.expect (mt::eq (strcmp (cancel_log, "ba"), 0)) << "nested order";
      });

    // pthread_exit() must run the pending clean-up handlers, and then the
    // destructors of the thread specific data. Each one appends a character to
    // a log, which records the order.
    ts.test ("Called by pthread_exit()", [] (auto& t)
      {
        pthread_t th;
        void* res = nullptr;
        cancel_log_len = 0;
        pthread_key_create (&cancel_key, key_log_destructor);
        pthread_create (&th, nullptr, cancel_exit_thread, nullptr);
        pthread_join (th, &res);
        t.expect (res == &cancel_marker) << "exit value";
        // The handlers in the reverse order, '2' and '1', followed by the
        // destructor, 'D'.
        t.expect (mt::eq (strcmp (cancel_log, "21D"), 0))
            << "handlers then destructors";
        pthread_key_delete (cancel_key);
      });
  }

  mt::static_suite ts_cleanup_handlers{ "Clean-up handlers", tr,
                                        check_cleanup_handlers };

  // --------------------------------------------------------------------------

  // nanosleep() and clock_nanosleep().
  void
  check_sleep (mt::test_case& t, void* arg)
  {
    pthread_t th;
    void* res = nullptr;
    cancel_stage = 0;
    timespec t1;
    timespec t2;
    clock_gettime (CLOCK_MONOTONIC, &t1);
    pthread_create (&th, nullptr, cancel_sleep_thread, arg);
    wait_stage (1);
    pthread_cancel (th);
    pthread_join (th, &res);
    clock_gettime (CLOCK_MONOTONIC, &t2);
    t.expect (res == PTHREAD_CANCELED) << "sleep cancelled";
    t.expect (mt::eq (cancel_stage, 1)) << "sleep ended early";
    // The request is sent after about 10 ms, in a sleep of 5 s.
    t.expect (mt::le (diff_ms (t2, t1), has_strict_timing ? 100 : 2000))
        << "sleep was interrupted";
  }

  void
  check_cancellation (mt::suite& ts)
  {
    // The cancelability state must be settable, and report the previous value,
    // as an application needs to restore it.
    ts.test ("State", [] (auto& t)
      {
        int old = -1;
        t.expect (
            mt::eq (pthread_setcancelstate (PTHREAD_CANCEL_DISABLE, &old), 0))
            << "setcancelstate";
        t.expect (mt::eq (old, PTHREAD_CANCEL_ENABLE)) << "default state";
        pthread_setcancelstate (PTHREAD_CANCEL_ENABLE, &old);
        t.expect (mt::eq (old, PTHREAD_CANCEL_DISABLE)) << "previous state";
        t.expect (mt::eq (pthread_setcancelstate (99, nullptr), EINVAL))
            << "invalid state";
      });

    // Only deferred cancellation is supported; the asynchronous type must be
    // refused explicitly, not silently accepted.
    ts.test ("Type", [] (auto& t)
      {
        int old = -1;
        t.expect (
            mt::eq (pthread_setcanceltype (PTHREAD_CANCEL_DEFERRED, &old), 0))
            << "setcanceltype";
        t.expect (mt::eq (old, PTHREAD_CANCEL_DEFERRED)) << "default type";
        t.expect (mt::eq (
            pthread_setcanceltype (PTHREAD_CANCEL_ASYNCHRONOUS, nullptr),
            ENOTSUP))
            << "asynchronous type";
        t.expect (mt::eq (pthread_setcanceltype (99, nullptr), EINVAL))
            << "invalid type";
      });

    // The initial thread was not created by pthread_create(), so its support
    // for cancellation must be checked separately. It cancels itself, with the
    // cancellation disabled. A helper of the layer then discards the pending
    // request, which would otherwise terminate the test program at a later
    // cancellation point.
    ts.test ("Main thread", [] (auto& t)
      {
        pthread_setcancelstate (PTHREAD_CANCEL_DISABLE, nullptr);
        int res = pthread_cancel (pthread_self ());
        os::posix_layer::cancellation_reset ();
        t.expect (mt::eq (res, 0)) << "cancel main thread";
        pthread_testcancel (); // Nothing pending.
      });

    // A thread created with the RTOS API was not started by the layer, which
    // therefore cannot make it act on a request; the function must report it,
    // not crash. The identifier is obtained by the thread itself.
    ts.test ("Core thread", [] (auto& t)
      {
        pthread_t core_id{};
        core_thread* core = new (core_storage)
            core_thread{ "th-posix-self", note_self, &core_id };
        // Wait until the thread has stored its identifier, which may take
        // longer than a fixed delay; the limit prevents a hang.
        for (int i = 0; i < 100 && core_id == pthread_t{}; ++i)
          {
            rtos::sysclock.sleep_for (1);
          }
        int res = pthread_cancel (core_id);
        core->kill ();
        core->core_thread::~core_thread ();
        t.expect (mt::eq (res, ENOTSUP)) << "cancel core thread";
      });

    // An identifier which does not designate a thread must be rejected.
    ts.test ("Unknown thread", [] (auto& t) {
        t.expect (mt::eq (pthread_cancel (0), ESRCH))
            << "cancel unknown thread";
      });

    // sem_wait() is a cancellation point, and a common place for a thread to
    // block. The thread is cancelled while blocked, with a clean-up handler
    // pushed.
    ts.test ("sem_wait()", [] (auto& t)
      {
        pthread_t th;
        void* res = nullptr;
        sem_init (&cancel_sem, 0, 0);
        cancel_stage = 0;
        cancel_handlers = 0;
        pthread_create (&th, nullptr, cancel_sem_thread, nullptr);
        wait_stage (1);
        t.expect (mt::eq (pthread_cancel (th), 0)) << "cancel";
        t.expect (mt::eq (pthread_join (th, &res), 0)) << "join";
        t.expect (res == PTHREAD_CANCELED) << "cancelled value";
        // Stage 2 would show that sem_wait() returned.
        t.expect (mt::eq (cancel_stage, 1)) << "sem_wait cancelled";
        t.expect (mt::eq (cancel_handlers, 1)) << "handler of sem_wait";
        sem_destroy (&cancel_sem);
      });

    // A thread cancelled in a condition wait must re-acquire the mutex before
    // the handlers run, so that they can safely unlock it. The handler stores
    // the result of the unlock.
    ts.test ("pthread_cond_wait()", [] (auto& t)
      {
        pthread_t th;
        void* res = nullptr;
        pthread_mutex_init (&cancel_mutex, nullptr);
        pthread_cond_init (&cancel_cond, nullptr);
        cancel_stage = 0;
        cancel_handlers = 0;
        cancel_unlock_res = -1;
        pthread_create (&th, nullptr, cancel_cond_thread, nullptr);
        wait_stage (1);
        pthread_cancel (th);
        pthread_join (th, &res);
        t.expect (res == PTHREAD_CANCELED) << "cond cancelled";
        t.expect (mt::eq (cancel_stage, 1)) << "cond_wait cancelled";
        t.expect (mt::eq (cancel_handlers, 1)) << "handler of cond_wait";
        // Unlocking succeeds only if the thread owns the mutex.
        t.expect (mt::eq (cancel_unlock_res, 0))
            << "mutex locked in the handler";
        pthread_cond_destroy (&cancel_cond);
        pthread_mutex_destroy (&cancel_mutex);
      });

    // nanosleep() is a cancellation point. The thread is cancelled while in a
    // sleep of 5 s, and the elapsed time shows that the sleep was interrupted.
    ts.test ("nanosleep()", check_sleep, static_cast<void*> (nullptr));
    // As above, for clock_nanosleep(), which has a separate implementation.
    ts.test ("clock_nanosleep()", check_sleep,
             static_cast<void*> (&cancel_marker));

    // pthread_join() is a cancellation point, and a cancelled join must leave
    // the target joinable. One thread joins another one, which waits for a
    // semaphore, and is then cancelled.
    ts.test ("pthread_join()", [] (auto& t)
      {
        void* res = nullptr;
        sem_init (&cancel_sem, 0, 0);
        cancel_stage = 0;
        cancel_handlers = 0;
        pthread_create (&join_target, nullptr, cancel_sem_thread, nullptr);
        wait_stage (1);
        pthread_t joiner;
        cancel_stage = 0;
        pthread_create (&joiner, nullptr, cancel_join_thread, nullptr);
        wait_stage (1);
        pthread_cancel (joiner);
        pthread_join (joiner, &res);
        t.expect (res == PTHREAD_CANCELED) << "joiner cancelled";
        t.expect (mt::eq (cancel_stage, 1)) << "join cancelled";
        // The request concerns only the joiner.
        t.expect (mt::eq (cancel_handlers, 0)) << "target not cancelled";
        sem_post (&cancel_sem);
        t.expect (mt::eq (pthread_join (join_target, &res), 0))
            << "target can be joined";
        sem_destroy (&cancel_sem);
      });

    // With the cancellation disabled, the request must neither interrupt a
    // wait, nor be lost. The thread is cancelled during a timed wait, and then
    // enables the cancellation.
    ts.test ("Disabled", [] (auto& t)
      {
        pthread_t th;
        void* res = nullptr;
        sem_init (&cancel_sem, 0, 0);
        cancel_stage = 0;
        pthread_create (&th, nullptr, cancel_disabled_thread, nullptr);
        wait_stage (1);
        pthread_cancel (th);
        pthread_join (th, &res);
        // Stage 3 follows both the wait, which ended with ETIMEDOUT, and a
        // pthread_testcancel() which had no effect.
        t.expect (mt::eq (cancel_stage, 3)) << "disabled: the wait timed out";
        t.expect (res == PTHREAD_CANCELED)
            << "disabled: cancelled when enabled";
        sem_destroy (&cancel_sem);
      });

    // An interrupt which arrives before the wait must not be lost, otherwise a
    // cancellation request could leave the thread blocked. The flag is set,
    // and then both forms of the condition wait are called.
    ts.test ("Interrupted before pthread_cond_wait()", [] (auto& t)
      {
        pthread_mutex_t m;
        pthread_cond_t c;
        pthread_mutex_init (&m, nullptr);
        pthread_cond_init (&c, nullptr);
        pthread_mutex_lock (&m);

        timespec t0;
        timespec t1;
        clock_gettime (CLOCK_MONOTONIC, &t0);
        rtos::this_thread::thread ().interrupt (true);
        pthread_cond_wait (&c, &m);
        int res_try = pthread_mutex_trylock (&m);

        timespec dl;
        clock_gettime (CLOCK_REALTIME, &dl);
        dl.tv_sec += 5;
        int res_timed = pthread_cond_timedwait (&c, &m, &dl);
        rtos::this_thread::thread ().interrupt (false);
        clock_gettime (CLOCK_MONOTONIC, &t1);

        pthread_mutex_unlock (&m);
        pthread_cond_destroy (&c);
        pthread_mutex_destroy (&m);

        // The mutex is re-locked before the wait returns.
        t.expect (mt::eq (res_try, EBUSY)) << "mutex locked";
        t.expect (mt::eq (res_timed, 0)) << "cond_timedwait";
        // The timed wait, with a time out of 5 s, returned at once.
        t.expect (
            mt::le (diff_ms (t1, t0), has_strict_timing ? max_late_ms : 2000))
            << "no wait";
      });
  }

  mt::static_suite ts_cancellation{ "Cancellation", tr, check_cancellation };
} // namespace

// ----------------------------------------------------------------------------
