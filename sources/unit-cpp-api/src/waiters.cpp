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
 * Functional tests of the lists of waiting threads, for all the
 * synchronisation objects: the next waiter when the resumed one is killed,
 * and the order when a priority changes.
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
  // The waits which would last forever with a wrong implementation expire,
  // and then the test fails.
  constexpr clock::duration_t rescue_ticks = 50;

#pragma GCC diagnostic push
#if defined(__clang__) // Clang only.
#pragma clang diagnostic ignored "-Wpadded"
#elif defined(__GNUC__) // GCC only, since Clang is handled above.
#pragma GCC diagnostic ignored "-Wpadded"
#endif // defined(__clang__)

  // Not a scoped enumeration, to allow a default case.
  enum : uint8_t
  {
    mutex_lock,
    semaphore_wait,
    queue_receive,
    queue_send,
    pool_alloc,
    // Killed before it runs.
    condvar_wait,
    // Killed while it waits for the mutex, after it was signalled.
    condvar_relock
  };

  using pool_type = memory_pool_inclusive<std::uintptr_t, 1>;
  using queue_type = message_queue_inclusive<std::uintptr_t, 1>;

  struct wait_objects
  {
    mutex mx{ "sw-k-mx" };
    condition_variable cv{ "sw-k-cv" };
    semaphore_counting sem{ "sw-k-sem", 2, 0 };
    queue_type receive_queue{ "sw-k-mqr" };
    queue_type send_queue{ "sw-k-mqs" };
    pool_type pool{ "sw-k-mp" };
  };

  struct wait_args
  {
    wait_objects* objects;
    uint8_t kind;
    result_t res;
  };

#pragma GCC diagnostic pop

  void*
  wait_func (void* args)
  {
    wait_args& a = *static_cast<wait_args*> (args);
    wait_objects& o = *a.objects;
    std::uintptr_t msg = 1;
    switch (a.kind)
      {
      case mutex_lock:
        a.res = o.mx.timed_lock (rescue_ticks);
        if (a.res == result::ok)
          {
            o.mx.unlock ();
          }
        break;

      case semaphore_wait:
        a.res = o.sem.timed_wait (rescue_ticks);
        break;

      case queue_receive:
        a.res = o.receive_queue.timed_receive (&msg, rescue_ticks);
        break;

      case queue_send:
        // Different from the message that fills the queue.
        msg = 2;
        a.res = o.send_queue.timed_send (&msg, rescue_ticks);
        break;

      case pool_alloc:
        {
          std::uintptr_t* block = o.pool.timed_alloc (rescue_ticks);
          a.res = (block != nullptr) ? result_t{ result::ok }
                                     : result_t{ ETIMEDOUT };
          if (block != nullptr)
            {
              o.pool.free (block);
            }
        }
        break;

      // The condition variables.
      default:
        o.mx.lock ();
        a.res = o.cv.timed_wait (o.mx, rescue_ticks);
        o.mx.unlock ();
        break;
      }
    return nullptr;
  }

  // Make the object available, which resumes a single thread.
  void
  resume_one (wait_objects& o, uint8_t kind, std::uintptr_t*& block)
  {
    std::uintptr_t msg = 1;
    switch (kind)
      {
      case mutex_lock:
        o.mx.unlock ();
        break;

      case semaphore_wait:
        o.sem.post ();
        break;

      case queue_receive:
        o.receive_queue.try_send (&msg);
        break;

      case queue_send:
        o.send_queue.try_receive (&msg);
        break;

      case pool_alloc:
        o.pool.free (block);
        block = nullptr;
        break;

      // The condition variables.
      default:
        o.cv.signal ();
        break;
      }
  }

  // --------------------------------------------------------------------------

  void
  check_killed_waiter (mt::test_case& t, uint8_t kind)
  {
    wait_objects o;
    std::uintptr_t msg = 1;

    // Make the object not available.
    o.mx.lock ();
    o.send_queue.try_send (&msg);
    std::uintptr_t* block = o.pool.try_alloc ();

    wait_args args1{ &o, kind, ENOTRECOVERABLE };
    wait_args args2{ &o, kind, ENOTRECOVERABLE };

    bool is_condvar = kind == condvar_wait || kind == condvar_relock;
    if (is_condvar)
      {
        o.mx.unlock ();
      }

    // Both start to wait while this thread sleeps, in this order.
    thread::attributes attr;
    attr.th_priority = thread::priority::below_normal;
    thread first{ "th-sw-k1", wait_func, &args1, attr };
    thread second{ "th-sw-k2", wait_func, &args2, attr };
    wait_until_blocked (first);
    wait_until_blocked (second);

    if (kind == condvar_relock)
      {
        o.mx.lock ();
        o.cv.signal ();
        // Let it wait for the mutex.
        wait_until_blocked (first);
        first.kill ();
        o.mx.unlock ();
      }
    else
      {
        // ----- Enter critical section ---------------------------------------
        scheduler::critical_section scs;

        // Make the first thread ready; it cannot run yet.
        resume_one (o, kind, block);
        first.kill ();
        // ----- Exit critical section ----------------------------------------
      }

    result_t res_sent = result::ok;
    std::uintptr_t sent = 2;
    if (kind == queue_send)
      {
        // Take out the message of the killed thread, to make room for the
        // next one.
        sent = 0;
        res_sent = o.send_queue.try_receive (&sent);
      }
    second.join ();

    if (block != nullptr)
      {
        o.pool.free (block);
      }
    if (!is_condvar && kind != mutex_lock)
      {
        o.mx.unlock ();
      }

    // Its result was never set.
    t.expect (mt::eq (args1.res, ENOTRECOVERABLE))
        << "the killed thread did not continue";
    t.expect (mt::eq (args2.res, result::ok)) << "the next thread";
    if (kind == queue_send)
      {
        // The sender is the exception: its message was already queued.
        t.expect (mt::eq (res_sent, result::ok))
            << "receive the message of the killed thread";
        t.expect (mt::eq (sent, 2U)) << "the message of the killed thread";
      }
  }

  // unlock(), post(), and the other functions that resume a single thread;
  // if that thread is killed before it uses the object, the next one must be
  // resumed, or must receive the object given to the killed one, otherwise
  // it waits for an object which is available. A waiting sender is an
  // exception: try_receive() already sent its message, which must remain in
  // the queue after it is killed.
  void
  check_killed (mt::suite& ts)
  {
    // The operations which resume a single thread must not lose the wake-up if
    // that thread is killed before it runs. Two threads wait, the object is
    // made available, and the first one is killed; here with a mutex.
    ts.test ("Mutex lock()", check_killed_waiter, uint8_t{ mutex_lock });
    // As above, for a semaphore.
    ts.test ("Semaphore wait()", check_killed_waiter,
             uint8_t{ semaphore_wait });
    // As above, for receiving from a queue.
    ts.test ("Message queue receive()", check_killed_waiter,
             uint8_t{ queue_receive });
    // As above, for sending to a full queue.
    ts.test ("Message queue send()", check_killed_waiter,
             uint8_t{ queue_send });
    // As above, for a memory pool.
    ts.test ("Memory pool alloc()", check_killed_waiter,
             uint8_t{ pool_alloc });
    // As above, for a condition variable which is signalled.
    ts.test ("Condition variable wait()", check_killed_waiter,
             uint8_t{ condvar_wait });
    // As above, with the thread killed while it locks the mutex again.
    ts.test ("Condition variable wait(), locking", check_killed_waiter,
             uint8_t{ condvar_relock });
  }

  // --------------------------------------------------------------------------

  void
  check_raised_waiter (mt::test_case& t, uint8_t kind)
  {
    wait_objects o;
    std::uintptr_t msg = 1;

    // Make the object not available.
    o.mx.lock ();
    o.send_queue.try_send (&msg);
    std::uintptr_t* block = o.pool.try_alloc ();

    wait_args args1{ &o, kind, ENOTRECOVERABLE };
    wait_args args2{ &o, kind, ENOTRECOVERABLE };

    if (kind == condvar_wait)
      {
        o.mx.unlock ();
      }

    // Both start to wait while this thread sleeps, in this order.
    thread::attributes attr;
    attr.th_priority = thread::priority::low;
    thread first{ "th-pi-o1", wait_func, &args1, attr };
    thread second{ "th-pi-o2", wait_func, &args2, attr };
    wait_until_blocked (first);
    wait_until_blocked (second);

    second.priority (thread::priority::below_normal);

    thread::state_t state1;
    thread::state_t state2;
    {
      // ----- Enter critical section -----------------------------------------
      scheduler::critical_section scs;

      // Make one thread ready; it cannot run yet.
      resume_one (o, kind, block);
      state1 = first.state ();
      state2 = second.state ();
      // ----- Exit critical section ------------------------------------------
    }

    // Release the other one too; the mutex and the block are released by the
    // first one which gets them.
    sysclock.sleep_for (2);
    if (kind != mutex_lock && kind != pool_alloc)
      {
        resume_one (o, kind, block);
      }
    first.join ();
    second.join ();

    if (block != nullptr)
      {
        o.pool.free (block);
      }
    if (kind != mutex_lock && kind != condvar_wait)
      {
        o.mx.unlock ();
      }

    // The raised thread must be resumed first, although it started to wait
    // second.
    t.expect (mt::eq (state1, thread::state::suspended))
        << "the first thread still waits";
    t.expect (mt::eq (state2, thread::state::ready))
        << "the raised thread is resumed";
    t.expect (mt::eq (args1.res, result::ok)) << "the first thread";
    t.expect (mt::eq (args2.res, result::ok)) << "the raised thread";
  }

  // The waiting lists are ordered by priority; when the priority of a waiting
  // thread is changed, it must be moved.
  void
  check_order (mt::suite& ts)
  {
    // The waiting lists are ordered by priority, so a thread whose priority is
    // raised while it waits must be moved ahead. The second of two waiting
    // threads is raised, and one object is made available; here a mutex.
    ts.test ("Mutex", check_raised_waiter, uint8_t{ mutex_lock });
    // As above, for a semaphore.
    ts.test ("Semaphore", check_raised_waiter, uint8_t{ semaphore_wait });
    // As above, for receiving from a queue.
    ts.test ("Message queue, receive", check_raised_waiter,
             uint8_t{ queue_receive });
    // As above, for sending to a full queue.
    ts.test ("Message queue, send", check_raised_waiter,
             uint8_t{ queue_send });
    // As above, for a memory pool.
    ts.test ("Memory pool", check_raised_waiter, uint8_t{ pool_alloc });
    // As above, for a condition variable.
    ts.test ("Condition variable", check_raised_waiter,
             uint8_t{ condvar_wait });
  }
} // namespace

static mt::static_suite ts_killed{ "Waiters - killed when resumed", tr,
                                   check_killed };

static mt::static_suite ts_order{ "Waiters - raised priority", tr,
                                  check_order };

// ----------------------------------------------------------------------------
