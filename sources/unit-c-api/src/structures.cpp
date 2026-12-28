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
 * Functional tests of the C structures: their members must be those of the C++
 * objects, which have the same storage.
 */

// ----------------------------------------------------------------------------

#include "test-unit-c-api.h"

#include <cmsis-plus/rtos/os-c-api.h>

#include <cstddef>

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

namespace
{
#if !defined(OS_USE_RTOS_PORT_TIMER)
  void
  empty_func (void*)
  {
  }
#endif

  void
  check_structures (mt::suite& ts)
  {
    // The C structures mirror the C++ objects, and applications read their
    // members directly, so a wrong layout gives wrong values without any
    // error. A counting semaphore is constructed with distinct values (7 and
    // 3), and one token is taken.
    ts.test ("os_semaphore_t", [] (auto& t)
      {
        os_semaphore_t semaphore;
        os_semaphore_counting_construct (&semaphore, "counting", 7, 3);
        os_semaphore_wait (&semaphore);
        os_semaphore_count_t max_count = semaphore.max_count;
        os_semaphore_count_t initial_count = semaphore.initial_count;
        os_semaphore_count_t count = semaphore.count;
        os_semaphore_destruct (&semaphore);

        t.expect (mt::eq (max_count, 7)) << "max_count";
        t.expect (mt::eq (initial_count, 3)) << "initial_count";
        t.expect (mt::eq (count, 2)) << "count";
      });

    // The acquired_mutexes member of the thread structure is read directly by
    // applications; it must change when the current thread locks a mutex, so
    // the difference around a lock is checked.
    ts.test ("os_thread_t", [] (auto& t)
      {
        os_mutex_t mutex;
        os_mutex_construct (&mutex, "acquired", nullptr);
        std::size_t acquired = os_this_thread ()->acquired_mutexes;
        os_mutex_lock (&mutex);
        acquired = os_this_thread ()->acquired_mutexes - acquired;
        os_mutex_unlock (&mutex);
        os_mutex_destruct (&mutex);

        t.expect (mt::eq (acquired, 1U)) << "acquired_mutexes";
      });

    // The attributes structure is initialised by the C++ code; a member read
    // from C must have the value documented for C, which shows that the two
    // layouts agree.
    ts.test ("os_mutex_attr_t", [] (auto& t)
      {
        os_mutex_attr_t attr;
        os_mutex_attr_init (&attr);
        t.expect (mt::eq (attr.mx_max_count, os_mutex_max_count))
            << "mx_max_count";
        t.expect (!attr.mx_interruptible) << "mx_interruptible";
      });

#if !defined(OS_USE_RTOS_PORT_TIMER)
    // The timer structure holds a state and the node which links the timer in
    // the clock list, both read by debuggers and applications. A timer with a
    // long period is started, so that it remains linked, and its members are
    // read in each state. It is not built if the port implements the timers,
    // since the structure is then different.
    ts.test ("os_timer_t", [] (auto& t)
      {
        os_timer_t timer;
        os_timer_construct (&timer, "links", empty_func, nullptr, nullptr);
        os_timer_state_t constructed = timer.state;
        os_timer_start (&timer, 1000);

        // The next node of the list must point back to the node of the timer.
        os_irq_state_t state = os_irq_critical_enter ();
        const auto* next = static_cast<os_internal_double_list_links_t*> (
            timer.clock_node.next);
        bool is_linked
            = (next->prev == static_cast<void*> (&timer.clock_node.prev));
        os_timer_state_t started = timer.state;
        os_irq_critical_exit (state);

        os_timer_stop (&timer);
        os_timer_state_t stopped = timer.state;
        os_timer_destruct (&timer);

        t.expect (mt::eq (constructed, os_timer_state_initialized))
            << "state after construct";
        // The next node must point back to the node of this timer, which
        // proves that clock_node is at the offset declared in C.
        t.expect (is_linked) << "clock_node";
        t.expect (mt::eq (started, os_timer_state_running))
            << "state after start";
        t.expect (mt::eq (stopped, os_timer_state_stopped))
            << "state after stop";
      });
#endif // !defined(OS_USE_RTOS_PORT_TIMER)
  }
} // namespace

static mt::static_suite ts_structures{ "Structures", tr, check_structures };

// ----------------------------------------------------------------------------
