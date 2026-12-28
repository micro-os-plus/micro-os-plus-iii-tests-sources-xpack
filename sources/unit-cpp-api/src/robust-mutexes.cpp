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
 * Functional tests of the robust mutexes: a robust mutex tells its next owner
 * that the previous one terminated.
 */

// ----------------------------------------------------------------------------

#include "test-unit-cpp-api.h"

#include <cmsis-plus/rtos/os.h>

#include <cerrno>
#include <cstdint>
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
  // The waits expire, to report a failure instead of blocking the test.
  constexpr clock::duration_t rescue_ticks = 100;

#pragma GCC diagnostic push
#if defined(__clang__) // Clang only.
#pragma clang diagnostic ignored "-Wpadded"
#elif defined(__GNUC__) // GCC only, since Clang is handled above.
#pragma GCC diagnostic ignored "-Wpadded"
#endif // defined(__clang__)

  struct owner_args
  {
    mutex* mx;
    int locks;
    bool must_exit;
    result_t lock_res;
    result_t unlock_res;
  };

#pragma GCC diagnostic pop

  // Lock the mutex, possibly several times, then either end while owning it,
  // or wait to be killed.
  void*
  owner_func (void* args)
  {
    owner_args& a = *static_cast<owner_args*> (args);
    for (int i = 0; i < a.locks; ++i)
      {
        a.lock_res = a.mx->timed_lock (rescue_ticks);
      }
    while (!a.must_exit)
      {
        sysclock.sleep_for (1000);
      }
    return nullptr;
  }

  // Wait for the mutex, and unlock it without calling consistent().
  void*
  waiter_func (void* args)
  {
    owner_args& a = *static_cast<owner_args*> (args);
    a.lock_res = a.mx->timed_lock (rescue_ticks);
    if (a.lock_res == result::ok || a.lock_res == EOWNERDEAD)
      {
        a.unlock_res = a.mx->unlock ();
      }
    return nullptr;
  }

  // --------------------------------------------------------------------------

  // The mutex can be used again after a reset.
  void
  check_reset (mt::test_case& t, mutex& mx)
  {
    mx.reset ();
    result_t res_lock = mx.try_lock ();
    result_t res_unlock = mx.unlock ();

    // reset() must recover even a mutex which is not recoverable.
    t.expect (mt::eq (res_lock, result::ok)) << "try_lock() after reset()";
    t.expect (mt::eq (res_unlock, result::ok)) << "unlock() after reset()";
  }

  // The owner is killed, nobody waits; the state is then made consistent.
  void
  check_consistent (mt::test_case& t, mutex& mx, int locks)
  {
    owner_args a{ &mx, locks, false, result::ok, result::ok };

    // Above the current thread, so it runs at once, until it sleeps.
    thread::attributes attr;
    attr.th_priority = thread::priority::above_normal;
    // The second owner terminates too, without calling consistent().
    result_t res_first;
    {
      thread th{ "th-rb-1", owner_func, &a, attr };
      th.kill ();
      res_first = a.lock_res;
    }
    result_t res_second;
    {
      thread th{ "th-rb-1", owner_func, &a, attr };
      th.kill ();
      res_second = a.lock_res;
    }

    result_t res_lock = mx.timed_lock (rescue_ticks);
    result_t res_consistent = mx.consistent ();
    result_t res_unlock = mx.unlock ();
    result_t res_lock_again = mx.try_lock ();
    result_t res_unlock_again = mx.unlock ();

    t.expect (mt::eq (res_first, result::ok)) << "lock() by the first owner";
    // A robust mutex reports that its owner died to the next one which locks
    // it. The second lock of a recursive mutex does not report it again.
    t.expect (mt::eq (res_second, (locks > 1) ? result_t{ result::ok }
                                              : result_t{ EOWNERDEAD }))
        << "lock() by the second owner";
    t.expect (mt::eq (res_lock, EOWNERDEAD)) << "timed_lock() after kill()";
    t.expect (mt::eq (res_consistent, result::ok)) << "consistent()";
    t.expect (mt::eq (res_unlock, result::ok)) << "unlock()";
    t.expect (mt::eq (res_lock_again, result::ok))
        << "try_lock() when consistent";
    t.expect (mt::eq (res_unlock_again, result::ok))
        << "unlock() when consistent";
  }

  // --------------------------------------------------------------------------

  void
  check_owner_killed (mt::test_case& t, mutex::protocol_t protocol)
  {
    mutex::attributes attr;
    attr.mx_robustness = mutex::robustness::robust;
    attr.mx_protocol = protocol;
    mutex mx{ "rb-mx", attr };
    check_consistent (t, mx, 1);
  }

  void
  check_owner_killed_recursive (mt::test_case& t, mutex::protocol_t protocol)
  {
    mutex::attributes_recursive attr;
    attr.mx_robustness = mutex::robustness::robust;
    attr.mx_protocol = protocol;
    mutex mx{ "rb-mx-r", attr };
    check_consistent (t, mx, 2);
  }

  // The owner ends by itself; the next owner must not wait for the idle
  // thread to destroy it.
  void
  check_owner_ends (mt::test_case& t, mutex::protocol_t protocol)
  {
    mutex::attributes mx_attr;
    mx_attr.mx_robustness = mutex::robustness::robust;
    mx_attr.mx_protocol = protocol;
    mutex mx{ "rb-mx", mx_attr };
    owner_args a{ &mx, 1, true, result::ok, result::ok };

    thread::attributes attr;
    attr.th_priority = thread::priority::above_normal;
    thread th{ "th-rb-2", owner_func, &a, attr };

    result_t res = mx.try_lock ();
    if (res == result::ok || res == EOWNERDEAD)
      {
        if (res == EOWNERDEAD)
          {
            mx.consistent ();
          }
        mx.unlock ();
      }
    th.join ();

    // The mutex must be available as soon as the thread ended.
    t.expect (mt::eq (res, EOWNERDEAD)) << "try_lock() after exit()";
  }

  // The owner is killed while two threads wait. The first one gets the
  // mutex, and abandons it; the second one must not wait forever.
  void
  check_two_waiters (mt::test_case& t, mutex::protocol_t protocol)
  {
    mutex::attributes mx_attr;
    mx_attr.mx_robustness = mutex::robustness::robust;
    mx_attr.mx_protocol = protocol;
    mutex mx{ "rb-mx", mx_attr };
    owner_args a{ &mx, 1, false, result::ok, result::ok };
    owner_args a1{ &mx, 0, false, result::ok, result::ok };
    owner_args a2{ &mx, 0, false, result::ok, result::ok };

    thread::attributes attr;
    attr.th_priority = thread::priority::high;
    thread owner{ "th-rb-3", owner_func, &a, attr };
    attr.th_priority = thread::priority::above_normal;
    thread th1{ "th-rb-4", waiter_func, &a1, attr };
    thread th2{ "th-rb-5", waiter_func, &a2, attr };
    // Be sure that both wait.
    wait_until_blocked (th1);
    wait_until_blocked (th2);

    owner.kill ();
    th1.join ();
    th2.join ();
    result_t res_lock = mx.lock ();
    result_t res_try_lock = mx.try_lock ();

    // The first waiter does not make the state consistent, so the mutex
    // becomes unusable for all the others.
    t.expect (mt::eq (a1.lock_res, EOWNERDEAD))
        << "timed_lock() of the first waiter";
    // POSIX: unlock() succeeds; only the next owners are told.
    t.expect (mt::eq (a1.unlock_res, result::ok))
        << "unlock() of the first waiter";
    t.expect (mt::eq (a2.lock_res, ENOTRECOVERABLE))
        << "timed_lock() of the second waiter";
    t.expect (mt::eq (res_lock, ENOTRECOVERABLE)) << "lock() when unusable";
    t.expect (mt::eq (res_try_lock, ENOTRECOVERABLE))
        << "try_lock() when unusable";
    check_reset (t, mx);
  }

  // --------------------------------------------------------------------------

  // The functions which wait on a condition variable.
  enum class wait_call : uint8_t
  {
    wait,
    timed_wait,
    wait_until
  };

#pragma GCC diagnostic push
#if defined(__clang__) // Clang only.
#pragma clang diagnostic ignored "-Wpadded"
#elif defined(__GNUC__) // GCC only, since Clang is handled above.
#pragma GCC diagnostic ignored "-Wpadded"
#endif // defined(__clang__)

  struct abandon_args
  {
    mutex* mx;
    condition_variable* cv;
    wait_call call;
    result_t lock_res;
    result_t wait_res;
    bool volatile done;
  };

#pragma GCC diagnostic pop

  // Lock the mutex whose owner died, and wait without making it consistent.
  void*
  abandon_func (void* args)
  {
    abandon_args& a = *static_cast<abandon_args*> (args);
    a.lock_res = a.mx->lock ();
    if (a.call == wait_call::wait)
      {
        a.wait_res = a.cv->wait (*a.mx);
      }
    else if (a.call == wait_call::timed_wait)
      {
        a.wait_res = a.cv->timed_wait (*a.mx, 10 * rescue_ticks);
      }
    else
      {
        // The deadline already passed.
        a.wait_res = a.cv->wait_until (*a.mx, sysclock.now ());
      }
    a.done = true;
    return nullptr;
  }

  void
  check_abandoned_by_wait (mt::test_case& t, wait_call call)
  {
    mutex::attributes mx_attr;
    mx_attr.mx_robustness = mutex::robustness::robust;
    mutex mx{ "rb-mx-cv", mx_attr };
    condition_variable cv{ "rb-cv" };
    owner_args owner{ &mx, 1, false, result::ok, result::ok };
    abandon_args a{ &mx, &cv, call, result::ok, result::ok, false };

    thread::attributes attr;
    attr.th_priority = thread::priority::above_normal;
    {
      thread th{ "th-rb-7", owner_func, &owner, attr };
      th.kill ();
    }
    thread th{ "th-rb-8", abandon_func, &a, attr };
    // Nobody signals the condition; give it time to return.
    for (clock::duration_t i = 0; i < rescue_ticks && !a.done; ++i)
      {
        sysclock.sleep_for (1);
      }
    bool done = a.done;
    // Release it, if it waits.
    cv.signal ();
    th.join ();

    t.expect (mt::eq (a.lock_res, EOWNERDEAD)) << "lock()";
    t.expect (done) << "returned without a signal";
    t.expect (mt::eq (a.wait_res, ENOTRECOVERABLE)) << "the wait";
    check_reset (t, mx);
  }

  // --------------------------------------------------------------------------

  void
  check_robust_mutexes (mt::suite& ts)
  {
    const auto protocols = { mutex::protocol_t{ mutex::protocol::none },
                             mutex::protocol_t{ mutex::protocol::inherit },
                             mutex::protocol_t{ mutex::protocol::protect } };

    // The death of the owner of a robust mutex must be reported to the next
    // owner, which can then repair the state. The owner is killed, twice, with
    // each of the protocols, which use different code.
    ts.test_each ("The owner is killed, protocol", protocols,
                  check_owner_killed);
    // As above, for a recursive mutex, locked twice by the owner.
    ts.test_each ("The owner of a recursive mutex is killed, protocol",
                  protocols, check_owner_killed_recursive);
    // As above, with the owner returning from its function instead of being
    // killed.
    ts.test_each ("The owner ends, protocol", protocols, check_owner_ends);
    // As above, with two threads already waiting when the owner is killed.
    ts.test_each ("The owner is killed, two waiters, protocol", protocols,
                  check_two_waiters);

    // A wait on a condition variable unlocks the mutex. If its state was not
    // made consistent, the mutex can never be locked again, so nobody could
    // signal the condition; the wait must return at once, although the unlock
    // itself is successful.
    ts.test ("Abandoned by wait()", check_abandoned_by_wait, wait_call::wait);
    // As above, for timed_wait(), which must not last until its deadline.
    ts.test ("Abandoned by timed_wait()", check_abandoned_by_wait,
             wait_call::timed_wait);
    // As above, for wait_until() with a deadline which already passed.
    ts.test ("Abandoned by wait_until()", check_abandoned_by_wait,
             wait_call::wait_until);

    // consistent() is valid only after EOWNERDEAD. POSIX requires EINVAL for
    // the other cases, which must not trigger an assertion in the debug
    // builds.
    ts.test ("consistent(), not applicable", [] (auto& t)
      {
        mutex stalled{ "rb-mx-n" };
        mutex::attributes attr;
        attr.mx_robustness = mutex::robustness::robust;
        mutex robust{ "rb-mx-r", attr };

        result_t res_stalled = stalled.consistent ();
        result_t res_free = robust.consistent ();
        result_t res_lock = robust.lock ();
        result_t res_owned = robust.consistent ();
        result_t res_unlock = robust.unlock ();

        t.expect (mt::eq (res_stalled, EINVAL)) << "a stalled mutex";
        t.expect (mt::eq (res_free, EINVAL)) << "a consistent mutex, free";
        t.expect (mt::eq (res_lock, result::ok)) << "lock()";
        t.expect (mt::eq (res_owned, EINVAL)) << "a consistent mutex, owned";
        t.expect (mt::eq (res_unlock, result::ok)) << "unlock()";
      });

    // The mutex of a killed thread remains locked, without an owner.
    ts.test ("Stalled recursive mutex", [] (auto& t)
      {
        mutex_recursive mx{ "rb-mx-s" };
        owner_args a{ &mx, 2, false, result::ok, result::ok };

        thread::attributes attr;
        attr.th_priority = thread::priority::above_normal;
        thread th{ "th-rb-6", owner_func, &a, attr };
        th.kill ();

        result_t res_timed = mx.timed_lock (rescue_ticks);
        result_t res_try = mx.try_lock ();
        result_t res_unlock = mx.unlock ();
        thread* owner = mx.owner ();

        t.expect (mt::eq (res_timed, ETIMEDOUT)) << "timed_lock()";
        t.expect (mt::eq (res_try, EBUSY)) << "try_lock()";
        t.expect (mt::eq (res_unlock, EPERM)) << "unlock()";
        t.expect (owner == nullptr) << "no owner";
        check_reset (t, mx);
      });
  }
} // namespace

static mt::static_suite ts_robust_mutexes{ "Mutexes - robust", tr,
                                           check_robust_mutexes };

// ----------------------------------------------------------------------------
