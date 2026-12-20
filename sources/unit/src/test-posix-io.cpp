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
#include <cmsis-plus/posix-io/file-descriptors-manager.h>
#include <cmsis-plus/posix-io/net-interface.h>
#include <cmsis-plus/posix-io/net-stack.h>
#include <cmsis-plus/posix-io/socket.h>
#include <cmsis-plus/posix-io/types.h>
#include <cmsis-plus/posix/sys/uio.h>

#include <cerrno>
#include <cstdarg>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <limits>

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

  // A socket which only accepts connections; `accept()` returns the given
  // socket, or the error.
  class sim_socket_impl : public posix::socket_impl
  {
  public:
    sim_socket_impl (void);

    sim_socket_impl (const sim_socket_impl&) = delete;
    sim_socket_impl (sim_socket_impl&&) = delete;
    sim_socket_impl&
    operator= (const sim_socket_impl&)
        = delete;
    sim_socket_impl&
    operator= (sim_socket_impl&&)
        = delete;

    virtual ~sim_socket_impl () override;

    virtual bool
    do_is_opened (void) override;

    virtual int
    do_close (void) override;

    virtual class posix::socket*
    do_accept (/* struct */ sockaddr* address,
               socklen_t* address_len) override;

    virtual int
    do_bind (const /* struct */ sockaddr* address,
             socklen_t address_len) override;

    virtual int
    do_connect (const /* struct */ sockaddr* address,
                socklen_t address_len) override;

    virtual int
    do_getpeername (/* struct */ sockaddr* address,
                    socklen_t* address_len) override;

    virtual int
    do_getsockname (/* struct */ sockaddr* address,
                    socklen_t* address_len) override;

    virtual int
    do_getsockopt (int level, int option_name, void* option_value,
                   socklen_t* option_len) override;

    virtual int
    do_listen (int backlog) override;

    virtual ssize_t
    do_recv (void* buffer, size_t length, int flags) override;

    virtual ssize_t
    do_recvfrom (void* buffer, size_t length, int flags,
                 /* struct */ sockaddr* address,
                 socklen_t* address_len) override;

    virtual ssize_t
    do_recvmsg (/* struct */ msghdr* message, int flags) override;

    virtual ssize_t
    do_send (const void* buffer, size_t length, int flags) override;

    virtual ssize_t
    do_sendmsg (const /* struct */ msghdr* message, int flags) override;

    virtual ssize_t
    do_sendto (const void* message, size_t length, int flags,
               const /* struct */ sockaddr* dest_addr,
               socklen_t dest_len) override;

    virtual int
    do_setsockopt (int level, int option_name, const void* option_value,
                   socklen_t option_len) override;

    virtual int
    do_shutdown (int how) override;

    virtual int
    do_sockatmark (void) override;

    virtual ssize_t
    do_read (void* buf, std::size_t nbyte) override;

    virtual ssize_t
    do_write (const void* buf, std::size_t nbyte) override;

    virtual off_t
    do_lseek (off_t offset, int whence) override;

    class posix::socket* accepted = nullptr;
    int error = 0;
    int close_count = 0;
  };

  class sim_net_stack_impl : public posix::net_stack_impl
  {
  public:
    sim_net_stack_impl (posix::net_interface& interface);

    virtual class posix::socket*
    do_socket (int domain, int type, int protocol) override;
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

  // --------------------------------------------------------------------------

  sim_socket_impl::sim_socket_impl (void)
  {
  }

  sim_socket_impl::~sim_socket_impl ()
  {
  }

  bool
  sim_socket_impl::do_is_opened (void)
  {
    return close_count == 0;
  }

  int
  sim_socket_impl::do_close (void)
  {
    ++close_count;
    return 0;
  }

  class posix::socket*
  sim_socket_impl::do_accept (/* struct */ sockaddr* address,
                              socklen_t* address_len)
  {
    if (accepted == nullptr)
      {
        errno = error;
      }
    return accepted;
  }

  int
  sim_socket_impl::do_bind (const /* struct */ sockaddr* address,
                            socklen_t address_len)
  {
    return 0;
  }

  int
  sim_socket_impl::do_connect (const /* struct */ sockaddr* address,
                               socklen_t address_len)
  {
    return 0;
  }

  int
  sim_socket_impl::do_getpeername (/* struct */ sockaddr* address,
                                   socklen_t* address_len)
  {
    return 0;
  }

  int
  sim_socket_impl::do_getsockname (/* struct */ sockaddr* address,
                                   socklen_t* address_len)
  {
    return 0;
  }

  int
  sim_socket_impl::do_getsockopt (int level, int option_name,
                                  void* option_value, socklen_t* option_len)
  {
    return 0;
  }

  int
  sim_socket_impl::do_listen (int backlog)
  {
    return 0;
  }

  ssize_t
  sim_socket_impl::do_recv (void* buffer, size_t length, int flags)
  {
    return 0;
  }

  ssize_t
  sim_socket_impl::do_recvfrom (void* buffer, size_t length, int flags,
                                /* struct */ sockaddr* address,
                                socklen_t* address_len)
  {
    return 0;
  }

  ssize_t
  sim_socket_impl::do_recvmsg (/* struct */ msghdr* message, int flags)
  {
    return 0;
  }

  ssize_t
  sim_socket_impl::do_send (const void* buffer, size_t length, int flags)
  {
    return 0;
  }

  ssize_t
  sim_socket_impl::do_sendmsg (const /* struct */ msghdr* message, int flags)
  {
    return 0;
  }

  ssize_t
  sim_socket_impl::do_sendto (const void* message, size_t length, int flags,
                              const /* struct */ sockaddr* dest_addr,
                              socklen_t dest_len)
  {
    return 0;
  }

  int
  sim_socket_impl::do_setsockopt (int level, int option_name,
                                  const void* option_value,
                                  socklen_t option_len)
  {
    return 0;
  }

  int
  sim_socket_impl::do_shutdown (int how)
  {
    return 0;
  }

  int
  sim_socket_impl::do_sockatmark (void)
  {
    return 0;
  }

  ssize_t
  sim_socket_impl::do_read (void* buf, std::size_t nbyte)
  {
    return 0;
  }

  ssize_t
  sim_socket_impl::do_write (const void* buf, std::size_t nbyte)
  {
    return 0;
  }

  off_t
  sim_socket_impl::do_lseek (off_t offset, int whence)
  {
    return 0;
  }

  sim_net_stack_impl::sim_net_stack_impl (posix::net_interface& interface)
      : posix::net_stack_impl{ interface }
  {
  }

  class posix::socket*
  sim_net_stack_impl::do_socket (int domain, int type, int protocol)
  {
    errno = EAFNOSUPPORT;
    return nullptr;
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

    // If the sum of the lengths overflows, nothing is written; the buffers
    // are not accessed.
    {
      constexpr std::size_t max
          = static_cast<std::size_t> (std::numeric_limits<ssize_t>::max ());
      posix::char_device_implementable<sim_char_impl> dev{ "sim-char",
                                                           device_size,
                                                           device_size, true };
      const iovec iov[][2] = {
        { { b1, 4 }, { b2, max - 3 } },
        { { b1, 4 }, { b2, std::numeric_limits<std::size_t>::max () } },
        { { b1, max + 1 }, { b2, 2 } },
      };
      for (auto&& v : iov)
        {
          errno = 0;
          ssize_t res = dev.writev (v, 2);
          int err = errno;
          if (res != -1 || err != EINVAL || dev.impl ().count != 0)
            {
              // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
              printf ("%s - writev(), length overflow: returned %d, "
                      "expected -1, errno %d, expected %d, written %u\n",
                      test_name, static_cast<int> (res), err, EINVAL,
                      static_cast<unsigned int> (dev.impl ().count));
              ret = 1;
            }
        }
    }

    if (ret == 0)
      {
        // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
        printf ("%s - writev() ok\n", test_name);
      }
    return ret;
  }

  // --------------------------------------------------------------------------

  // socket() and accept() return a null pointer, or -1, and set errno, if
  // there is no new socket.
  int
  test_sockets (void)
  {
    int ret = 0;

    // Until a network stack is registered, no address family is supported.
    {
      errno = 0;
      class posix::socket* sock = posix::socket (1, 1, 0);
      int err = errno;
      if (sock != nullptr || err != EAFNOSUPPORT)
        {
          // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
          printf ("%s - socket(): returned %p, expected null, errno %d, "
                  "expected %d\n",
                  test_name, static_cast<void*> (sock), err, EAFNOSUPPORT);
          ret = 1;
        }

#if !defined(OS_USE_SEMIHOSTING_SYSCALLS)
      errno = 0;
      int fd = __posix_socket (1, 1, 0);
      err = errno;
      if (fd != -1 || err != EAFNOSUPPORT)
        {
          // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
          printf ("%s - __posix_socket(): returned %d, expected -1, errno "
                  "%d, expected %d\n",
                  test_name, fd, err, EAFNOSUPPORT);
          ret = 1;
        }
#endif // !defined(OS_USE_SEMIHOSTING_SYSCALLS)
    }

    {
      // Enough for the listening socket and one accepted socket.
      posix::file_descriptors_manager fdm{ 2 };

      // The network interfaces cannot be constructed yet; the stack only
      // keeps a reference, which is not used.
      alignas (posix::net_interface)
          std::byte interface_storage[sizeof (posix::net_interface)]{};
      void* storage = interface_storage;
      sim_net_stack_impl stack_impl{ *static_cast<posix::net_interface*> (
          storage) };
      posix::net_stack stack{ stack_impl, "sim-net" };

      sim_socket_impl listen_impl;
      class posix::socket listen_sock{ listen_impl, stack };
      int listen_fd = posix::file_descriptors_manager::allocate (&listen_sock);

      sim_socket_impl new_impl1;
      class posix::socket new_sock1{ new_impl1, stack };
      sim_socket_impl new_impl2;
      class posix::socket new_sock2{ new_impl2, stack };

      // The implementation returns an error.
      listen_impl.error = ECONNABORTED;
      errno = 0;
      class posix::socket* sock = listen_sock.accept (nullptr, nullptr);
      int err = errno;
      bool is_ok = (listen_fd >= 0 && sock == nullptr && err == ECONNABORTED);

#if !defined(OS_USE_SEMIHOSTING_SYSCALLS)
      errno = 0;
      int fd = __posix_accept (listen_fd, nullptr, nullptr);
      err = errno;
      is_ok = is_ok && fd == -1 && err == ECONNABORTED;
#endif // !defined(OS_USE_SEMIHOSTING_SYSCALLS)
      if (!is_ok)
        {
          // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
          printf ("%s - accept(), error: returned %p, expected null, errno "
                  "%d, expected %d\n",
                  test_name, static_cast<void*> (sock), err, ECONNABORTED);
          ret = 1;
        }

      // Successful.
      listen_impl.accepted = &new_sock1;
#if !defined(OS_USE_SEMIHOSTING_SYSCALLS)
      fd = __posix_accept (listen_fd, nullptr, nullptr);
#else
      sock = listen_sock.accept (nullptr, nullptr);
      int fd = (sock != nullptr) ? sock->file_descriptor () : -1;
#endif // !defined(OS_USE_SEMIHOSTING_SYSCALLS)
      if (fd < 0 || fd != new_sock1.file_descriptor ()
          || posix::file_descriptors_manager::socket (fd) != &new_sock1)
        {
          // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
          printf ("%s - accept(): returned the descriptor %d, expected %d\n",
                  test_name, fd, new_sock1.file_descriptor ());
          ret = 1;
        }

      // No more file descriptors; the new socket is closed.
      listen_impl.accepted = &new_sock2;
      errno = 0;
      sock = listen_sock.accept (nullptr, nullptr);
      err = errno;
      if (sock != nullptr || err == 0 || new_impl2.close_count != 1)
        {
          // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
          printf ("%s - accept(), no more descriptors: returned %p, "
                  "expected null, errno %d, closed %d times\n",
                  test_name, static_cast<void*> (sock), err,
                  new_impl2.close_count);
          ret = 1;
        }

      new_sock1.close ();
      listen_sock.close ();
    }

    if (ret == 0)
      {
        // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
        printf ("%s - socket() and accept() ok\n", test_name);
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

  if (test_sockets () != 0)
    {
      return 1;
    }

  // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
  printf ("\n%s - done\n", test_name);

  return 0;
}

// ----------------------------------------------------------------------------
