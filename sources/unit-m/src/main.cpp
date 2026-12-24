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

// ----------------------------------------------------------------------------

// The unit tests of the exceptions support: the `throws()` and `nothrow()`
// comparators, the unexpected exceptions, and the failed `require()`.
// The suites are in `exceptions.cpp`; without exceptions, there are none.

#include "test-unit-m.h"

#include "micro-os-plus/micro-test-plus.h"
#include <cmsis-plus/rtos/os.h>

#include <stdio.h>

namespace mt = micro_os_plus::micro_test_plus;

// ----------------------------------------------------------------------------

#if defined(__GNUC__)
#pragma GCC diagnostic ignored "-Waggregate-return"
#if defined(__clang__)
#pragma clang diagnostic ignored "-Wc++98-compat"
#pragma clang diagnostic ignored "-Wexit-time-destructors"
#pragma clang diagnostic ignored "-Wglobal-constructors"
#endif // defined(__clang__)
#endif // defined(__GNUC__)

// ----------------------------------------------------------------------------

mt::runner tr;

int
os_main (int argc, char* argv[])
{
  tr.initialise (argc, argv);
  [[maybe_unused]] auto& ts = tr.add_top_suite ("Top suite");

  // --------------------------------------------------------------------------

  // run_suites() must be always called, otherwise the test suites
  // are not executed.
  int code = tr.run_suites ();

  return code;
}

// ----------------------------------------------------------------------------
