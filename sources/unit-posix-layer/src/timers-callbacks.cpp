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
 * Functional tests of the functions called by the timers, which may delete
 * the timer, end the thread, or cancel it.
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
  volatile int callback_count = 0;
  volatile int callback_started = 0;
  volatile int callback_ended = 0;
  volatile int callback_res = 0;
  volatile int callback_state = 0;

  timer_t callback_timer;

  void
  deleting_callback (sigval)
  {
    callback_res = timer_delete (callback_timer);
    callback_count = callback_count + 1;
  }

  void
  slow_callback (sigval)
  {
    callback_started = 1;
    // Long enough for the timer to be deleted meanwhile.
    rtos::sysclock.sleep_for (20 + extra_ticks);
    callback_ended = 1;
  }

  [[noreturn]] void
  exiting_callback (sigval)
  {
    callback_count = callback_count + 1;
    pthread_exit (nullptr);
  }

  void
  self_cancelling_callback (sigval)
  {
    callback_res = pthread_cancel (pthread_self ());
    callback_count = callback_count + 1;
    pthread_testcancel ();
    callback_ended = 1; // Must not be reached.
  }

  void
  disabling_callback (sigval)
  {
    int old = -1;
    pthread_setcancelstate (PTHREAD_CANCEL_DISABLE, &old);
    callback_state = old;
    callback_count = callback_count + 1;
  }

  [[noreturn]] void
  deleting_exiting_callback (sigval)
  {
    timer_delete (callback_timer);
    callback_count = callback_count + 1;
    pthread_exit (nullptr);
  }

  // Create a timer with a function, and arm it.
  timer_t
  start_timer (void (*function) (sigval), long first_ms, long interval_ms)
  {
    sigevent sev{};
    sev.sigev_notify = SIGEV_THREAD;
    sev.sigev_notify_function = function;
    timer_t id{};
    timer_create (CLOCK_MONOTONIC, &sev, &id);
    callback_timer = id;
    itimerspec its{};
    its.it_value.tv_nsec = first_ms * 1000000;
    its.it_interval.tv_nsec = interval_ms * 1000000;
    timer_settime (id, 0, &its, nullptr);
    return id;
  }

  // Wait for a number of notifications, at most one second.
  bool
  wait_callbacks (int n)
  {
    for (int i = 0; i < 1000 && callback_count < n; ++i)
      {
        rtos::sysclock.sleep_for (1);
      }
    rtos::sysclock.sleep_for (5);
    return callback_count >= n;
  }

  // --------------------------------------------------------------------------

  void
  check_timers_callbacks (mt::suite& ts)
  {
    // A notification function may delete its own timer, which must not
    // deadlock, and must end the notifications.
    ts.test ("Deletes the timer", [] (auto& t)
      {
        itimerspec its{};
        callback_count = 0;
        callback_res = -1;
        timer_t id = start_timer (deleting_callback, 2, 2);
        t.expect (wait_callbacks (1)) << "notified";
        rtos::sysclock.sleep_for (10);
        t.expect (mt::eq (callback_res, 0)) << "delete in callback, result";
        t.expect (mt::eq (callback_count, 1)) << "no more notifications";
        fails_with (t, timer_gettime (id, &its) == -1, EINVAL, "deleted");
      });

    // timer_delete() must return at once, while the function is running, and
    // must not stop it.
    ts.test ("Deleted while the function runs", [] (auto& t)
      {
        callback_started = 0;
        callback_ended = 0;
        timer_t id = start_timer (slow_callback, 1, 0);
        while (callback_started == 0)
          {
            rtos::sysclock.sleep_for (1);
          }
        const int res = timer_delete (id);
        const int ended = callback_ended;
        rtos::sysclock.sleep_for (50 + 2 * extra_ticks);

        t.expect (mt::eq (res, 0)) << "delete during callback";
        // The function was still in its sleep.
        t.expect (mt::eq (ended, 0)) << "delete did not wait";
        t.expect (mt::eq (callback_ended, 1)) << "callback ended";
      });

    // A function which calls pthread_exit() must not end the notification
    // thread, which also serves the following notifications.
    ts.test ("Calls pthread_exit()", [] (auto& t)
      {
        callback_count = 0;
        timer_t id = start_timer (exiting_callback, 10, 10);
        t.expect (wait_callbacks (3)) << "notified after pthread_exit()";
        timer_delete (id);
        rtos::sysclock.sleep_for (20);
      });

    // Likewise, a function which cancels itself must be terminated, without
    // stopping the following notifications.
    ts.test ("Cancels itself", [] (auto& t)
      {
        callback_count = 0;
        callback_res = -1;
        callback_ended = 0;
        timer_t id = start_timer (self_cancelling_callback, 10, 10);
        t.expect (wait_callbacks (2)) << "notified after cancellation";
        timer_delete (id);
        rtos::sysclock.sleep_for (20);
        t.expect (mt::eq (callback_res, 0)) << "cancel the callback thread";
        t.expect (mt::eq (callback_ended, 0)) << "cancelled in the callback";
      });

    // The cancellation state is not kept from one notification to the next
    // one.
    ts.test ("Disables the cancellation", [] (auto& t)
      {
        callback_count = 0;
        callback_state = -1;
        timer_t id = start_timer (disabling_callback, 10, 10);
        t.expect (wait_callbacks (2)) << "notified";
        timer_delete (id);
        t.expect (mt::eq (callback_state, PTHREAD_CANCEL_ENABLE))
            << "cancellation enabled again";
      });

    // The combination of two previous cases, followed by a second timer, which
    // shows that the notifications still work.
    ts.test ("Deletes the timer and exits", [] (auto& t)
      {
        callback_count = 0;
        start_timer (deleting_exiting_callback, 5, 0);
        t.expect (wait_callbacks (1)) << "delete and exit";
        callback_count = 0;
        timer_t id = start_timer (disabling_callback, 5, 0);
        t.expect (wait_callbacks (1)) << "notified after delete and exit";
        timer_delete (id);
      });
  }

  mt::static_suite ts_timers_callbacks{ "Timers - callbacks", tr,
                                        check_timers_callbacks };
} // namespace

// ----------------------------------------------------------------------------
