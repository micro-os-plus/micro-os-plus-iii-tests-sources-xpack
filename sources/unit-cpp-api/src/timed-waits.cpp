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
 * Functional tests of the timed waits which are satisfied before the
 * deadline, but whose threads run only after it.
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

  // Not a scoped enumeration, to allow a default case.
  enum : uint8_t
  {
    mutex_lock,
    semaphore_wait,
    queue_receive,
    queue_send,
    pool_alloc,
    event_flags_wait,
    thread_flags_wait
  };

  using pool_type = memory_pool_inclusive<std::uintptr_t, 1>;
  using queue_type = message_queue_inclusive<std::uintptr_t, 1>;

  struct wait_objects
  {
    mutex mx{ "lt-mx" };
    semaphore_counting sem{ "lt-sem", 2, 0 };
    queue_type receive_queue{ "lt-mqr" };
    queue_type send_queue{ "lt-mqs" };
    pool_type pool{ "lt-mp" };
    event_flags ev{ "lt-ev" };
  };

  struct wait_args
  {
    wait_objects* objects;
    uint8_t kind;
    clock::duration_t timeout;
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
        a.res = o.mx.timed_lock (a.timeout);
        if (a.res == result::ok)
          {
            o.mx.unlock ();
          }
        break;

      case semaphore_wait:
        a.res = o.sem.timed_wait (a.timeout);
        break;

      case queue_receive:
        a.res = o.receive_queue.timed_receive (&msg, a.timeout);
        break;

      case queue_send:
        a.res = o.send_queue.timed_send (&msg, a.timeout);
        break;

      case pool_alloc:
        {
          std::uintptr_t* block = o.pool.timed_alloc (a.timeout);
          a.res = (block != nullptr) ? result_t{ result::ok }
                                     : result_t{ ETIMEDOUT };
          if (block != nullptr)
            {
              o.pool.free (block);
            }
        }
        break;

      case event_flags_wait:
        a.res = o.ev.timed_wait (1, a.timeout);
        break;

      case thread_flags_wait:
      default:
        a.res = this_thread::flags_timed_wait (1, a.timeout);
        break;
      }
    return nullptr;
  }

  // Make the object available, which satisfies the wait of the thread.
  void
  satisfy (wait_objects& o, uint8_t kind, std::uintptr_t*& block, thread& th)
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

      case event_flags_wait:
        o.ev.raise (1);
        break;

      case thread_flags_wait:
      default:
        th.flags_raise (1);
        break;
      }
  }

  // The timeout; the object must become available before it expires.
  constexpr clock::duration_t ticks = 5 + extra_ticks;

  void
  check_wait (mt::test_case& t, uint8_t kind, clock::duration_t timeout,
              bool is_available, const char* what)
  {
    wait_objects o;
    std::uintptr_t msg = 1;

    // Make the object not available.
    o.mx.lock ();
    o.send_queue.try_send (&msg);
    std::uintptr_t* block = o.pool.try_alloc ();

    wait_args a{ &o, kind, timeout, ENOTRECOVERABLE };
    thread::priority_t prio = this_thread::thread ().priority ();

    // Above this thread, so it starts at once, and waits.
    thread::attributes attr;
    attr.th_priority = thread::priority::high;
    thread th{ "th-late", wait_func, &a, attr };

    {
      // ----- Enter critical section -----------------------------------------
      scheduler::critical_section scs;

      if (is_available)
        {
          satisfy (o, kind, block, th);
        }
      busy_wait (2 * ticks);
      // ----- Exit critical section ------------------------------------------
    }
    th.join ();

    thread::priority_t prio_after = this_thread::thread ().priority ();
    if (block != nullptr)
      {
        o.pool.free (block);
      }
    if (o.mx.owner () == &this_thread::thread ())
      {
        o.mx.unlock ();
      }

    // With the object available, the function succeeds even after the
    // deadline; otherwise it times out.
    t.expect (mt::eq (a.res, is_available ? result_t{ result::ok }
                                          : result_t{ ETIMEDOUT }))
        << what;
    // A mutex wait must not leave an inherited priority behind.
    t.expect (mt::eq (prio_after, prio)) << what << ", the priority";
  }

  // The object becomes available while the thread waits, but the thread runs
  // only after the deadline, so it must get the object. When the object is
  // not available, the function must fail with a timeout, also when the
  // timeout is zero.
  void
  check_waits (mt::test_case& t, uint8_t kind)
  {
    check_wait (t, kind, ticks, true, "available");
    check_wait (t, kind, ticks, false, "not available");
    check_wait (t, kind, 0, false, "not available, zero timeout");
  }

  void
  check_timed_waits (mt::suite& ts)
  {
    // A thread which was given the object must keep it, even if it runs after
    // its deadline; with no object, it must time out. Each kind of wait is
    // delayed by a critical section, here for a mutex.
    ts.test ("Mutex timed_lock()", check_waits, uint8_t{ mutex_lock });
    // As above, for a semaphore.
    ts.test ("Semaphore timed_wait()", check_waits, uint8_t{ semaphore_wait });
    // As above, for receiving from a queue.
    ts.test ("Message queue timed_receive()", check_waits,
             uint8_t{ queue_receive });
    // As above, for sending to a full queue.
    ts.test ("Message queue timed_send()", check_waits, uint8_t{ queue_send });
    // As above, for a memory pool.
    ts.test ("Memory pool timed_alloc()", check_waits, uint8_t{ pool_alloc });
    // As above, for event flags.
    ts.test ("Event flags timed_wait()", check_waits,
             uint8_t{ event_flags_wait });
    // As above, for the thread flags.
    ts.test ("Thread flags_timed_wait()", check_waits,
             uint8_t{ thread_flags_wait });

    // A zero timeout must still wait for the next tick, otherwise a loop would
    // not let the threads with lower priorities run.
    ts.test ("A zero timeout waits for the next tick", [] (auto& t)
      {
        semaphore_counting sem{ "lt-zero", 1, 0 };
        constexpr unsigned int calls = 10;
        clock::timestamp_t begin = sysclock.now ();
        for (unsigned int i = 0; i < calls; ++i)
          {
            sem.timed_wait (0);
          }
        clock::timestamp_t elapsed = sysclock.now () - begin;

        // Ten calls must span at least nine ticks.
        t.expect (mt::ge (elapsed, calls - 1)) << "elapsed ticks";
      });
  }
} // namespace

static mt::static_suite ts_timed_waits{ "Timed waits", tr, check_timed_waits };

// ----------------------------------------------------------------------------
