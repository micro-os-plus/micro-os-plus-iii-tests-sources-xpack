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
 * The implementation of the simulated devices, sockets, and file systems.
 */

// ----------------------------------------------------------------------------

#include "simulated-devices.h"

#include <cerrno>
#include <cstring>
#include <limits>

// ----------------------------------------------------------------------------

#if defined(__clang__) // Clang only.
#pragma clang diagnostic ignored "-Wc++98-compat"
#pragma clang diagnostic ignored "-Wunsafe-buffer-usage"
#if (__clang_major__ >= 20)
#pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
#endif // (__clang_major__ >= 20)
#pragma clang diagnostic ignored "-Wunused-parameter"
#elif defined(__GNUC__) // GCC only, since Clang is handled above.
#pragma GCC diagnostic ignored "-Wunused-parameter"
#endif // defined(__clang__)

// ----------------------------------------------------------------------------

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

// ----------------------------------------------------------------------------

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
sim_block_impl::do_read_block (void* buf, posix::block_device::blknum_t blknum,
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

// ----------------------------------------------------------------------------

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
sim_socket_impl::do_getsockopt (int level, int option_name, void* option_value,
                                socklen_t* option_len)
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
                                const void* option_value, socklen_t option_len)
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

sim_file_impl::sim_file_impl (posix::file_system& fs) : posix::file_impl{ fs }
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

// ----------------------------------------------------------------------------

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

// ----------------------------------------------------------------------------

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

// ----------------------------------------------------------------------------
