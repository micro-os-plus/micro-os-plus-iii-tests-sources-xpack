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
 * Functional tests of the ISO C++ classes in `os::estd`, implemented with the
 * objects of the RTOS.
 */

// ----------------------------------------------------------------------------

#include "test-unit-cpp-api.h"

#include <cmsis-plus/estd/chrono>
#include <cmsis-plus/estd/condition_variable>
#include <cmsis-plus/estd/mutex>
#include <cmsis-plus/estd/thread>
#include <cmsis-plus/rtos/os.h>

#include <cerrno>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <system_error>

namespace mt = micro_os_plus::micro_test_plus;

// ----------------------------------------------------------------------------

#if defined(__GNUC__) // Both GCC and Clang, since Clang defines it too.
#pragma GCC diagnostic ignored "-Waggregate-return"
#endif // defined(__GNUC__)

#if defined(__clang__) // Clang only.
#pragma clang diagnostic ignored "-Wc++98-compat"
#pragma clang diagnostic ignored "-Wc++98-compat-bind-to-temporary-copy"
#pragma clang diagnostic ignored "-Wexit-time-destructors"
#pragma clang diagnostic ignored "-Wglobal-constructors"
#endif // defined(__clang__)

// ----------------------------------------------------------------------------

using namespace os;
using namespace os::rtos;

// ----------------------------------------------------------------------------

// The exceptions need the state of each thread; the POSIX port variant which
// runs all the threads on a single host thread cannot separate them.
#if defined(__cpp_exceptions) \
    && (defined(OS_IS_CROSS_BUILD) || defined(OS_HAS_PORT_CONTEXT_DESTROY))
#define TEST_HAS_THREAD_EXCEPTIONS
#endif

// ----------------------------------------------------------------------------

namespace
{
#pragma GCC diagnostic push
#if defined(__clang__) // Clang only.
#pragma clang diagnostic ignored "-Wpadded"
#elif defined(__GNUC__) // GCC only, since Clang is handled above.
#pragma GCC diagnostic ignored "-Wpadded"
#endif // defined(__clang__)

  template <typename Mutex_T>
  struct lock_args
  {
    Mutex_T* mx;
    bool volatile locked;
  };

#pragma GCC diagnostic pop

  template <typename Mutex_T>
  void*
  try_lock_func (void* args)
  {
    lock_args<Mutex_T>& a = *static_cast<lock_args<Mutex_T>*> (args);
    a.locked = a.mx->try_lock ();
    if (a.locked)
      {
        a.mx->unlock ();
      }
    return nullptr;
  }

  template <typename Mutex_T>
  void*
  lock_func (void* args)
  {
    lock_args<Mutex_T>& a = *static_cast<lock_args<Mutex_T>*> (args);
    a.mx->lock ();
    a.locked = true;
    a.mx->unlock ();
    return nullptr;
  }

  // Call try_lock() in another thread, while this one owns the mutex, and
  // after it unlocked it.
  template <typename Mutex_T>
  void
  check_try_lock (mt::test_case& t)
  {
    Mutex_T mx;
    lock_args<Mutex_T> busy{ &mx, true };
    lock_args<Mutex_T> available{ &mx, false };

    mx.lock ();
    {
      thread th{ "th-iso-try", try_lock_func<Mutex_T>, &busy };
      th.join ();
    }
    mx.unlock ();
    {
      thread th{ "th-iso-try", try_lock_func<Mutex_T>, &available };
      th.join ();
    }

    // Any other error than a locked mutex throws, or, for the recursive
    // mutex, whose function is `noexcept`, terminates the program.
    t.expect (!busy.locked) << "locked by another thread";
    t.expect (available.locked) << "not locked";
  }

  // --------------------------------------------------------------------------

  void
  check_mutexes (mt::suite& ts)
  {
    // ISO C++ requires `false` from try_lock() when another thread owns the
    // mutex. The result of the RTOS mutex, an error number, must be
    // recognised.
    ts.test ("try_lock(), mutex", check_try_lock<os::estd::mutex>);
    // As above, for a recursive mutex.
    ts.test ("try_lock(), recursive_mutex",
             check_try_lock<os::estd::recursive_mutex>);

    // ISO C++ has no interruption of a wait, so lock() must wait for the
    // mutex, and not throw, when the thread is interrupted.
    ts.test ("lock(), interrupted", [] (auto& t)
      {
        os::estd::mutex mx;
        lock_args<os::estd::mutex> a{ &mx, false };

        mx.lock ();
        // Above the current thread, so it starts at once, and blocks.
        thread::attributes attr;
        attr.th_priority = thread::priority::above_normal;
        thread th{ "th-iso-lock", lock_func<os::estd::mutex>, &a, attr };
        wait_until_blocked (th);
        th.interrupt ();
        sysclock.sleep_for (2);
        bool locked = a.locked;
        mx.unlock ();
        th.join ();

        t.expect (!locked) << "still waiting";
        t.expect (a.locked) << "locked after unlock()";
      });
  }

  // --------------------------------------------------------------------------

  // The duration of the waits, in ticks.
  constexpr uint32_t wait_ticks = 3;
  constexpr os::estd::chrono::systicks wait_duration{ wait_ticks };

  // Call a function which must wait for `wait_ticks`, at different moments of
  // a tick, and return the average duration, in percents of the requested one.
  // The high resolution clock is used, since the clocks of the functions
  // tested count only entire ticks.
  // The moments are uniform in a tick, so the average is half a tick longer
  // than requested (117%), and it would be half a tick shorter (85%) if the
  // elapsed part of the present tick were not considered. The shortest call
  // cannot be tested on a host, which may deliver a tick late, and the next
  // one in time.
  template <typename Function_T>
  uint32_t
  average_percents (Function_T function)
  {
    constexpr uint32_t steps = 8;
    const clock::timestamp_t cycles_per_tick
        = hrclock.input_clock_frequency_hz () / clock_systick::frequency_hz;
    clock::timestamp_t total = 0;
    for (uint32_t i = 0; i < steps; ++i)
      {
        // Start at the beginning of a tick, then advance in it. The limit ends
        // the loop if the clock is broken.
        sysclock.sleep_for (1);
        clock::timestamp_t begin = hrclock.now ();
        for (uint32_t n = 0;
             n < 1000000
             && hrclock.now () - begin < i * cycles_per_tick / steps;
             ++n)
          {
            __asm__ volatile ("" ::: "memory");
          }

        begin = hrclock.now ();
        function ();
        total += hrclock.now () - begin;
      }
    return static_cast<uint32_t> (total * 100
                                  / (steps * wait_ticks * cycles_per_tick));
  }

  // The high resolution clock of QEMU is not exact, and may step back by up to
  // two ticks (see `clocks.cpp`), so the durations are only reported there.
#if defined(MICRO_OS_PLUS_DEVICE_QEMU_CORTEXM)
  constexpr uint32_t least_percents = 0;
#else
  constexpr uint32_t least_percents = 100;
#endif

  void
  check_timing (mt::suite& ts)
  {
    // ISO C++ requires the functions with a duration to wait at least for that
    // duration. The present tick is partly elapsed, so the durations of the
    // RTOS, counted from its beginning, are shorter.
    ts.test ("sleep_for()", [] (auto& t)
      {
        uint32_t percents = average_percents ([]
          { os::estd::this_thread::sleep_for (wait_duration); });

        t.expect (mt::ge (percents, least_percents)) << "percents";
      });

    // As above, for a condition variable which is not notified.
    ts.test ("condition_variable, wait_for()", [] (auto& t)
      {
        os::estd::mutex mx;
        os::estd::condition_variable cv;
        std::unique_lock<os::estd::mutex> lock{ mx };
        int timeouts = 0;
        uint32_t percents = average_percents ([&]
          {
            timeouts += (cv.wait_for (lock, wait_duration)
                         == os::estd::cv_status::timeout);
          });

        t.expect (mt::ge (percents, least_percents)) << "percents";
        t.expect (mt::eq (timeouts, 8)) << "the results";
      });

    // As above, with a predicate, which uses other functions.
    ts.test ("condition_variable, wait_for(), predicate", [] (auto& t)
      {
        os::estd::mutex mx;
        os::estd::condition_variable cv;
        std::unique_lock<os::estd::mutex> lock{ mx };
        int timeouts = 0;
        uint32_t percents = average_percents ([&] {
            timeouts
                += !cv.wait_for (lock, wait_duration, [] { return false; });
          });

        t.expect (mt::ge (percents, least_percents)) << "percents";
        t.expect (mt::eq (timeouts, 8)) << "the results";
      });

    // A timeout must not be reported before the deadline. The clock has a
    // resolution higher than a tick, and the deadline is not at the beginning
    // of a tick.
    ts.test ("condition_variable, wait_until()", [] (auto& t)
      {
        using hr_clock = os::estd::chrono::high_resolution_clock;
        os::estd::mutex mx;
        os::estd::condition_variable cv;
        std::unique_lock<os::estd::mutex> lock{ mx };
        int timeouts = 0;
        uint32_t percents = average_percents ([&]
          {
            timeouts += (cv.wait_until (lock, hr_clock::now () + wait_duration)
                         == os::estd::cv_status::timeout);
          });

        t.expect (mt::ge (percents, least_percents)) << "percents";
        t.expect (mt::eq (timeouts, 8)) << "the results";
      });

    // A deadline which already passed must not suspend the thread. The clock
    // counts the ticks with an unsigned type, in which the time left would be
    // very long.
    ts.test ("condition_variable, wait_until(), passed", [] (auto& t)
      {
        using tick_clock = os::estd::chrono::systick_clock;
        os::estd::mutex mx;
        os::estd::condition_variable cv;
        std::unique_lock<os::estd::mutex> lock{ mx };
        sysclock.sleep_for (2);
        os::estd::cv_status status = cv.wait_until (
            lock, tick_clock::now () - os::estd::chrono::systicks{ 2 });

        t.expect (status == os::estd::cv_status::timeout) << "timeout";
        t.expect (lock.owns_lock ()) << "the mutex is owned";
      });

    // The timed functions of the mutexes must also wait at least for the
    // duration. The mutex is locked by the current thread; the normal one
    // is not recursive, so the thread waits for itself.
    ts.test ("timed_mutex, try_lock_for()", [] (auto& t)
      {
        os::estd::timed_mutex mx;
        int refused = 0;
        mx.lock ();
        uint32_t percents = average_percents ([&]
          { refused += !mx.try_lock_for (wait_duration); });
        mx.unlock ();

        t.expect (mt::ge (percents, least_percents)) << "percents";
        t.expect (mt::eq (refused, 8)) << "the results";
      });

    // The deadline of sleep_until() is at a tick, so the thread must wake up at
    // that tick, not at the next one. A late call is accepted, since a tick
    // may occur before the clock is read; on QEMU, and on a host, which may
    // stall, more of them, but not all.
    ts.test ("sleep_until()", [] (auto& t)
      {
        using tick_clock = os::estd::chrono::systick_clock;
        using steady_clock = os::estd::chrono::steady_clock;
        int early = 0;
        int late = 0;
        for (int i = 0; i < 5; ++i)
          {
            auto deadline = tick_clock::now () + wait_duration;
            os::estd::this_thread::sleep_until (deadline);
            auto now = tick_clock::now ();
            early += (now < deadline);
            late += (now > deadline);

            auto steady_deadline = steady_clock::now () + wait_duration;
            os::estd::this_thread::sleep_until (steady_deadline);
            auto steady_now = steady_clock::now ();
            early += (steady_now < steady_deadline);
            late += (steady_now > steady_deadline);
          }

        t.expect (mt::eq (early, 0)) << "early";
        t.expect (mt::le (late, has_strict_timing ? 1 : 9)) << "late";
      });
  }

  // --------------------------------------------------------------------------

#if defined(TEST_HAS_THREAD_EXCEPTIONS)

#pragma GCC diagnostic push
#if defined(__clang__) // Clang only.
#pragma clang diagnostic ignored "-Wpadded"
#elif defined(__GNUC__) // GCC only, since Clang is handled above.
#pragma GCC diagnostic ignored "-Wpadded"
#endif // defined(__clang__)

  struct self_join_args
  {
    os::estd::thread th;
    semaphore_binary assigned{ "iso-join", 0 };
    int error = 0;
    bool is_joinable = false;
  };

#pragma GCC diagnostic pop

  void
  self_join_func (self_join_args* a)
  {
    // Until the thread object is assigned.
    a->assigned.wait ();
    try
      {
        a->th.join ();
      }
    catch (const std::system_error& e)
      {
        a->error = e.code ().value ();
      }
    a->is_joinable = a->th.joinable ();
  }

  void
  check_threads (mt::suite& ts)
  {
    // ISO C++ requires `resource_deadlock_would_occur` from join() when a
    // thread joins itself. The thread must remain joinable, and must not be
    // freed while it runs, so it is joined again by the current thread.
    ts.test ("join() of the current thread", [] (auto& t)
      {
        // The unwinder needs a larger stack.
        std::size_t stack_size = thread::stack::default_size ();
        thread::stack::default_size (2 * stack_size);

        self_join_args a;
        a.th = os::estd::thread{ self_join_func, &a };
        thread::stack::default_size (stack_size);

        a.assigned.post ();
        a.th.join ();

        t.expect (mt::eq (a.error, EDEADLK)) << "the exception";
        t.expect (a.is_joinable) << "still joinable";
        t.expect (!a.th.joinable ()) << "joined by the other thread";
      });
  }

#endif // defined(TEST_HAS_THREAD_EXCEPTIONS)
} // namespace

static mt::static_suite ts_iso_cpp_mutexes{ "ISO C++ - mutexes", tr,
                                            check_mutexes };

static mt::static_suite ts_iso_cpp_timing{ "ISO C++ - timing", tr,
                                           check_timing };

#if defined(TEST_HAS_THREAD_EXCEPTIONS)
static mt::static_suite ts_iso_cpp_threads{ "ISO C++ - threads", tr,
                                            check_threads };
#endif // defined(TEST_HAS_THREAD_EXCEPTIONS)

// ----------------------------------------------------------------------------
