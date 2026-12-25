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
 * Functional tests of the file functions which POSIX requires to be
 * cancellation points.
 */

// ----------------------------------------------------------------------------

#include "test-unit-posix-layer.h"

namespace mt = micro_os_plus::micro_test_plus;

// ----------------------------------------------------------------------------

#if defined(__GNUC__) // Both GCC and Clang, since Clang defines it too.
#pragma GCC diagnostic ignored "-Waggregate-return"
#if !defined(__clang__) // GCC only.
// The casts are needed where the types have other sizes (32-bit targets).
#pragma GCC diagnostic ignored "-Wuseless-cast"
#endif // !defined(__clang__)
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
  volatile int cancel_stage = 0;

#if !defined(OS_IS_CROSS_BUILD)

  void
  wait_stage (int stage)
  {
    while (cancel_stage != stage)
      {
        rtos::sysclock.sleep_for (1);
      }
    // Let the thread block.
    rtos::sysclock.sleep_for (10);
  }

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wpadded"

  // A character device whose reads wait until a character is sent.
  class waiting_impl : public posix::char_device_impl
  {
  public:
    rtos::semaphore_binary ready{ "rdy", 0 };
    bool opened = false;

    virtual bool
    do_is_opened (void) override
    {
      return opened;
    }

    virtual bool
    do_is_connected (void) override
    {
      return opened;
    }

    virtual int
    do_vopen (const char*, int, std::va_list) override
    {
      opened = true;
      return 0;
    }

    virtual int
    do_close (void) override
    {
      opened = false;
      return 0;
    }

    virtual ssize_t
    do_read (void* buf, std::size_t) override
    {
      if (ready.wait () == EINTR)
        {
          errno = EINTR;
          return -1;
        }
      *static_cast<char*> (buf) = 'x';
      return 1;
    }

    virtual ssize_t
    do_write (const void*, std::size_t nbyte) override
    {
      return static_cast<ssize_t> (nbyte);
    }

    virtual int
    do_vioctl (int, std::va_list) override
    {
      return 0;
    }

    virtual void
    do_sync (void) override
    {
    }
  };

#pragma GCC diagnostic pop

  void*
  blocked_read_thread (void* arg)
  {
    char ch = 0;
    cancel_stage = 1;
    __posix_cancellable_read (*static_cast<int*> (arg), &ch, 1);
    cancel_stage = 2;
    return nullptr;
  }

#endif // !defined(OS_IS_CROSS_BUILD)

  // --------------------------------------------------------------------------

  // The file functions, with a request pending; `arg` selects one.
  void*
  pending_file_thread (void* arg)
  {
    pthread_cancel (pthread_self ());

    // In this implementation, neither stdio nor the functions used by it are
    // cancellation points.
    printf ("%s", "");
    fflush (stdout);
    cancel_stage = 1;

#if defined(OS_IS_CROSS_BUILD)
    switch (reinterpret_cast<std::intptr_t> (arg))
      {
      case 0:
        open ("none", O_RDONLY);
        break;
      case 1:
        close (-1);
        break;
      case 2:
        read (-1, nullptr, 0);
        break;
      case 3:
        write (-1, nullptr, 0);
        break;
      case 4:
        fsync (-1);
        break;
      default:
        fdatasync (-1);
        break;
      }
#else
    switch (reinterpret_cast<std::intptr_t> (arg))
      {
      case 0:
        __posix_cancellable_open ("none", O_RDONLY);
        break;
      case 1:
        __posix_cancellable_close (-1);
        break;
      case 2:
        __posix_cancellable_read (-1, nullptr, 0);
        break;
      case 3:
        __posix_cancellable_write (-1, nullptr, 0);
        break;
      case 4:
        __posix_cancellable_fsync (-1);
        break;
      default:
        __posix_cancellable_fdatasync (-1);
        break;
      }
#endif // defined(OS_IS_CROSS_BUILD)

    cancel_stage = 2;
    return nullptr;
  }

  void
  check_pending (mt::test_case& t, std::intptr_t index)
  {
    pthread_t th;
    void* res = nullptr;
    cancel_stage = 0;
    pthread_create (&th, nullptr, pending_file_thread,
                    reinterpret_cast<void*> (index));
    pthread_join (th, &res);
    // The pending request must be acted upon by the file function itself.
    t.expect (res == PTHREAD_CANCELED) << "cancelled";
    // Stage 2 is stored after the call, so the value 1 proves that the thread
    // never returned from it, and that printf() and fflush() did not cancel it
    // earlier.
    t.expect (mt::eq (cancel_stage, 1)) << "in the function";
  }

  // --------------------------------------------------------------------------

  void
  check_cancellation_files (mt::suite& ts)
  {
    const char* const names[] = { "open()",  "close()", "read()",
                                  "write()", "fsync()", "fdatasync()" };
    std::intptr_t index = 0;
    for (const char* name : names)
      {
        // POSIX requires these functions to be cancellation points. One thread
        // for each function requests its own cancellation, and then calls it
        // with arguments which would fail; the thread must terminate inside
        // the call.
        ts.test (name, check_pending, index);
        ++index;
      }

#if !defined(OS_IS_CROSS_BUILD)
    // A request must also interrupt a thread which is already blocked in a
    // file function. A character device which blocks on a semaphore is read by
    // a thread, which is then cancelled.
    ts.test ("Blocked read()", [] (auto& t)
      {
        pthread_t th;
        void* res = nullptr;
        posix::file_descriptors_manager fdm{ 1 };
        posix::char_device_implementable<waiting_impl> dev{ "waiting" };
        int fd = __posix_cancellable_open ("/dev/waiting", O_RDONLY);
        // Without the descriptor, the following steps are meaningless.
        t.require (mt::ge (fd, 0)) << "open the device";

        cancel_stage = 0;
        pthread_create (&th, nullptr, blocked_read_thread, &fd);
        wait_stage (1);
        pthread_cancel (th);
        // Without the interruption, the read remains blocked; release it, so
        // that the test ends.
        rtos::sysclock.sleep_for (2);
        dev.impl ().ready.post ();
        pthread_join (th, &res);
        dev.impl ().ready.reset ();
        int res_close = __posix_cancellable_close (fd);

        // The thread was cancelled, not released by the post of the semaphore.
        t.expect (res == PTHREAD_CANCELED) << "blocked read cancelled";
        t.expect (mt::eq (cancel_stage, 1)) << "in the function";
        t.expect (mt::eq (res_close, 0)) << "close the device";
      });
#endif // !defined(OS_IS_CROSS_BUILD)
  }

  mt::static_suite ts_cancellation_files{ "Cancellation - file functions", tr,
                                          check_cancellation_files };
} // namespace

// ----------------------------------------------------------------------------
