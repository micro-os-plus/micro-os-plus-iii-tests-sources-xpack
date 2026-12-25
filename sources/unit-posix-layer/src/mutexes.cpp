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
 * Functional tests of the mutexes: the types, the static initialiser, and
 * the errors.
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
  // A static mutex can be destroyed only once, so it is used by one test.
  pthread_mutex_t static_mutex = PTHREAD_MUTEX_INITIALIZER;

  void*
  unlock_of_another (void* arg)
  {
    const int res = pthread_mutex_unlock (static_cast<pthread_mutex_t*> (arg));
    return reinterpret_cast<void*> (static_cast<std::intptr_t> (res));
  }

  // --------------------------------------------------------------------------

  void
  check_recursive_limit (mt::test_case& t)
  {
    pthread_mutex_t m;
    pthread_mutexattr_t attr;
    pthread_mutexattr_init (&attr);
    pthread_mutexattr_settype (&attr, PTHREAD_MUTEX_RECURSIVE);
    pthread_mutex_init (&m, &attr);
    int locked = 0;
    while (locked < rtos::mutex::max_count && pthread_mutex_lock (&m) == 0)
      {
        ++locked;
      }
    // The mutex is locked repeatedly until the count of the core is reached.
    t.expect (mt::eq (locked, rtos::mutex::max_count)) << "recursive locks";
    // At the limit, all the forms of the lock must report EAGAIN, instead of
    // overflowing the counter or waiting.
    t.expect (mt::eq (pthread_mutex_trylock (&m), EAGAIN))
        << "recursive trylock at the limit";
    timespec abstime;
    clock_gettime (CLOCK_REALTIME, &abstime);
    add_ms (abstime, 20);
    t.expect (mt::eq (pthread_mutex_timedlock (&m, &abstime), EAGAIN))
        << "recursive timedlock at the limit";
    abstime.tv_nsec = -1;
    // The limit takes precedence, since the function does not have to wait, so
    // the deadline is not examined.
    t.expect (mt::eq (pthread_mutex_timedlock (&m, &abstime), EAGAIN))
        << "recursive timedlock at the limit, invalid timeout";
    t.expect (mt::eq (pthread_mutex_lock (&m), EAGAIN))
        << "recursive lock at the limit";
    while (locked > 0 && pthread_mutex_unlock (&m) == 0)
      {
        --locked;
      }
    // Each successful lock was matched by an unlock.
    t.expect (mt::eq (locked, 0)) << "recursive unlocks";
    pthread_mutex_destroy (&m);

    pthread_mutexattr_destroy (&attr);
  }

  // --------------------------------------------------------------------------

  void
  check_mutexes (mt::suite& ts)
  {
    // The basic life cycle of a mutex: lock, try to lock, unlock, and destroy,
    // with the errors for a locked, destroyed, or null object.
    ts.test ("Default attributes", [] (auto& t)
      {
        pthread_mutex_t m;

        t.expect (mt::eq (pthread_mutex_init (&m, nullptr), 0)) << "init";
        t.expect (mt::eq (pthread_mutex_lock (&m), 0)) << "lock";
        t.expect (mt::eq (pthread_mutex_trylock (&m), EBUSY))
            << "trylock, locked";
        t.expect (mt::eq (pthread_mutex_destroy (&m), EBUSY))
            << "destroy, locked";
        t.expect (mt::eq (pthread_mutex_unlock (&m), 0)) << "unlock";
        t.expect (mt::eq (pthread_mutex_trylock (&m), 0)) << "trylock";
        t.expect (mt::eq (pthread_mutex_unlock (&m), 0)) << "unlock";
        t.expect (mt::eq (pthread_mutex_destroy (&m), 0)) << "destroy";
        t.expect (mt::eq (pthread_mutex_lock (&m), EINVAL))
            << "lock, destroyed";
        t.expect (mt::eq (pthread_mutex_lock (nullptr), EINVAL))
            << "lock, null";
      });

    // A statically initialised mutex is created at its first use, so it must
    // work without pthread_mutex_init().
    ts.test ("Static initialiser", [] (auto& t)
      {
        t.expect (mt::eq (pthread_mutex_lock (&static_mutex), 0))
            << "static lock";
        t.expect (mt::eq (pthread_mutex_trylock (&static_mutex), EBUSY))
            << "static trylock";
        t.expect (mt::eq (pthread_mutex_unlock (&static_mutex), 0))
            << "static unlock";
        t.expect (mt::eq (pthread_mutex_destroy (&static_mutex), 0))
            << "static destroy";
      });

    // The error checking type must report a relock by the owner, which would
    // otherwise deadlock, and an unlock of a free mutex.
    ts.test ("Error checking", [] (auto& t)
      {
        pthread_mutexattr_t attr;
        pthread_mutex_t m;

        pthread_mutexattr_init (&attr);
        pthread_mutexattr_settype (&attr, PTHREAD_MUTEX_ERRORCHECK);
        pthread_mutex_init (&m, &attr);
        t.expect (mt::eq (pthread_mutex_lock (&m), 0)) << "errorcheck lock";
        t.expect (mt::eq (pthread_mutex_lock (&m), EDEADLK))
            << "errorcheck relock";
        t.expect (mt::eq (pthread_mutex_unlock (&m), 0))
            << "errorcheck unlock";
        t.expect (mt::eq (pthread_mutex_unlock (&m), EPERM))
            << "errorcheck unlock again";
        pthread_mutex_destroy (&m);
        pthread_mutexattr_destroy (&attr);
      });

    // A recursive mutex is released only after as many unlocks as locks.
    ts.test ("Recursive", [] (auto& t)
      {
        pthread_mutexattr_t attr;
        pthread_mutex_t m;

        pthread_mutexattr_init (&attr);
        pthread_mutexattr_settype (&attr, PTHREAD_MUTEX_RECURSIVE);
        pthread_mutex_init (&m, &attr);
        t.expect (mt::eq (pthread_mutex_lock (&m), 0)) << "recursive lock 1";
        t.expect (mt::eq (pthread_mutex_lock (&m), 0)) << "recursive lock 2";
        t.expect (mt::eq (pthread_mutex_trylock (&m), 0))
            << "recursive trylock 3";
        t.expect (mt::eq (pthread_mutex_unlock (&m), 0))
            << "recursive unlock 3";
        t.expect (mt::eq (pthread_mutex_unlock (&m), 0))
            << "recursive unlock 2";
        // Still locked once.
        t.expect (mt::eq (pthread_mutex_destroy (&m), EBUSY))
            << "recursive destroy, locked";
        t.expect (mt::eq (pthread_mutex_unlock (&m), 0))
            << "recursive unlock 1";
        t.expect (mt::eq (pthread_mutex_destroy (&m), 0))
            << "recursive destroy";
        pthread_mutexattr_destroy (&attr);
      });

    // The recursive type and the inheritance protocol are set independently in
    // the attributes; a mutex with both must still be locked and unlocked.
    ts.test ("Recursive, with priority inheritance", [] (auto& t)
      {
        pthread_mutexattr_t attr;
        pthread_mutex_t m;

        pthread_mutexattr_init (&attr);
        pthread_mutexattr_settype (&attr, PTHREAD_MUTEX_RECURSIVE);
        pthread_mutexattr_setprotocol (&attr, PTHREAD_PRIO_INHERIT);
        pthread_mutex_init (&m, &attr);
        t.expect (mt::eq (pthread_mutex_lock (&m), 0)) << "inherit lock";
        t.expect (mt::eq (pthread_mutex_unlock (&m), 0)) << "inherit unlock";
        pthread_mutex_destroy (&m);
        pthread_mutexattr_destroy (&attr);
      });

    // The errors of unlock() for a thread which does not own the mutex, also
    // through pthread_cond_wait(). Regression: together with the next two
    // tests, these cover the errors of unlock() and of trylock(), and a
    // recursive mutex at the limit of its count.
    ts.test ("Errors, not owned", [] (auto& t)
      {
        pthread_mutex_t m;
        pthread_mutex_init (&m, nullptr);
        t.expect (mt::eq (pthread_mutex_unlock (&m), EPERM))
            << "unlock, not locked";
        pthread_mutex_lock (&m);
        pthread_t th{};
        void* value = nullptr;
        pthread_create (&th, nullptr, unlock_of_another, &m);
        pthread_join (th, &value);
        t.expect (mt::eq (
            static_cast<int> (reinterpret_cast<std::intptr_t> (value)), EPERM))
            << "unlock, locked by another";
        pthread_mutex_unlock (&m);
        pthread_cond_t cond;
        pthread_cond_init (&cond, nullptr);
        // The wait must unlock the mutex, which is not owned.
        t.expect (mt::eq (pthread_cond_wait (&cond, &m), EPERM))
            << "wait with a mutex not locked";
        pthread_cond_destroy (&cond);
        pthread_mutex_destroy (&m);
      });

    // trylock() by the owner of an error checking mutex must report that it is
    // busy, not a deadlock.
    ts.test ("Errors, owned by the caller", [] (auto& t)
      {
        pthread_mutex_t m;
        pthread_mutexattr_t attr;
        pthread_mutexattr_init (&attr);
        pthread_mutexattr_settype (&attr, PTHREAD_MUTEX_ERRORCHECK);
        pthread_mutex_init (&m, &attr);
        pthread_mutex_lock (&m);
        t.expect (mt::eq (pthread_mutex_trylock (&m), EBUSY))
            << "errorcheck trylock, locked by the caller";
        pthread_mutex_unlock (&m);
        pthread_mutex_destroy (&m);
        pthread_mutexattr_destroy (&attr);
      });

    // A recursive mutex has a limited count, which must be enforced.
    ts.test ("Errors, recursive at the limit", check_recursive_limit);
  }

  mt::static_suite ts_mutexes{ "Mutexes", tr, check_mutexes };
} // namespace

// ----------------------------------------------------------------------------
