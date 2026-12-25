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
 * Simulated devices, sockets, and file systems, to test the POSIX I/O
 * classes without any hardware.
 */

// ----------------------------------------------------------------------------

#ifndef SIMULATED_DEVICES_H_
#define SIMULATED_DEVICES_H_

// ----------------------------------------------------------------------------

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

#include <cstdarg>
#include <cstddef>
#include <ctime>

// ----------------------------------------------------------------------------

#pragma GCC diagnostic push
#if defined(__clang__) // Clang only.
#pragma clang diagnostic ignored "-Wc++98-compat"
#pragma clang diagnostic ignored "-Wpadded"
#elif defined(__GNUC__) // GCC only, since Clang is handled above.
#pragma GCC diagnostic ignored "-Wpadded"
#endif // defined(__clang__)

// ----------------------------------------------------------------------------

namespace posix = os::posix;

// The size of the data of the simulated devices, in bytes.
constexpr std::size_t device_size = 32;

// ----------------------------------------------------------------------------

// A device that accepts a limited number of bytes in each call, and in
// total; when it is full, it returns an error, or zero.
class sim_char_impl : public posix::char_device_impl
{
public:
  sim_char_impl (std::size_t call_limit, std::size_t capacity, bool is_error);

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
  do_accept (/* struct */ sockaddr* address, socklen_t* address_len) override;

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

// ----------------------------------------------------------------------------

#pragma GCC diagnostic pop

// ----------------------------------------------------------------------------

#endif // SIMULATED_DEVICES_H_

// ----------------------------------------------------------------------------
