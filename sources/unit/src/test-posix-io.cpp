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
#include <cmsis-plus/posix-io/file-system.h>
#include <cmsis-plus/posix-io/file.h>
#include <cmsis-plus/posix-io/net-interface.h>
#include <cmsis-plus/posix-io/net-stack.h>
#include <cmsis-plus/posix-io/socket.h>
#include <cmsis-plus/posix-io/types.h>
#include <cmsis-plus/posix/sys/ioctl.h>
#include <cmsis-plus/posix/sys/uio.h>

#include <cerrno>
#include <cstdarg>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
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

    // Change only the reported size, not the available data.
    void
    set_size (posix::block_device::blknum_t num_blocks,
              std::size_t block_size_bytes);

    char data[device_size + 1]{};
    bool is_opened = true;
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

  class sim_file_impl : public posix::file_impl
  {
  public:
    sim_file_impl (posix::file_system& fs);

    sim_file_impl (const sim_file_impl&) = delete;
    sim_file_impl (sim_file_impl&&) = delete;
    sim_file_impl&
    operator= (const sim_file_impl&)
        = delete;
    sim_file_impl&
    operator= (sim_file_impl&&)
        = delete;

    virtual ~sim_file_impl () override;

    virtual bool
    do_is_opened (void) override;

    virtual int
    do_close (void) override;

    virtual ssize_t
    do_read (void* buf, std::size_t nbyte) override;

    virtual ssize_t
    do_write (const void* buf, std::size_t nbyte) override;

    virtual off_t
    do_lseek (off_t offset, int whence) override;

    virtual int
    do_ftruncate (off_t length) override;

    virtual int
    do_fsync (void) override;

    // The number of existing objects, and of the opened files.
    static int objects;
    static int opened;

  private:
    bool is_opened_ = true;
  };

  using sim_file = posix::file_implementable<sim_file_impl>;

  // A file system which only remembers the names.
  class sim_fs_impl : public posix::file_system_impl
  {
  public:
    sim_fs_impl (posix::block_device& device);

    sim_fs_impl (const sim_fs_impl&) = delete;
    sim_fs_impl (sim_fs_impl&&) = delete;
    sim_fs_impl&
    operator= (const sim_fs_impl&)
        = delete;
    sim_fs_impl&
    operator= (sim_fs_impl&&)
        = delete;

    virtual ~sim_fs_impl () override;

    virtual int
    do_umount (unsigned int flags) override;

    virtual posix::file*
    do_vopen (posix::file_system& fs, const char* path, int oflag,
              std::va_list args) override;

    virtual posix::directory*
    do_opendir (posix::file_system& fs, const char* dirname) override;

    virtual int
    do_rename (const char* existing, const char* _new) override;

    virtual int
    do_vmkfs (int options, std::va_list args) override;

    virtual int
    do_vmount (unsigned int flags, std::va_list args) override;

    virtual int
    do_mkdir (const char* path, mode_t mode) override;

    virtual int
    do_rmdir (const char* path) override;

    virtual void
    do_sync (void) override;

    virtual int
    do_chmod (const char* path, mode_t mode) override;

    virtual int
    do_stat (const char* path, struct stat* buf) override;

    virtual int
    do_truncate (const char* path, off_t length) override;

    virtual int
    do_unlink (const char* path) override;

    virtual int
    do_utime (const char* path, const /* struct */ utimbuf* times) override;

    virtual int
    do_statvfs (struct statvfs* buf) override;

    const char* existing_name = nullptr;
    const char* new_name = nullptr;
    int umount_error = 0;
    std::time_t access_time = 0;
    std::time_t modification_time = 0;
  };

  using sim_fs = posix::file_system_implementable<sim_fs_impl>;

  struct lookup_case
  {
    const char* path;
    // The index of the file system, or -1.
    int index;
    const char* adjusted;
  };

  struct rename_case
  {
    const char* existing_name;
    const char* new_name;
    // The index of the file system, or -1 if it fails.
    int index;
    int error;
    const char* adjusted_existing;
    const char* adjusted_new;
  };

  struct lseek_case
  {
    const char* what;
    // The offset before the call.
    off_t initial;
    off_t offset;
    int whence;
    off_t expected;
    int error;
  };

  struct device_end_case
  {
    const char* what;
    bool is_write;
    off_t initial;
    std::size_t length;
    ssize_t expected;
    int error;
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
    return is_opened;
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

  void
  sim_block_impl::set_size (posix::block_device::blknum_t num_blocks,
                            std::size_t block_size_bytes)
  {
    num_blocks_ = num_blocks;
    block_logical_size_bytes_ = block_size_bytes;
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

  int sim_file_impl::objects;
  int sim_file_impl::opened;

  sim_file_impl::sim_file_impl (posix::file_system& fs)
      : posix::file_impl{ fs }
  {
    ++objects;
    ++opened;
  }

  sim_file_impl::~sim_file_impl ()
  {
    --objects;
  }

  bool
  sim_file_impl::do_is_opened (void)
  {
    return is_opened_;
  }

  int
  sim_file_impl::do_close (void)
  {
    is_opened_ = false;
    --opened;
    return 0;
  }

  ssize_t
  sim_file_impl::do_read (void* buf, std::size_t nbyte)
  {
    return 0;
  }

  ssize_t
  sim_file_impl::do_write (const void* buf, std::size_t nbyte)
  {
    return 0;
  }

  off_t
  sim_file_impl::do_lseek (off_t offset, int whence)
  {
    return 0;
  }

  int
  sim_file_impl::do_ftruncate (off_t length)
  {
    return 0;
  }

  int
  sim_file_impl::do_fsync (void)
  {
    return 0;
  }

  // --------------------------------------------------------------------------

  sim_fs_impl::sim_fs_impl (posix::block_device& device)
      : posix::file_system_impl{ device }
  {
  }

  sim_fs_impl::~sim_fs_impl ()
  {
  }

  int
  sim_fs_impl::do_umount (unsigned int flags)
  {
    if (umount_error != 0)
      {
        errno = umount_error;
        return -1;
      }
    return 0;
  }

  posix::file*
  sim_fs_impl::do_vopen (posix::file_system& fs, const char* path, int oflag,
                         std::va_list args)
  {
    return fs.allocate_file<sim_file> ();
  }

  posix::directory*
  sim_fs_impl::do_opendir (posix::file_system& fs, const char* dirname)
  {
    errno = ENOENT;
    return nullptr;
  }

  int
  sim_fs_impl::do_rename (const char* existing, const char* _new)
  {
    existing_name = existing;
    new_name = _new;
    return 0;
  }

  int
  sim_fs_impl::do_vmkfs (int options, std::va_list args)
  {
    return 0;
  }

  int
  sim_fs_impl::do_vmount (unsigned int flags, std::va_list args)
  {
    return 0;
  }

  int
  sim_fs_impl::do_mkdir (const char* path, mode_t mode)
  {
    return 0;
  }

  int
  sim_fs_impl::do_rmdir (const char* path)
  {
    return 0;
  }

  void
  sim_fs_impl::do_sync (void)
  {
  }

  int
  sim_fs_impl::do_chmod (const char* path, mode_t mode)
  {
    return 0;
  }

  int
  sim_fs_impl::do_stat (const char* path, struct stat* buf)
  {
    return 0;
  }

  int
  sim_fs_impl::do_truncate (const char* path, off_t length)
  {
    return 0;
  }

  int
  sim_fs_impl::do_unlink (const char* path)
  {
    return 0;
  }

  int
  sim_fs_impl::do_utime (const char* path, const /* struct */ utimbuf* times)
  {
    access_time = times->actime;
    modification_time = times->modtime;
    return 0;
  }

  int
  sim_fs_impl::do_statvfs (struct statvfs* buf)
  {
    return 0;
  }

  // --------------------------------------------------------------------------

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
      if (sock != nullptr || err != EMFILE || new_impl2.close_count != 1)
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

  // --------------------------------------------------------------------------

  int
  test_block_devices (void)
  {
    int ret = 0;

    constexpr off_t size = static_cast<off_t> (device_size);
    constexpr off_t max = std::numeric_limits<off_t>::max ();

    posix::block_device_implementable<sim_block_impl> dev{ "sim-block" };

    const lseek_case cases[] = {
      { "SEEK_SET", 4, 8, SEEK_SET, 8, 0 },
      { "SEEK_SET, beyond the end", 4, size + 4, SEEK_SET, size + 4, 0 },
      { "SEEK_SET, negative", 4, -1, SEEK_SET, -1, EINVAL },
      { "SEEK_CUR", 4, 8, SEEK_CUR, 12, 0 },
      { "SEEK_CUR, backwards", 12, -8, SEEK_CUR, 4, 0 },
      { "SEEK_CUR, negative", 4, -8, SEEK_CUR, -1, EINVAL },
      { "SEEK_CUR, overflow", 4, max, SEEK_CUR, -1, EOVERFLOW },
      { "SEEK_END", 4, 0, SEEK_END, size, 0 },
      { "SEEK_END, backwards", 4, -4, SEEK_END, size - 4, 0 },
      { "SEEK_END, beyond the end", 4, 4, SEEK_END, size + 4, 0 },
      { "SEEK_END, negative", 4, -size - 1, SEEK_END, -1, EINVAL },
      { "SEEK_END, overflow", 4, max, SEEK_END, -1, EOVERFLOW },
      { "wrong whence", 4, 0, 99, -1, EINVAL },
    };
    for (auto&& c : cases)
      {
        dev.lseek (c.initial, SEEK_SET);
        errno = 0;
        off_t res = dev.lseek (c.offset, c.whence);
        int err = errno;

        // After an error, the offset remains unchanged.
        off_t after = dev.lseek (0, SEEK_CUR);
        if (res != c.expected || err != c.error
            || after != ((c.error == 0) ? c.expected : c.initial))
          {
            // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
            printf ("%s - lseek(), %s: returned %ld, expected %ld, errno %d, "
                    "expected %d, then at %ld\n",
                    test_name, c.what, static_cast<long> (res),
                    static_cast<long> (c.expected), err, c.error,
                    static_cast<long> (after));
            ret = 1;
          }
      }

    // At the end of the device, only the available blocks are transferred.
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
    for (auto&& c : end_cases)
      {
        char buf[8]{};
        dev.lseek (c.initial, SEEK_SET);
        errno = 0;
        ssize_t res = c.is_write ? dev.write (buf, c.length)
                                 : dev.read (buf, c.length);
        int err = errno;
        off_t after = dev.lseek (0, SEEK_CUR);
        if (res != c.expected || err != c.error
            || after != c.initial + ((res > 0) ? static_cast<off_t> (res) : 0))
          {
            // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
            printf ("%s - end of the device, %s: returned %d, expected %d, "
                    "errno %d, expected %d, then at %ld\n",
                    test_name, c.what, static_cast<int> (res),
                    static_cast<int> (c.expected), err, c.error,
                    static_cast<long> (after));
            ret = 1;
          }
      }

    // The sum of the block number and of the count overflows.
    {
      constexpr posix::block_device::blknum_t last
          = std::numeric_limits<posix::block_device::blknum_t>::max ();
      char buf[2 * sim_block_impl::block_size]{};
      errno = 0;
      ssize_t read_res = dev.read_block (buf, last, 2);
      int read_err = errno;
      errno = 0;
      ssize_t write_res = dev.write_block (buf, last, 2);
      int write_err = errno;
      if (read_res != -1 || read_err != EINVAL || write_res != -1
          || write_err != EINVAL)
        {
          // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
          printf ("%s - read_block() and write_block(), overflow: returned %d "
                  "and %d, expected -1, errno %d and %d, expected %d\n",
                  test_name, static_cast<int> (read_res),
                  static_cast<int> (write_res), read_err, write_err, EINVAL);
          ret = 1;
        }
    }

    // The size of 8 GB does not fit in 32 bits; the size of 2 GB does not
    // fit in a signed offset of 32 bits, but the last block does.
    {
      constexpr std::size_t large_block = 512;

      dev.impl ().set_size (std::size_t{ 1 } << 24, large_block);
      uint64_t device_bytes = 0;
      int res = dev.ioctl (static_cast<int> (BLKGETSIZE64), &device_bytes);
      if (res != 0 || device_bytes != (uint64_t{ 1 } << 33))
        {
          // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
          printf ("%s - BLKGETSIZE64: returned %d, size %lu MB, expected "
                  "8192\n",
                  test_name, res,
                  static_cast<unsigned long> (device_bytes >> 20));
          ret = 1;
        }

      dev.impl ().set_size (std::size_t{ 1 } << 22, large_block);
      constexpr off_t last = max - static_cast<off_t> (large_block) + 1;
      constexpr bool is_small = (sizeof (off_t) == sizeof (int32_t));
      errno = 0;
      off_t end = dev.lseek (0, SEEK_END);
      int err = errno;
      off_t end_block
          = dev.lseek (-static_cast<off_t> (large_block), SEEK_END);
      bool is_ok
          = is_small
                ? (end == -1 && err == EOVERFLOW && end_block == last)
                : (end > 0 && end_block > 0
                   && end - end_block == static_cast<off_t> (large_block));
      if (!is_ok)
        {
          // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
          printf ("%s - lseek(), 2 GB: returned %ld and %ld, errno %d\n",
                  test_name, static_cast<long> (end),
                  static_cast<long> (end_block), err);
          ret = 1;
        }

      dev.impl ().set_size (device_size / sim_block_impl::block_size,
                            sim_block_impl::block_size);
    }

#if !defined(OS_USE_SEMIHOSTING_SYSCALLS)
    // The C function accepts block devices, but not character devices.
    {
      posix::file_descriptors_manager fdm{ 2 };

      posix::char_device_implementable<sim_char_impl> char_dev{
        "sim-char", device_size, device_size, false
      };
      int fd = posix::file_descriptors_manager::allocate (&dev);
      int char_fd = posix::file_descriptors_manager::allocate (&char_dev);

      // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
      std::memcpy (&dev.impl ().data[device_size - 4], "last", 4);
      char buf[5]{};
      errno = 0;
      off_t res = __posix_lseek (fd, -4, SEEK_END);
      int err = errno;
      ssize_t count = __posix_read (fd, buf, 4);
      // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
      if (res != size - 4 || count != 4 || std::strcmp (buf, "last") != 0)
        {
          // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
          printf ("%s - __posix_lseek(): returned %ld, expected %ld, errno "
                  "%d, read '%s'\n",
                  test_name, static_cast<long> (res),
                  static_cast<long> (size - 4), err, buf);
          ret = 1;
        }

      errno = 0;
      res = __posix_lseek (char_fd, 0, SEEK_SET);
      err = errno;
      if (res != -1 || err != ESPIPE)
        {
          // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
          printf ("%s - __posix_lseek(), character device: returned %ld, "
                  "errno %d, expected %d\n",
                  test_name, static_cast<long> (res), err, ESPIPE);
          ret = 1;
        }

      char_dev.close ();
      dev.close ();
    }
#endif // !defined(OS_USE_SEMIHOSTING_SYSCALLS)

    if (ret == 0)
      {
        // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
        printf ("%s - block devices ok\n", test_name);
      }
    return ret;
  }

  // --------------------------------------------------------------------------

  // Check the result and `errno` of the previous call; return 1 if wrong.
  int
  check_errno (const char* what, bool is_ok, int expected)
  {
    int err = errno;
    if (is_ok && err == expected)
      {
        return 0;
      }
    // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
    printf ("%s - errno, %s: %s, errno %d, expected %d\n", test_name, what,
            is_ok ? "correct result" : "wrong result", err, expected);
    return 1;
  }

  int
  test_errno (void)
  {
    int failed = 0;
    char buf[sim_block_impl::block_size]{};

    posix::file_descriptors_manager fdm{ 2 };
    posix::block_device_implementable<sim_block_impl> dev{ "sim-block" };

    // No device, and no file system.
    errno = 0;
    failed += check_errno ("open(), no file system",
                           posix::open ("/nowhere/a", 0) == nullptr, ENOENT);
    errno = 0;
    failed += check_errno ("opendir(), no file system",
                           posix::opendir ("/nowhere/a") == nullptr, ENOENT);
    errno = 0;
    failed
        += check_errno ("opendir() of a device",
                        posix::opendir ("/dev/sim-block") == nullptr, ENOTDIR);

    // Successful calls must not change `errno`; the value is arbitrary.
    errno = EDOM;
    posix::io* io = posix::open ("/dev/sim-block", 0);
    failed += check_errno ("open()", io == &dev, EDOM);
    const int fd = dev.file_descriptor ();

    errno = EDOM;
    failed += check_errno ("write()", dev.write (buf, sizeof (buf)) > 0, EDOM);
    errno = EDOM;
    failed += check_errno ("lseek()", dev.lseek (0, SEEK_SET) == 0, EDOM);
    errno = EDOM;
    failed += check_errno ("read()", dev.read (buf, sizeof (buf)) > 0, EDOM);
    errno = EDOM;
    std::size_t block_size = 0;
    failed += check_errno (
        "ioctl()", dev.ioctl (static_cast<int> (BLKSSZGET), &block_size) == 0,
        EDOM);

    {
      sim_fs fs{ "fs", dev };
      errno = EDOM;
      failed += check_errno ("mount()", fs.mount ("/ram") == 0, EDOM);
      errno = EDOM;
      failed += check_errno ("mkdir()", posix::mkdir ("/ram/a", 0) == 0, EDOM);
      errno = EDOM;
      failed += check_errno ("unlink()", posix::unlink ("/ram/a") == 0, EDOM);
      errno = EDOM;
      posix::io* f = posix::open ("/ram/f", 0);
      failed += check_errno ("open() of a file", f != nullptr, EDOM);
      if (f != nullptr)
        {
          errno = EDOM;
          failed += check_errno ("close() of a file", f->close () == 0, EDOM);
        }
      fs.deallocate_files<sim_file> ();
      errno = EDOM;
      failed += check_errno ("umount()", fs.umount () == 0, EDOM);
    }

    {
      errno = EDOM;
      void* volatile mem = std::malloc (8);
      failed += check_errno ("malloc()", mem != nullptr, EDOM);
      errno = EDOM;
      mem = std::realloc (mem, 16);
      failed += check_errno ("realloc()", mem != nullptr, EDOM);
      std::free (mem);
      errno = EDOM;
      mem = std::calloc (2, 8);
      failed += check_errno ("calloc()", mem != nullptr, EDOM);
      std::free (mem);
    }

    // The descriptors that are not sockets.
    errno = 0;
    failed += check_errno (
        "socket(), not a socket",
        posix::file_descriptors_manager::socket (fd) == nullptr, ENOTSOCK);
    for (int invalid : { -1, 99 })
      {
        errno = 0;
        failed += check_errno (
            "socket(), invalid descriptor",
            posix::file_descriptors_manager::socket (invalid) == nullptr,
            EBADF);
      }

#if !defined(OS_USE_SEMIHOSTING_SYSCALLS)
    errno = 0;
    failed += check_errno ("__posix_bind(), not a socket",
                           __posix_bind (fd, nullptr, 0) == -1, ENOTSOCK);
    errno = 0;
    failed += check_errno ("__posix_bind(), invalid descriptor",
                           __posix_bind (99, nullptr, 0) == -1, EBADF);
    errno = 0;
    failed += check_errno ("__posix_sockatmark(), not a socket",
                           __posix_sockatmark (fd) == -1, ENOTTY);

    errno = 0;
    failed += check_errno ("__posix_tcdrain(), not a terminal",
                           __posix_tcdrain (fd) == -1, ENOTTY);
    errno = 0;
    failed += check_errno ("__posix_tcgetattr(), not a terminal",
                           __posix_tcgetattr (fd, nullptr) == -1, ENOTTY);
    errno = 0;
    failed += check_errno ("__posix_tcsetattr(), not a terminal",
                           __posix_tcsetattr (fd, 0, nullptr) == -1, ENOTTY);
    errno = 0;
    failed += check_errno ("__posix_tcflush(), not a terminal",
                           __posix_tcflush (fd, 0) == -1, ENOTTY);
    errno = 0;
    failed += check_errno ("__posix_tcsendbreak(), not a terminal",
                           __posix_tcsendbreak (fd, 0) == -1, ENOTTY);

    errno = EDOM;
    failed
        += check_errno ("__posix_isatty (0)", __posix_isatty (0) == 1, EDOM);
    errno = 0;
    failed += check_errno ("__posix_isatty(), not a terminal",
                           __posix_isatty (fd) == 0, ENOTTY);
    for (int invalid : { -1, 99 })
      {
        errno = 0;
        failed += check_errno ("__posix_isatty(), invalid descriptor",
                               __posix_isatty (invalid) == 0, EBADF);
      }
#endif // !defined(OS_USE_SEMIHOSTING_SYSCALLS)

    errno = EDOM;
    failed += check_errno (
        "__posix_readdir_r()",
        __posix_readdir_r (nullptr, nullptr, nullptr) == ENOSYS, EDOM);

    errno = EDOM;
    failed += check_errno ("close()", dev.close () == 0, EDOM);

    if (failed == 0)
      {
        // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
        printf ("%s - errno ok\n", test_name);
      }
    return failed;
  }

  // --------------------------------------------------------------------------

  bool
  is_same (const char* s1, const char* s2)
  {
    if (s1 == nullptr || s2 == nullptr)
      {
        return s1 == s2;
      }
    // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
    return std::strcmp (s1, s2) == 0;
  }

  const char*
  printable (const char* str)
  {
    return (str != nullptr) ? str : "(null)";
  }

  int
  test_file_systems (void)
  {
    int ret = 0;

    posix::block_device_implementable<sim_block_impl> dev{ "sim-block" };
    sim_fs fs0{ "fs0", dev };
    sim_fs fs1{ "fs1", dev };
    sim_fs fs2{ "fs2", dev };
    sim_fs fs3{ "fs3", dev };
    sim_fs* const all[] = { &fs0, &fs1, &fs2, &fs3 };

    // Two mount points with a common prefix, with and without a trailing
    // separator, and a nested one.
    int res = fs0.mount ("/ram") + fs1.mount ("/ramdisk/")
              + fs2.mount ("/ram/sub");
    if (res != 0)
      {
        // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
        printf ("%s - mount() failed\n", test_name);
        ret = 1;
      }

    // The longest mount point is used, and it must end at a separator.
    const lookup_case lookups[] = {
      { "/ram/a", 0, "/a" },
      { "/ram//a/b", 0, "/a/b" },
      { "/ram/", 0, "/" },
      { "/ram", 0, "/" },
      { "/ramdisk/a", 1, "/a" },
      { "/ramdisk", 1, "/" },
      { "/ram/sub/a", 2, "/a" },
      { "/ram/sub", 2, "/" },
      { "/ram/subway", 0, "/subway" },
      { "/rams/a", -1, "/rams/a" },
      { "/r", -1, "/r" },
    };
    for (auto&& c : lookups)
      {
        const char* path = c.path;
        posix::file_system* fs = posix::file_system::identify_mounted (&path);
        posix::file_system* expected = (c.index >= 0) ? all[c.index] : nullptr;
        if (fs != expected || !is_same (path, c.adjusted))
          {
            // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
            printf ("%s - lookup of '%s': found %s, expected %s, path '%s', "
                    "expected '%s'\n",
                    test_name, c.path, (fs != nullptr) ? fs->name () : "none",
                    (expected != nullptr) ? expected->name () : "none", path,
                    c.adjusted);
            ret = 1;
          }
      }

    // A file cannot be renamed to another file system.
    const rename_case renames[] = {
      { "/ram/a", "/ram/b", 0, 0, "/a", "/b" },
      { "/ram/a", "/ram//d/b", 0, 0, "/a", "/d/b" },
      { "/ram/a", "/ramdisk/b", -1, EXDEV, nullptr, nullptr },
      { "/ramdisk/a", "/ram/b", -1, EXDEV, nullptr, nullptr },
      { "/ram/a", "/ram/sub/b", -1, EXDEV, nullptr, nullptr },
      { "/ram/a", "/b", -1, ENOENT, nullptr, nullptr },
      { "/a", "/ram/b", -1, ENOENT, nullptr, nullptr },
    };
    for (auto&& c : renames)
      {
        for (auto* fs : all)
          {
            fs->impl ().existing_name = nullptr;
            fs->impl ().new_name = nullptr;
          }
        errno = 0;
        res = posix::rename (c.existing_name, c.new_name);
        int err = errno;

        bool is_ok = (res == ((c.index >= 0) ? 0 : -1)) && err == c.error;
        const char* existing_name = nullptr;
        const char* new_name = nullptr;
        for (int i = 0; i < 4; ++i)
          {
            sim_fs_impl& impl = all[i]->impl ();
            if (impl.existing_name != nullptr)
              {
                existing_name = impl.existing_name;
                new_name = impl.new_name;
                is_ok = is_ok && i == c.index;
              }
          }
        if (!is_ok || !is_same (existing_name, c.adjusted_existing)
            || !is_same (new_name, c.adjusted_new))
          {
            // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
            printf ("%s - rename ('%s', '%s'): returned %d, errno %d, "
                    "expected %d, renamed '%s' to '%s'\n",
                    test_name, c.existing_name, c.new_name, res, err, c.error,
                    printable (existing_name), printable (new_name));
            ret = 1;
          }
      }

    // With a null pointer, the times are set to the current time.
    for (int i = 0; i < 2; ++i)
      {
        sim_fs_impl& impl = fs0.impl ();
        impl.access_time = 0;
        impl.modification_time = 0;

        const std::time_t before = std::time (nullptr);
        errno = 0;
        res = (i == 0) ? posix::utime ("/ram/a", nullptr)
                       : fs0.utime ("/a", nullptr);
        int err = errno;
        const std::time_t after = std::time (nullptr);

        if (res != 0 || impl.access_time < before || impl.access_time > after
            || impl.access_time != impl.modification_time)
          {
            // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
            printf ("%s - utime() %d: returned %d, errno %d, times %ld and "
                    "%ld, expected %ld\n",
                    test_name, i, res, err,
                    static_cast<long> (impl.access_time),
                    static_cast<long> (impl.modification_time),
                    static_cast<long> (before));
            ret = 1;
          }
      }

    {
      /* struct */ utimbuf times{};
      times.actime = 1;
      times.modtime = 2;
      res = posix::utime ("/ram/a", &times);
      if (res != 0 || fs0.impl ().access_time != 1
          || fs0.impl ().modification_time != 2)
        {
          // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
          printf ("%s - utime(): returned %d, expected 0\n", test_name, res);
          ret = 1;
        }
    }

    // If umount() fails, the file system remains mounted.
    {
      fs3.mount ("/");
      const char* path = "/x";

      errno = 0;
      res = fs3.umount ();
      int err = errno;
      bool is_mounted = posix::file_system::identify_mounted (&path) == &fs3;
      if (res != -1 || err != EBUSY || !is_mounted
          || !is_same (fs3.mounted_path (), "/"))
        {
          // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
          printf ("%s - umount() of the root, busy: returned %d, errno %d, "
                  "expected %d, %s\n",
                  test_name, res, err, EBUSY,
                  is_mounted ? "mounted" : "not mounted");
          ret = 1;
        }

      for (int i = 0; i < 2; ++i)
        {
          // First the device is not opened, then the implementation fails.
          const bool is_closed = (i == 0);
          const int expected = is_closed ? EBADF : EIO;
          dev.impl ().is_opened = !is_closed;
          fs0.impl ().umount_error = EIO;

          errno = 0;
          res = fs0.umount ();
          err = errno;

          path = "/ram/x";
          is_mounted = posix::file_system::identify_mounted (&path) == &fs0;
          if (res != -1 || err != expected || !is_mounted
              || !is_same (fs0.mounted_path (), "/ram"))
            {
              // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
              printf ("%s - umount(), %s: returned %d, errno %d, expected "
                      "%d, %s\n",
                      test_name, is_closed ? "device closed" : "error", res,
                      err, expected, is_mounted ? "mounted" : "not mounted");
              ret = 1;
            }
        }
      fs0.impl ().umount_error = 0;
    }

    // If there are no more file descriptors, the file is closed, and its
    // object is reused.
    {
      posix::file_descriptors_manager fdm{ 1 };

      posix::io* f1 = posix::open ("/ram/f1", 0);
      errno = 0;
      posix::io* f2 = posix::open ("/ram/f2", 0);
      int err = errno;
      posix::io* f3 = posix::open ("/ram/f3", 0);
      if (f1 == nullptr || f2 != nullptr || f3 != nullptr || err != EMFILE
          || sim_file_impl::opened != 1 || sim_file_impl::objects != 2)
        {
          // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
          printf ("%s - open(), no more descriptors: returned %p, %p, and "
                  "%p, expected null for the last two, errno %d, %d opened, "
                  "expected 1, %d objects, expected 2\n",
                  test_name, static_cast<void*> (f1), static_cast<void*> (f2),
                  static_cast<void*> (f3), err, sim_file_impl::opened,
                  sim_file_impl::objects);
          ret = 1;
        }
      if (f1 != nullptr)
        {
          f1->close ();
        }
      fs0.deallocate_files<sim_file> ();
      if (sim_file_impl::objects != 0)
        {
          // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
          printf ("%s - open(), no more descriptors: %d objects lost\n",
                  test_name, sim_file_impl::objects);
          ret = 1;
        }
    }

    // The root must be the last.
    for (auto* fs : all)
      {
        res = fs->umount ();
        if (res != 0 || fs->mounted_path () != nullptr)
          {
            // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
            printf ("%s - umount() of %s: returned %d, expected 0\n",
                    test_name, fs->name (), res);
            ret = 1;
          }
      }
    const char* path = "/ram/x";
    if (posix::file_system::identify_mounted (&path) != nullptr)
      {
        // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
        printf ("%s - umount(): still mounted\n", test_name);
        ret = 1;
      }

    if (ret == 0)
      {
        // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
        printf ("%s - file systems ok\n", test_name);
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

  if (test_block_devices () != 0)
    {
      return 1;
    }

  if (test_errno () != 0)
    {
      return 1;
    }

  if (test_file_systems () != 0)
    {
      return 1;
    }

  // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
  printf ("\n%s - done\n", test_name);

  return 0;
}

// ----------------------------------------------------------------------------
