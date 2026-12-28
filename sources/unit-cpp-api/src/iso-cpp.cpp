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
 * Functional tests of the ISO C++ classes in `os::estd`, implemented with the
 * objects of the RTOS.
 */

// ----------------------------------------------------------------------------

#include "test-unit-cpp-api.h"

#include <cmsis-plus/estd/mutex>
#include <cmsis-plus/rtos/os.h>

#include <cerrno>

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

  template <typename Mutex_T>
  struct lock_args
  {
    Mutex_T* mx;
    bool volatile locked;
  };

#pragma GCC diagnostic pop

  template <typename Mutex_T>
  void*
  try_lock_func (void* args)
  {
    lock_args<Mutex_T>& a = *static_cast<lock_args<Mutex_T>*> (args);
    a.locked = a.mx->try_lock ();
    if (a.locked)
      {
        a.mx->unlock ();
      }
    return nullptr;
  }

  template <typename Mutex_T>
  void*
  lock_func (void* args)
  {
    lock_args<Mutex_T>& a = *static_cast<lock_args<Mutex_T>*> (args);
    a.mx->lock ();
    a.locked = true;
    a.mx->unlock ();
    return nullptr;
  }

  // Call try_lock() in another thread, while this one owns the mutex, and
  // after it unlocked it.
  template <typename Mutex_T>
  void
  check_try_lock (mt::test_case& t)
  {
    Mutex_T mx;
    lock_args<Mutex_T> busy{ &mx, true };
    lock_args<Mutex_T> available{ &mx, false };

    mx.lock ();
    {
      thread th{ "th-iso-try", try_lock_func<Mutex_T>, &busy };
      th.join ();
    }
    mx.unlock ();
    {
      thread th{ "th-iso-try", try_lock_func<Mutex_T>, &available };
      th.join ();
    }

    // Any other error than a locked mutex throws, or, for the recursive
    // mutex, whose function is `noexcept`, terminates the program.
    t.expect (!busy.locked) << "locked by another thread";
    t.expect (available.locked) << "not locked";
  }

  // --------------------------------------------------------------------------

  void
  check_mutexes (mt::suite& ts)
  {
    // ISO C++ requires `false` from try_lock() when another thread owns the
    // mutex. The result of the RTOS mutex, an error number, must be
    // recognised.
    ts.test ("try_lock(), mutex", check_try_lock<os::estd::mutex>);
    // As above, for a recursive mutex.
    ts.test ("try_lock(), recursive_mutex",
             check_try_lock<os::estd::recursive_mutex>);

    // ISO C++ has no interruption of a wait, so lock() must wait for the
    // mutex, and not throw, when the thread is interrupted.
    ts.test ("lock(), interrupted", [] (auto& t)
      {
        os::estd::mutex mx;
        lock_args<os::estd::mutex> a{ &mx, false };

        mx.lock ();
        // Above the current thread, so it starts at once, and blocks.
        thread::attributes attr;
        attr.th_priority = thread::priority::above_normal;
        thread th{ "th-iso-lock", lock_func<os::estd::mutex>, &a, attr };
        wait_until_blocked (th);
        th.interrupt ();
        sysclock.sleep_for (2);
        bool locked = a.locked;
        mx.unlock ();
        th.join ();

        t.expect (!locked) << "still waiting";
        t.expect (a.locked) << "locked after unlock()";
      });
  }
} // namespace

static mt::static_suite ts_iso_cpp_mutexes{ "ISO C++ - mutexes", tr,
                                            check_mutexes };

// ----------------------------------------------------------------------------
