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
 * Functional tests of the order in which the threads run, when their
 * priorities change, and with each of the scheduling policies.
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

namespace
{
  // The order in which the threads of the scheduling test ran.
  int run_order[4];
  int run_count = 0;

  void*
  note_run (void* arg)
  {
    run_order[run_count++]
        = static_cast<int> (reinterpret_cast<std::intptr_t> (arg));
    return nullptr;
  }

  void
  create_at (pthread_t& th, int prio, int number)
  {
    pthread_attr_t attr;
    pthread_attr_init (&attr);
    pthread_attr_setinheritsched (&attr, PTHREAD_EXPLICIT_SCHED);
    sched_param param{};
    param.sched_priority = prio;
    // Without time slices, a tick cannot change the order of the threads
    // before they record it.
    pthread_attr_setschedpolicy (&attr, SCHED_FIFO);
    pthread_attr_setschedparam (&attr, &param);
    pthread_create (
        &th, &attr, note_run,
        reinterpret_cast<void*> (static_cast<std::intptr_t> (number)));
    pthread_attr_destroy (&attr);
  }

  bool volatile fifo_peer_ran;
  bool volatile fifo_peer_seen;

  // Keep the processor for several ticks, without blocking or yielding.
  void*
  fifo_busy_thread (void*)
  {
    const auto end = rtos::sysclock.now () + 10;
    while (rtos::sysclock.now () < end)
      {
      }
    fifo_peer_seen = fifo_peer_ran;
    return nullptr;
  }

  void*
  fifo_peer_thread (void*)
  {
    fifo_peer_ran = true;
    return nullptr;
  }

  // --------------------------------------------------------------------------

  // How the priority of a thread changes.
  enum class change
  {
    param_lowered,
    param_same,
    prio_lowered
  };

  // Regression: pthread_setschedparam() placed a thread whose priority was
  // lowered at the head of its list, as pthread_setschedprio() does.
  void
  check_priority_change (mt::test_case& t, change c, int expected)
  {
    const int low = current_priority () - 2;

    run_count = 0;
    pthread_t first{};
    pthread_t second{};
    // The threads have lower priorities, so they do not run yet. The one
    // which changes is above the other, or before it at its priority.
    create_at (first, c == change::param_same ? low : low + 1, 1);
    create_at (second, low, 2);

    sched_param param{};
    param.sched_priority = low;
    if (c == change::prio_lowered)
      {
        pthread_setschedprio (first, low);
      }
    else
      {
        pthread_setschedparam (first, SCHED_FIFO, &param);
      }
    pthread_join (first, nullptr);
    pthread_join (second, nullptr);

    // Otherwise the order is meaningless.
    t.expect (mt::eq (run_count, 2)) << "both threads ran";
    t.expect (mt::eq (run_order[0], expected)) << "first thread to run";
  }

  // Regression: SCHED_FIFO threads were time sliced, as SCHED_RR ones.
  void
  check_policy (mt::test_case& t, int created_as, int changed_to)
  {
    sched_param param{};
    // Lower than the caller, so they run only while it waits.
    param.sched_priority = current_priority () - 2;

    fifo_peer_ran = false;
    fifo_peer_seen = false;

    pthread_attr_t attr;
    pthread_attr_init (&attr);
    pthread_attr_setinheritsched (&attr, PTHREAD_EXPLICIT_SCHED);
    pthread_attr_setschedpolicy (&attr, created_as);
    pthread_attr_setschedparam (&attr, &param);

    pthread_t busy{};
    pthread_t peer{};
    pthread_create (&busy, &attr, fifo_busy_thread, nullptr);
    if (changed_to != created_as)
      {
        pthread_setschedparam (busy, changed_to, &param);
      }
    pthread_create (&peer, &attr, fifo_peer_thread, nullptr);

    // The caller preempts the busy thread, which must then continue
    // before the peer.
    rtos::sysclock.sleep_for (3);

    pthread_join (busy, nullptr);
    pthread_join (peer, nullptr);
    pthread_attr_destroy (&attr);

    t.expect (mt::eq (fifo_peer_seen ? 1 : 0, changed_to == SCHED_RR ? 1 : 0))
        << "the peer ran before the end of the busy thread";
  }

  // --------------------------------------------------------------------------

  void
  check_scheduling_order (mt::suite& ts)
  {
    // POSIX places a thread at the tail of the list of its new priority when
    // pthread_setschedparam() lowers it. Two threads of lower priorities are
    // created, one is changed, and the order in which they run is recorded.
    ts.test ("setschedparam(), lowered, at the tail", check_priority_change,
             change::param_lowered, 2);
    // The same applies when the priority does not actually change.
    ts.test ("setschedparam(), same priority, at the tail",
             check_priority_change, change::param_same, 2);
    // pthread_setschedprio() is different: a lowered thread goes to the head
    // of the list.
    ts.test ("setschedprio(), lowered, at the head", check_priority_change,
             change::prio_lowered, 1);

    // pthread_setschedparam() of the calling thread must let the other threads
    // of its priority run, even with an unchanged priority.
    ts.test ("setschedparam() of the caller", [] (auto& t)
      {
        int policy = 0;
        sched_param own{};
        pthread_getschedparam (pthread_self (), &policy, &own);

        run_count = 0;
        pthread_t peer{};
        create_at (peer, own.sched_priority, 1);
        pthread_setschedparam (pthread_self (), policy, &own);
        // The peer ran during the call.
        t.expect (mt::eq (run_count, 1)) << "setschedparam of the caller";
        pthread_join (peer, nullptr);
      });

    // SCHED_FIFO threads are not time sliced. A thread keeps the processor for
    // ten ticks, and checks whether its peer, of the same priority, ran
    // meanwhile.
    ts.test ("FIFO keeps the processor", check_policy, SCHED_FIFO, SCHED_FIFO);
    // SCHED_RR threads of the same priority share the processor.
    ts.test ("RR shares the processor", check_policy, SCHED_RR, SCHED_RR);
    // The policy can be changed after the creation, and must take effect.
    ts.test ("Changed to FIFO", check_policy, SCHED_RR, SCHED_FIFO);
    // As above, in the opposite direction.
    ts.test ("Changed to RR", check_policy, SCHED_FIFO, SCHED_RR);
  }

  mt::static_suite ts_scheduling_order{ "Scheduling - order", tr,
                                        check_scheduling_order };
} // namespace

// ----------------------------------------------------------------------------
