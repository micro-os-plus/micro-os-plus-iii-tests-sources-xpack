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
 * Functional tests of the event flags: the waiters woken by raise().
 */

// ----------------------------------------------------------------------------

#include "test-unit-cpp-api.h"

#include <cmsis-plus/rtos/os.h>

#include <array>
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
  // The tests which would hang, or last too long, with a wrong
  // implementation are ended by a timer, and then fail.
  constexpr clock::duration_t rescue_ticks = 50;
  constexpr flags::mask_t flag = 0x1;

#pragma GCC diagnostic push
#if defined(__clang__) // Clang only.
#pragma clang diagnostic ignored "-Wpadded"
#elif defined(__GNUC__) // GCC only, since Clang is handled above.
#pragma GCC diagnostic ignored "-Wpadded"
#endif // defined(__clang__)

  struct two_waiters_args
  {
    event_flags* evf;
    std::array<thread* volatile, 2> waiter;
    std::array<result_t volatile, 2> res;
    uint32_t volatile entered;
    uint32_t volatile done;
    bool volatile rescued;
  };

#pragma GCC diagnostic pop

  // The two waiters compete for the same flag; only one can have it.
  void*
  compete_func (void* args)
  {
    two_waiters_args& a = *static_cast<two_waiters_args*> (args);
    uint32_t i = a.entered;
    a.entered = i + 1;
    a.waiter[i] = &this_thread::thread ();
    a.res[i]
        = a.evf->wait (flag, nullptr, flags::mode::all | flags::mode::clear);
    a.done = a.done + 1;
    return nullptr;
  }

  void
  rescue_func (void* args)
  {
    two_waiters_args& a = *static_cast<two_waiters_args*> (args);
    a.rescued = true;
    a.waiter[0]->interrupt ();
    a.waiter[1]->interrupt ();
  }

  // --------------------------------------------------------------------------

#pragma GCC diagnostic push
#if defined(__clang__) // Clang only.
#pragma clang diagnostic ignored "-Wpadded"
#elif defined(__GNUC__) // GCC only, since Clang is handled above.
#pragma GCC diagnostic ignored "-Wpadded"
#endif // defined(__clang__)

  struct kill_args
  {
    event_flags* evf;
    thread* victim;
    result_t res;
  };

#pragma GCC diagnostic pop

  void*
  raise_func (void* args)
  {
    static_cast<kill_args*> (args)->evf->raise (flag);
    return nullptr;
  }

  void*
  wait_and_kill_func (void* args)
  {
    kill_args& a = *static_cast<kill_args*> (args);
    a.res = a.evf->timed_wait (flag, rescue_ticks, nullptr, flags::mode::all);
    if (a.victim != nullptr)
      {
        a.victim->kill ();
      }
    return nullptr;
  }

  // --------------------------------------------------------------------------

  void
  check_event_flags (mt::suite& ts)
  {
    // raise() must wake up each waiter once. The second waiter does not find
    // the flag, cleared by the first one, and waits again in the same list; if
    // it is woken up again by the same raise(), and it has a higher priority
    // than the caller, raise() never returns.
    ts.test ("raise() with two waiters", [] (auto& t)
      {
        event_flags evf{ "sw-evf" };
        two_waiters_args a{};
        a.evf = &evf;

        thread::attributes attr;
        attr.th_priority = thread::priority::above_normal;
        // Both run at once, and block.
        thread th1{ "th-sw1", compete_func, &a, attr };
        thread th2{ "th-sw2", compete_func, &a, attr };

        timer tm{ "sw-tm", rescue_func, &a };
        tm.start (rescue_ticks);
        evf.raise (flag);
        uint32_t first = a.done;
        evf.raise (flag);
        uint32_t second = a.done;
        tm.stop ();

        if (second < 2)
          {
            // Let the waiters end.
            th1.interrupt ();
            th2.interrupt ();
          }
        th1.join ();
        th2.join ();

        // The rescue timer expires only if raise() is still looping.
        t.expect (!a.rescued) << "raise() returned";
        // One raise() satisfies only one waiter, since it clears the flag.
        t.expect (mt::eq (first, 1U))
            << "waiters done after the first raise()";
        t.expect (mt::eq (second, 2U))
            << "waiters done after the second raise()";
        t.expect (mt::eq (a.res[0], result::ok)) << "wait() of one waiter";
        t.expect (mt::eq (a.res[1], result::ok)) << "wait() of the other one";
      });

    // The first thread woken up kills the one which wakes them up; the others
    // must also wake up, and not use the stack of the killed thread.
    ts.test ("raise() by a killed thread", [] (auto& t)
      {
        event_flags evf{ "sw-evf" };
        thread::attributes attr;

        // It does not start yet, the current thread has a higher priority.
        attr.th_priority = thread::priority::below_normal;
        kill_args a0{ &evf, nullptr, ENOTRECOVERABLE };
        thread th0{ "th-sw0", raise_func, &a0, attr };

        attr.th_priority = thread::priority::above_normal;
        kill_args a1{ &evf, &th0, ENOTRECOVERABLE };
        kill_args a2{ &evf, nullptr, ENOTRECOVERABLE };
        thread th1{ "th-sw1", wait_and_kill_func, &a1, attr };
        thread th2{ "th-sw2", wait_and_kill_func, &a2, attr };

        th1.join ();
        th2.join ();
        th0.join ();

        t.expect (mt::eq (a1.res, result::ok)) << "wait() of the killer";
        // This one is woken up after the raising thread no longer exists.
        t.expect (mt::eq (a2.res, result::ok)) << "wait() of the other waiter";
      });
  }
} // namespace

static mt::static_suite ts_event_flags{ "Event flags", tr, check_event_flags };

// ----------------------------------------------------------------------------
