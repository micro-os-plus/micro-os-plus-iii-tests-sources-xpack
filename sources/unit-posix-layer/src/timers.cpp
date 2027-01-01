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
 * Functional tests of the timers which notify a thread.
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
  volatile int timer_count = 0;
  volatile int timer_value = 0;

  // Called by the notification thread of the layer.
  void
  timer_func (sigval value)
  {
    timer_value = value.sival_int;
    timer_count = timer_count + 1;
  }

  // Wait up to 1 s for the counter to reach a value.
  bool
  wait_timer_count (int n)
  {
    for (int i = 0; i < 1000 && timer_count < n; ++i)
      {
        rtos::sysclock.sleep_for (1);
      }
    return timer_count >= n;
  }

  // An event which calls the function above in the notification thread.
  sigevent
  thread_event (void)
  {
    sigevent sev = {};
    sev.sigev_notify = SIGEV_THREAD;
    sev.sigev_notify_function = timer_func;
    sev.sigev_value.sival_int = 42;
    return sev;
  }

  // --------------------------------------------------------------------------

  void
  check_timers (mt::suite& ts)
  {
    // The life cycle of a timer: a new one is disarmed, and a deleted one is
    // refused by all functions.
    ts.test ("Create and delete", [] (auto& t)
      {
        timer_t id;
        sigevent sev = thread_event ();
        t.expect (mt::eq (timer_create (CLOCK_MONOTONIC, &sev, &id), 0))
            << "timer_create";

        itimerspec its;
        t.expect (mt::eq (timer_gettime (id, &its), 0))
            << "timer_gettime disarmed";
        t.expect (mt::eq (its.it_value.tv_sec, 0)) << "disarmed value";
        t.expect (mt::eq (its.it_value.tv_nsec, 0)) << "disarmed value";
        t.expect (mt::eq (timer_delete (id), 0)) << "timer_delete";
        fails_with (t, timer_delete (id) == -1, EINVAL, "timer_delete again");
        fails_with (t, timer_gettime (id, &its) == -1, EINVAL,
                    "timer_gettime deleted");
      });

    // The arguments of timer_create() must be validated.
    ts.test ("Create, errors", [] (auto& t)
      {
        timer_t id;
        sigevent sev = thread_event ();
        fails_with (t, timer_create (__posix_to_clockid (99), &sev, &id) == -1,
                    EINVAL, "timer_create invalid clock");

        // A null event asks for a signal, and there are no signals.
        fails_with (t, timer_create (CLOCK_REALTIME, nullptr, &id) == -1,
                    EINVAL, "timer_create null event");

        // Regression: the attributes of the notification thread were ignored.
        pthread_attr_t notify_attr;
        pthread_attr_init (&notify_attr);
        sigevent with_attr = sev;
        // On a host, the member has the type of the host; only its value
        // counts.
        with_attr.sigev_notify_attributes
            = reinterpret_cast<decltype (with_attr.sigev_notify_attributes)> (
                &notify_attr);
        fails_with (t, timer_create (CLOCK_MONOTONIC, &with_attr, &id) == -1,
                    ENOTSUP, "timer_create with attributes");
        pthread_attr_destroy (&notify_attr);
      });

    // The simplest timer: it must notify once, after the programmed time,
    // passing the value of the event.
    ts.test ("One shot", [] (auto& t)
      {
        timer_t id;
        sigevent sev = thread_event ();
        timer_create (CLOCK_MONOTONIC, &sev, &id);
        itimerspec its;
        timer_value = 0;
        its.it_value = { 0, 20000000 };
        its.it_interval = { 0, 0 };
        timer_count = 0;
        t.expect (mt::eq (timer_settime (id, 0, &its, nullptr), 0))
            << "timer_settime";
        t.expect (wait_timer_count (1)) << "one shot fires";
        t.expect (mt::eq (timer_value, 42)) << "value passed";
        rtos::sysclock.sleep_for (50);
        t.expect (mt::eq (timer_count, 1)) << "one shot fires once";
        timer_delete (id);
      });

    // A periodic timer must notify repeatedly, report its interval, and stop
    // when disarmed. Disarming it returns the old value.
    ts.test ("Periodic", [] (auto& t)
      {
        timer_t id;
        sigevent sev = thread_event ();
        timer_create (CLOCK_MONOTONIC, &sev, &id);
        itimerspec its;
        its.it_value = { 0, 10000000 };
        its.it_interval = { 0, 10000000 };
        timer_count = 0;
        itimerspec old;
        timer_settime (id, 0, &its, nullptr);
        t.expect (wait_timer_count (3)) << "periodic fires";
        t.expect (mt::eq (timer_gettime (id, &its), 0))
            << "timer_gettime periodic";
        t.expect (mt::eq (its.it_interval.tv_sec, 0)) << "interval";
        t.expect (mt::ge (its.it_interval.tv_nsec, 10000000)) << "interval";

        // Disarm, and get the old value.
        its.it_value = { 0, 0 };
        its.it_interval = { 0, 0 };
        t.expect (mt::eq (timer_settime (id, 0, &its, &old), 0)) << "disarm";
        t.expect (mt::ge (old.it_interval.tv_nsec, 10000000))
            << "old interval";
        rtos::sysclock.sleep_for (20);
        int stopped = timer_count;
        rtos::sysclock.sleep_for (50);
        t.expect (mt::eq (timer_count, stopped)) << "disarmed does not fire";
        t.expect (mt::ge (timer_getoverrun (id), 0)) << "overrun";
        timer_delete (id);
      });

    // With TIMER_ABSTIME, the value is a time of the clock, not a delay.
    ts.test ("Absolute time", [] (auto& t)
      {
        timer_t id;
        sigevent sev = thread_event ();
        timer_create (CLOCK_MONOTONIC, &sev, &id);
        itimerspec its;
        its.it_interval = { 0, 0 };
        timespec now;
        clock_gettime (CLOCK_MONOTONIC, &now);
        add_ms (now, 20);
        its.it_value = now;
        timer_count = 0;
        t.expect (mt::eq (timer_settime (id, TIMER_ABSTIME, &its, nullptr), 0))
            << "timer_settime absolute";
        t.expect (wait_timer_count (1)) << "absolute fires";

        its.it_value = { 0, -1 };
        fails_with (t, timer_settime (id, 0, &its, nullptr) == -1, EINVAL,
                    "timer_settime invalid");
        timer_delete (id);
      });

    // Disarming a timer must still store the new interval, and accept an
    // invalid one, which is stored as zero. Regression: the new interval was
    // not stored, and an invalid one was rejected.
    ts.test ("Disarm", [] (auto& t)
      {
        timer_t id;
        sigevent sev = {};
        sev.sigev_notify = SIGEV_NONE;
        t.expect (mt::eq (timer_create (CLOCK_MONOTONIC, &sev, &id), 0))
            << "disarm, create";

        itimerspec its{};
        its.it_value = { 10, 0 };
        its.it_interval = { 5, 0 };
        timer_settime (id, 0, &its, nullptr);

        its.it_value = { 0, 0 };
        its.it_interval = { 2, 0 };
        t.expect (mt::eq (timer_settime (id, 0, &its, nullptr), 0))
            << "disarm";
        itimerspec cur{};
        timer_gettime (id, &cur);
        t.expect (mt::eq (cur.it_value.tv_sec, 0)) << "disarmed, value";
        t.expect (mt::eq (cur.it_value.tv_nsec, 0)) << "disarmed, value";
        t.expect (mt::eq (static_cast<int> (cur.it_interval.tv_sec), 2))
            << "disarmed, interval";

        its.it_interval = { 0, -1 };
        t.expect (mt::eq (timer_settime (id, 0, &its, nullptr), 0))
            << "disarm, invalid interval";
        timer_gettime (id, &cur);
        t.expect (mt::eq (static_cast<int> (cur.it_interval.tv_sec), 0))
            << "disarm, invalid interval, stored";

        its.it_value = { 1, 0 };
        // When the timer is armed, an invalid interval is an error.
        fails_with (t, timer_settime (id, 0, &its, nullptr) == -1, EINVAL,
                    "arm, invalid interval");
        timer_delete (id);
      });

    // A timer must never expire early. It is armed for 5 ms at the start of a
    // tick, and the remaining time is read at once; the ticks which occur
    // between the two are added to it.
    ts.test ("Relative time, not early", [] (auto& t)
      {
        timer_t id;
        itimerspec its;
        sigevent none = {};
        none.sigev_notify = SIGEV_NONE;
        timer_create (CLOCK_MONOTONIC, &none, &id);
        its = {};
        its.it_value.tv_nsec = 5000000;
        its.it_interval.tv_nsec = 5000000;
        itimerspec left{};
        rtos::sysclock.sleep_for (1); // Start of a tick.
        const auto begin = rtos::sysclock.now ();
        timer_settime (id, 0, &its, nullptr);
        timer_gettime (id, &left);
        const long elapsed_ns
            = static_cast<long> ((rtos::sysclock.now () - begin) * 1000000000
                                 / rtos::clock_systick::frequency_hz);
        t.expect (mt::eq (left.it_value.tv_sec, 0))
            << "relative timer not early";
        // More than 5 ms remain, since a tick is added.
        t.expect (mt::gt (left.it_value.tv_nsec + elapsed_ns, 5000000))
            << "relative timer not early";
        t.expect (mt::eq (left.it_interval.tv_nsec, 5000000))
            << "interval not changed";
        timer_delete (id);
      });

    // With SIGEV_NONE, the application only reads the remaining time; an armed
    // timer must be deletable.
    ts.test ("Without notification", [] (auto& t)
      {
        timer_t id;
        itimerspec its;
        sigevent none = {};
        none.sigev_notify = SIGEV_NONE;
        t.expect (mt::eq (timer_create (CLOCK_REALTIME, &none, &id), 0))
            << "timer_create none";
        its.it_value = { 10, 0 };
        its.it_interval = { 0, 0 };
        timer_settime (id, 0, &its, nullptr);
        timer_gettime (id, &its);
        t.expect (mt::ge (its.it_value.tv_sec, 9)) << "remaining time";
        t.expect (mt::eq (timer_delete (id), 0)) << "delete armed";
      });

    // The same timer is reused in the different modes, after it expired, and
    // after it was disarmed.
    ts.test ("Armed again", [] (auto& t)
      {
        timer_t id;
        sigevent sev = thread_event ();
        t.expect (mt::eq (timer_create (CLOCK_MONOTONIC, &sev, &id), 0))
            << "timer_create";

        // One shot, after 20 ms.
        itimerspec its;
        its.it_value = { 0, 20000000 };
        its.it_interval = { 0, 0 };
        timer_count = 0;
        timer_settime (id, 0, &its, nullptr);
        t.expect (wait_timer_count (1)) << "one shot fires";

        // Periodic, every 10 ms, after the timer expired.
        its.it_value = { 0, 10000000 };
        its.it_interval = { 0, 10000000 };
        timer_count = 0;
        t.expect (mt::eq (timer_settime (id, 0, &its, nullptr), 0))
            << "arm the expired timer";
        t.expect (wait_timer_count (3)) << "periodic fires, after it expired";

        its.it_value = { 0, 0 };
        its.it_interval = { 0, 0 };
        timer_settime (id, 0, &its, nullptr);
        rtos::sysclock.sleep_for (20);

        // Absolute time, after the timer was disarmed.
        timespec now;
        clock_gettime (CLOCK_MONOTONIC, &now);
        add_ms (now, 20);
        its.it_value = now;
        timer_count = 0;
        t.expect (mt::eq (timer_settime (id, TIMER_ABSTIME, &its, nullptr), 0))
            << "arm the disarmed timer";
        t.expect (wait_timer_count (1)) << "absolute fires, after disarmed";
        rtos::sysclock.sleep_for (50);
        t.expect (mt::eq (timer_count, 1)) << "absolute fires once";
        timer_delete (id);
      });
  }

  mt::static_suite ts_timers{ "Timers", tr, check_timers };
} // namespace

// ----------------------------------------------------------------------------
