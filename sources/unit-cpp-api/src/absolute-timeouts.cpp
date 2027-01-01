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
 * Functional tests of the absolute timeouts: the *_until() functions wait
 * until a deadline given as a time stamp of a clock.
 */

// ----------------------------------------------------------------------------

#include "test-unit-cpp-api.h"

#include <cmsis-plus/rtos/os.h>

#include <cerrno>
#include <cstdint>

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

namespace
{
  using pool_type = memory_pool_inclusive<std::uintptr_t, 1>;
  using queue_type = message_queue_inclusive<std::uintptr_t, 1>;

  constexpr flags::mask_t flag = 0x1;

  constexpr clock::duration_t span = 5;

  // The ticks that a check tolerates in addition to the expected time: on a
  // slow emulated target, creating a thread or a stall of the host may last
  // a tick or more, and the clock has only a resolution of a tick. A
  // deadline in the past that is waited for, or lost, takes much longer, up
  // to the deadline, so it is still detected.
  constexpr clock::duration_t max_stall = OS_INTEGER_TEST_STALL_TICKS;

#pragma GCC diagnostic push
#if defined(__clang__) // Clang only.
#pragma clang diagnostic ignored "-Wpadded"
#elif defined(__GNUC__) // GCC only, since Clang is handled above.
#pragma GCC diagnostic ignored "-Wpadded"
#endif // defined(__clang__)

  struct wait_result
  {
    clock::timestamp_t elapsed;
    result_t res;
  };

#pragma GCC diagnostic pop

  // Call `wait` with the current time stamp, and measure how long it lasts.
  template <typename Callable_T>
  wait_result
  measure (Callable_T&& wait)
  {
    if (sysclock.now () < 3)
      {
        // Avoid a deadline that wraps, as `now () - 1` would at startup.
        sysclock.sleep_for (3);
      }
    clock::timestamp_t start = sysclock.now ();
    result_t res = wait (start);
    return { sysclock.now () - start, res };
  }

  // The result of an allocation: a timeout if there is no block. The block
  // is returned to the pool.
  result_t
  alloc_result (pool_type& pool, void* p)
  {
    if (p == nullptr)
      {
        return ETIMEDOUT;
      }
    pool.free (static_cast<std::uintptr_t*> (p));
    return result::ok;
  }

  // The elapsed ticks must be in [min, max].
  void
  expect_wait (mt::test_case& t, const wait_result& actual, result_t expected,
               clock::duration_t min, clock::duration_t max, const char* what,
               const mt::reflection::source_location& sl
               = mt::reflection::source_location::current ())
  {
    t.expect (mt::eq (actual.res, expected), sl) << what;
    // The number of ticks is checked as a range, since the wait cannot be
    // timed exactly.
    t.expect (mt::all_of (mt::ge (actual.elapsed, min),
                          mt::le (actual.elapsed, max)),
              sl)
        << what << ", elapsed ticks";
  }

  // --------------------------------------------------------------------------

  // Take the mutex, and keep it until the gate is posted or, without a gate,
  // for two ticks.
  struct locker_args
  {
    mutex* mx;
    semaphore* gate;
  };

  void*
  locker_func (void* args)
  {
    locker_args* a = static_cast<locker_args*> (args);
    a->mx->lock ();
    if (a->gate != nullptr)
      {
        a->gate->wait ();
      }
    else
      {
        sysclock.sleep_for (2);
      }
    a->mx->unlock ();
    return nullptr;
  }

  // --------------------------------------------------------------------------

  // The deadline already passed: when nothing is available, the functions do
  // not wait; otherwise the deadline does not matter.
  void
  check_past (mt::suite& ts)
  {
    // A deadline which already passed must not block, and, if the object is
    // available, must still succeed. The semaphore is waited for with and
    // without a token.
    ts.test ("Semaphore", [] (auto& t)
      {
        semaphore sem{ "sem-ab" };
        auto wait = [&sem] (clock::timestamp_t start)
          { return sem.wait_until (start - 1); };

        expect_wait (t, measure (wait), ETIMEDOUT, 0, max_stall, "no token");
        sem.post ();
        expect_wait (t, measure (wait), result::ok, 0, max_stall,
                     "with a token");
      });

    // As above, for the allocation from a memory pool, empty and not.
    ts.test ("Memory pool", [] (auto& t)
      {
        pool_type pool{ "mp-ab" };
        auto wait = [&pool] (clock::timestamp_t start)
          { return alloc_result (pool, pool.alloc_until (start - 1)); };

        std::uintptr_t* blk = pool.alloc ();
        expect_wait (t, measure (wait), ETIMEDOUT, 0, max_stall,
                     "no free block");
        pool.free (blk);
        expect_wait (t, measure (wait), result::ok, 0, max_stall,
                     "with a free block");
      });

    // As above, for both directions of a message queue, empty and full.
    ts.test ("Message queue", [] (auto& t)
      {
        queue_type queue{ "mq-ab" };
        std::uintptr_t msg = 7;
        std::uintptr_t rmsg = 0;
        auto receive = [&] (clock::timestamp_t start)
          { return queue.receive_until (&rmsg, start - 1); };
        auto send = [&] (clock::timestamp_t start)
          { return queue.send_until (&msg, start - 1); };

        expect_wait (t, measure (receive), ETIMEDOUT, 0, max_stall,
                     "receive_until(), empty");
        // Fills the queue.
        t.expect (mt::eq (queue.try_send (&msg), result::ok)) << "try_send()";
        expect_wait (t, measure (send), ETIMEDOUT, 0, max_stall,
                     "send_until(), full");
        expect_wait (t, measure (receive), result::ok, 0, max_stall,
                     "receive_until(), with a message");
        expect_wait (t, measure (send), result::ok, 0, max_stall,
                     "send_until(), with space");
      });

    // As above, for the event flags.
    ts.test ("Event flags", [] (auto& t)
      {
        event_flags evf{ "ev-ab" };
        flags::mask_t oflags = 0;
        auto wait = [&] (clock::timestamp_t start)
          { return evf.wait_until (flag, start - 1, &oflags); };

        expect_wait (t, measure (wait), ETIMEDOUT, 0, max_stall, "not raised");
        evf.raise (flag);
        expect_wait (t, measure (wait), result::ok, 0, max_stall, "raised");
      });

    // As above, for the thread flags of the current thread.
    ts.test ("Thread flags", [] (auto& t)
      {
        this_thread::flags_clear (flag);

        wait_result actual = measure ([] (clock::timestamp_t start)
          { return this_thread::flags_wait_until (flag, start - 1); });
        expect_wait (t, actual, ETIMEDOUT, 0, max_stall, "not raised");
      });

    // A mutex has no case in which it is free and contended at the same time,
    // so only the failure is checked: another thread holds it. It stays locked
    // until the gate is posted, so that the check does not depend on the
    // timing.
    ts.test ("Mutex", [] (auto& t)
      {
        mutex mx{ "mtx-ab" };
        semaphore gate{ "sem-ab-gate" };
        locker_args args{ &mx, &gate };
        thread::attributes attr;
        attr.th_priority = thread::priority::above_normal;
        thread th{ "th-ab-mtx2", locker_func, &args, attr };
        // Let the thread take the mutex.
        sysclock.sleep_for (1);

        wait_result actual = measure ([&mx] (clock::timestamp_t start)
          { return mx.lock_until (start); });
        if (actual.res == result::ok)
          {
            mx.unlock ();
          }
        gate.post ();
        th.join ();

        expect_wait (t, actual, ETIMEDOUT, 0, max_stall, "lock_until(), held");
      });
  }

  // --------------------------------------------------------------------------

  // Nothing becomes available until the deadline.
  void
  check_reached (mt::suite& ts)
  {
    // A timed wait for something which never happens must last until the
    // deadline. Each object is waited for, and the elapsed ticks are measured;
    // the semaphore also with an explicit clock.
    ts.test ("Semaphore", [] (auto& t)
      {
        semaphore sem{ "sem-ab" };

        wait_result actual = measure ([&sem] (clock::timestamp_t start)
          { return sem.wait_until (start + span); });
        expect_wait (t, actual, ETIMEDOUT, span, span + max_stall,
                     "wait_until()");

        actual = measure ([&sem] (clock::timestamp_t start)
          { return sem.wait_until (start + span, sysclock); });
        expect_wait (t, actual, ETIMEDOUT, span, span + max_stall,
                     "wait_until(), on sysclock");
      });

    // As above, with the only block of a memory pool already taken.
    ts.test ("Memory pool", [] (auto& t)
      {
        pool_type pool{ "mp-ab" };
        std::uintptr_t* blk = pool.alloc ();

        wait_result actual = measure ([&pool] (clock::timestamp_t start)
          { return alloc_result (pool, pool.alloc_until (start + span)); });
        pool.free (blk);

        expect_wait (t, actual, ETIMEDOUT, span, span + max_stall,
                     "alloc_until()");
      });

    // As above, receiving from an empty queue.
    ts.test ("Message queue", [] (auto& t)
      {
        queue_type queue{ "mq-ab" };
        std::uintptr_t rmsg = 0;

        wait_result actual = measure ([&] (clock::timestamp_t start)
          { return queue.receive_until (&rmsg, start + span); });
        expect_wait (t, actual, ETIMEDOUT, span, span + max_stall,
                     "receive_until()");
      });

    // As above, for flags which are never raised.
    ts.test ("Event flags", [] (auto& t)
      {
        event_flags evf{ "ev-ab" };
        flags::mask_t oflags = 0;

        wait_result actual = measure ([&] (clock::timestamp_t start)
          { return evf.wait_until (flag, start + span, &oflags); });
        expect_wait (t, actual, ETIMEDOUT, span, span + max_stall,
                     "wait_until()");
      });

    // As above, for the flags of the current thread.
    ts.test ("Thread flags", [] (auto& t)
      {
        this_thread::flags_clear (flag);

        wait_result actual = measure ([] (clock::timestamp_t start)
          { return this_thread::flags_wait_until (flag, start + span); });
        expect_wait (t, actual, ETIMEDOUT, span, span + max_stall,
                     "flags_wait_until()");
      });

    // A condition variable which is not signalled; the mutex must be owned
    // again, which unlock() confirms.
    ts.test ("Condition variable", [] (auto& t)
      {
        mutex mx{ "mtx-ab" };
        condition_variable cv{ "cv-ab" };

        mx.lock ();
        wait_result actual = measure ([&] (clock::timestamp_t start)
          { return cv.wait_until (mx, start + span); });
        result_t res = mx.unlock ();

        expect_wait (t, actual, ETIMEDOUT, span, span + max_stall,
                     "wait_until()");
        t.expect (mt::eq (res, result::ok)) << "unlock()";
      });
  }

  // --------------------------------------------------------------------------

  // The deadline of the satisfied waits is far away.
  constexpr clock::duration_t far_span = 10 * span;
  // They are satisfied after two ticks. On QEMU, and on a host, the limit is
  // half of the time to the deadline, so a wait which ignored the event still
  // fails.
  constexpr clock::duration_t max_satisfied
      = has_strict_timing ? 2 + max_stall : 5 * span;

#pragma GCC diagnostic push
#if defined(__clang__) // Clang only.
#pragma clang diagnostic ignored "-Wpadded"
#elif defined(__GNUC__) // GCC only, since Clang is handled above.
#pragma GCC diagnostic ignored "-Wpadded"
#endif // defined(__clang__)

  // What satisfies the wait, after a short delay.
  struct action_args
  {
    void (*action) (void*);
    void* object;
  };

#pragma GCC diagnostic pop

  void*
  action_func (void* args)
  {
    action_args* a = static_cast<action_args*> (args);
    sysclock.sleep_for (2);
    a->action (a->object);
    return nullptr;
  }

  // Call `wait` while another thread, which runs when this one blocks, does
  // the action.
  template <typename Callable_T>
  wait_result
  measure_satisfied (void (*action) (void*), void* object, Callable_T&& wait)
  {
    action_args args{ action, object };
    thread::attributes attr;
    attr.th_priority = thread::priority::above_normal;
    thread th{ "th-ab", action_func, &args, attr };
    wait_result actual = measure (wait);
    th.join ();
    return actual;
  }

  struct signal_args
  {
    mutex* mx;
    condition_variable* cv;
  };

  void
  check_satisfied (mt::suite& ts)
  {
    // A wait must end as soon as it is satisfied, long before its deadline.
    // Another thread posts the semaphore after two ticks.
    ts.test ("Semaphore", [] (auto& t)
      {
        semaphore sem{ "sem-ab" };

        wait_result actual = measure_satisfied ([] (void* p) {
            static_cast<semaphore*> (p)->post ();
          }, &sem, [&sem] (clock::timestamp_t start) {
            return sem.wait_until (start + far_span);
          });
        expect_wait (t, actual, result::ok, 0, max_satisfied, "wait_until()");
      });

    // As above, with a signal sent to a condition variable.
    ts.test ("Condition variable", [] (auto& t)
      {
        mutex mx{ "mtx-ab" };
        condition_variable cv{ "cv-ab" };
        signal_args args{ &mx, &cv };

        // This thread holds the mutex until it waits, so the signal cannot
        // come before the wait, even if this thread is delayed.
        mx.lock ();
        wait_result actual = measure_satisfied (
            [] (void* p)
          {
            signal_args* a = static_cast<signal_args*> (p);
            a->mx->lock ();
            a->cv->signal ();
            a->mx->unlock ();
          }, &args, [&] (clock::timestamp_t start)
          {
            result_t res = cv.wait_until (mx, start + far_span);
            mx.unlock ();
            return res;
          });
        expect_wait (t, actual, result::ok, 0, max_satisfied, "wait_until()");
      });

    // As above, for a memory block freed by the other thread.
    ts.test ("Memory pool", [] (auto& t)
      {
        pool_type pool{ "mp-ab" };
        // The block that the other thread frees.
        static std::uintptr_t* blk;
        blk = pool.try_alloc ();

        wait_result actual = measure_satisfied ([] (void* p) {
            static_cast<pool_type*> (p)->free (blk);
          }, &pool, [&pool] (clock::timestamp_t start) {
            return alloc_result (pool, pool.alloc_until (start + far_span));
          });
        expect_wait (t, actual, result::ok, 0, max_satisfied, "alloc_until()");
      });

    // As above, for a sender waiting for space in a full queue.
    ts.test ("Message queue, send", [] (auto& t)
      {
        queue_type queue{ "mq-ab" };
        std::uintptr_t msg = 7;
        queue.try_send (&msg);

        wait_result actual = measure_satisfied ([] (void* p)
          {
            std::uintptr_t m = 0;
            static_cast<queue_type*> (p)->try_receive (&m);
          }, &queue, [&] (clock::timestamp_t start) {
            return queue.send_until (&msg, start + far_span);
          });
        expect_wait (t, actual, result::ok, 0, max_satisfied, "send_until()");
      });

    // As above, for a receiver waiting for a message.
    ts.test ("Message queue, receive", [] (auto& t)
      {
        queue_type queue{ "mq-ab" };
        std::uintptr_t rmsg = 0;

        wait_result actual = measure_satisfied ([] (void* p)
          {
            std::uintptr_t m = 0;
            static_cast<queue_type*> (p)->send (&m);
          }, &queue, [&] (clock::timestamp_t start) {
            return queue.receive_until (&rmsg, start + far_span);
          });
        expect_wait (t, actual, result::ok, 0, max_satisfied,
                     "receive_until()");
      });

    // As above, for event flags raised by the other thread.
    ts.test ("Event flags", [] (auto& t)
      {
        event_flags evf{ "ev-ab" };
        flags::mask_t oflags = 0;

        wait_result actual = measure_satisfied ([] (void* p)
          { static_cast<event_flags*> (p)->raise (flag); }, &evf,
                                                [&] (clock::timestamp_t start)
          { return evf.wait_until (flag, start + far_span, &oflags); });
        expect_wait (t, actual, result::ok, 0, max_satisfied, "wait_until()");
      });

    // As above, for thread flags raised by the other thread.
    ts.test ("Thread flags", [] (auto& t)
      {
        this_thread::flags_clear (flag);

        wait_result actual = measure_satisfied ([] (void* p) {
            static_cast<thread*> (p)->flags_raise (flag);
          }, &this_thread::thread (), [] (clock::timestamp_t start) {
            return this_thread::flags_wait_until (flag, start + far_span);
          });
        expect_wait (t, actual, result::ok, 0, max_satisfied,
                     "flags_wait_until()");
      });

    // As above, for a mutex, which the other thread holds for two ticks.
    ts.test ("Mutex", [] (auto& t)
      {
        mutex mx{ "mtx-ab" };
        locker_args args{ &mx, nullptr };
        thread::attributes attr;
        attr.th_priority = thread::priority::above_normal;
        thread th{ "th-ab-mtx", locker_func, &args, attr };
        // Let the thread take the mutex.
        sysclock.sleep_for (1);

        wait_result actual = measure ([&mx] (clock::timestamp_t start)
          { return mx.lock_until (start + far_span); });
        if (actual.res == result::ok)
          {
            mx.unlock ();
          }
        th.join ();

        expect_wait (t, actual, result::ok, 0, max_stall + 2, "lock_until()");
      });

    // An adjustable clock may be changed while a thread waits for one of its
    // times; the wait must be computed again. The offset of rtclock is moved
    // past a deadline which was 500 ticks away.
    ts.test ("The offset of rtclock changes", [] (auto& t)
      {
        semaphore sem{ "sem-ab" };
        // Computed before the other thread changes the offset.
        clock::timestamp_t deadline = rtclock.now () + 500;

        wait_result actual = measure_satisfied ([] (void*)
          { rtclock.offset (1000); }, nullptr, [&] (clock::timestamp_t)
          { return sem.wait_until (deadline, rtclock); });
        rtclock.offset (0);

        expect_wait (t, actual, ETIMEDOUT, 0, max_satisfied, "wait_until()");
      });
  }
} // namespace

static mt::static_suite ts_past{ "Absolute timeouts - in the past", tr,
                                 check_past };

static mt::static_suite ts_reached{ "Absolute timeouts - reached", tr,
                                    check_reached };

static mt::static_suite ts_satisfied{ "Absolute timeouts - satisfied", tr,
                                      check_satisfied };

// ----------------------------------------------------------------------------
