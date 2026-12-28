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
 * Functional tests of the semaphores.
 */

// ----------------------------------------------------------------------------

#include "test-unit-cpp-api.h"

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
  // Post a full semaphore, empty it, and post it again.
  void
  check_post_overflow (mt::test_case& t, semaphore& sem,
                       semaphore::count_t max_value)
  {
    result_t res_full = sem.post ();
    semaphore::count_t value_full = sem.value ();

    int taken = 0;
    while (sem.try_wait () == result::ok)
      {
        ++taken;
      }
    result_t res_empty = sem.post ();
    semaphore::count_t value_empty = sem.value ();

    t.expect (mt::eq (res_full, EOVERFLOW)) << "post() at the maximum";
    t.expect (mt::eq (value_full, max_value)) << "the value is not changed";
    t.expect (mt::eq (taken, static_cast<int> (max_value)))
        << "the number of tokens";
    t.expect (mt::eq (res_empty, result::ok)) << "post() when empty";
    t.expect (mt::eq (value_empty, 1)) << "the value after post()";
  }

  // --------------------------------------------------------------------------

  void
  check_semaphores (mt::suite& ts)
  {
    // POSIX requires EOVERFLOW from sem_post() when the value would exceed
    // the maximum. The refused token must not be counted, and the semaphore
    // must remain usable.
    ts.test ("post(), binary, at the maximum", [] (auto& t)
      {
        semaphore_binary sem{ "sp-b", 1 };
        check_post_overflow (t, sem, 1);
      });
    // As above, for a counting semaphore.
    ts.test ("post(), counting, at the maximum", [] (auto& t)
      {
        semaphore_counting sem{ "sp-c", 3, 3 };
        check_post_overflow (t, sem, 3);
      });
  }
} // namespace

static mt::static_suite ts_semaphores{ "Semaphores", tr, check_semaphores };

// ----------------------------------------------------------------------------
