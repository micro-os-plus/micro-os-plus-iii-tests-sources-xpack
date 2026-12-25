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
 * Functional tests of the information about the system, and of the
 * functions of the files which need no file.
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
  check_system (mt::suite& ts)
  {
    // Applications query the configuration at run time with sysconf(). Values
    // which are fixed, options which are missing, limits which do not exist,
    // and unknown names are all checked.
    ts.test ("sysconf()", [] (auto& t)
      {
        t.expect (mt::eq (sysconf (_SC_THREADS), 200809L))
            << "sysconf, threads";
        errno = 0;
        // A missing option is reported with -1, and errno unchanged, unlike an
        // unknown name.
        errno_is (t, sysconf (_SC_MEMLOCK) == -1, 0,
                  "sysconf, missing option");
        t.expect (mt::eq (sysconf (_SC_THREAD_KEYS_MAX),
                          OS_INTEGER_POSIX_LAYER_KEYS_MAX))
            << "sysconf, keys";
        t.expect (
            mt::eq (sysconf (_SC_CLK_TCK),
                    static_cast<long> (rtos::clock_systick::frequency_hz)))
            << "sysconf, clock ticks";
        errno = 0;
        // The same for a limit which is not fixed.
        errno_is (t, sysconf (_SC_TIMER_MAX) == -1, 0,
                  "sysconf, no fixed limit");
        fails_with (t, sysconf (-5) == -1, EINVAL, "sysconf, unknown");
      });

    // confstr() has no values to report here; it must still tell a name
    // without a value from an unknown one.
    ts.test ("confstr()", [] (auto& t)
      {
        char buf[8];
        errno = 0;
        errno_is (t, confstr (_CS_PATH, buf, sizeof (buf)) == 0, 0,
                  "confstr, no value");
        errno_is (t, confstr (-5, buf, sizeof (buf)) == 0, EINVAL,
                  "confstr, unknown");
      });

    // uname() must identify the system, so that a portable program can adapt
    // to it.
    ts.test ("uname()", [] (auto& t)
      {
        utsname names{};
        t.expect (mt::eq (uname (&names), 0)) << "uname";
        t.expect (mt::eq (strcmp (names.sysname, "micro-os-plus"), 0))
            << "uname, system";
        t.expect (mt::ne (names.release[0], '\0')) << "uname, release";
        t.expect (mt::ne (names.machine[0], '\0')) << "uname, machine";
        fails_with (t, uname (nullptr) == -1, EFAULT, "uname, null");
      });

    // fdatasync() is mapped by the layer to the POSIX I/O functions; a bad
    // descriptor must be reported.
    ts.test ("fdatasync(), bad descriptor", [] (auto& t)
      {
#if !defined(OS_IS_CROSS_BUILD)
        fails_with (t, __posix_fdatasync (-1) == -1, EBADF,
                    "fdatasync, bad descriptor");
#elif defined(OS_USE_SEMIHOSTING_SYSCALLS)
        // With semihosting, the system function is not implemented.
        fails_with (t, fdatasync (-1) == -1, ENOSYS, "fdatasync, semihosting");
#else
        fails_with (t, fdatasync (-1) == -1, EBADF,
                    "fdatasync, bad descriptor");
#endif
      });
  }

  mt::static_suite ts_system{ "System", tr, check_system };
} // namespace

// ----------------------------------------------------------------------------
