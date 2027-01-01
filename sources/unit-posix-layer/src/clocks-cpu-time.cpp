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
 * Functional tests of the clocks of the processor time of the threads.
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

#if defined(OS_INCLUDE_RTOS_STATISTICS_THREAD_CPU_CYCLES)

namespace
{
  int64_t
  microseconds (clockid_t clock_id)
  {
    timespec ts{};
    if (clock_gettime (clock_id, &ts) != 0)
      {
        return -1;
      }
    return static_cast<int64_t> (ts.tv_sec) * 1000000 + ts.tv_nsec / 1000;
  }

  constexpr int64_t tick_microseconds
      = 1000000 / rtos::clock_systick::frequency_hz;

  // Of the ten ticks of spinning, the first may be partly elapsed, so about
  // nine are measured. On QEMU, whose high resolution clock is not exact, and
  // on a loaded host, only half of them are required.
  constexpr int64_t least_spun_ticks = has_strict_timing ? 8 : 5;

  // A sleep must not be charged to the thread, except for entering and leaving
  // it.
  constexpr int64_t most_slept_ticks = has_strict_timing ? 2 : 5;

  void
  spin_for_ticks (unsigned int ticks)
  {
    const auto end = rtos::sysclock.now () + ticks;
    while (rtos::sysclock.now () < end)
      {
      }
  }

  sem_t cpu_spun;
  sem_t cpu_release;

  void*
  cpu_time_thread (void*)
  {
    spin_for_ticks (10);
    sem_post (&cpu_spun);
    sem_wait (&cpu_release);
    return nullptr;
  }

  // --------------------------------------------------------------------------

  void
  check_clocks_cpu_time (mt::suite& ts)
  {
    // The CPU time clock of a thread must count only the time during which the
    // thread runs. The clock is read before and after spinning, and after a
    // sleep.
    ts.test ("Current thread", [] (auto& t)
      {
        const int64_t start = microseconds (CLOCK_THREAD_CPUTIME_ID);
        spin_for_ticks (10);
        const int64_t spun = microseconds (CLOCK_THREAD_CPUTIME_ID);
        rtos::sysclock.sleep_for (10);
        const int64_t slept = microseconds (CLOCK_THREAD_CPUTIME_ID);
        t.expect (mt::ge (start, 0)) << "cpu time, readable";
        t.expect (mt::gt (spun - start, least_spun_ticks * tick_microseconds))
            << "cpu time, running";
        t.expect (mt::lt (slept - spun, most_slept_ticks * tick_microseconds))
            << "cpu time, sleeping";
      });

    // The clock must report a resolution, and, in this implementation, being
    // driven only by the scheduler, it cannot be set.
    ts.test ("Resolution", [] (auto& t)
      {
        timespec res{};
        t.expect (clock_getres (CLOCK_THREAD_CPUTIME_ID, &res) == 0)
            << "cpu time, resolution";
        t.expect (mt::gt (res.tv_nsec, 0)) << "cpu time, resolution";
        fails_with (t, clock_settime (CLOCK_THREAD_CPUTIME_ID, &res) == -1,
                    EINVAL, "cpu time, cannot be set");
      });

    // Timers measuring CPU time are not implemented; creating one must fail
    // explicitly.
    ts.test ("No timers", [] (auto& t)
      {
        sigevent none = {};
        none.sigev_notify = SIGEV_NONE;
        timer_t id;
        fails_with (t,
                    timer_create (CLOCK_THREAD_CPUTIME_ID, &none, &id) == -1,
                    ENOTSUP, "cpu time, no timers");
      });

    // pthread_getcpuclockid() must return a clock which works for the calling
    // thread; its readings cannot precede those of CLOCK_THREAD_CPUTIME_ID.
    ts.test ("pthread_getcpuclockid(), self", [] (auto& t)
      {
        const int64_t before = microseconds (CLOCK_THREAD_CPUTIME_ID);
        clockid_t own{};
        t.expect (mt::eq (pthread_getcpuclockid (pthread_self (), &own), 0))
            << "getcpuclockid, self";
        t.expect (mt::ge (microseconds (own), before)) << "own clock";
      });

    // The invalid arguments of pthread_getcpuclockid() must be reported: a
    // null pointer, and an identifier which does not designate a thread.
    ts.test ("pthread_getcpuclockid(), errors", [] (auto& t)
      {
        clockid_t own{};
        t.expect (
            mt::eq (pthread_getcpuclockid (pthread_self (), nullptr), EINVAL))
            << "getcpuclockid, null";
        t.expect (mt::eq (pthread_getcpuclockid (0, &own), ESRCH))
            << "getcpuclockid, unknown";
      });

    // The clock of another thread is needed to measure it from outside. A
    // helper thread spins for ten ticks, and then blocks, and its clock is
    // read while blocked, and after it is joined. The helper has a higher
    // priority, so that the test continues only after the helper is blocked;
    // with the same priority, its time slice may end before `sem_wait()`.
    ts.test ("pthread_getcpuclockid(), other thread", [] (auto& t)
      {
        clockid_t own{};
        pthread_getcpuclockid (pthread_self (), &own);

        sem_init (&cpu_spun, 0, 0);
        sem_init (&cpu_release, 0, 0);
        pthread_t th = create_thread_at (t, current_priority () + 1,
                                         cpu_time_thread, nullptr);
        sem_wait (&cpu_spun);
        clockid_t other{};
        t.expect (mt::eq (pthread_getcpuclockid (th, &other), 0))
            << "getcpuclockid";
        // Each thread has its own clock identifier.
        t.expect (mt::ne (other, own)) << "distinct clocks";
        const int64_t used = microseconds (other);
        rtos::sysclock.sleep_for (5);
        t.expect (mt::gt (used, least_spun_ticks * tick_microseconds))
            << "other thread, used";
        // The clock of a blocked thread does not advance.
        t.expect (mt::eq (microseconds (other), used))
            << "other thread, blocked";
        sem_post (&cpu_release);
        pthread_join (th, nullptr);
        // The identifier must not give access to a terminated thread.
        fails_with (t, microseconds (other) == -1, EINVAL,
                    "clock of a joined thread");
        sem_destroy (&cpu_spun);
        sem_destroy (&cpu_release);
      });
  }

  mt::static_suite ts_clocks_cpu_time{ "Clocks - CPU time", tr,
                                       check_clocks_cpu_time };
} // namespace

#endif // defined(OS_INCLUDE_RTOS_STATISTICS_THREAD_CPU_CYCLES)

// ----------------------------------------------------------------------------
