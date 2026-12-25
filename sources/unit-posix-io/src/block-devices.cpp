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
 * Functional tests of the block devices.
 */

// ----------------------------------------------------------------------------

#include "test-unit-posix-io.h"
#include "simulated-devices.h"

#include <cerrno>
#include <cstdint>
#include <cstdio>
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
  using sim_block_device = posix::block_device_implementable<sim_block_impl>;

  constexpr off_t size = static_cast<off_t> (device_size);
  constexpr off_t max_offset = std::numeric_limits<off_t>::max ();

#pragma GCC diagnostic push
#if defined(__clang__) // Clang only.
#pragma clang diagnostic ignored "-Wpadded"
#elif defined(__GNUC__) // GCC only, since Clang is handled above.
#pragma GCC diagnostic ignored "-Wpadded"
#endif // defined(__clang__)
  struct lseek_case
  {
    const char* name;
    // The offset before the call.
    off_t initial;
    off_t offset;
    int whence;
    off_t expected;
    int error;
  };

  struct device_end_case
  {
    const char* name;
    bool is_write;
    off_t initial;
    std::size_t length;
    ssize_t expected;
    int error;
  };
#pragma GCC diagnostic pop

  // --------------------------------------------------------------------------

  void
  check_lseek (mt::test_case& t, const lseek_case& c)
  {
    sim_block_device dev{ "sim-block" };

    dev.lseek (c.initial, SEEK_SET);
    errno = 0;
    off_t res = dev.lseek (c.offset, c.whence);
    int err = errno;
    off_t after = dev.lseek (0, SEEK_CUR);

    t.expect (mt::eq (res, c.expected)) << "result";
    t.expect (mt::eq (err, c.error)) << "errno";
    // After an error, the offset remains unchanged.
    t.expect (mt::eq (after, (c.error == 0) ? c.expected : c.initial))
        << "offset after the call";
  }

  // At the end of the device, only the available blocks are transferred.
  void
  check_device_end (mt::test_case& t, const device_end_case& c)
  {
    sim_block_device dev{ "sim-block" };
    char buf[8]{};

    dev.lseek (c.initial, SEEK_SET);
    errno = 0;
    ssize_t res
        = c.is_write ? dev.write (buf, c.length) : dev.read (buf, c.length);
    int err = errno;
    off_t after = dev.lseek (0, SEEK_CUR);

    t.expect (mt::eq (res, c.expected)) << "result";
    t.expect (mt::eq (err, c.error)) << "errno";
    t.expect (
        mt::eq (after, c.initial + ((res > 0) ? static_cast<off_t> (res) : 0)))
        << "offset after the call";
  }

  void
  check_block_devices (mt::suite& ts)
  {
    const lseek_case lseek_cases[] = {
      { "SEEK_SET", 4, 8, SEEK_SET, 8, 0 },
      { "SEEK_SET, beyond the end", 4, size + 4, SEEK_SET, size + 4, 0 },
      { "SEEK_SET, negative", 4, -1, SEEK_SET, -1, EINVAL },
      { "SEEK_CUR", 4, 8, SEEK_CUR, 12, 0 },
      { "SEEK_CUR, backwards", 12, -8, SEEK_CUR, 4, 0 },
      { "SEEK_CUR, negative", 4, -8, SEEK_CUR, -1, EINVAL },
      { "SEEK_CUR, overflow", 4, max_offset, SEEK_CUR, -1, EOVERFLOW },
      { "SEEK_END", 4, 0, SEEK_END, size, 0 },
      { "SEEK_END, backwards", 4, -4, SEEK_END, size - 4, 0 },
      { "SEEK_END, beyond the end", 4, 4, SEEK_END, size + 4, 0 },
      { "SEEK_END, negative", 4, -size - 1, SEEK_END, -1, EINVAL },
      { "SEEK_END, overflow", 4, max_offset, SEEK_END, -1, EOVERFLOW },
      { "lseek(), wrong whence", 4, 0, 99, -1, EINVAL },
    };
    for (const auto& c : lseek_cases)
      {
        // The offset arithmetic of lseek() has boundaries (negative results,
        // overflow, offsets beyond the end) where an error is easily missed.
        // Each case of the table starts from a known offset, seeks, and checks
        // the result, errno, and the offset read back.
        ts.test (c.name, check_lseek, c);
      }

    const device_end_case end_cases[] = {
      { "read(), all", false, size - 8, 8, 8, 0 },
      { "read(), partial", false, size - 4, 8, 4, 0 },
      { "read(), at the end", false, size, 8, 0, 0 },
      { "read(), after the end", false, size + 4, 8, 0, 0 },
      { "read(), not aligned", false, size - 4, 7, -1, EINVAL },
      { "write(), all", true, size - 8, 8, 8, 0 },
      { "write(), partial", true, size - 4, 8, 4, 0 },
      { "write(), at the end", true, size, 8, -1, ENOSPC },
      { "write(), after the end", true, size + 4, 8, -1, ENOSPC },
    };
    for (const auto& c : end_cases)
      {
        // Transfers which reach the end of the device must be shortened or
        // refused, and must never pass the end. Each case of the table reads
        // or writes near the end, and checks the result, errno, and the new
        // offset.
        ts.test (c.name, check_device_end, c);
      }

    // A block number near the maximum, plus the count, wraps around, and could
    // pass a range check. Two blocks are requested from the last possible
    // block number, for reading and writing.
    ts.test ("Block number overflow", [] (auto& t)
      {
        constexpr posix::block_device::blknum_t last
            = std::numeric_limits<posix::block_device::blknum_t>::max ();
        sim_block_device dev{ "sim-block" };
        char buf[2 * sim_block_impl::block_size]{};

        errno = 0;
        ssize_t read_res = dev.read_block (buf, last, 2);
        int read_err = errno;
        errno = 0;
        ssize_t write_res = dev.write_block (buf, last, 2);
        int write_err = errno;

        t.expect (mt::eq (read_res, -1)) << "read_block()";
        t.expect (mt::eq (read_err, EINVAL)) << "read_block(), errno";
        t.expect (mt::eq (write_res, -1)) << "write_block()";
        t.expect (mt::eq (write_err, EINVAL)) << "write_block(), errno";
      });

    // A size of 8 GB does not fit in 32 bits, and a truncated product is
    // easily returned. A large size is simulated, without storage, and read
    // with the ioctl() which returns bytes.
    ts.test ("Size of 8 GB", [] (auto& t)
      {
        sim_block_device dev{ "sim-block" };
        dev.impl ().set_size (std::size_t{ 1 } << 24, 512);

        uint64_t device_bytes = 0;
        int res = dev.ioctl (static_cast<int> (BLKGETSIZE64), &device_bytes);

        t.expect (mt::eq (res, 0)) << "ioctl()";
        t.expect (mt::eq (device_bytes, uint64_t{ 1 } << 33)) << "size";
      });

    // The size of 2 GB does not fit in a signed offset of 32 bits, but the
    // offset of the last block does. A device of this size is simulated, and
    // the end and the last block are sought; the expected results depend on
    // the width of off_t.
    ts.test ("Offsets at 2 GB", [] (auto& t)
      {
        constexpr std::size_t large_block = 512;
        sim_block_device dev{ "sim-block" };
        dev.impl ().set_size (std::size_t{ 1 } << 22, large_block);

        errno = 0;
        off_t end = dev.lseek (0, SEEK_END);
        int err = errno;
        off_t end_block
            = dev.lseek (-static_cast<off_t> (large_block), SEEK_END);

        if constexpr (sizeof (off_t) == sizeof (int32_t))
          {
            t.expect (mt::eq (end, -1)) << "end";
            t.expect (mt::eq (err, EOVERFLOW)) << "end, errno";
            // With 32-bit offsets, the last block must still be reachable.
            t.expect (mt::eq (
                end_block, max_offset - static_cast<off_t> (large_block) + 1))
                << "last block";
          }
        else
          {
            t.expect (mt::gt (end, 0)) << "end, errno " << err;
            t.expect (mt::gt (end_block, 0)) << "last block";
            // With 64-bit offsets, the end is one block beyond the last block.
            t.expect (
                mt::eq (end - end_block, static_cast<off_t> (large_block)))
                << "distance to the last block";
          }
      });

#if !defined(OS_USE_SEMIHOSTING_SYSCALLS)
    // The C function accepts block devices, although they are devices, not
    // files. A marker is written at the end of the storage, then sought and
    // read through a file descriptor.
    ts.test ("__posix_lseek()", [] (auto& t)
      {
        posix::file_descriptors_manager fdm{ 1 };
        sim_block_device dev{ "sim-block" };
        int fd = posix::file_descriptors_manager::allocate (&dev);

        std::memcpy (&dev.impl ().data[device_size - 4], "last", 4);
        char buf[5]{};
        off_t res = __posix_lseek (fd, -4, SEEK_END);
        ssize_t count = __posix_read (fd, buf, 4);
        dev.close ();

        t.expect (mt::eq (res, size - 4)) << "result";
        t.expect (mt::eq (count, 4)) << "bytes read";
        t.expect (std::strcmp (buf, "last") == 0) << "read '" << buf << "'";
      });

    // The C function must refuse to seek on a character device, which has no
    // offset. A seek is attempted through a file descriptor, and ESPIPE is
    // expected.
    ts.test ("__posix_lseek(), character device", [] (auto& t)
      {
        posix::file_descriptors_manager fdm{ 1 };
        posix::char_device_implementable<sim_char_impl> dev{
          "sim-char", device_size, device_size, false
        };
        int fd = posix::file_descriptors_manager::allocate (&dev);

        errno = 0;
        off_t res = __posix_lseek (fd, 0, SEEK_SET);
        int err = errno;
        dev.close ();

        t.expect (mt::eq (res, -1)) << "result";
        t.expect (mt::eq (err, ESPIPE)) << "errno";
      });
#endif // !defined(OS_USE_SEMIHOSTING_SYSCALLS)
  }

  mt::static_suite ts_block_devices{ "Block devices", tr,
                                     check_block_devices };
} // namespace

// ----------------------------------------------------------------------------
