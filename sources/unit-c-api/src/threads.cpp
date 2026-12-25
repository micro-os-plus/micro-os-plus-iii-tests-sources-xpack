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
 * Functional tests of the C API of the threads. The calls are made from C++;
 * the `rtos-apis` test checks that the header compiles as C.
 */

// ----------------------------------------------------------------------------

#include "test-unit-c-api.h"

#include <cmsis-plus/rtos/os-c-api.h>

#include <cerrno>
#include <string_view>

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
#pragma GCC diagnostic push
#if defined(__clang__) // Clang only.
#pragma clang diagnostic ignored "-Wpadded"
#elif defined(__GNUC__) // GCC only, since Clang is handled above.
#pragma GCC diagnostic ignored "-Wpadded"
#endif // defined(__clang__)

  // Construct a thread, and join and destruct it at the end of the scope,
  // also when the test case is stopped by a failed requirement.
  class scoped_thread
  {
  public:
    scoped_thread (const char* name, os_thread_func_t func,
                   os_thread_func_args_t args = nullptr,
                   const os_thread_attr_t* attr = nullptr)
    {
      os_thread_construct (&thread_, name, func, args, attr);
    }

    ~scoped_thread ()
    {
      join ();
      os_thread_destruct (&thread_);
    }

    scoped_thread (const scoped_thread&) = delete;
    scoped_thread (scoped_thread&&) = delete;
    scoped_thread&
    operator= (const scoped_thread&)
        = delete;
    scoped_thread&
    operator= (scoped_thread&&)
        = delete;

    void
    join ()
    {
      if (!joined_)
        {
          os_thread_join (&thread_, nullptr);
          joined_ = true;
        }
    }

    os_thread_t*
    get ()
    {
      return &thread_;
    }

  private:
    os_thread_t thread_;
    bool joined_ = false;
  };

  // --------------------------------------------------------------------------

  constexpr os_flags_mask_t release_flag = 0x8;

  void*
  flags_func (void*)
  {
    os_this_thread_flags_wait (release_flag, nullptr,
                               os_flags_mode_all | os_flags_mode_clear);
    return nullptr;
  }

  // Construct a thread that waits for a flag, and release and destruct it at
  // the end of the scope. It is not joined, so that it can be detached.
  class waiting_worker
  {
  public:
    explicit waiting_worker (os_thread_func_args_t args = nullptr)
    {
      os_thread_construct (&thread_, "flags", flags_func, args, nullptr);
      wait_until_blocked ();
    }

    ~waiting_worker ()
    {
      release ();
      os_thread_destruct (&thread_);
    }

    waiting_worker (const waiting_worker&) = delete;
    waiting_worker (waiting_worker&&) = delete;
    waiting_worker&
    operator= (const waiting_worker&)
        = delete;
    waiting_worker&
    operator= (waiting_worker&&)
        = delete;

    void
    wait_until_blocked ()
    {
      wait_for_state (os_thread_state_suspended);
    }

    // Let the thread end, and wait for the idle thread to destroy it.
    void
    release ()
    {
      if (!released_)
        {
          os_thread_flags_raise (&thread_, release_flag, nullptr);
          wait_for_state (os_thread_state_destroyed);
          released_ = true;
        }
    }

    os_thread_t*
    get ()
    {
      return &thread_;
    }

  private:
    void
    wait_for_state (os_thread_state_t state)
    {
      for (int i = 0; i < 1000 && os_thread_get_state (&thread_) != state; ++i)
        {
          os_sysclock_sleep_for (1);
        }
    }

    os_thread_t thread_;
    bool released_ = false;
  };

#pragma GCC diagnostic pop

  bool
  is_child (os_thread_t* parent, os_thread_t* child)
  {
    os_iterator_t end = os_children_threads_iter_end (parent);
    for (os_iterator_t it = os_children_threads_iter_begin (parent); it != end;
         it = os_children_threads_iter_next (it))
      {
        if (os_children_threads_iter_get (it) == child)
          {
            return true;
          }
      }
    return false;
  }

  // --------------------------------------------------------------------------

  bool volatile yield_stop;
  unsigned int volatile yield_count;

  void*
  yield_func (void*)
  {
    while (!yield_stop)
      {
        yield_count = yield_count + 1;
        os_this_thread_yield ();
      }
    return nullptr;
  }

  // --------------------------------------------------------------------------

  os_result_t volatile interrupt_first;
  os_result_t volatile interrupt_pending;
  os_result_t volatile interrupt_cleared;
  bool volatile interrupt_seen;
  bool volatile interrupt_previous;

  void*
  interrupt_func (void*)
  {
    interrupt_first = os_sysclock_sleep_for (1000);
    interrupt_seen = os_thread_is_interrupted (os_this_thread ());

    // The flag is still set, so a new wait returns immediately.
    interrupt_pending = os_sysclock_sleep_for (1000);

    interrupt_previous = os_thread_interrupt (os_this_thread (), false);
    interrupt_cleared = os_sysclock_sleep_for (1);
    return nullptr;
  }

  // --------------------------------------------------------------------------

  os_mutex_t inherit_mutex;
  os_thread_prio_t volatile inherit_before;
  os_thread_prio_t volatile inherit_during;
  os_thread_prio_t volatile inherit_after;

  void*
  inherit_func (void*)
  {
    os_mutex_lock (&inherit_mutex);
    inherit_before = os_thread_get_priority_inherited (os_this_thread ());
    // Wait for the main thread to wait for the mutex, and inherit its
    // priority; a fixed sleep is not enough if a tick is delayed.
    for (int i = 0; i < 100
                    && os_thread_get_priority_inherited (os_this_thread ())
                           == os_thread_priority_none;
         ++i)
      {
        os_sysclock_sleep_for (1);
      }
    inherit_during = os_thread_get_priority_inherited (os_this_thread ());
    os_mutex_unlock (&inherit_mutex);
    inherit_after = os_thread_get_priority_inherited (os_this_thread ());
    return nullptr;
  }

  // --------------------------------------------------------------------------

  void
  check_threads (mt::suite& ts)
  {
    // A yield must pass the processor to a thread of the same priority. A
    // worker counts and yields in a loop, while the current thread yields 100
    // times; the count shows that the two threads alternate.
    ts.test ("os_this_thread_yield()", [] (auto& t)
      {
        yield_stop = false;
        yield_count = 0;
        unsigned int count;
        os_clock_timestamp_t ticks;
        {
          scoped_thread worker{ "yield", yield_func };
          os_clock_timestamp_t begin = os_sysclock_now ();
          for (int i = 0; i < 100; ++i)
            {
              os_this_thread_yield ();
            }
          count = yield_count;
          ticks = os_sysclock_now () - begin;
          yield_stop = true;
        }

        // Each yield must run the other thread. A tick may interrupt the other
        // thread before it counts, so the elapsed ticks are added to the
        // count, and one missing count is accepted.
        t.expect (mt::ge (count + ticks, 99U)) << "the other thread ran";
      });

    // Interrupting a thread must end its wait with EINTR, keep the flag set
    // until it is cleared, and then allow normal waits. A worker sleeps for a
    // long time and is interrupted; it records the results of three waits,
    // which are checked after it is joined.
    ts.test ("os_thread_interrupt()", [] (auto& t)
      {
        os_clock_timestamp_t begin = os_sysclock_steady_now ();
        {
          scoped_thread worker{ "interrupt", interrupt_func };
          os_sysclock_sleep_for (3);
          // The sleeping thread is not yet interrupted.
          t.expect (!os_thread_is_interrupted (worker.get ()))
              << "not interrupted";
          // The function returns the previous state of the flag.
          t.expect (!os_thread_interrupt (worker.get (), true))
              << "the previous state";
        }

        t.expect (mt::eq (interrupt_first, EINTR)) << "first wait";
        t.expect (interrupt_seen) << "the flag is set";
        t.expect (mt::eq (interrupt_pending, EINTR)) << "second wait";
        // The call which clears the flag returns its previous value.
        t.expect (interrupt_previous) << "the flag was set";
        t.expect (mt::eq (interrupt_cleared, ETIMEDOUT)) << "third wait";
        // The long waits (1000 ticks each) ended early.
        t.expect (mt::lt (os_sysclock_steady_now () - begin, 1000U))
            << "the waits were interrupted";
      });

    // A thread must keep the argument given to its constructor. A blocked
    // worker is constructed with the address of a local variable, which is
    // read back.
    ts.test ("os_thread_get_function_args()", [] (auto& t)
      {
        int args = 0;
        waiting_worker worker{ &args };
        t.expect (os_thread_get_function_args (worker.get ()) == &args)
            << "the arguments of the constructor";
      });

    // A thread must be able to read the flags of another thread, with and
    // without clearing them. A worker waits for a different flag, two other
    // flags (0x5) are raised, and they are read step by step while it is
    // blocked.
    ts.test ("os_thread_flags_get()", [] (auto& t)
      {
        waiting_worker worker;
        os_thread_flags_raise (worker.get (), 0x5, nullptr);
        // The worker is resumed to check its flags, and waits again.
        worker.wait_until_blocked ();

        t.expect (mt::eq (os_thread_flags_get (worker.get (), 0x4, 0), 0x4U))
            << "not cleared";
        t.expect (mt::eq (
            os_thread_flags_get (worker.get (), 0x4, os_flags_mode_clear),
            0x4U))
            << "the value before it is cleared";
        t.expect (mt::eq (os_thread_flags_get (worker.get (), 0, 0), 0x1U))
            << "the other flag remains";
      });

    // A detached thread must no longer be a child of the thread which created
    // it, must become a top thread, and must be destroyed without a join. A
    // blocked worker is detached, checked in the lists of children, and then
    // released.
    ts.test ("os_thread_detach()", [] (auto& t)
      {
        waiting_worker worker;
        t.expect (is_child (os_this_thread (), worker.get ()))
            << "a child of the current thread";
        t.expect (mt::eq (os_thread_detach (worker.get ()), os_ok))
            << "detached";
        t.expect (!is_child (os_this_thread (), worker.get ()))
            << "no longer a child";
        t.expect (is_child (nullptr, worker.get ())) << "a top thread";

        worker.release ();
        t.expect (mt::eq (os_thread_get_state (worker.get ()),
                          os_thread_state_destroyed))
            << "destroyed without a join";
        // A destroyed thread cannot be detached again.
        t.expect (mt::eq (os_thread_detach (worker.get ()), EINVAL))
            << "already destroyed";
      });

#if defined(OS_INCLUDE_RTOS_STATISTICS_THREAD_CONTEXT_SWITCHES)
    // Clearing the statistics of one thread must reset its count of context
    // switches. The worker is suspended, so its count does not change
    // meanwhile.
    ts.test ("os_thread_stat_clear()", [] (auto& t)
      {
        // The worker is suspended, so its statistics do not change.
        waiting_worker worker;
        t.expect (
            mt::gt (os_thread_stat_get_context_switches (worker.get ()), 0U))
            << "before";
        os_thread_stat_clear (worker.get ());
        t.expect (
            mt::eq (os_thread_stat_get_context_switches (worker.get ()), 0U))
            << "after";
      });

    // Clearing the statistics of the scheduler must reset the global count.
    // The interrupts are disabled, so that no context switch occurs between
    // the reads.
    ts.test ("os_sched_stat_clear()", [] (auto& t)
      {
        // No context switches in the critical section.
        os_irq_state_t state = os_irq_critical_enter ();
        os_statistics_counter_t before = os_sched_stat_get_context_switches ();
        os_sched_stat_clear ();
        os_statistics_counter_t after = os_sched_stat_get_context_switches ();
        os_irq_critical_exit (state);

        t.expect (mt::gt (before, 0U)) << "before";
        t.expect (mt::eq (after, 0U)) << "after";
      });
#endif // defined(OS_INCLUDE_RTOS_STATISTICS_THREAD_CONTEXT_SWITCHES)

    // The idle thread must have the priority selected by the configuration,
    // which the scheduler relies on. It is found by its name in the list of
    // top threads, after it had time to run and set its priority.
    ts.test ("The idle thread priority", [] (auto& t)
      {
#if OS_BOOL_RTOS_THREAD_IDLE_PRIORITY_BELOW_IDLE
        const os_thread_prio_t expected = os_thread_priority_idle - 1;
#else
        const os_thread_prio_t expected = os_thread_priority_idle;
#endif
        // The idle thread sets its priority when it first runs.
        os_sysclock_sleep_for (2);

        os_iterator_t end = os_children_threads_iter_end (nullptr);
        os_iterator_t it = os_children_threads_iter_begin (nullptr);
        while (it != end
               && std::string_view{ os_thread_get_name (
                      os_children_threads_iter_get (it)) }
                      != "idle")
          {
            it = os_children_threads_iter_next (it);
          }

        t.require (it != end) << "the idle thread is found";
        t.expect (
            mt::eq (os_thread_get_priority (os_children_threads_iter_get (it)),
                    expected))
            << "priority";
      });

    // A thread which owns a mutex must inherit the priority of a thread which
    // waits for it, only for that time. A worker of lower priority locks the
    // mutex and records its inherited priority before the current thread
    // waits, while it waits, and after the unlock.
    ts.test ("os_thread_get_priority_inherited()", [] (auto& t)
      {
        constexpr os_thread_prio_t sentinel = 0xFF;
        inherit_before = sentinel;
        os_mutex_construct (&inherit_mutex, "inherit", nullptr);

        os_thread_attr_t attr;
        os_thread_attr_init (&attr);
        attr.th_priority = os_thread_priority_below_normal;
        {
          scoped_thread worker{ "inherit", inherit_func, nullptr, &attr };
          // Let the worker lock the mutex.
          for (int i = 0; i < 100 && inherit_before == sentinel; ++i)
            {
              os_sysclock_sleep_for (1);
            }
          os_mutex_lock (&inherit_mutex);
          os_mutex_unlock (&inherit_mutex);
        }
        os_mutex_destruct (&inherit_mutex);

        t.expect (mt::eq (inherit_before, os_thread_priority_none))
            << "before";
        t.expect (mt::eq (inherit_during,
                          os_thread_get_priority (os_this_thread ())))
            << "while a thread waits";
        t.expect (mt::eq (inherit_after, os_thread_priority_none)) << "after";
      });
  }
} // namespace

static mt::static_suite ts_threads{ "Threads", tr, check_threads };

// ----------------------------------------------------------------------------
