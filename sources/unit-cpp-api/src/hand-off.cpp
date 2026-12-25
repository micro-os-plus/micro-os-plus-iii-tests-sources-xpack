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
 * Functional tests of the direct hand-off: the semaphore tokens, the memory
 * pool blocks, and the messages are given directly to the first waiting
 * thread.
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

#pragma GCC diagnostic push
#if defined(__clang__) // Clang only.
#pragma clang diagnostic ignored "-Wpadded"
#elif defined(__GNUC__) // GCC only, since Clang is handled above.
#pragma GCC diagnostic ignored "-Wpadded"
#endif // defined(__clang__)

  // Only the pointer to the object used by the thread function is set.
  struct wait_args
  {
    semaphore* sem = nullptr;
    pool_type* pool = nullptr;
    queue_type* queue = nullptr;
    clock::duration_t timeout = 0; // 0 for the untimed calls
    result_t res = ENOTRECOVERABLE;
    std::uintptr_t* blk = nullptr;
    std::uintptr_t msg = 0;
    message_queue::priority_t mprio = 0;
    bool volatile done = false;
  };

#pragma GCC diagnostic pop

  void*
  semaphore_func (void* args)
  {
    wait_args* p = static_cast<wait_args*> (args);
    p->res = (p->timeout != 0) ? p->sem->timed_wait (p->timeout)
                               : p->sem->wait ();
    p->done = true;
    return nullptr;
  }

  void*
  pool_func (void* args)
  {
    wait_args* p = static_cast<wait_args*> (args);
    p->blk = (p->timeout != 0) ? p->pool->timed_alloc (p->timeout)
                               : p->pool->alloc ();
    p->res = result::ok;
    if (p->blk == nullptr)
      {
        p->res = this_thread::thread ().interrupted () ? EINTR : ETIMEDOUT;
      }
    p->done = true;
    return nullptr;
  }

  void*
  receive_func (void* args)
  {
    wait_args* p = static_cast<wait_args*> (args);
    p->res = (p->timeout != 0)
                 ? p->queue->timed_receive (&p->msg, p->timeout, &p->mprio)
                 : p->queue->receive (&p->msg, &p->mprio);
    p->done = true;
    return nullptr;
  }

  void*
  send_func (void* args)
  {
    wait_args* p = static_cast<wait_args*> (args);
    p->res = p->queue->send (&p->msg);
    p->done = true;
    return nullptr;
  }

  // --------------------------------------------------------------------------

  // The timeout of the first waiter; it must not expire before the main
  // thread releases the object, even when the main thread is delayed.
  constexpr clock::duration_t timeout_ticks = 2 * OS_INTEGER_TEST_STALL_TICKS;

  // Long enough for any scenario; used to end it when the test fails.
  constexpr clock::duration_t rescue_ticks = 200;

  // The block to be released by release_block().
  std::uintptr_t* owned_blk;

  void
  release_token (wait_args& a)
  {
    a.sem->post ();
  }

  void
  release_block (wait_args& a)
  {
    if (owned_blk != nullptr)
      {
        a.pool->free (owned_blk);
      }
  }

  void
  release_message (wait_args& a)
  {
    std::uintptr_t m = 42;
    // Non-blocking, it is called with the scheduler locked.
    a.queue->try_send (&m);
  }

  // Waiter A (high) and waiter C (above_normal) block with `func`. With the
  // scheduler locked, `release` wakes A, the head of the waiting list,
  // which cannot run; meanwhile the timeout of A expires, or A is
  // interrupted. The object was already given to A, so A must keep it, and
  // C must get it only after another release.
  void
  check_late_waiter (mt::test_case& t, void* (*func) (void*),
                     void (*release) (wait_args&), wait_args& a, wait_args& c,
                     bool is_interrupted)
  {
    thread::attributes attr;
    attr.th_priority = thread::priority::high;
    thread tha{ "th-lwa", func, &a, attr };
    attr.th_priority = thread::priority::above_normal;
    thread thc{ "th-lwc", func, &c, attr };
    // Let both run and block.
    wait_until_blocked (tha);
    wait_until_blocked (thc);

    {
      // ----- Enter critical section -----------------------------------------
      scheduler::critical_section scs;

      release (a);
      if (is_interrupted)
        {
          tha.interrupt ();
        }
      else
        {
          busy_wait (2 * a.timeout);
        }
      // ----- Exit critical section ------------------------------------------
    }

    // Let both waiters run.
    wait_until_done (a.done);
    sysclock.sleep_for (2);
    bool early = c.done;

    // Used only by the memory pool.
    owned_blk = a.blk;
    release (c);

    bool woken = wait_until_done (c.done);
    if (!woken)
      {
        // Release the remaining waiter.
        thc.interrupt ();
      }
    tha.join ();
    thc.join ();

    // The object was given to the first waiter before its wait was abandoned,
    // so it must report success.
    t.expect (mt::eq (a.res, result::ok)) << "the first waiter";
    // The second waiter must still be blocked, since only one object was
    // released.
    t.expect (!early) << "the next waiter is not woken too early";
    t.expect (woken) << "the next waiter is woken";
    t.expect (mt::eq (c.res, result::ok)) << "the next waiter";
  }

  void
  check_semaphore (mt::test_case& t, clock::duration_t timeout,
                   bool is_interrupted)
  {
    semaphore sem{ "sem-lw" };
    wait_args a;
    a.sem = &sem;
    a.timeout = timeout;
    wait_args c;
    c.sem = &sem;
    check_late_waiter (t, semaphore_func, release_token, a, c, is_interrupted);
  }

  void
  check_pool (mt::test_case& t, clock::duration_t timeout, bool is_interrupted)
  {
    pool_type pool{ "mp-lw" };
    owned_blk = pool.alloc ();
    wait_args a;
    a.pool = &pool;
    a.timeout = timeout;
    wait_args c;
    c.pool = &pool;
    check_late_waiter (t, pool_func, release_block, a, c, is_interrupted);
    if (c.blk != nullptr)
      {
        pool.free (c.blk);
      }
  }

  void
  check_queue (mt::test_case& t, clock::duration_t timeout,
               bool is_interrupted)
  {
    queue_type queue{ "mq-lw" };
    wait_args a;
    a.queue = &queue;
    a.timeout = timeout;
    wait_args c;
    c.queue = &queue;
    check_late_waiter (t, receive_func, release_message, a, c, is_interrupted);
  }

  // A waiter woken by a single wake-up gets the object even if its deadline
  // passes, or if it is interrupted, before it runs.
  void
  check_late_waiters (mt::suite& ts)
  {
    // A release gives the object to a particular waiter. If the deadline of
    // that waiter expires before it runs, it must still take the object,
    // otherwise the object, or the wake-up of the next waiter, is lost. Here,
    // with a semaphore.
    ts.test ("Semaphore, the deadline passes", check_semaphore, timeout_ticks,
             false);
    // As above, with an interrupt instead of the deadline.
    ts.test ("Semaphore, interrupted", check_semaphore, clock::duration_t{ 0 },
             true);
    // As above, with a block of a memory pool.
    ts.test ("Memory pool, the deadline passes", check_pool, timeout_ticks,
             false);
    // As above, with a memory pool and an interrupt.
    ts.test ("Memory pool, interrupted", check_pool, rescue_ticks, true);
    // As above, with a message in a queue.
    ts.test ("Message queue, the deadline passes", check_queue, timeout_ticks,
             false);
    // As above, with a queue and an interrupt.
    ts.test ("Message queue, interrupted", check_queue, rescue_ticks, true);
  }

  // --------------------------------------------------------------------------

  // The waiters have a lower priority than the main thread, so they run only
  // when it sleeps.

  // What was given to a waiter cannot be taken by a thread with a higher
  // priority, which runs first.
  void
  check_not_taken (mt::suite& ts)
  {
    // A token given to a waiter must not be taken by a thread of a higher
    // priority which runs before the waiter does.
    ts.test ("Semaphore token", [] (auto& t)
      {
        semaphore sem{ "sem-ho1" };
        wait_args w;
        w.sem = &sem;
        thread::attributes attr;
        attr.th_priority = thread::priority::below_normal;
        thread th{ "th-ho1", semaphore_func, &w, attr };
        wait_until_blocked (th);

        sem.post ();
        result_t res = sem.try_wait ();

        // Let the waiter run.
        if (!wait_until_done (w.done))
          {
            // The token was taken; post another one, to end the waiter.
            sem.post ();
          }
        th.join ();

        // The token is already reserved.
        t.expect (mt::eq (res, EWOULDBLOCK)) << "try_wait() after post()";
        t.expect (mt::eq (w.res, result::ok)) << "wait() of the waiter";
        t.expect (mt::eq (sem.value (), 0)) << "no token remains";
      });

    // As above, for a block of a memory pool.
    ts.test ("Memory pool block", [] (auto& t)
      {
        pool_type pool{ "mp-ho1" };
        std::uintptr_t* blk = pool.alloc ();
        wait_args w;
        w.pool = &pool;
        thread::attributes attr;
        attr.th_priority = thread::priority::below_normal;
        thread th{ "th-ho2", pool_func, &w, attr };
        wait_until_blocked (th);

        pool.free (blk);
        std::uintptr_t* p = pool.try_alloc ();

        if (!wait_until_done (w.done))
          {
            // The block was taken; free it again, to end the waiter.
            pool.free (p);
          }
        th.join ();
        if (w.blk != nullptr)
          {
            pool.free (w.blk);
          }

        t.expect (p == nullptr) << "try_alloc() after free()";
        t.expect (w.blk == blk) << "the waiter has the block";
      });

    // As above, for a message in a queue, with its priority.
    ts.test ("Message", [] (auto& t)
      {
        queue_type queue{ "mq-ho1" };
        wait_args w;
        w.queue = &queue;
        thread::attributes attr;
        attr.th_priority = thread::priority::below_normal;
        thread th{ "th-ho7", receive_func, &w, attr };
        wait_until_blocked (th);

        std::uintptr_t m = 7;
        queue.try_send (&m, 3);
        std::uintptr_t r = 0;
        result_t res = queue.try_receive (&r);

        if (!wait_until_done (w.done))
          {
            // The message was taken; send another one, to end the waiter.
            m = 8;
            queue.try_send (&m);
          }
        th.join ();

        // The queue must appear empty.
        t.expect (mt::eq (res, EWOULDBLOCK)) << "try_receive() after send()";
        t.expect (mt::eq (w.res, result::ok)) << "receive() of the waiter";
        t.expect (mt::eq (w.msg, 7U)) << "the message";
        t.expect (mt::eq (w.mprio, 3)) << "the priority of the message";
      });

    // As above, for the space in a full queue, which was promised to a waiting
    // sender.
    ts.test ("Room for a message", [] (auto& t)
      {
        queue_type queue{ "mq-ho2" };
        std::uintptr_t m = 1;
        queue.try_send (&m);
        wait_args w;
        w.queue = &queue;
        w.msg = 2;
        thread::attributes attr;
        attr.th_priority = thread::priority::below_normal;
        thread th{ "th-ho8", send_func, &w, attr };
        wait_until_blocked (th);

        std::uintptr_t r1 = 0;
        queue.try_receive (&r1);
        m = 3;
        result_t res = queue.try_send (&m);

        // If the room was taken, the waiter remains blocked until the next
        // receive.
        wait_until_done (w.done);
        std::uintptr_t r2 = 0;
        queue.try_receive (&r2);
        th.join ();

        // The room is reserved, although the queue has a free slot.
        t.expect (mt::eq (res, EWOULDBLOCK)) << "try_send() after receive()";
        t.expect (mt::eq (w.res, result::ok)) << "send() of the waiter";
        t.expect (mt::eq (r1, 1U)) << "the first message";
        t.expect (mt::eq (r2, 2U)) << "the message of the waiter";
      });
  }

  // --------------------------------------------------------------------------

  // What was given to a waiter which is killed goes to the next waiter. The
  // first waiter cannot run before it is killed.
  void
  check_killed (mt::suite& ts)
  {
    // If the waiter to which a token was given is killed before it runs, the
    // token must be passed to the next waiter.
    ts.test ("Semaphore token", [] (auto& t)
      {
        semaphore sem{ "sem-ho2" };
        wait_args w1;
        w1.sem = &sem;
        wait_args w2;
        w2.sem = &sem;
        thread::attributes attr;
        attr.th_priority = thread::priority::below_normal;
        thread th1{ "th-ho3", semaphore_func, &w1, attr };
        wait_until_blocked (th1);
        thread th2{ "th-ho4", semaphore_func, &w2, attr };
        wait_until_blocked (th2);

        sem.post ();
        th1.kill ();

        bool woken = wait_until_done (w2.done);
        if (!woken)
          {
            th2.interrupt ();
          }
        th2.join ();

        // Otherwise the scenario was not exercised.
        t.expect (!w1.done) << "the killed waiter did not run";
        t.expect (woken) << "the next waiter is woken";
        t.expect (mt::eq (w2.res, result::ok)) << "wait() of the next waiter";
        t.expect (mt::eq (sem.value (), 0)) << "no token remains";
      });

    // As above, for a memory block.
    ts.test ("Memory pool block", [] (auto& t)
      {
        pool_type pool{ "mp-ho2" };
        std::uintptr_t* blk = pool.alloc ();
        wait_args w1;
        w1.pool = &pool;
        wait_args w2;
        w2.pool = &pool;
        thread::attributes attr;
        attr.th_priority = thread::priority::below_normal;
        thread th1{ "th-ho5", pool_func, &w1, attr };
        wait_until_blocked (th1);
        thread th2{ "th-ho6", pool_func, &w2, attr };
        wait_until_blocked (th2);

        pool.free (blk);
        th1.kill ();

        bool woken = wait_until_done (w2.done);
        if (!woken)
          {
            th2.interrupt ();
          }
        th2.join ();
        if (w2.blk != nullptr)
          {
            pool.free (w2.blk);
          }

        t.expect (!w1.done) << "the killed waiter did not run";
        t.expect (woken) << "the next waiter is woken";
        t.expect (w2.blk == blk) << "the next waiter has the block";
        t.expect (mt::eq (pool.count (), 0U)) << "no block remains allocated";
      });

    // As above, for a message.
    ts.test ("Message", [] (auto& t)
      {
        queue_type queue{ "mq-ho3" };
        wait_args w1;
        w1.queue = &queue;
        wait_args w2;
        w2.queue = &queue;
        thread::attributes attr;
        attr.th_priority = thread::priority::below_normal;
        thread th1{ "th-ho9", receive_func, &w1, attr };
        wait_until_blocked (th1);
        thread th2{ "th-ho10", receive_func, &w2, attr };
        wait_until_blocked (th2);

        std::uintptr_t m = 5;
        queue.try_send (&m);
        th1.kill ();

        bool woken = wait_until_done (w2.done);
        if (!woken)
          {
            th2.interrupt ();
          }
        th2.join ();

        t.expect (!w1.done) << "the killed receiver did not run";
        t.expect (woken) << "the next receiver is woken";
        t.expect (mt::eq (w2.res, result::ok))
            << "receive() of the next receiver";
        t.expect (mt::eq (w2.msg, 5U)) << "the message";
        t.expect (mt::eq (queue.length (), 0U)) << "no message remains";
      });
  }
} // namespace

static mt::static_suite ts_late_waiters{ "Hand-off - late waiters", tr,
                                         check_late_waiters };

static mt::static_suite ts_not_taken{ "Hand-off - higher priorities", tr,
                                      check_not_taken };

static mt::static_suite ts_killed{ "Hand-off - killed waiters", tr,
                                   check_killed };

// ----------------------------------------------------------------------------
