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
 * Functional tests of the mutexes with a priority ceiling.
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

  enum class lock_call : uint8_t
  {
    lock,
    timed_lock,
    try_lock
  };

  struct lock_args
  {
    mutex* mx;
    lock_call call;
    result_t res;
    bool volatile done;
  };

#pragma GCC diagnostic pop

  void*
  lock_func (void* args)
  {
    lock_args& a = *static_cast<lock_args*> (args);
    a.res = (a.call == lock_call::lock)         ? a.mx->lock ()
            : (a.call == lock_call::timed_lock) ? a.mx->timed_lock (200)
                                                : a.mx->try_lock ();
    if (a.res == result::ok)
      {
        a.mx->unlock ();
      }
    a.done = true;
    return nullptr;
  }

  mutex::attributes
  ceiling_attributes (thread::priority_t ceiling)
  {
    mutex::attributes attr;
    attr.mx_protocol = mutex::protocol::protect;
    attr.mx_priority_ceiling = ceiling;
    return attr;
  }

  // --------------------------------------------------------------------------

  // The priority of the first of two waiting threads is raised above the
  // ceiling; both must lock the mutex. A thread refused after the wait would
  // leave the next one blocked, with the mutex free.
  void
  check_raised (mt::test_case& t, lock_call call)
  {
    mutex mx{ "cl-mx", ceiling_attributes (thread::priority::high) };
    mx.lock ();

    lock_args a1{ &mx, call, ENOTRECOVERABLE, false };
    lock_args a2{ &mx, call, ENOTRECOVERABLE, false };
    thread::attributes attr;
    attr.th_priority = thread::priority::above_normal;
    thread th1{ "th-cl1", lock_func, &a1, attr };
    thread th2{ "th-cl2", lock_func, &a2, attr };
    // Let them wait.
    wait_until_blocked (th1);
    wait_until_blocked (th2);
    bool is_early = a1.done || a2.done;

    th1.priority (thread::priority::realtime);
    mx.unlock ();

    bool is_blocked = !wait_until_done (a2.done);
    if (is_blocked)
      {
        // Wake the second thread, to end the test.
        mx.lock ();
        mx.unlock ();
      }
    th1.join ();
    th2.join ();

    // Otherwise the priority was not raised during a wait.
    t.expect (!is_early) << "both threads wait";
    t.expect (!is_blocked) << "the second thread is not left blocked";
    t.expect (mt::eq (a1.res, result::ok)) << "the first thread";
    t.expect (mt::eq (a2.res, result::ok)) << "the second thread";
  }

  // A thread above the ceiling is refused at once, with the mutex owned by
  // another thread, or free.
  void
  check_refused (mt::test_case& t, lock_call call, bool is_owned)
  {
    mutex mx{ "cl-mx", ceiling_attributes (thread::priority::high) };
    if (is_owned)
      {
        mx.lock ();
      }

    lock_args a{ &mx, call, ENOTRECOVERABLE, false };
    thread::attributes attr;
    attr.th_priority = thread::priority::realtime;
    // Above this thread, so it runs at once.
    thread th{ "th-cl", lock_func, &a, attr };
    bool at_once = a.done;
    if (is_owned)
      {
        mx.unlock ();
      }
    th.join ();
    thread* owner = mx.owner ();

    // The call returned before the owner unlocked.
    t.expect (at_once) << "refused without a wait";
    t.expect (mt::eq (a.res, EINVAL)) << "the result";
    t.expect (owner == nullptr) << "the mutex is free";
  }

  // --------------------------------------------------------------------------

  void
  check_mutex_ceilings (mt::suite& ts)
  {
    // prio_ceiling() changes the ceiling without applying the priority protect
    // protocol to the caller. It is called by a thread above the ceiling, and
    // again with a pending interrupt. See #15 of the POSIX compatibility
    // review.
    ts.test ("prio_ceiling()", [] (auto& t)
      {
        thread& crt = this_thread::thread ();
        thread::priority_t prio = crt.priority ();
        // This thread has a priority higher than the ceiling.
        mutex mx{ "pi-m1", ceiling_attributes (thread::priority::low) };

        thread::priority_t old_ceiling = thread::priority::none;
        result_t res = mx.prio_ceiling (thread::priority::high, &old_ceiling);
        thread::priority_t new_ceiling = mx.prio_ceiling ();
        thread::priority_t prio_after = crt.priority ();

        t.expect (mt::eq (res, result::ok)) << "above the ceiling";
        t.expect (mt::eq (old_ceiling, thread::priority::low))
            << "the old value";
        t.expect (mt::eq (new_ceiling, thread::priority::high))
            << "the new value";
        t.expect (mt::eq (prio_after, prio)) << "the priority of the thread";

        // A pending interrupt does not end the function.
        crt.interrupt ();
        res = mx.prio_ceiling (thread::priority::realtime, &old_ceiling);
        bool is_interrupted = crt.interrupted ();
        crt.interrupt (false);

        t.expect (mt::eq (res, result::ok)) << "interrupted";
        t.expect (mt::eq (old_ceiling, thread::priority::high))
            << "interrupted, the old value";
        // The flag was not consumed.
        t.expect (is_interrupted) << "the interrupt flag is still set";
      });

    // POSIX requires EINVAL for a ceiling out of range; the mutex must not
    // change. The two limits are accepted.
    ts.test ("prio_ceiling(), out of range", [] (auto& t)
      {
        mutex mx{ "cl-mx", ceiling_attributes (thread::priority::high) };
        thread::priority_t old_ceiling = thread::priority::none;

        result_t res_below = mx.prio_ceiling (
            static_cast<thread::priority_t> (thread::priority::lowest - 1),
            &old_ceiling);
        result_t res_above = mx.prio_ceiling (
            static_cast<thread::priority_t> (thread::priority::highest + 1),
            &old_ceiling);
        thread::priority_t ceiling = mx.prio_ceiling ();
        thread* owner = mx.owner ();
        // The limits are valid.
        result_t res_lowest = mx.prio_ceiling (thread::priority::lowest);
        result_t res_highest = mx.prio_ceiling (thread::priority::highest);

        t.expect (mt::eq (res_below, EINVAL)) << "below the lowest";
        t.expect (mt::eq (res_above, EINVAL)) << "above the highest";
        t.expect (mt::eq (old_ceiling, thread::priority::none))
            << "the old value is not stored";
        t.expect (mt::eq (ceiling, thread::priority::high))
            << "the ceiling is not changed";
        t.expect (owner == nullptr) << "the mutex is free";
        t.expect (mt::eq (res_lowest, result::ok)) << "the lowest";
        t.expect (mt::eq (res_highest, result::ok)) << "the highest";
      });

    // Without the priority protect protocol the ceiling has no meaning; POSIX
    // requires EINVAL.
    ts.test_each ("prio_ceiling(), not protect, protocol",
                  { mutex::protocol_t{ mutex::protocol::none },
                    mutex::protocol_t{ mutex::protocol::inherit } },
                  [] (auto& t, mutex::protocol_t protocol)
      {
        mutex::attributes attr;
        attr.mx_protocol = protocol;
        mutex mx{ "cl-mx", attr };
        thread::priority_t ceiling = mx.prio_ceiling ();

        result_t res = mx.prio_ceiling (thread::priority::high);
        thread::priority_t new_ceiling = mx.prio_ceiling ();

        t.expect (mt::eq (res, EINVAL)) << "the result";
        t.expect (mt::eq (new_ceiling, ceiling)) << "the ceiling";
      });

    // POSIX checks the ceiling when the lock function is called, so a thread
    // whose priority is raised while it waits still gets the mutex, and the
    // other waiters after it.
    ts.test ("lock(), raised above the ceiling", check_raised,
             lock_call::lock);
    // As above, for timed_lock().
    ts.test ("timed_lock(), raised above the ceiling", check_raised,
             lock_call::timed_lock);

    // A thread above the ceiling must be refused at once, here by lock(),
    // while the mutex is owned.
    ts.test ("lock(), above the ceiling, owned", check_refused,
             lock_call::lock, true);
    // As above, with a free mutex.
    ts.test ("lock(), above the ceiling, free", check_refused, lock_call::lock,
             false);
    // As above, for timed_lock().
    ts.test ("timed_lock(), above the ceiling, owned", check_refused,
             lock_call::timed_lock, true);
    // As above, for a free mutex.
    ts.test ("timed_lock(), above the ceiling, free", check_refused,
             lock_call::timed_lock, false);
    // As above, for try_lock().
    ts.test ("try_lock(), above the ceiling, owned", check_refused,
             lock_call::try_lock, true);
    // As above, for a free mutex.
    ts.test ("try_lock(), above the ceiling, free", check_refused,
             lock_call::try_lock, false);

    // The owner of a recursive mutex, raised above the ceiling, must still be
    // able to lock it again.
    ts.test ("Recursive, the owner is above the ceiling", [] (auto& t)
      {
        mutex::attributes attr = ceiling_attributes (thread::priority::high);
        attr.mx_type = mutex::type::recursive;
        mutex mx{ "cl-mx", attr };
        thread& crt = this_thread::thread ();
        thread::priority_t prio = crt.priority ();

        mx.lock ();
        crt.priority (thread::priority::realtime);
        result_t res_lock = mx.lock ();
        result_t res_try_lock = mx.try_lock ();
        if (res_try_lock == result::ok)
          {
            mx.unlock ();
          }
        if (res_lock == result::ok)
          {
            mx.unlock ();
          }
        mx.unlock ();
        crt.priority (prio);
        thread* owner = mx.owner ();
        thread::priority_t prio_after = crt.priority ();

        t.expect (mt::eq (res_lock, result::ok)) << "lock()";
        t.expect (mt::eq (res_try_lock, result::ok)) << "try_lock()";
        t.expect (owner == nullptr) << "the mutex is free";
        t.expect (mt::eq (prio_after, prio)) << "the priority is restored";
      });
  }
} // namespace

static mt::static_suite ts_mutex_ceilings{ "Mutexes - priority ceiling", tr,
                                           check_mutex_ceilings };

// ----------------------------------------------------------------------------
