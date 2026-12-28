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
 * Functional tests of the trace functions, present only in the debug builds.
 */

// ----------------------------------------------------------------------------

#include "test-unit-cpp-api.h"

#include <cmsis-plus/diag/trace.h>

#include <array>
#include <cstddef>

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
#if (__clang_major__ >= 20)
#pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
#endif // (__clang_major__ >= 20)
#endif // defined(__clang__)

// ----------------------------------------------------------------------------

using namespace os;

// ----------------------------------------------------------------------------

// Without TRACE, the trace functions are empty.
#if defined(TRACE)

// The size of the buffer of `trace::vprintf()`, as in `trace.cpp`.
#if !defined(OS_INTEGER_TRACE_PRINTF_TMP_ARRAY_SIZE)
#define OS_INTEGER_TRACE_PRINTF_TMP_ARRAY_SIZE (200)
#endif

// ----------------------------------------------------------------------------

namespace
{
  constexpr std::size_t buffer_size = OS_INTEGER_TRACE_PRINTF_TMP_ARRAY_SIZE;

  // Print a message with the given length, ended with a newline, and return
  // the number of characters written.
  int
  print_message (std::size_t length)
  {
    static std::array<char, 2 * buffer_size + 1> message;
    message.fill ('t');
    message[length - 1] = '\n';
    message[length] = '\0';

    return trace::printf ("%s", message.data ());
  }

  // --------------------------------------------------------------------------

  void
  check_trace (mt::suite& ts)
  {
    // A message longer than the buffer must be truncated, and not read beyond
    // the end of the buffer. The function returns the number of characters
    // written, which cannot exceed the size of the buffer, less the
    // terminator. The longest message which fits, the first one which does
    // not, and a much longer one are printed.
    ts.test ("printf(), long messages", [] (auto& t)
      {
        constexpr int longest = static_cast<int> (buffer_size) - 1;

        int res_fits = print_message (buffer_size - 1);
        int res_exceeds = print_message (buffer_size);
        int res_long = print_message (2 * buffer_size);

        t.expect (mt::eq (res_fits, longest)) << "the longest which fits";
        t.expect (mt::eq (res_exceeds, longest)) << "one character more";
        t.expect (mt::eq (res_long, longest)) << "twice the buffer";
      });
  }
} // namespace

static mt::static_suite ts_trace{ "Trace", tr, check_trace };

#endif // defined(TRACE)

// ----------------------------------------------------------------------------
