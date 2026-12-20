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
 * Functional tests of the POSIX I/O classes, with simulated devices.
 */

#if defined(OS_USE_OS_APP_CONFIG_H)
#include <cmsis-plus/os-app-config.h>
#endif

#include <cmsis-plus/posix-io/block-device.h>
#include <cmsis-plus/posix-io/char-device.h>
#include <cmsis-plus/posix/sys/uio.h>

#include <cerrno>
#include <cstdarg>
#include <cstddef>
#include <cstdio>
#include <cstring>

#include <test-unit.h>

// ----------------------------------------------------------------------------

#if defined(__clang__)
#pragma clang diagnostic ignored "-Wc++98-compat"
#pragma clang diagnostic ignored "-Wunsafe-buffer-usage"
#if (__clang_major__ >= 20)
#pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
#endif // (__clang_major__ >= 20)
#endif

// ----------------------------------------------------------------------------

using namespace os;

// ----------------------------------------------------------------------------

namespace
{
  const char* test_name = "Unit POSIX I/O";

  constexpr std::size_t device_size = 32;

  // --------------------------------------------------------------------------

#pragma GCC diagnostic push
#if defined(__clang__)
#pragma clang diagnostic ignored "-Wpadded"
#elif defined(__GNUC__)
#pragma GCC diagnostic ignored "-Wpadded"
#endif

  // A device that accepts a limited number of bytes in each call, and in
  // total; when it is full, it returns an error, or zero.
  class sim_char_impl : public posix::char_device_impl
  {
  public:
    sim_char_impl (std::size_t call_limit, std::size_t capacity,
                   bool is_error);

    sim_char_impl (const sim_char_impl&) = delete;
    sim_char_impl (sim_char_impl&&) = delete;
    sim_char_impl&
    operator= (const sim_char_impl&)
        = delete;
    sim_char_impl&
    operator= (sim_char_impl&&)
        = delete;

    virtual ~sim_char_impl () override;

    virtual bool
    do_is_opened (void) override;

    virtual int
    do_vopen (const char* path, int oflag, std::va_list args) override;

    virtual ssize_t
    do_read (void* buf, std::size_t nbyte) override;

    virtual ssize_t
    do_write (const void* buf, std::size_t nbyte) override;

    virtual int
    do_vioctl (int request, std::va_list args) override;

    virtual int
    do_close (void) override;

    char data[device_size + 1]{};
    std::size_t count = 0;

  private:
    std::size_t call_limit_;
    std::size_t capacity_;
    bool is_error_;
  };

  // A device with blocks of 4 bytes.
  class sim_block_impl : public posix::block_device_impl
  {
  public:
    static constexpr std::size_t block_size = 4;

    sim_block_impl (void);

    sim_block_impl (const sim_block_impl&) = delete;
    sim_block_impl (sim_block_impl&&) = delete;
    sim_block_impl&
    operator= (const sim_block_impl&)
        = delete;
    sim_block_impl&
    operator= (sim_block_impl&&)
        = delete;

    virtual ~sim_block_impl () override;

    virtual bool
    do_is_opened (void) override;

    virtual int
    do_vopen (const char* path, int oflag, std::va_list args) override;

    virtual ssize_t
    do_read_block (void* buf, posix::block_device::blknum_t blknum,
                   std::size_t nblocks) override;

    virtual ssize_t
    do_write_block (const void* buf, posix::block_device::blknum_t blknum,
                    std::size_t nblocks) override;

    virtual int
    do_vioctl (int request, std::va_list args) override;

    virtual void
    do_sync (void) override;

    virtual int
    do_close (void) override;

    char data[device_size + 1]{};
  };

  struct writev_case
  {
    const char* what;
    std::size_t call_limit;
    std::size_t capacity;
    bool is_error;
    ssize_t expected;
    const char* data;
  };

#pragma GCC diagnostic pop

  // --------------------------------------------------------------------------

#pragma GCC diagnostic push
#if defined(__clang__)
#pragma clang diagnostic ignored "-Wunused-parameter"
#elif defined(__GNUC__)
#pragma GCC diagnostic ignored "-Wunused-parameter"
#endif

  sim_char_impl::sim_char_impl (std::size_t call_limit, std::size_t capacity,
                                bool is_error)
      : call_limit_{ call_limit }, capacity_{ capacity }, is_error_{ is_error }
  {
  }

  sim_char_impl::~sim_char_impl ()
  {
  }

  bool
  sim_char_impl::do_is_opened (void)
  {
    return true;
  }

  int
  sim_char_impl::do_vopen (const char* path, int oflag, std::va_list args)
  {
    return 0;
  }

  ssize_t
  sim_char_impl::do_read (void* buf, std::size_t nbyte)
  {
    return 0;
  }

  ssize_t
  sim_char_impl::do_write (const void* buf, std::size_t nbyte)
  {
    std::size_t available = capacity_ - count;
    if (available == 0 && is_error_)
      {
        errno = EIO;
        return -1;
      }
    std::size_t n = nbyte;
    if (n > call_limit_)
      {
        n = call_limit_;
      }
    if (n > available)
      {
        n = available;
      }
    std::memcpy (&data[count], buf, n);
    count += n;
    return static_cast<ssize_t> (n);
  }

  int
  sim_char_impl::do_vioctl (int request, std::va_list args)
  {
    return 0;
  }

  int
  sim_char_impl::do_close (void)
  {
    return 0;
  }

  // --------------------------------------------------------------------------

  sim_block_impl::sim_block_impl (void)
  {
    block_logical_size_bytes_ = block_size;
    block_physical_size_bytes_ = block_size;
    num_blocks_ = device_size / block_size;
  }

  sim_block_impl::~sim_block_impl ()
  {
  }

  bool
  sim_block_impl::do_is_opened (void)
  {
    return true;
  }

  int
  sim_block_impl::do_vopen (const char* path, int oflag, std::va_list args)
  {
    return 0;
  }

  ssize_t
  sim_block_impl::do_read_block (void* buf,
                                 posix::block_device::blknum_t blknum,
                                 std::size_t nblocks)
  {
    std::memcpy (buf, &data[blknum * block_size], nblocks * block_size);
    return static_cast<ssize_t> (nblocks);
  }

  ssize_t
  sim_block_impl::do_write_block (const void* buf,
                                  posix::block_device::blknum_t blknum,
                                  std::size_t nblocks)
  {
    std::memcpy (&data[blknum * block_size], buf, nblocks * block_size);
    return static_cast<ssize_t> (nblocks);
  }

  int
  sim_block_impl::do_vioctl (int request, std::va_list args)
  {
    return 0;
  }

  void
  sim_block_impl::do_sync (void)
  {
  }

  int
  sim_block_impl::do_close (void)
  {
    return 0;
  }

#pragma GCC diagnostic pop

  // --------------------------------------------------------------------------

  // writev() writes each buffer completely before the next one, so the data
  // written is always a prefix of the data in the buffers, and the result is
  // its length; an error is returned only if nothing was written.
  int
  test_writev (void)
  {
    int ret = 0;

    char b1[] = "abcd";
    char b2[] = "ef";
    char b3[] = "ghi";
    char empty[] = "";

    const writev_case cases[] = {
      { "complete", device_size, device_size, true, 9, "abcdefghi" },
      { "partial, first buffer", 2, device_size, true, 2, "ab" },
      { "partial, last buffer", device_size, 8, true, 8, "abcdefgh" },
      { "partial, middle buffer", device_size, 5, true, 5, "abcde" },
      { "error, first buffer", device_size, 0, true, -1, "" },
      { "error, next buffer", device_size, 4, true, 4, "abcd" },
      { "nothing accepted", device_size, 0, false, 0, "" },
      { "nothing more accepted", device_size, 4, false, 4, "abcd" },
    };

    for (auto&& c : cases)
      {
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
        off_t expected_offset = (c.expected > 0) ? c.expected : 0;

        if (res != c.expected || std::strcmp (dev.impl ().data, c.data) != 0
            || (res < 0 && err != EIO) || offset != expected_offset)
          {
            // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
            printf ("%s - writev(), %s: returned %d, expected %d, written "
                    "'%s', expected '%s', errno %d, offset %d\n",
                    test_name, c.what, static_cast<int> (res),
                    static_cast<int> (c.expected), dev.impl ().data, c.data,
                    err, static_cast<int> (offset));
            ret = 1;
          }
      }

    // The block devices write at the current offset, which must advance
    // after each buffer, and after each call.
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

      const char* expected = "ABCDEFGHIJKLABCDEFGHIJKLIJKL";
      if (res1 != 12 || res2 != 12 || res3 != 4 || offset != 28
          || std::strcmp (dev.impl ().data, expected) != 0)
        {
          // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
          printf ("%s - writev(), block device: returned %d, %d, and %d, "
                  "expected 12, 12, and 4, written '%s', expected '%s', "
                  "offset %d\n",
                  test_name, static_cast<int> (res1), static_cast<int> (res2),
                  static_cast<int> (res3), dev.impl ().data, expected,
                  static_cast<int> (offset));
          ret = 1;
        }
    }

    if (ret == 0)
      {
        // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
        printf ("%s - writev() ok\n", test_name);
      }
    return ret;
  }
} // namespace

// ----------------------------------------------------------------------------

int
test_unit_posix_io (void)
{
  // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
  printf ("\n%s - started\n", test_name);

  if (test_writev () != 0)
    {
      return 1;
    }

  // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
  printf ("\n%s - done\n", test_name);

  return 0;
}

// ----------------------------------------------------------------------------
