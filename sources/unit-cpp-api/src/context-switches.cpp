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
 * Functional tests of the context switches: a thread which must run is not
 * delayed.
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
#pragma GCC diagnostic push
#if defined(__clang__) // Clang only.
#pragma clang diagnostic ignored "-Wpadded"
#elif defined(__GNUC__) // GCC only, since Clang is handled above.
#pragma GCC diagnostic ignored "-Wpadded"
#endif // defined(__clang__)

  struct count_args
  {
    semaphore* sem;
    uint32_t volatile count;
  };

#pragma GCC diagnostic pop

  constexpr uint32_t iterations = 5;

  void*
  count_func (void* args)
  {
    count_args& a = *static_cast<count_args*> (args);
    for (uint32_t i = 0; i < iterations; ++i)
      {
        a.sem->wait ();
        a.count = a.count + 1;
      }
    return nullptr;
  }

  // --------------------------------------------------------------------------

  using queue_type = message_queue_inclusive<std::uintptr_t, 1>;

  // The waits which would last forever with a wrong implementation expire,
  // and then the test fails.
  constexpr clock::duration_t rescue_ticks = 50;

#pragma GCC diagnostic push
#if defined(__clang__) // Clang only.
#pragma clang diagnostic ignored "-Wpadded"
#elif defined(__GNUC__) // GCC only, since Clang is handled above.
#pragma GCC diagnostic ignored "-Wpadded"
#endif // defined(__clang__)

  struct queue_args
  {
    queue_type* queue;
    bool is_timed;
    result_t first_res;
    result_t second_res;
    bool volatile second_done;
    bool in_order;
  };

#pragma GCC diagnostic pop

  // The first thread, with the lower priority, waits until it can receive,
  // or send; when it does, it wakes up the second one.
  void*
  first_receive_func (void* args)
  {
    queue_args& a = *static_cast<queue_args*> (args);
    std::uintptr_t msg;
    a.first_res = a.is_timed ? a.queue->timed_receive (&msg, rescue_ticks)
                             : a.queue->receive (&msg);
    a.in_order = a.second_done;
    return nullptr;
  }

  void*
  first_send_func (void* args)
  {
    queue_args& a = *static_cast<queue_args*> (args);
    std::uintptr_t msg = 1;
    a.first_res = a.is_timed ? a.queue->timed_send (&msg, rescue_ticks)
                             : a.queue->send (&msg);
    a.in_order = a.second_done;
    return nullptr;
  }

  void*
  second_send_func (void* args)
  {
    queue_args& a = *static_cast<queue_args*> (args);
    std::uintptr_t msg = 2;
    a.second_res = a.queue->timed_send (&msg, rescue_ticks);
    a.second_done = true;
    return nullptr;
  }

  void*
  second_receive_func (void* args)
  {
    queue_args& a = *static_cast<queue_args*> (args);
    std::uintptr_t msg;
    a.second_res = a.queue->timed_receive (&msg, rescue_ticks);
    a.second_done = true;
    return nullptr;
  }

  // A thread which waits for a message, receives it, and by this allows a
  // thread with a higher priority to send, must be preempted before
  // receive() returns; the same for send(), with the roles exchanged.
  void
  check_queue (mt::test_case& t, bool is_send, bool is_timed)
  {
    queue_type queue{ "sw-mq" };
    queue_args a{ &queue,          is_timed, ENOTRECOVERABLE,
                  ENOTRECOVERABLE, false,    false };

    std::uintptr_t msg = 0;
    if (is_send)
      {
        queue.try_send (&msg);
      }

    // It starts to wait while this thread sleeps.
    thread::attributes attr;
    attr.th_priority = thread::priority::below_normal;
    thread first{ "th-sw-1", is_send ? first_send_func : first_receive_func,
                  &a, attr };
    wait_until_blocked (first);

    // Make the first thread ready; it cannot run yet.
    result_t res = is_send ? queue.try_receive (&msg) : queue.try_send (&msg);

    // The second thread finds the queue as before, so it waits.
    attr.th_priority = thread::priority::above_normal;
    thread second{ "th-sw-2", is_send ? second_receive_func : second_send_func,
                   &a, attr };

    if (res != result::ok)
      {
        // Do not wait forever for an untimed call.
        first.interrupt ();
      }
    first.join ();
    second.join ();

    // Without the wake up, the first thread never runs.
    t.expect (mt::eq (res, result::ok)) << "wake up the first thread";
    t.expect (mt::eq (a.first_res, result::ok)) << "the first thread";
    t.expect (mt::eq (a.second_res, result::ok)) << "the second thread";
    // The first thread saw the second one as done when it returned from its
    // own call, so it was preempted as required.
    t.expect (a.in_order) << "the second thread ran in time";
  }

  // --------------------------------------------------------------------------

  void
  check_context_switches (mt::suite& ts)
  {
    // While it owns a mutex with a priority ceiling, this thread runs at the
    // ceiling. When unlock() lowers the priority back, a thread with a
    // priority in between, which became ready meanwhile, must run before
    // unlock() returns, not at the next tick. The tick can hide the delay, but
    // not in several consecutive iterations.
    ts.test ("unlock() with a lowered priority", [] (auto& t)
      {
        semaphore_binary sem{ "sw-sem", 0 };
        count_args a{ &sem, 0 };

        mutex::attributes mx_attr;
        mx_attr.mx_protocol = mutex::protocol::protect;
        mx_attr.mx_priority_ceiling = thread::priority::high;
        mutex mx{ "sw-mx", mx_attr };

        thread::attributes attr;
        attr.th_priority = thread::priority::above_normal;
        thread th{ "th-sw", count_func, &a, attr };

        uint32_t early = 0;
        uint32_t late = 0;
        for (uint32_t i = 0; i < iterations; ++i)
          {
            mx.lock ();
            sem.post ();
            if (a.count != i)
              {
                ++early;
              }
            mx.unlock ();
            if (a.count != i + 1)
              {
                ++late;
                // Let it run.
                sysclock.sleep_for (2);
              }
          }
        th.join ();

        // The thread must not run while the priority is raised.
        t.expect (mt::eq (early, 0U)) << "switches too early";
        t.expect (mt::eq (late, 0U)) << "switches too late";
      });

    // While the scheduler is locked, a switch requested by the thread remains
    // pending, and it is done before the scheduler is unlocked. A thread of a
    // higher priority waits for a semaphore, which is posted in a critical
    // section.
    ts.test ("post() with the scheduler locked", [] (auto& t)
      {
        semaphore_binary sem{ "sw-sem", 0 };
        semaphore_wait_args a{ &sem, ENOTRECOVERABLE, false };

        thread::attributes attr;
        attr.th_priority = thread::priority::above_normal;
        thread th{ "th-sw", semaphore_wait_func, &a, attr };

        bool ran_locked;
        bool pending_locked;
        {
          // ----- Enter critical section -------------------------------------
          scheduler::critical_section scs;

          sem.post ();
          ran_locked = a.done;
          pending_locked = scheduler::is_reschedule_pending ();
          // ----- Exit critical section --------------------------------------
        }
        bool ran_unlocked = a.done;
        bool pending_unlocked = scheduler::is_reschedule_pending ();
        th.join ();

        t.expect (!ran_locked) << "locked, the thread did not run";
        t.expect (pending_locked) << "locked, the switch is pending";
        t.expect (ran_unlocked) << "unlocked, the thread ran";
        t.expect (!pending_unlocked) << "unlocked, no switch is pending";
      });

    // A receive() which had to wait, and which by receiving allows a sender of
    // a higher priority to continue, must be preempted before it returns.
    ts.test ("Message queue receive() after a wait", check_queue, false,
             false);
    // As above, with the roles of the sender and receiver exchanged.
    ts.test ("Message queue send() after a wait", check_queue, true, false);
    // As above, for timed_receive(), which has its own code.
    ts.test ("Message queue timed_receive() after a wait", check_queue, false,
             true);
    // As above, for timed_send().
    ts.test ("Message queue timed_send() after a wait", check_queue, true,
             true);
  }
} // namespace

static mt::static_suite ts_context_switches{ "Context switches", tr,
                                             check_context_switches };

// ----------------------------------------------------------------------------
