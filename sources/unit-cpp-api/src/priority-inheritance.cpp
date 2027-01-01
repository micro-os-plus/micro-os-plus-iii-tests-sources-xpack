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
 * Functional tests of the priority inheritance: the chains of mutexes, and
 * the priority of the owner. The simple cases are in mutexes.cpp.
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
  // Long enough for any scenario; used to end it when the test fails.
  constexpr clock::duration_t rescue_ticks = 200;

#pragma GCC diagnostic push
#if defined(__clang__) // Clang only.
#pragma clang diagnostic ignored "-Wpadded"
#elif defined(__GNUC__) // GCC only, since Clang is handled above.
#pragma GCC diagnostic ignored "-Wpadded"
#endif // defined(__clang__)

  // A thread which owns a mutex, and waits for another one.
  struct link_args
  {
    // Locked first; may be nullptr.
    mutex* owned;
    mutex* wanted;
    // Between the two locks.
    clock::duration_t delay;
    clock::duration_t timeout;
    result_t res;
  };

#pragma GCC diagnostic pop

  void*
  link_func (void* args)
  {
    link_args& a = *static_cast<link_args*> (args);
    if (a.owned != nullptr)
      {
        a.owned->lock ();
      }
    if (a.delay != 0)
      {
        sysclock.sleep_for (a.delay);
      }
    a.res = a.wanted->timed_lock (a.timeout);
    if (a.res == result::ok)
      {
        a.wanted->unlock ();
      }
    if (a.owned != nullptr)
      {
        a.owned->unlock ();
      }
    return nullptr;
  }

  void*
  try_lock_func (void* args)
  {
    link_args& a = *static_cast<link_args*> (args);
    a.res = a.wanted->try_lock ();
    return nullptr;
  }

  // --------------------------------------------------------------------------

  // What happens in the chain.
  enum class chain_event : uint8_t
  {
    timeout,
    interrupt,
    kill_middle,
    kill_end
  };

  // This thread owns m1; the first thread owns m2, and waits for m1; the
  // second one waits for m2. When the first one no longer waits, this thread
  // must no longer inherit the priority of the second one.
  void
  check_chain_event (mt::test_case& t, chain_event event)
  {
    // It must not expire before the chain is complete.
    constexpr clock::duration_t short_ticks = 5 + extra_ticks;

    thread& crt = this_thread::thread ();
    thread::priority_t prio = crt.priority ();
    mutex::attributes mx_attr;
    mx_attr.mx_interruptible = (event == chain_event::interrupt);
    mutex m1{ "pi-m1", mx_attr };
    mutex m2{ "pi-m2" };
    link_args a1{ &m2, &m1, 0,
                  (event == chain_event::timeout) ? short_ticks : rescue_ticks,
                  ENOTRECOVERABLE };
    link_args a2{ nullptr, &m2, 0, rescue_ticks, ENOTRECOVERABLE };

    // The results expected from the two threads.
    result_t expected1 = ENOTRECOVERABLE;
    result_t expected2 = result::ok;
    // The priority of this thread after the event.
    thread::priority_t expected_after = prio;

    m1.lock ();
    thread::attributes attr;
    attr.th_priority = thread::priority::above_normal;
    thread th1{ "th-pi-b1", link_func, &a1, attr };
    attr.th_priority = thread::priority::high;
    thread th2{ "th-pi-b2", link_func, &a2, attr };
    thread::priority_t prio_boosted = crt.priority ();

    if (event == chain_event::timeout)
      {
        sysclock.sleep_for (2 * short_ticks);
        expected1 = ETIMEDOUT;
      }
    else if (event == chain_event::interrupt)
      {
        th1.interrupt ();
        // This thread still has the inherited priority, so th1 runs only
        // while it sleeps; a tick that comes twice in a row can end the
        // sleep before th1 finishes, so wait for the priority.
        for (int i = 0; i < 100 && crt.priority () != prio; ++i)
          {
            sysclock.sleep_for (1);
          }
        expected1 = EINTR;
      }
    else if (event == chain_event::kill_middle)
      {
        th1.kill ();
        // The mutex of the killed thread remains locked, and the wait for it
        // times out.
        expected2 = ETIMEDOUT;
      }
    else
      {
        // The thread in the middle still waits.
        th2.kill ();
        expected1 = result::ok;
        expected2 = ENOTRECOVERABLE;
        expected_after = thread::priority::above_normal;
      }
    thread::priority_t prio_after = crt.priority ();
    thread::priority_t prio_middle = th1.priority ();

    m1.unlock ();
    th1.join ();
    th2.join ();
    thread::priority_t prio_end = crt.priority ();

    // The event must be applied to a chain which was actually formed.
    t.expect (mt::eq (prio_boosted, thread::priority::high))
        << "the inherited priority";
    if (event == chain_event::kill_end)
      {
        // With the second thread killed, the first one keeps no inherited
        // priority, but its own.
        t.expect (mt::eq (prio_middle, expected_after))
            << "the priority of the first thread, after the event";
      }
    t.expect (mt::eq (prio_after, expected_after))
        << "the priority after the event";
    t.expect (mt::eq (prio_end, prio)) << "the priority after unlock()";
    t.expect (mt::eq (a1.res, expected1)) << "timed_lock(), first thread";
    t.expect (mt::eq (a2.res, expected2)) << "timed_lock(), second thread";
  }

  void
  check_chains (mt::suite& ts)
  {
    // Priority inheritance must be transitive: a thread blocked on a mutex
    // whose owner is itself blocked must raise the whole chain. Three mutexes
    // and three threads of increasing priorities are chained.
    ts.test ("Three mutexes", [] (auto& t)
      {
        thread& crt = this_thread::thread ();
        thread::priority_t prio = crt.priority ();
        mutex m1{ "pi-m1" };
        mutex m2{ "pi-m2" };
        mutex m3{ "pi-m3" };
        link_args a1{ &m2, &m1, 0, rescue_ticks, ENOTRECOVERABLE };
        link_args a2{ &m3, &m2, 0, rescue_ticks, ENOTRECOVERABLE };
        link_args a3{ nullptr, &m3, 0, rescue_ticks, ENOTRECOVERABLE };

        m1.lock ();

        // Each has a higher priority than this thread, and starts at once.
        thread::attributes attr;
        attr.th_priority = thread::priority::above_normal;
        thread th1{ "th-pi-c1", link_func, &a1, attr };
        attr.th_priority = thread::priority::high;
        thread th2{ "th-pi-c2", link_func, &a2, attr };
        thread::priority_t prio_two = crt.priority ();
        attr.th_priority = thread::priority::realtime;
        thread th3{ "th-pi-c3", link_func, &a3, attr };
        thread::priority_t prio_three2 = th2.priority ();
        thread::priority_t prio_three1 = th1.priority ();
        thread::priority_t prio_three = crt.priority ();

        m1.unlock ();
        thread::priority_t prio_after = crt.priority ();
        th3.join ();
        th2.join ();
        th1.join ();

        t.expect (mt::eq (prio_two, thread::priority::high))
            << "the owner, with two mutexes";
        t.expect (mt::eq (prio_three2, thread::priority::realtime))
            << "the second thread, with three mutexes";
        t.expect (mt::eq (prio_three1, thread::priority::realtime))
            << "the first thread, with three mutexes";
        t.expect (mt::eq (prio_three, thread::priority::realtime))
            << "the owner, with three mutexes";
        t.expect (mt::eq (prio_after, prio)) << "the owner, after unlock()";
        t.expect (mt::eq (a1.res, result::ok)) << "the first thread";
        t.expect (mt::eq (a2.res, result::ok)) << "the second thread";
        t.expect (mt::eq (a3.res, result::ok)) << "the third thread";
      });

    // A chain is broken by a time out in its middle, and the priorities must
    // be computed again.
    ts.test ("Timeout in the middle", check_chain_event, chain_event::timeout);
    // As above, with the middle thread interrupted.
    ts.test ("interrupt() in the middle", check_chain_event,
             chain_event::interrupt);
    // As above, with the middle thread killed.
    ts.test ("kill() in the middle", check_chain_event,
             chain_event::kill_middle);
    // The thread at the end of the chain, which gives the priority, is killed.
    ts.test ("kill() at the end", check_chain_event, chain_event::kill_end);

    // Two threads wait for each other; the priority of a third one must go
    // around the circle only once.
    ts.test ("Deadlock", [] (auto& t)
      {
        mutex m1{ "pi-m1" };
        mutex m2{ "pi-m2" };
        // Each thread keeps its first mutex long enough for the other one
        // to lock its own, even if this thread is delayed.
        constexpr clock::duration_t hold_ticks
            = OS_INTEGER_TEST_STALL_TICKS + 2;
        // The timeout of the first thread ends the deadlock; it must not
        // expire before the priorities are read, even if this thread is
        // delayed.
        link_args a1{ &m1, &m2, hold_ticks,
                      5 * OS_INTEGER_TEST_STALL_TICKS + 5, ENOTRECOVERABLE };
        link_args a2{ &m2, &m1, hold_ticks, rescue_ticks, ENOTRECOVERABLE };
        link_args a3{ nullptr, &m1, 0, rescue_ticks, ENOTRECOVERABLE };

        thread::attributes attr;
        attr.th_priority = thread::priority::above_normal;
        thread th1{ "th-pi-d1", link_func, &a1, attr };
        thread th2{ "th-pi-d2", link_func, &a2, attr };
        // Let the deadlock form: both delays must expire.
        sysclock.sleep_for (hold_ticks + OS_INTEGER_TEST_STALL_TICKS + 2);
        attr.th_priority = thread::priority::high;
        thread th3{ "th-pi-d3", link_func, &a3, attr };
        thread::priority_t prio1 = th1.priority ();
        thread::priority_t prio2 = th2.priority ();

        // The timeout of the first thread ends the deadlock.
        th1.join ();
        th2.join ();
        th3.join ();

        t.expect (mt::eq (prio1, thread::priority::high))
            << "the priority of the first thread";
        t.expect (mt::eq (prio2, thread::priority::high))
            << "the priority of the second thread";
        t.expect (mt::eq (a1.res, ETIMEDOUT)) << "the first thread";
        t.expect (mt::eq (a2.res, result::ok)) << "the second thread";
        t.expect (mt::eq (a3.res, result::ok)) << "the third thread";
      });
  }

  // --------------------------------------------------------------------------

  // Reset by its owner, which then ends.
  void*
  reset_func (void* args)
  {
    link_args& a = *static_cast<link_args*> (args);
    thread& crt = this_thread::thread ();
    a.wanted->lock ();
    // Let the other thread start to wait.
    sysclock.sleep_for (a.delay);
    bool was_raised = crt.priority () == thread::priority::high;
    a.wanted->reset ();
    a.res = (was_raised && crt.priority () == thread::priority::above_normal)
                ? result_t{ result::ok }
                : result_t{ EINVAL };
    return nullptr;
  }

  void
  check_owner (mt::suite& ts)
  {
    // The owner inherits the new priority of a waiting thread, also when it is
    // lowered.
    ts.test ("priority() of the waiting threads", [] (auto& t)
      {
        thread& crt = this_thread::thread ();
        thread::priority_t prio = crt.priority ();
        mutex m1{ "pi-m1" };
        mutex m2{ "pi-m2" };
        link_args a1{ &m2, &m1, 0, rescue_ticks, ENOTRECOVERABLE };
        link_args a2{ nullptr, &m2, 0, rescue_ticks, ENOTRECOVERABLE };

        m1.lock ();
        thread::attributes attr;
        attr.th_priority = thread::priority::above_normal;
        thread th1{ "th-pi-p1", link_func, &a1, attr };
        attr.th_priority = thread::priority::high;
        thread th2{ "th-pi-p2", link_func, &a2, attr };

        th2.priority (thread::priority::realtime);
        thread::priority_t prio_raised = crt.priority ();
        th2.priority (thread::priority::low);
        thread::priority_t prio_lowered = crt.priority ();
        th1.priority (thread::priority::low);
        thread::priority_t prio_below = crt.priority ();

        m1.unlock ();
        th1.join ();
        th2.join ();

        t.expect (mt::eq (prio_raised, thread::priority::realtime))
            << "raised";
        t.expect (mt::eq (prio_lowered, thread::priority::above_normal))
            << "lowered";
        // A waiter below the assigned priority of the owner has no effect.
        t.expect (mt::eq (prio_below, prio)) << "lowered below the owner";
        t.expect (mt::eq (a1.res, result::ok)) << "the first thread";
        t.expect (mt::eq (a2.res, result::ok)) << "the second thread";
      });

    // The assigned priority is not changed by the priority inheritance, and
    // `priority (prio)` changes only the assigned one (#19 of the POSIX
    // compatibility review).
    ts.test ("The assigned priority", [] (auto& t)
      {
        thread& crt = this_thread::thread ();
        thread::priority_t prio = crt.priority_assigned ();
        mutex m1{ "pi-m1" };
        link_args a1{ nullptr, &m1, 0, rescue_ticks, ENOTRECOVERABLE };

        m1.lock ();
        thread::attributes attr;
        attr.th_priority = thread::priority::high;
        thread th1{ "th-pi-a1", link_func, &a1, attr };

        // The waiting thread gives its priority to this one.
        thread::priority_t boosted = crt.priority ();
        thread::priority_t boosted_inherited = crt.priority_inherited ();
        thread::priority_t boosted_assigned = crt.priority_assigned ();
        thread::priority_t boosted_c = os_thread_get_priority_assigned (
            reinterpret_cast<os_thread_t*> (&crt));

        // A new assigned priority, lower than the inherited one.
        crt.priority (thread::priority::low);
        thread::priority_t set = crt.priority ();
        thread::priority_t set_assigned = crt.priority_assigned ();

        m1.unlock ();
        th1.join ();
        thread::priority_t after = crt.priority ();
        thread::priority_t after_inherited = crt.priority_inherited ();
        thread::priority_t after_assigned = crt.priority_assigned ();
        crt.priority (prio);

        t.expect (mt::eq (boosted, thread::priority::high))
            << "priority(), while boosted";
        t.expect (mt::eq (boosted_inherited, thread::priority::high))
            << "priority_inherited(), while boosted";
        t.expect (mt::eq (boosted_assigned, prio))
            << "priority_assigned(), while boosted";
        t.expect (mt::eq (boosted_c, prio))
            << "os_thread_get_priority_assigned(), while boosted";
        // The inherited priority still prevails.
        t.expect (mt::eq (set, thread::priority::high))
            << "priority(), set while boosted";
        t.expect (mt::eq (set_assigned, thread::priority::low))
            << "priority_assigned(), set while boosted";
        t.expect (mt::eq (after, thread::priority::low))
            << "priority(), after unlock()";
        t.expect (mt::eq (after_inherited, thread::priority::none))
            << "priority_inherited(), after unlock()";
        t.expect (mt::eq (after_assigned, thread::priority::low))
            << "priority_assigned(), after unlock()";
        t.expect (mt::eq (a1.res, result::ok)) << "timed_lock()";
      });

    // Only a thread which blocks gives its priority to the owner.
    ts.test ("try_lock()", [] (auto& t)
      {
        thread& crt = this_thread::thread ();
        thread::priority_t prio = crt.priority ();
        mutex m1{ "pi-m1" };
        link_args a1{ nullptr, &m1, 0, 0, ENOTRECOVERABLE };

        m1.lock ();
        thread::attributes attr;
        attr.th_priority = thread::priority::high;
        thread th1{ "th-pi-t1", try_lock_func, &a1, attr };
        thread::priority_t prio_after = crt.priority ();
        m1.unlock ();
        th1.join ();

        t.expect (mt::eq (prio_after, prio)) << "the priority of the owner";
        t.expect (mt::eq (a1.res, EBUSY)) << "try_lock()";
      });

    // A thread which locks a mutex, for which others already wait, inherits
    // their priority. The mutex is unlocked and taken again before the woken
    // thread runs.
    ts.test ("Locked while others wait", [] (auto& t)
      {
        thread& crt = this_thread::thread ();
        thread::priority_t prio = crt.priority ();
        mutex m1{ "pi-m1" };
        link_args a1{ nullptr, &m1, 0, rescue_ticks, ENOTRECOVERABLE };
        link_args a2{ nullptr, &m1, 0, rescue_ticks, ENOTRECOVERABLE };

        m1.lock ();
        thread::attributes attr;
        attr.th_priority = thread::priority::above_normal;
        thread th1{ "th-pi-n1", link_func, &a1, attr };
        attr.th_priority = thread::priority::high;
        thread th2{ "th-pi-n2", link_func, &a2, attr };

        thread::priority_t prio_unlocked;
        thread::priority_t prio_locked;
        result_t res;
        {
          // ----- Enter critical section -------------------------------------
          scheduler::critical_section scs;

          // Resume the second thread, and lock again before it runs; the
          // first thread still waits.
          m1.unlock ();
          prio_unlocked = crt.priority ();
          res = m1.try_lock ();
          prio_locked = crt.priority ();
          // ----- Exit critical section --------------------------------------
        }
        // The second thread ran, and waits again.
        thread::priority_t prio_both = crt.priority ();
        m1.unlock ();
        thread::priority_t prio_end = crt.priority ();
        th1.join ();
        th2.join ();

        t.expect (mt::eq (prio_unlocked, prio)) << "after unlock()";
        t.expect (mt::eq (res, result::ok)) << "try_lock()";
        t.expect (mt::eq (prio_locked, thread::priority::above_normal))
            << "after try_lock(), one thread waits";
        t.expect (mt::eq (prio_both, thread::priority::high))
            << "after try_lock(), both threads wait";
        t.expect (mt::eq (prio_end, prio)) << "after the last unlock()";
        t.expect (mt::eq (a1.res, result::ok)) << "the first thread";
        t.expect (mt::eq (a2.res, result::ok)) << "the second thread";
      });

    // After reset(), the previous owner neither owns the mutex, nor inherits
    // the priority of the waiting threads, which are resumed.
    ts.test ("reset()", [] (auto& t)
      {
        mutex m1{ "pi-m1" };
        // The owner sleeps until the other thread waits.
        link_args a1{ nullptr, &m1, 3 + extra_ticks, 0, ENOTRECOVERABLE };
        link_args a2{ nullptr, &m1, 0, rescue_ticks, ENOTRECOVERABLE };

        thread::attributes attr;
        attr.th_priority = thread::priority::above_normal;
        thread th1{ "th-pi-r1", reset_func, &a1, attr };
        attr.th_priority = thread::priority::high;
        thread th2{ "th-pi-r2", link_func, &a2, attr };
        th1.join ();
        th2.join ();

        // The thread checks both priorities itself.
        t.expect (mt::eq (a1.res, result::ok))
            << "the priority of the owner is raised, then restored";
        t.expect (mt::eq (a2.res, result::ok)) << "timed_lock() after reset()";
      });
  }
} // namespace

static mt::static_suite ts_chains{ "Mutexes - inheritance chains", tr,
                                   check_chains };

static mt::static_suite ts_owner{ "Mutexes - inheritance of the owner", tr,
                                  check_owner };

// ----------------------------------------------------------------------------
