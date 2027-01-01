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
 * Functional tests of the condition variables.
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

  struct timed_wait_args
  {
    mutex* mx;
    condition_variable* cv;
    clock::duration_t timeout;
    result_t res;
  };

#pragma GCC diagnostic pop

  void*
  timed_wait_func (void* args)
  {
    timed_wait_args* p = static_cast<timed_wait_args*> (args);

    p->mx->lock ();
    p->res = p->cv->timed_wait (*p->mx, p->timeout);
    p->mx->unlock ();

    return nullptr;
  }

  // --------------------------------------------------------------------------

  void
  check_condition_variables (mt::suite& ts)
  {
    // The wait fails in unlock(), after the thread was linked to the
    // condition variable and marked suspended. It must return the error with
    // the thread running; a thread left `suspended` would be lost at the
    // next context switch, so the state is read before anything that may
    // switch, including the checks, which write to stdout.
    ts.test ("Wait with a mutex not owned", [] (auto& t)
      {
        mutex::attributes attr;
        attr.mx_type = mutex::type::errorcheck;
        mutex mx{ "mx-ec", attr };
        condition_variable cv{ "cv-ec" };

        result_t res_wait = cv.wait (mx);
        thread::state_t state_wait = this_thread::thread ().state ();
        result_t res_timed = cv.timed_wait (mx, 10);
        thread::state_t state_timed = this_thread::thread ().state ();

        // A mutex which is not locked cannot be released by the wait.
        t.expect (mt::eq (res_wait, EPERM)) << "wait()";
        t.expect (mt::eq (state_wait, thread::state::running))
            << "running after wait()";
        t.expect (mt::eq (res_timed, EPERM)) << "timed_wait()";
        t.expect (mt::eq (state_timed, thread::state::running))
            << "running after timed_wait()";

        // Still scheduled.
        this_thread::yield ();
        // sleep_for() returns result::ok when it completes, which shows that
        // the thread is still resumed by the scheduler.
        t.expect (mt::eq (sysclock.sleep_for (1), result::ok))
            << "still scheduled";
      });

    // A wait which is not signalled must time out, and return with the mutex
    // owned.
    ts.test ("timed_wait() not signalled", [] (auto& t)
      {
        mutex mx{ "mx-tw" };
        condition_variable cv{ "cv-tw" };

        mx.lock ();
        result_t res = cv.timed_wait (mx, 2);
        thread* owner = mx.owner ();
        mx.unlock ();

        t.expect (mt::eq (res, ETIMEDOUT)) << "timeout";
        t.expect (owner == &this_thread::thread ()) << "mutex re-acquired";
      });

    // A signal consumed before the deadline must be reported as success, even
    // if the mutex can be taken again only after the deadline. The timeout
    // must not expire before the signal, even if this thread is delayed.
    ts.test ("timed_wait() signalled before the deadline", [] (auto& t)
      {
        mutex mx{ "mx-tw" };
        condition_variable cv{ "cv-tw" };
        timed_wait_args args{ &mx, &cv, 5 + extra_ticks, ENOTRECOVERABLE };

        // Above the current thread, so it starts at once, locks the mutex
        // and blocks in timed_wait(), which releases the mutex.
        thread::attributes attr;
        attr.th_priority = thread::priority::above_normal;
        thread th{ "th-tw", timed_wait_func, &args, attr };

        mx.lock ();
        // The waiter wakes and blocks re-acquiring the mutex.
        cv.signal ();
        // Hold the mutex past the waiter deadline.
        sysclock.sleep_for (2 * args.timeout);
        mx.unlock ();
        th.join ();

        t.expect (mt::eq (args.res, result::ok)) << "the signal is consumed";
      });
  }

  // --------------------------------------------------------------------------

#pragma GCC diagnostic push
#if defined(__clang__) // Clang only.
#pragma clang diagnostic ignored "-Wpadded"
#elif defined(__GNUC__) // GCC only, since Clang is handled above.
#pragma GCC diagnostic ignored "-Wpadded"
#endif // defined(__clang__)

  struct relock_args
  {
    mutex* mx;
    condition_variable* cv;
    // Zero for wait().
    clock::duration_t timeout;
    result_t res;
    bool is_owner;
    bool is_interrupted;
    bool volatile done;
  };

#pragma GCC diagnostic pop

  // What happens while the thread waits.
  enum class relock_event : uint8_t
  {
    interrupt_free,
    interrupt_owned,
    signal_interrupt,
    timeout_interrupt,
    above_ceiling
  };

  void*
  relock_func (void* args)
  {
    relock_args& a = *static_cast<relock_args*> (args);
    thread& crt = this_thread::thread ();
    a.mx->lock ();
    a.res = (a.timeout == 0) ? a.cv->wait (*a.mx)
                             : a.cv->timed_wait (*a.mx, a.timeout);
    a.is_owner = a.mx->owner () == &crt;
    // Set by interrupt(), and not cleared by the wait.
    a.is_interrupted = crt.interrupted ();
    if (a.is_owner)
      {
        a.mx->unlock ();
      }
    a.done = true;
    return nullptr;
  }

  void
  check_relock (mt::test_case& t, relock_event event,
                clock::duration_t timeout, int expected)
  {
    mutex::attributes mx_attr;
    if (event == relock_event::above_ceiling)
      {
        mx_attr.mx_protocol = mutex::protocol::protect;
        mx_attr.mx_priority_ceiling = thread::priority::high;
      }
    mutex mx{ "rl-mx", mx_attr };
    condition_variable cv{ "rl-cv" };
    relock_args a{ &mx, &cv, timeout, ENOTRECOVERABLE, false, false, false };

    // Above this thread, so it starts at once, and waits.
    thread::attributes attr;
    attr.th_priority = thread::priority::above_normal;
    thread th{ "th-rl", relock_func, &a, attr };

    bool is_early = false;
    if (event == relock_event::interrupt_free)
      {
        th.interrupt ();
      }
    else if (event == relock_event::above_ceiling)
      {
        th.priority (thread::priority::realtime);
        cv.signal ();
      }
    else
      {
        mx.lock ();
        if (event == relock_event::signal_interrupt)
          {
            cv.signal ();
          }
        else if (event == relock_event::timeout_interrupt)
          {
            sysclock.sleep_for (2 * timeout);
          }
        // Twice, since the thread must continue to wait each time.
        th.interrupt ();
        sysclock.sleep_for (2);
        th.interrupt ();
        sysclock.sleep_for (2);
        is_early = a.done;
        mx.unlock ();
      }
    th.join ();

    t.expect (!is_early) << "the thread waits for the mutex";
    t.expect (mt::eq (a.res, expected)) << "the result";
    t.expect (a.is_owner) << "the mutex is owned";
    t.expect (mt::eq (a.is_interrupted, event != relock_event::above_ceiling))
        << "the interrupt flag";
  }

  // A wait returns with the mutex owned, regardless what happens while the
  // thread waits for the mutex.
  void
  check_relocks (mt::suite& ts)
  {
    constexpr clock::duration_t forever = 0;
    constexpr clock::duration_t timeout = 200;

    // POSIX allows no return from a condition wait without the mutex, so an
    // interrupted waiter must first get the mutex. Here the mutex is free. The
    // following cases combine both forms of the wait with various events.
    ts.test ("wait(), interrupt() when the mutex is free", check_relock,
             relock_event::interrupt_free, forever, 0);
    // The mutex is held by the test thread when the waiter is interrupted,
    // twice.
    ts.test ("wait(), interrupt() when the mutex is owned", check_relock,
             relock_event::interrupt_owned, forever, 0);
    // The same, after a signal.
    ts.test ("wait(), interrupt() after signal()", check_relock,
             relock_event::signal_interrupt, forever, 0);
    // As above, for the timed wait.
    ts.test ("timed_wait(), interrupt() when the mutex is owned", check_relock,
             relock_event::interrupt_owned, timeout, 0);
    // As above, for the timed wait, after a signal.
    ts.test ("timed_wait(), interrupt() after signal()", check_relock,
             relock_event::signal_interrupt, timeout, 0);
    // The interrupt arrives after the deadline already passed, so the result
    // remains ETIMEDOUT.
    ts.test ("timed_wait(), interrupt() after the timeout", check_relock,
             relock_event::timeout_interrupt,
             clock::duration_t{ 5 + extra_ticks }, ETIMEDOUT);
    // The priority of the waiter is raised above the ceiling of a protect
    // mutex while it waits; it must still get the mutex back.
    ts.test ("wait(), priority above the ceiling", check_relock,
             relock_event::above_ceiling, forever, 0);
    // As above, for the timed wait.
    ts.test ("timed_wait(), priority above the ceiling", check_relock,
             relock_event::above_ceiling, timeout, 0);
  }
} // namespace

static mt::static_suite ts_condition_variables{ "Condition variables", tr,
                                                check_condition_variables };

static mt::static_suite ts_relocks{ "Condition variables - relock", tr,
                                    check_relocks };

// ----------------------------------------------------------------------------
