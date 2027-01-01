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
 * Functional tests of the timers and of the sleeps of several months.
 *
 * This suite must be the last one, since it moves the system clock by
 * months. The suites run in the order of their names, so do not add one whose
 * name follows.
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
  constexpr uint64_t ticks_per_day
      = uint64_t{ 24 } * 60 * 60 * rtos::clock_systick::frequency_hz;

  constexpr time_t seconds_per_day = 24 * 60 * 60;

  // Advance the system clock, as after a deep sleep, so that times of months
  // can be tested. The scheduler is locked, so that the threads which are
  // woken up run only afterwards.
  void
  advance_days (unsigned int days)
  {
    uint64_t ticks = days * ticks_per_day;
    {
      rtos::scheduler::critical_section scs;
      while (ticks != 0)
        {
          const uint32_t step = ticks > (1u << 30)
                                    ? (1u << 30)
                                    : static_cast<uint32_t> (ticks);
          rtos::sysclock.update_for_slept_time (step);
          ticks -= step;
        }
    }
    // Let the woken threads run.
    rtos::sysclock.sleep_for (10 + extra_ticks);
  }

  volatile int long_count = 0;

  void
  long_callback (sigval)
  {
    long_count = long_count + 1;
  }

  // The time, rounded to days.
  int
  in_days (const timespec& ts)
  {
    return static_cast<int> ((ts.tv_sec + seconds_per_day / 2)
                             / seconds_per_day);
  }

  volatile int long_sleep_result = -1;

  void*
  long_sleeper (void*)
  {
    timespec ts{};
    ts.tv_sec = 60 * seconds_per_day;
    long_sleep_result = nanosleep (&ts, nullptr);
    return nullptr;
  }

  // A timer which counts its notifications.
  timer_t
  create_counting_timer (mt::test_case& t)
  {
    sigevent sev{};
    sev.sigev_notify = SIGEV_THREAD;
    sev.sigev_notify_function = long_callback;
    timer_t id{};
    t.expect (mt::eq (timer_create (CLOCK_MONOTONIC, &sev, &id), 0))
        << "long timer create";
    long_count = 0;
    return id;
  }

  // --------------------------------------------------------------------------

  // Regression: the sleeps and the timers longer than the core durations,
  // about 49.7 days at 1000 Hz, were silently shortened.
  void
  check_timers_long_durations (mt::suite& ts)
  {
    // Times longer than the durations of the core must not be truncated. The
    // clock is advanced artificially, so that months pass in a moment. Here, a
    // single expiration after 60 days.
    ts.test ("Once, after 60 days", [] (auto& t)
      {
        timer_t id = create_counting_timer (t);
        itimerspec its{};
        itimerspec left{};
        its.it_value.tv_sec = 60 * seconds_per_day;
        long_count = 0;
        timer_settime (id, 0, &its, nullptr);
        timer_gettime (id, &left);
        t.expect (mt::eq (in_days (left.it_value), 60)) << "long timer armed";
        advance_days (50);
        timer_gettime (id, &left);
        t.expect (mt::eq (long_count, 0)) << "long timer after 50 days";
        t.expect (mt::eq (in_days (left.it_value), 10))
            << "long timer remaining";
        advance_days (11);
        t.expect (mt::eq (long_count, 1)) << "long timer expired";
        advance_days (100);
        t.expect (mt::eq (long_count, 1)) << "long timer expired once";
        timer_delete (id);
      });

    // As above, with a first time of 60 days, and then an interval of 100
    // days, both longer than the range of the core.
    ts.test ("Long interval, after a long first time", [] (auto& t)
      {
        timer_t id = create_counting_timer (t);
        itimerspec its{};
        itimerspec left{};
        its.it_value.tv_sec = 60 * seconds_per_day;
        its.it_interval.tv_sec = 100 * seconds_per_day;
        long_count = 0;
        timer_settime (id, 0, &its, nullptr);
        timer_gettime (id, &left);
        t.expect (mt::eq (in_days (left.it_interval), 100)) << "long interval";
        advance_days (59);
        t.expect (mt::eq (long_count, 0)) << "long periodic, before the first";
        advance_days (2);
        t.expect (mt::eq (long_count, 1)) << "long periodic, first";
        advance_days (98);
        t.expect (mt::eq (long_count, 1))
            << "long periodic, before the second";
        advance_days (2);
        t.expect (mt::eq (long_count, 2)) << "long periodic, second";
        timer_delete (id);
      });

    // A long first time followed by a short interval uses a different path of
    // the implementation.
    ts.test ("Short interval, after a long first time", [] (auto& t)
      {
        timer_t id = create_counting_timer (t);
        itimerspec its{};
        its.it_value.tv_sec = 60 * seconds_per_day;
        its.it_interval.tv_sec = seconds_per_day;
        long_count = 0;
        timer_settime (id, 0, &its, nullptr);
        advance_days (59);
        t.expect (mt::eq (long_count, 0)) << "long first, before it";
        advance_days (1);
        t.expect (mt::eq (long_count, 1)) << "long first";
        advance_days (1);
        t.expect (mt::eq (long_count, 2)) << "long first, then the interval";
        timer_delete (id);
      });

    // A timer armed again must not keep the state of the previous long time or
    // interval.
    ts.test ("Armed again", [] (auto& t)
      {
        timer_t id = create_counting_timer (t);
        itimerspec its{};
        its.it_value.tv_sec = 60 * seconds_per_day;
        timer_settime (id, 0, &its, nullptr);
        advance_days (61);
        t.expect (mt::eq (long_count, 1)) << "expired";

        its.it_interval.tv_sec = 100 * seconds_per_day;
        long_count = 0;
        timer_settime (id, 0, &its, nullptr);
        advance_days (59);
        t.expect (mt::eq (long_count, 0)) << "long interval, before the first";
        advance_days (2);
        t.expect (mt::eq (long_count, 1)) << "long interval, first";

        its.it_interval.tv_sec = seconds_per_day;
        long_count = 0;
        timer_settime (id, 0, &its, nullptr);
        advance_days (59);
        t.expect (mt::eq (long_count, 0))
            << "short interval, before the first";
        advance_days (1);
        t.expect (mt::eq (long_count, 1)) << "short interval, first";
        advance_days (1);
        t.expect (mt::eq (long_count, 2)) << "short interval, second";
        timer_delete (id);
      });

    // The same limit applies to nanosleep(). A thread sleeps for 60 days,
    // while the clock is advanced.
    ts.test ("Sleep of 60 days", [] (auto& t)
      {
        pthread_t th{};
        long_sleep_result = -1;
        pthread_create (&th, nullptr, long_sleeper, nullptr);
        rtos::sysclock.sleep_for (10 + extra_ticks);
        advance_days (50);
        t.expect (mt::eq (long_sleep_result, -1))
            << "long sleep after 50 days";
        advance_days (11);
        t.expect (mt::eq (long_sleep_result, 0)) << "long sleep ended";
        pthread_join (th, nullptr);
      });
  }

  mt::static_suite ts_timers_long_durations{ "Timers - long durations", tr,
                                             check_timers_long_durations };
} // namespace

// ----------------------------------------------------------------------------
