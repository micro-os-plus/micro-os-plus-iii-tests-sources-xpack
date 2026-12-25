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
 * Functional tests of the locks of the streams, which on a host are not
 * implemented.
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
#if defined(OS_IS_CROSS_BUILD)

  // Set by the threads which use a stream locked by another thread.
  volatile int stream_try_result;
  volatile int stream_used;

  void*
  try_stream_thread (void*)
  {
    stream_try_result = ftrylockfile (stdout);
    if (stream_try_result == 0)
      {
        funlockfile (stdout);
      }
    return nullptr;
  }

  void*
  use_stream_thread (void*)
  {
    fflush (stdout); // Takes the lock of the stream.
    stream_used = 1;
    return nullptr;
  }

  // The locks of the streams, those which the C library takes; the checks
  // are made with the stream unlocked, since they may use it.
  void
  check_stream_locks (mt::test_case& t)
  {
    pthread_t th{};
    flockfile (stdout);
    flockfile (stdout); // Recursive.
    int res_owner = ftrylockfile (stdout);
    funlockfile (stdout);
    funlockfile (stdout);

    // Still locked once.
    stream_try_result = -1;
    pthread_create (&th, nullptr, try_stream_thread, nullptr);
    pthread_join (th, nullptr);
    int res_locked = stream_try_result;

    // A function of the library waits for the lock.
    stream_used = 0;
    pthread_create (&th, nullptr, use_stream_thread, nullptr);
    rtos::sysclock.sleep_for (5);
    int used_locked = stream_used;
    funlockfile (stdout);
    pthread_join (th, nullptr);

    // The lock is recursive, so the owner can take it again.
    t.expect (mt::eq (res_owner, 0)) << "ftrylockfile, owner";
    // The stream was locked three times, and unlocked only twice, so another
    // thread must not get it.
    t.expect (mt::ne (res_locked, 0)) << "locked stream";
    // The stored values show that fflush() in the other thread waited, and
    // continued after the unlock.
    t.expect (mt::eq (used_locked, 0)) << "library waits";
    t.expect (mt::eq (stream_used, 1)) << "library resumes";

    stream_try_result = -1;
    pthread_create (&th, nullptr, try_stream_thread, nullptr);
    pthread_join (th, nullptr);
    // The lock is free again.
    t.expect (mt::eq (stream_try_result, 0)) << "unlocked stream";
  }

#else

  void
  check_not_implemented (mt::test_case& t)
  {
    errno = 0;
    // The function returns the error.
    t.expect (mt::eq (ftrylockfile (stdout), ENOSYS)) << "ftrylockfile";
    errno = 0;
    flockfile (stdout);
    // The other two return nothing, and report the error in errno.
    errno_is (t, true, ENOSYS, "flockfile");
    errno = 0;
    funlockfile (stdout);
    errno_is (t, true, ENOSYS, "funlockfile");
  }

#endif // defined(OS_IS_CROSS_BUILD)

  // --------------------------------------------------------------------------

  void
  check_streams (mt::suite& ts)
  {
#if defined(OS_IS_CROSS_BUILD)
    // The stream locks are those of the C library, so they must also stop its
    // own functions. The test thread locks stdout, and other threads try to
    // lock it, and to flush it.
    ts.test ("Locks", check_stream_locks);
#else
    // Where the C library has no stream locks, the functions must report
    // ENOSYS.
    ts.test ("Locks, not implemented", check_not_implemented);
#endif // defined(OS_IS_CROSS_BUILD)
  }

  mt::static_suite ts_streams{ "Streams", tr, check_streams };
} // namespace

// ----------------------------------------------------------------------------
