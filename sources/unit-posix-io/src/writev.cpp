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
 * Functional tests of the vectored writes on the simulated devices.
 */

// ----------------------------------------------------------------------------

#include "test-unit-posix-io.h"
#include "simulated-devices.h"

#include <cerrno>
#include <cstring>
#include <limits>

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
#pragma GCC diagnostic push
#if defined(__clang__) // Clang only.
#pragma clang diagnostic ignored "-Wpadded"
#elif defined(__GNUC__) // GCC only, since Clang is handled above.
#pragma GCC diagnostic ignored "-Wpadded"
#endif // defined(__clang__)
  struct writev_case
  {
    const char* name;
    std::size_t call_limit;
    std::size_t capacity;
    bool is_error;
    ssize_t expected;
    const char* data;
  };
#pragma GCC diagnostic pop

  // Each buffer is written completely before the next one, so the data
  // written is always a prefix of the data in the buffers, and the result is
  // its length; an error is returned only if nothing was written.
  void
  check_char_device (mt::test_case& t, const writev_case& c)
  {
    char b1[] = "abcd";
    char b2[] = "ef";
    char b3[] = "ghi";
    char empty[] = "";

    posix::char_device_implementable<sim_char_impl> dev{
      "sim-char", c.call_limit, c.capacity, c.is_error
    };
    const iovec iov[] = {
      { b1, 4 },
      { empty, 0 },
      { b2, 2 },
      { b3, 3 },
    };

    errno = 0;
    ssize_t res = dev.writev (iov, 4);
    int err = errno;
    off_t offset = dev.impl ().offset ();

    t.expect (mt::eq (res, c.expected)) << "result";
    t.expect (std::strcmp (dev.impl ().data, c.data) == 0)
        << "written '" << dev.impl ().data << "'";
    if (c.expected < 0)
      {
        t.expect (mt::eq (err, EIO)) << "errno";
      }
    // The offset advances by the number of bytes written, and not at all after
    // an error.
    t.expect (mt::eq (offset,
                      static_cast<off_t> ((c.expected > 0) ? c.expected : 0)))
        << "offset";
  }

  // The block devices write at the current offset, which must advance
  // after each buffer, and after each call.
  void
  check_block_device (mt::test_case& t)
  {
    posix::block_device_implementable<sim_block_impl> dev{ "sim-block" };
    char d1[] = "ABCDEFGH";
    char d2[] = "IJKL";
    char d3[] = "MN";
    const iovec iov[] = {
      { d1, 8 },
      { d2, 4 },
    };
    ssize_t res1 = dev.writev (iov, 2);
    ssize_t res2 = dev.writev (iov, 2);
    // The length of the second buffer is not a multiple of the block size.
    const iovec iov_wrong[] = {
      { d2, 4 },
      { d3, 2 },
    };
    ssize_t res3 = dev.writev (iov_wrong, 2);
    off_t offset = dev.impl ().offset ();

    t.expect (mt::eq (res1, 12)) << "first call";
    t.expect (mt::eq (res2, 12)) << "second call";
    t.expect (mt::eq (res3, 4)) << "second buffer not aligned";
    t.expect (mt::eq (offset, 28)) << "offset";
    t.expect (std::strcmp (dev.impl ().data, "ABCDEFGHIJKLABCDEFGHIJKLIJKL")
              == 0)
        << "written '" << dev.impl ().data << "'";
  }

  // If the sum of the lengths overflows, nothing is written; the buffers
  // are not accessed.
  void
  check_length_overflow (mt::test_case& t, std::size_t length1,
                         std::size_t length2)
  {
    char b1[] = "abcd";
    char b2[] = "ef";

    posix::char_device_implementable<sim_char_impl> dev{ "sim-char",
                                                         device_size,
                                                         device_size, true };
    const iovec iov[] = {
      { b1, length1 },
      { b2, length2 },
    };

    errno = 0;
    ssize_t res = dev.writev (iov, 2);
    int err = errno;

    t.expect (mt::eq (res, -1)) << "result";
    t.expect (mt::eq (err, EINVAL)) << "errno";
    t.expect (mt::eq (dev.impl ().count, 0U)) << "nothing written";
  }

  void
  check_writev (mt::suite& ts)
  {
    const writev_case cases[] = {
      { "Complete", device_size, device_size, true, 9, "abcdefghi" },
      { "Partial, first buffer", 2, device_size, true, 2, "ab" },
      { "Partial, last buffer", device_size, 8, true, 8, "abcdefgh" },
      { "Partial, middle buffer", device_size, 5, true, 5, "abcde" },
      { "Error, first buffer", device_size, 0, true, -1, "" },
      { "Error, next buffer", device_size, 4, true, 4, "abcd" },
      { "Nothing accepted", device_size, 0, false, 0, "" },
      { "Nothing more accepted", device_size, 4, false, 4, "abcd" },
    };
    for (const auto& c : cases)
      {
        // writev() must stop at the first short or failed write, and report
        // the number of bytes already written, not an error, so that no data
        // is lost or repeated. The simulated device limits the size of a call
        // and the total capacity, and its data shows what was written.
        ts.test (c.name, check_char_device, c);
      }

    // A block device writes at the current offset, which must advance after
    // each buffer and each call. Data is written in several calls, the last
    // with a buffer whose length is not a multiple of the block size.
    ts.test ("Block device", check_block_device);

    constexpr std::size_t max
        = static_cast<std::size_t> (std::numeric_limits<ssize_t>::max ());
    // The sum of the lengths must not exceed the maximum of the result type;
    // it exceeds it here by one.
    ts.test ("Length overflow, by one", check_length_overflow,
             std::size_t{ 4 }, max - 3);
    // The sum of the lengths wraps around in the size type, so a check of the
    // total alone would accept it.
    ts.test ("Length overflow, second buffer", check_length_overflow,
             std::size_t{ 4 }, std::numeric_limits<std::size_t>::max ());
    // The first buffer alone is too long, which must be detected before any
    // addition.
    ts.test ("Length overflow, first buffer", check_length_overflow, max + 1,
             std::size_t{ 2 });
  }

  mt::static_suite ts_writev{ "Vectored writes", tr, check_writev };
} // namespace

// ----------------------------------------------------------------------------
