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
 * Functional tests of the values of `errno` set by the POSIX I/O functions.
 */

// ----------------------------------------------------------------------------

#include "test-unit-posix-io.h"
#include "simulated-devices.h"

#include <cerrno>
#include <cstddef>
#include <cstdio>
#include <cstdlib>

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
  // Check the result and the `errno` of the previous call, which is
  // evaluated before this function is entered.
  void
  expect_errno (mt::test_case& t, const char* what, bool is_ok, int expected,
                const mt::reflection::source_location& sl
                = mt::reflection::source_location::current ())
  {
    const int err = errno;
    t.expect (is_ok, sl) << what << ", result";
    t.expect (mt::eq (err, expected), sl) << what << ", errno";
  }

#pragma GCC diagnostic push
#if defined(__clang__) // Clang only.
#pragma clang diagnostic ignored "-Wpadded"
#elif defined(__GNUC__) // GCC only, since Clang is handled above.
#pragma GCC diagnostic ignored "-Wpadded"
#endif // defined(__clang__)
  // A device with a file descriptor.
  struct device_fixture
  {
    device_fixture () : fd{ posix::file_descriptors_manager::allocate (&dev) }
    {
    }

    device_fixture (const device_fixture&) = delete;
    device_fixture (device_fixture&&) = delete;
    device_fixture&
    operator= (const device_fixture&)
        = delete;
    device_fixture&
    operator= (device_fixture&&)
        = delete;

    ~device_fixture ()
    {
      dev.close ();
    }

    posix::file_descriptors_manager fdm{ 2 };
    posix::block_device_implementable<sim_block_impl> dev{ "sim-block" };
    int fd;
  };
#pragma GCC diagnostic pop

  // --------------------------------------------------------------------------

  void
  check_errno (mt::suite& ts)
  {
    // Without a file system or a device, the calls must fail with the error
    // which names the cause.
    ts.test ("No device, and no file system", [] (auto& t)
      {
        posix::file_descriptors_manager fdm{ 2 };
        posix::block_device_implementable<sim_block_impl> dev{ "sim-block" };

        errno = 0;
        expect_errno (t, "open(), no file system",
                      posix::open ("/nowhere/a", 0) == nullptr, ENOENT);
        errno = 0;
        expect_errno (t, "opendir(), no file system",
                      posix::opendir ("/nowhere/a") == nullptr, ENOENT);
        errno = 0;
        expect_errno (t, "opendir() of a device",
                      posix::opendir ("/dev/sim-block") == nullptr, ENOTDIR);
      });

    // Successful calls must not change errno; an arbitrary value is set before
    // each call, and checked after it.
    ts.test ("Successful device calls", [] (auto& t)
      {
        char buf[sim_block_impl::block_size]{};
        posix::file_descriptors_manager fdm{ 2 };
        posix::block_device_implementable<sim_block_impl> dev{ "sim-block" };

        errno = EDOM;
        posix::io* io = posix::open ("/dev/sim-block", 0);
        expect_errno (t, "open()", io == &dev, EDOM);
        errno = EDOM;
        expect_errno (t, "write()", dev.write (buf, sizeof (buf)) > 0, EDOM);
        errno = EDOM;
        expect_errno (t, "lseek()", dev.lseek (0, SEEK_SET) == 0, EDOM);
        errno = EDOM;
        expect_errno (t, "read()", dev.read (buf, sizeof (buf)) > 0, EDOM);
        errno = EDOM;
        std::size_t block_size = 0;
        expect_errno (
            t, "ioctl()",
            dev.ioctl (static_cast<int> (BLKSSZGET), &block_size) == 0, EDOM);
        errno = EDOM;
        expect_errno (t, "close()", dev.close () == 0, EDOM);
      });

    // The same rule for the calls which pass through a file system, which have
    // more layers that could set errno.
    ts.test ("Successful file system calls", [] (auto& t)
      {
        posix::file_descriptors_manager fdm{ 2 };
        posix::block_device_implementable<sim_block_impl> dev{ "sim-block" };
        sim_fs fs{ "fs", dev };

        errno = EDOM;
        expect_errno (t, "mount()", fs.mount ("/ram") == 0, EDOM);
        errno = EDOM;
        expect_errno (t, "mkdir()", posix::mkdir ("/ram/a", 0) == 0, EDOM);
        errno = EDOM;
        expect_errno (t, "unlink()", posix::unlink ("/ram/a") == 0, EDOM);
        errno = EDOM;
        posix::io* f = posix::open ("/ram/f", 0);
        expect_errno (t, "open() of a file", f != nullptr, EDOM);
        if (f != nullptr)
          {
            errno = EDOM;
            expect_errno (t, "close() of a file", f->close () == 0, EDOM);
          }
        fs.deallocate_files<sim_file> ();
        errno = EDOM;
        expect_errno (t, "umount()", fs.umount () == 0, EDOM);
      });

    // The same rule for the allocators of the C library. µOS++ replaces them
    // on the embedded targets; the native builds test those of the host.
    ts.test ("Successful allocations", [] (auto& t)
      {
        errno = EDOM;
        void* volatile mem = std::malloc (8);
        expect_errno (t, "malloc()", mem != nullptr, EDOM);
        errno = EDOM;
        mem = std::realloc (mem, 16);
        expect_errno (t, "realloc()", mem != nullptr, EDOM);
        std::free (mem);
        errno = EDOM;
        mem = std::calloc (2, 8);
        expect_errno (t, "calloc()", mem != nullptr, EDOM);
        std::free (mem);
      });

    // A function for sockets, called for a descriptor of a device, must report
    // ENOTSOCK, and for an invalid descriptor, EBADF; the descriptor table
    // holds different kinds of objects.
    ts.test ("Descriptors that are not sockets", [] (auto& t)
      {
        device_fixture f;

        errno = 0;
        expect_errno (t, "socket(), not a socket",
                      posix::file_descriptors_manager::socket (f.fd)
                          == nullptr,
                      ENOTSOCK);
        for (int invalid : { -1, 99 })
          {
            errno = 0;
            expect_errno (t, "socket(), invalid descriptor",
                          posix::file_descriptors_manager::socket (invalid)
                              == nullptr,
                          EBADF);
          }

#if !defined(OS_USE_SEMIHOSTING_SYSCALLS)
        errno = 0;
        expect_errno (t, "__posix_bind(), not a socket",
                      __posix_bind (f.fd, nullptr, 0) == -1, ENOTSOCK);
        errno = 0;
        expect_errno (t, "__posix_bind(), invalid descriptor",
                      __posix_bind (99, nullptr, 0) == -1, EBADF);
        errno = 0;
        expect_errno (t, "__posix_sockatmark(), not a socket",
                      __posix_sockatmark (f.fd) == -1, ENOTTY);
#endif // !defined(OS_USE_SEMIHOSTING_SYSCALLS)
      });

#if !defined(OS_USE_SEMIHOSTING_SYSCALLS)
    // Terminal functions, called for a descriptor which is not a terminal,
    // must report ENOTTY, not crash.
    ts.test ("Descriptors that are not terminals", [] (auto& t)
      {
        device_fixture f;

        errno = 0;
        expect_errno (t, "__posix_tcdrain()", __posix_tcdrain (f.fd) == -1,
                      ENOTTY);
        errno = 0;
        expect_errno (t, "__posix_tcgetattr()",
                      __posix_tcgetattr (f.fd, nullptr) == -1, ENOTTY);
        errno = 0;
        expect_errno (t, "__posix_tcsetattr()",
                      __posix_tcsetattr (f.fd, 0, nullptr) == -1, ENOTTY);
        errno = 0;
        expect_errno (t, "__posix_tcflush()", __posix_tcflush (f.fd, 0) == -1,
                      ENOTTY);
        errno = 0;
        expect_errno (t, "__posix_tcsendbreak()",
                      __posix_tcsendbreak (f.fd, 0) == -1, ENOTTY);
      });

    // __posix_isatty() returns a boolean, so only errno tells the reason for a
    // false result; descriptor 0 is a terminal, a device is not, and two
    // descriptors are invalid.
    ts.test ("__posix_isatty()", [] (auto& t)
      {
        device_fixture f;

        errno = EDOM;
        expect_errno (t, "terminal", __posix_isatty (0) == 1, EDOM);
        errno = 0;
        expect_errno (t, "not a terminal", __posix_isatty (f.fd) == 0, ENOTTY);
        for (int invalid : { -1, 99 })
          {
            errno = 0;
            expect_errno (t, "invalid descriptor",
                          __posix_isatty (invalid) == 0, EBADF);
          }
      });
#endif // !defined(OS_USE_SEMIHOSTING_SYSCALLS)

    // The reentrant readdir returns the error, so errno must not change. It
    // is not implemented, and returns ENOSYS.
    ts.test ("__posix_readdir_r()", [] (auto& t)
      {
        errno = EDOM;
        expect_errno (t, "not implemented",
                      __posix_readdir_r (nullptr, nullptr, nullptr) == ENOSYS,
                      EDOM);
      });
  }

  mt::static_suite ts_errno{ "errno", tr, check_errno };
} // namespace

// ----------------------------------------------------------------------------
