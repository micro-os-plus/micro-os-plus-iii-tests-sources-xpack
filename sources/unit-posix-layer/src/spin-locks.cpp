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
 * Functional tests of the spin locks.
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
  void
  check_spin_locks (mt::suite& ts)
  {
    // The complete life cycle of a spin lock, with a single thread: the
    // trylock and destroy functions must report a held lock, and a destroyed
    // lock must be refused.
    ts.test ("Lock and unlock", [] (auto& t)
      {
        pthread_spinlock_t lock;

        // Only one process exists, so a shared lock is not supported.
        t.expect (mt::eq (pthread_spin_init (&lock, PTHREAD_PROCESS_SHARED),
                          ENOTSUP))
            << "spin_init shared";
        t.expect (
            mt::eq (pthread_spin_init (&lock, PTHREAD_PROCESS_PRIVATE), 0))
            << "spin_init";
        t.expect (mt::eq (pthread_spin_trylock (&lock), 0)) << "spin_trylock";
        t.expect (mt::eq (pthread_spin_trylock (&lock), EBUSY))
            << "spin_trylock held";
        t.expect (mt::eq (pthread_spin_destroy (&lock), EBUSY))
            << "spin_destroy held";
        t.expect (mt::eq (pthread_spin_unlock (&lock), 0)) << "spin_unlock";
        t.expect (mt::eq (pthread_spin_lock (&lock), 0)) << "spin_lock";
        t.expect (mt::eq (pthread_spin_unlock (&lock), 0))
            << "spin_unlock again";
        t.expect (mt::eq (pthread_spin_destroy (&lock), 0)) << "spin_destroy";
        t.expect (mt::eq (pthread_spin_lock (&lock), EINVAL))
            << "spin_lock destroyed";
      });
  }

  mt::static_suite ts_spin_locks{ "Spin locks", tr, check_spin_locks };
} // namespace

// ----------------------------------------------------------------------------
