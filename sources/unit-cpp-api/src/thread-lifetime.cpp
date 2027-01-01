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
 * Functional tests of the end of the threads: join(), and the threads that
 * end before those that they created.
 */

// ----------------------------------------------------------------------------

#include "test-unit-cpp-api.h"

#include <cmsis-plus/rtos/os.h>

#include <array>
#include <cerrno>
#include <cstddef>
#include <new>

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
  // The tests which would hang, or last too long, with a wrong
  // implementation are ended by a timer, and then fail.
  constexpr clock::duration_t rescue_ticks = 50;

  bool volatile busy_must_stop;

  void*
  busy_func (void*)
  {
    // The idle thread has a lower priority, so it does not run; the yield is
    // necessary only for the ports without preemption.
    while (!busy_must_stop)
      {
        this_thread::yield ();
      }
    return nullptr;
  }

  void
  busy_rescue_func (void*)
  {
    busy_must_stop = true;
  }

  // Sleep, and return the argument.
  void*
  sleep_func (void* args)
  {
    clock::duration_t ticks = *static_cast<const clock::duration_t*> (args);
    if (ticks > 0)
      {
        sysclock.sleep_for (ticks);
      }
    return args;
  }

  void*
  joiner_func (void* args)
  {
    static_cast<thread*> (args)->join ();
    return nullptr;
  }

  // Wait to be resumed, but not by the thread that ends.
  void*
  suspend_func (void* args)
  {
    this_thread::suspend ();
    *static_cast<bool volatile*> (args) = true;
    return nullptr;
  }

  void
  check_join (mt::suite& ts)
  {
    // join() must not wait for the idle thread, which does not run while any
    // other thread is busy, not even for one with a lower priority than the
    // caller. Join a thread which already terminated, then one which
    // terminates later.
    ts.test ("With a busy thread", [] (auto& t)
      {
        busy_must_stop = false;
        thread::attributes attr;
        attr.th_priority = thread::priority::below_normal;
        thread busy{ "th-sw-busy", busy_func, nullptr, attr };

        timer tm{ "sw-tm", busy_rescue_func, nullptr };
        tm.start (rescue_ticks);

        const std::array<clock::duration_t, 2> delays{ 0, 2 };
        std::array<result_t, 2> results{ ENOTRECOVERABLE, ENOTRECOVERABLE };
        std::array<const void*, 2> values{ nullptr, nullptr };
        std::array<thread::state_t, 2> states{ thread::state::undefined,
                                               thread::state::undefined };
        attr.th_priority = thread::priority::above_normal;
        for (std::size_t i = 0; i < delays.size (); ++i)
          {
            // Runs at once, until it ends, or sleeps.
            thread th{ "th-sw-join", sleep_func,
                       const_cast<clock::duration_t*> (&delays[i]), attr };
            void* value = nullptr;
            results[i] = th.join (&value);
            values[i] = value;
            states[i] = th.state ();
          }

        tm.stop ();
        bool rescued = busy_must_stop;
        busy_must_stop = true;
        busy.join ();

        // The rescue timer expires only if join() is still waiting.
        t.expect (!rescued) << "join() returned in time";
        for (std::size_t i = 0; i < delays.size (); ++i)
          {
            t.expect (mt::eq (results[i], result::ok))
                << "join(), the thread ends after" << delays[i] << "ticks";
            t.expect (values[i] == &delays[i]) << "the value";
            t.expect (mt::eq (states[i], thread::state::destroyed))
                << "the state";
          }
      });

    // If a thread that waits in join() is killed, the other thread must not
    // use it when it ends; another thread may exist at the same address. A
    // second thread is created in the same memory as the killed one.
    ts.test ("The waiting thread is killed", [] (auto& t)
      {
        // The target must still run when the waiting thread is killed.
        clock::duration_t delay = 5 + extra_ticks;
        bool volatile resumed = false;

        thread target{ "th-sw-jk-target", sleep_func, &delay };

        alignas (thread) std::byte storage[sizeof (thread)];
        void* address = storage;

        thread* joiner
            = new (address) thread{ "th-sw-jk-joiner", joiner_func, &target };
        wait_until_blocked (*joiner);
        joiner->kill ();
        joiner->~thread ();

        thread* other = new (address) thread{ "th-sw-jk-other", suspend_func,
                                              const_cast<bool*> (&resumed) };

        // Let the target end before joining it, otherwise the new join()
        // would replace the killed thread.
        for (int i = 0;
             i < 1000 && target.state () != thread::state::destroyed; ++i)
          {
            sysclock.sleep_for (1);
          }
        // Let the other thread run, if it was resumed.
        sysclock.sleep_for (5);
        bool was_resumed = resumed;

        // The thread can still be joined.
        void* value = nullptr;
        result_t res = target.join (&value);

        other->resume ();
        other->join ();
        bool is_ended = resumed;
        other->~thread ();

        // The end of the target must not resume the new thread.
        t.expect (!was_resumed) << "the other thread is not resumed";
        t.expect (is_ended) << "the other thread ended";
        t.expect (mt::eq (res, result::ok)) << "join()";
        t.expect (value == &delay) << "the value";
      });
  }

  // --------------------------------------------------------------------------

  struct parent_args
  {
    semaphore* created;
    semaphore* gate;
    semaphore* go; // Posted to let the parent end.
    thread* child; // Constructed by the parent, in this storage.
  };

  void*
  child_func (void* args)
  {
    static_cast<semaphore*> (args)->wait ();
    return nullptr;
  }

  void*
  parent_func (void* args)
  {
    parent_args* a = static_cast<parent_args*> (args);
    new (a->child) thread{ "th-or-child", child_func, a->gate };
    a->created->post ();
    // Wait to be let go, or to be killed.
    a->go->wait ();
    return nullptr;
  }

  bool
  is_child_of (const thread* child, thread* parent)
  {
    for (auto&& th : scheduler::children_threads (parent))
      {
        if (&th == child)
          {
            return true;
          }
      }
    return false;
  }

  void
  check_parent (mt::test_case& t, bool is_killed)
  {
    alignas (thread) std::byte storage[sizeof (thread)];
    thread* child = static_cast<thread*> (static_cast<void*> (storage));
    semaphore created{ "sem-or-created" };
    semaphore gate{ "sem-or-gate" };
    semaphore go{ "sem-or-go" };
    parent_args a{ &created, &gate, &go, child };

    bool was_linked;
    bool is_linked;
    bool is_top;
    {
      thread parent{ "th-or-parent", parent_func, &a };
      created.wait ();
      was_linked = is_child_of (child, &parent);
      if (is_killed)
        {
          parent.kill ();
        }
      else
        {
          go.post ();
          parent.join ();
        }
      is_linked = is_child_of (child, &parent);
      is_top = is_child_of (child, nullptr);
      // The parent object is destroyed here, before the child ends.
    }

    gate.post ();
    child->join ();
    thread::state_t state = child->state ();
    child->~thread ();

    // Otherwise the removal could not be observed.
    t.expect (was_linked) << "the child was linked to the parent";
    t.expect (!is_linked) << "the child is removed from the parent";
    t.expect (is_top) << "the child is in the top list";
    t.expect (mt::eq (state, thread::state::destroyed))
        << "the child ended after the parent";
  }

  // A thread may end before the threads that it created, which then continue
  // without a parent (#16 of the POSIX compatibility review).
  void
  check_parents (mt::suite& ts)
  {
    // A thread may end before the threads that it created, which then continue
    // without a parent (#16 of the POSIX compatibility review). A thread
    // creates a child and returns; its object is destroyed while the child
    // still waits, and the lists of children are inspected.
    ts.test ("The parent ends before its child", check_parent, false);
    // As above, with the parent killed.
    ts.test ("The parent is killed before its child", check_parent, true);
  }
} // namespace

static mt::static_suite ts_join{ "Threads - join", tr, check_join };

static mt::static_suite ts_parents{ "Threads - parents", tr, check_parents };

// ----------------------------------------------------------------------------
