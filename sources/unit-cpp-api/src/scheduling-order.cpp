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
 * Functional tests of the order of the threads with the same priority, as
 * required by POSIX for SCHED_FIFO and SCHED_RR: a thread which becomes ready
 * goes after the others of its priority, a preempted thread goes before them,
 * and only yield() and the end of the time slice move the running thread
 * after them.
 */

// ----------------------------------------------------------------------------

#include "test-unit-cpp-api.h"

#include <cmsis-plus/rtos/os.h>

#include <array>
#include <cstddef>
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

  struct order_args
  {
    // The identifiers of the threads, one decimal digit each, in the order
    // in which they ran.
    unsigned int volatile* order;
    // Wait for it first, if not null.
    semaphore* sem;
    unsigned int id;
  };

#pragma GCC diagnostic pop

  void
  append (unsigned int volatile* order, unsigned int id)
  {
    *order = (*order * 10) + id;
  }

  void*
  order_func (void* args)
  {
    order_args& a = *static_cast<order_args*> (args);
    if (a.sem != nullptr)
      {
        a.sem->wait ();
      }
    append (a.order, a.id);
    return nullptr;
  }

  thread::priority_t
  relative_priority (int offset)
  {
    return static_cast<thread::priority_t> (this_thread::thread ().priority ()
                                            + offset);
  }

  // Without time slices, a tick cannot move the running thread between two
  // steps; the order is otherwise the same. The numbers in the comments are
  // the identifiers of the threads; the running thread is 1.
  void
  check_order (mt::suite& ts)
  {
    // The running thread wakes up a thread of its priority (2), and continues
    // until it yields. The order is recorded as decimal digits.
    ts.test ("post() to a thread of the same priority", [] (auto& t)
      {
        bool was_preemptive = scheduler::preemptive (false);
        unsigned int volatile order = 0;
        semaphore sem{ "so-sem" };
        order_args args{ &order, &sem, 2 };

        thread::attributes attr;
        attr.th_priority = relative_priority (0);
        thread th{ "th-so-post", order_func, &args, attr };
        // Let it wait.
        this_thread::yield ();

        sem.post ();
        append (&order, 1);
        this_thread::yield ();
        th.join ();
        scheduler::preemptive (was_preemptive);

        t.expect (mt::eq (order, 12U)) << "the order";
      });

    // The running thread is preempted by a thread with a higher priority (3),
    // and continues before another thread of its priority (2), which was
    // already ready.
    ts.test ("Preempted thread", [] (auto& t)
      {
        bool was_preemptive = scheduler::preemptive (false);
        unsigned int volatile order = 0;
        semaphore sem_peer{ "so-sem-peer" };
        semaphore sem_high{ "so-sem-high" };
        order_args peer_args{ &order, &sem_peer, 2 };
        order_args high_args{ &order, &sem_high, 3 };

        thread::attributes attr;
        attr.th_priority = relative_priority (0);
        thread peer{ "th-so-peer", order_func, &peer_args, attr };
        attr.th_priority = relative_priority (1);
        thread high{ "th-so-high", order_func, &high_args, attr };
        // Let both wait.
        this_thread::yield ();

        {
          // ----- Enter critical section -------------------------------------
          scheduler::critical_section scs;

          // The peer becomes ready first, then the thread with the higher
          // priority, which runs when the scheduler is unlocked.
          sem_peer.post ();
          sem_high.post ();
          // ----- Exit critical section --------------------------------------
        }
        append (&order, 1);
        this_thread::yield ();
        peer.join ();
        high.join ();
        scheduler::preemptive (was_preemptive);

        t.expect (mt::eq (order, 312U)) << "the order";
      });

    // The creator continues before the new thread of its priority (2).
    ts.test ("New thread of the same priority", [] (auto& t)
      {
        bool was_preemptive = scheduler::preemptive (false);
        unsigned int volatile order = 0;
        order_args args{ &order, nullptr, 2 };

        thread::attributes attr;
        attr.th_priority = relative_priority (0);
        thread th{ "th-so-new", order_func, &args, attr };
        append (&order, 1);
        this_thread::yield ();
        th.join ();
        scheduler::preemptive (was_preemptive);

        t.expect (mt::eq (order, 12U)) << "the order";
      });

    // A ready thread whose priority is lowered (4) goes before the others of
    // its new priority (2, 3); one whose priority is raised (5) goes after
    // them.
    ts.test ("priority() of ready threads", [] (auto& t)
      {
        bool was_preemptive = scheduler::preemptive (false);
        unsigned int volatile order = 0;
        order_args args2{ &order, nullptr, 2 };
        order_args args3{ &order, nullptr, 3 };
        order_args args4{ &order, nullptr, 4 };
        order_args args5{ &order, nullptr, 5 };

        // The stacks are static, since the default allocator of the stacks
        // may be too small for four of them; the thread objects are allocated
        // dynamically, since the main thread has a small stack on the cross
        // builds.
        using stack_array
            = std::array<thread::stack::allocation_element_t,
                         port::stack::default_size_bytes
                             / sizeof (thread::stack::allocation_element_t)>;
        static std::array<stack_array, 4> stacks;

        // All below the running thread, so none runs yet.
        thread::priority_t low = relative_priority (-2);
        thread::attributes attr;
        attr.th_stack_size_bytes = sizeof (stack_array);
        attr.th_priority = low;
        attr.th_stack_address = stacks[0].data ();
        thread* th2 = new thread{ "th-so-2", order_func, &args2, attr };
        attr.th_stack_address = stacks[1].data ();
        thread* th3 = new thread{ "th-so-3", order_func, &args3, attr };
        attr.th_priority = relative_priority (-1);
        attr.th_stack_address = stacks[2].data ();
        thread* th4 = new thread{ "th-so-4", order_func, &args4, attr };
        attr.th_priority = relative_priority (-3);
        attr.th_stack_address = stacks[3].data ();
        thread* th5 = new thread{ "th-so-5", order_func, &args5, attr };

        th4->priority (low);
        th5->priority (low);
        th2->join ();
        th3->join ();
        th4->join ();
        th5->join ();
        delete th2;
        delete th3;
        delete th4;
        delete th5;
        scheduler::preemptive (was_preemptive);

        t.expect (mt::eq (order, 4235U)) << "the order";
      });

    // The running thread lowers its priority to that of a ready thread (2),
    // and continues until it yields.
    ts.test ("priority() of the running thread", [] (auto& t)
      {
        bool was_preemptive = scheduler::preemptive (false);
        unsigned int volatile order = 0;
        order_args args{ &order, nullptr, 2 };
        thread& crt = this_thread::thread ();
        thread::priority_t prio = crt.priority ();

        thread::priority_t low = relative_priority (-2);
        thread::attributes attr;
        attr.th_priority = low;
        thread th{ "th-so-low", order_func, &args, attr };

        crt.priority (low);
        append (&order, 1);
        this_thread::yield ();
        crt.priority (prio);
        th.join ();
        scheduler::preemptive (was_preemptive);

        t.expect (mt::eq (order, 12U)) << "the order";
      });
  }

  // --------------------------------------------------------------------------

#pragma GCC diagnostic push
#if defined(__clang__) // Clang only.
#pragma clang diagnostic ignored "-Wpadded"
#elif defined(__GNUC__) // GCC only, since Clang is handled above.
#pragma GCC diagnostic ignored "-Wpadded"
#endif // defined(__clang__)

  struct busy_args
  {
    bool volatile* must_stop;
    unsigned int volatile count;
  };

  struct slice_args
  {
    // The tick when the thread started to run.
    clock::timestamp_t volatile begin;
    bool volatile is_done;
  };

#pragma GCC diagnostic pop

  void*
  busy_func (void* args)
  {
    busy_args& a = *static_cast<busy_args*> (args);
    while (!*a.must_stop)
      {
        a.count = a.count + 1;
      }
    return nullptr;
  }

  void*
  slice_func (void* args)
  {
    slice_args* a = static_cast<slice_args*> (args);

    // Run across one tick, without waiting.
    clock::timestamp_t begin = sysclock.now ();
    a->begin = begin;
    while (sysclock.now () == begin)
      {
        __asm__ volatile ("" ::: "memory");
      }
    a->is_done = true;
    return nullptr;
  }

  void
  check_time_slices (mt::suite& ts)
  {
    // Two threads of the same priority, which never wait, share the processor
    // at the ticks; the running thread, which sleeps, runs again.
    ts.test ("Round-robin", [] (auto& t)
      {
        bool volatile must_stop = false;
        busy_args args1{ &must_stop, 0 };
        busy_args args2{ &must_stop, 0 };

        bool was_preemptive = scheduler::preemptive (true);

        thread::attributes attr;
        attr.th_priority = relative_priority (0);
        thread th1{ "th-so-busy-1", busy_func, &args1, attr };
        thread th2{ "th-so-busy-2", busy_func, &args2, attr };
        sysclock.sleep_for (10);
        must_stop = true;
        th1.join ();
        th2.join ();

        scheduler::preemptive (was_preemptive);

        t.expect (mt::ne (args1.count, 0U)) << "the first thread ran";
        t.expect (mt::ne (args2.count, 0U)) << "the second thread ran";
      });

    // A thread which starts during a tick period is not moved after the
    // running thread at the next tick, but runs until the end of the following
    // period; otherwise a thread which just started could be moved at once.
    //
    // The test is valid only if the thread starts in the same tick period as
    // the one in which the test thread woke up. If a tick occurs before that,
    // for example because the emulator or the host stalled, the thread can
    // legitimately be started by a rotation, at the beginning of a period, and
    // is moved at the next tick, since it completed its slice. So such an
    // attempt is discarded, and repeated. The same for an attempt in which two
    // ticks passed before the thread ran again (see below).
    ts.test ("A complete time slice", [] (auto& t)
      {
        constexpr int max_attempts = 20;

        bool was_preemptive = scheduler::preemptive (true);
        bool is_complete = false;
        bool is_valid = false;

        for (int attempt = 0; attempt < max_attempts && !is_valid; ++attempt)
          {
            slice_args args{ 0, false };

            // This thread does not run at the next tick, so it does not own
            // the time slice.
            sysclock.sleep_for (1);
            clock::timestamp_t woke = sysclock.now ();

            thread::attributes attr;
            attr.th_priority = relative_priority (0);
            thread th{ "th-so-slice", slice_func, &args, attr };
            this_thread::yield ();
            bool was_done = args.is_done;
            clock::timestamp_t resumed = sysclock.now ();
            th.join ();

            // The attempt counts only if the thread started in the period of
            // the wake-up. If it did not finish, the attempt is a failure
            // only if this thread resumed within one tick; after two ticks,
            // which can occur back to back when the emulator or the host
            // stalls in an interrupt handler, the thread legitimately
            // completed its slice at the second one, before it could notice
            // the first.
            if (args.begin == woke && (was_done || resumed - woke <= 1))
              {
                is_valid = true;
                is_complete = was_done;
              }
          }

        scheduler::preemptive (was_preemptive);

        t.expect (is_valid) << "an attempt started in the tick of the wake-up";
        t.expect (is_complete)
            << "a thread which just started is not moved at the next tick";
      });
  }
} // namespace

static mt::static_suite ts_order{ "Scheduling - order", tr, check_order };

static mt::static_suite ts_time_slices{ "Scheduling - time slices", tr,
                                        check_time_slices };

// ----------------------------------------------------------------------------
