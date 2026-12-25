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
 * Unit tests of the C API of the µOS++ RTOS, written with µTest++.
 *
 * There is no top suite: each of the other source files defines a static
 * suite, which registers itself with the runner below.
 */

// ----------------------------------------------------------------------------

#include "test-unit-c-api.h"

#include <cmsis-plus/rtos/os-c-api.h>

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

mt::runner tr;

int
os_main (int argc, char* argv[])
{
  tr.initialise (argc, argv);

  return tr.run_suites ();
}

// ----------------------------------------------------------------------------
