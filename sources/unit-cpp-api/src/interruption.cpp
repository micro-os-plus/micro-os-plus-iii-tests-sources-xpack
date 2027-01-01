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
 * Functional tests of thread::interrupt(): the waits entered with a pending
 * interrupt, and the mutexes that cannot be interrupted.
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
  constexpr clock::duration_t timeout = 10;

  void*
  post_func (void* args)
  {
    sysclock.sleep_for (timeout / 2);
    static_cast<semaphore*> (args)->post ();
    return nullptr;
  }

  // Hold the mutex for two timeouts, or more where the waiting thread may be
  // delayed.
  void*
  mutex_owner_func (void* args)
  {
    mutex* mx = static_cast<mutex*> (args);
    mx->lock ();
    sysclock.sleep_for (2 * timeout + extra_ticks);
    mx->unlock ();
    return nullptr;
  }

  // Let the owner lock it; wait for it, instead of assuming that one tick is
  // enough.
  void
  wait_until_owned (mutex& mx)
  {
    for (int i = 0; i < 1000 && mx.owner () == nullptr; ++i)
      {
        sysclock.sleep_for (1);
      }
  }

  // Call `wait` with the interrupt flag set, then clear the flag.
  template <typename Callable_T>
  result_t
  call_interrupted (Callable_T&& wait)
  {
    thread& crt = this_thread::thread ();
    crt.interrupt ();
    result_t res = wait ();
    crt.interrupt (false);
    return res;
  }

  // --------------------------------------------------------------------------

  // A wait entered with the interrupt flag already set must return EINTR
  // without blocking. A wait which blocks ends with a timeout, or succeeds,
  // so the result is enough; the elapsed time is not checked, since a stall
  // of the emulator or of the host can make it long.
  void
  check_pending (mt::suite& ts)
  {
    // interrupt() makes the next blocking call return EINTR. Each kind of wait
    // is called with the flag already set, starting with the thread flags.
    ts.test ("Thread flags", [] (auto& t)
      {
        result_t res = call_interrupted ([]
          { return this_thread::flags_timed_wait (0x1, timeout); });

        t.expect (mt::eq (res, EINTR)) << "flags_timed_wait()";
      });

    // As above, for a sleep.
    ts.test ("Clock", [] (auto& t)
      {
        result_t res
            = call_interrupted ([] { return sysclock.sleep_for (timeout); });

        t.expect (mt::eq (res, EINTR)) << "sleep_for()";
      });

    // As above, for a semaphore, which additionally must still succeed if a
    // token is available, and work again once the flag is cleared.
    ts.test ("Semaphore", [] (auto& t)
      {
        semaphore sem{ "sem-pi" };

        result_t res
            = call_interrupted ([&sem] { return sem.timed_wait (timeout); });
        t.expect (mt::eq (res, EINTR)) << "timed_wait()";

        // A wait that completes without blocking still succeeds.
        sem.post ();
        res = call_interrupted ([&sem] { return sem.timed_wait (timeout); });
        t.expect (mt::eq (res, result::ok)) << "timed_wait() with a token";

        // After the flag is cleared, waits block again.
        res = sem.timed_wait (2);
        t.expect (mt::eq (res, ETIMEDOUT))
            << "timed_wait() after interrupt(false)";
      });

    // As above, for the wait without a time out, which has its own code. A
    // helper posts later, so that a wait which blocks does not hang the test.
    ts.test ("Semaphore, untimed", [] (auto& t)
      {
        semaphore sem{ "sem-pi" };
        thread th{ "th-pi-post", post_func, &sem };

        result_t res_first = call_interrupted ([&sem] { return sem.wait (); });
        // The token of the helper is still delivered, unless the first wait
        // blocked, and consumed it.
        result_t res_next = ENOTRECOVERABLE;
        if (res_first != result::ok)
          {
            res_next = sem.wait ();
          }
        th.join ();

        t.expect (mt::eq (res_first, EINTR)) << "wait()";
        t.expect (mt::eq (res_next, result::ok))
            << "wait() after interrupt(false)";
      });

    // As above, for an interruptible mutex owned by another thread.
    ts.test ("Mutex owned by another thread", [] (auto& t)
      {
        mutex::attributes attr;
        attr.mx_interruptible = true;
        mutex mx{ "mx-pi", attr };
        thread th{ "th-pi-mx", mutex_owner_func, &mx };
        wait_until_owned (mx);

        result_t res
            = call_interrupted ([&mx] { return mx.timed_lock (timeout); });
        if (res == result::ok)
          {
            mx.unlock ();
          }
        th.join ();

        t.expect (mt::eq (res, EINTR)) << "timed_lock()";
      });

    // As above, for a memory pool with no free block.
    ts.test ("Memory pool, no free block", [] (auto& t)
      {
        memory_pool_inclusive<std::uintptr_t, 1> pool{ "mp-pi" };
        std::uintptr_t* blk = pool.alloc ();

        std::uintptr_t* p = nullptr;
        call_interrupted ([&]
          {
            p = pool.timed_alloc (timeout);
            return result_t{ result::ok };
          });
        pool.free (blk);

        // The allocation reports the interruption only by returning no block.
        t.expect (p == nullptr) << "timed_alloc()";
      });

    // As above, for an empty message queue.
    ts.test ("Message queue, empty", [] (auto& t)
      {
        message_queue_inclusive<std::uintptr_t, 1> queue{ "mq-pi" };
        std::uintptr_t msg;

        result_t res = call_interrupted ([&]
          { return queue.timed_receive (&msg, timeout); });

        t.expect (mt::eq (res, EINTR)) << "timed_receive()";
      });

    // As above, for event flags.
    ts.test ("Event flags, not raised", [] (auto& t)
      {
        event_flags ev{ "ev-pi" };

        result_t res = call_interrupted ([&ev]
          { return ev.timed_wait (0x1, timeout); });

        t.expect (mt::eq (res, EINTR)) << "timed_wait()";
      });
  }

  // --------------------------------------------------------------------------

#pragma GCC diagnostic push
#if defined(__clang__) // Clang only.
#pragma clang diagnostic ignored "-Wpadded"
#elif defined(__GNUC__) // GCC only, since Clang is handled above.
#pragma GCC diagnostic ignored "-Wpadded"
#endif // defined(__clang__)

  struct lock_result
  {
    result_t res;
    clock::duration_t elapsed;
    bool is_interrupted;
  };

#pragma GCC diagnostic pop

  void*
  interrupt_func (void* args)
  {
    sysclock.sleep_for (timeout / 2);
    static_cast<thread*> (args)->interrupt ();
    return nullptr;
  }

  // Call `lock`, unlock the mutex if it was locked, and clear the interrupt
  // flag.
  template <typename Callable_T>
  lock_result
  call_lock (mutex& mx, Callable_T&& lock)
  {
    thread& crt = this_thread::thread ();
    clock::timestamp_t begin = sysclock.now ();
    result_t res = lock ();
    clock::duration_t elapsed
        = static_cast<clock::duration_t> (sysclock.now () - begin);
    bool is_interrupted = crt.interrupted ();
    crt.interrupt (false);
    if (res == result::ok)
      {
        mx.unlock ();
      }
    return { res, elapsed, is_interrupted };
  }

  // The flag must remain set, and the wait must last long enough.
  void
  expect_lock (mt::test_case& t, const lock_result& actual, result_t expected,
               clock::duration_t min_elapsed, const char* what,
               const mt::reflection::source_location& sl
               = mt::reflection::source_location::current ())
  {
    t.expect (mt::eq (actual.res, expected), sl) << what;
    // The elapsed time shows that the wait was not cut short.
    t.expect (mt::ge (actual.elapsed, min_elapsed), sl)
        << what << ", elapsed ticks";
    // The flag must not be consumed, so the next interruptible call sees it.
    t.expect (actual.is_interrupted, sl) << what << ", the flag is still set";
  }

  // A mutex created with mx_interruptible false ignores interrupt(), as
  // pthread_mutex_lock(), pthread_mutex_timedlock(), and
  // pthread_mutex_clocklock() must never return EINTR.
  void
  check_uninterruptible (mt::suite& ts)
  {
    // An uninterruptible mutex, needed by the POSIX mutexes, must ignore the
    // flag in all the forms of the lock. Here the mutex is free.
    ts.test ("Pending, the mutex is free", [] (auto& t)
      {
        mutex::attributes attr;
        attr.mx_interruptible = false;
        mutex mx{ "mx-um", attr };
        thread& crt = this_thread::thread ();

        crt.interrupt ();
        lock_result lock = call_lock (mx, [&mx] { return mx.lock (); });
        crt.interrupt ();
        lock_result timed_lock
            = call_lock (mx, [&mx] { return mx.timed_lock (timeout); });
        crt.interrupt ();
        lock_result lock_until = call_lock (mx, [&mx]
          { return mx.lock_until (sysclock.now () + timeout); });

        expect_lock (t, lock, result::ok, 0, "lock()");
        expect_lock (t, timed_lock, result::ok, 0, "timed_lock()");
        expect_lock (t, lock_until, result::ok, 0, "lock_until()");
      });

    // As above, with the mutex owned by another thread, so the calls wait. The
    // owner holds it for two timeouts; the first two waits use one, so the
    // last one lasts about another one.
    ts.test ("Pending, the mutex is owned", [] (auto& t)
      {
        mutex::attributes attr;
        attr.mx_interruptible = false;
        mutex mx{ "mx-um", attr };
        thread& crt = this_thread::thread ();
        thread th{ "th-um-owner", mutex_owner_func, &mx };
        wait_until_owned (mx);

        crt.interrupt ();
        lock_result timed_lock
            = call_lock (mx, [&mx] { return mx.timed_lock (timeout / 2); });
        crt.interrupt ();
        lock_result lock_until = call_lock (mx, [&mx]
          { return mx.lock_until (sysclock.now () + timeout / 2); });
        crt.interrupt ();
        lock_result lock = call_lock (mx, [&mx] { return mx.lock (); });
        th.join ();

        expect_lock (t, timed_lock, ETIMEDOUT, timeout / 2 - 1,
                     "timed_lock()");
        expect_lock (t, lock_until, ETIMEDOUT, timeout / 2 - 1,
                     "lock_until()");
        expect_lock (t, lock, result::ok, timeout / 2, "lock()");
      });

    // As above, with the interrupt arriving while the thread waits. It arrives
    // after half of a timeout, and the owner releases the mutex after about
    // two timeouts, minus one tick.
    ts.test ("Interrupted while waiting", [] (auto& t)
      {
        mutex::attributes attr;
        attr.mx_interruptible = false;
        mutex mx{ "mx-um", attr };
        thread th{ "th-um-owner", mutex_owner_func, &mx };
        wait_until_owned (mx);
        thread ti{ "th-um-interrupt", interrupt_func,
                   &this_thread::thread () };

        lock_result lock = call_lock (mx, [&mx] { return mx.lock (); });
        ti.join ();
        th.join ();

        expect_lock (t, lock, result::ok, timeout, "lock()");
      });

    // As above, for a mutex created without attributes, which must be
    // uninterruptible too.
    ts.test ("The default mutex, interrupted while waiting", [] (auto& t)
      {
        mutex mx{ "mx-um-default" };
        thread th{ "th-um-owner", mutex_owner_func, &mx };
        wait_until_owned (mx);
        thread ti{ "th-um-interrupt", interrupt_func,
                   &this_thread::thread () };

        lock_result lock = call_lock (mx, [&mx] { return mx.lock (); });
        ti.join ();
        th.join ();

        expect_lock (t, lock, result::ok, timeout, "lock()");
      });

    // The control case: with the attribute set, the same wait is interrupted.
    ts.test ("An interruptible mutex returns EINTR", [] (auto& t)
      {
        mutex::attributes attr;
        attr.mx_interruptible = true;
        mutex mx{ "mx-um-intr", attr };
        thread th{ "th-um-owner", mutex_owner_func, &mx };
        wait_until_owned (mx);
        thread ti{ "th-um-interrupt", interrupt_func,
                   &this_thread::thread () };

        lock_result lock = call_lock (mx, [&mx] { return mx.lock (); });
        ti.join ();
        th.join ();

        t.expect (mt::eq (lock.res, EINTR)) << "lock()";
      });
  }
} // namespace

static mt::static_suite ts_pending{ "Interruption - pending", tr,
                                    check_pending };

static mt::static_suite ts_uninterruptible{
  "Interruption - uninterruptible mutexes", tr, check_uninterruptible
};

// ----------------------------------------------------------------------------
