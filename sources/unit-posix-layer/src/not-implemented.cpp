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
 * Functional tests of the functions which are declared, but are not
 * implemented.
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
  void
  check_not_implemented (mt::suite& ts)
  {
    // Functions declared by the headers, but not implemented, must fail with
    // ENOSYS, rather than pretend to succeed, or be missing at link time.
    // These are the memory locks.
    ts.test ("Memory locks", [] (auto& t)
      {
        int memory = 0;

        errno = 0;
        fails_with (t, mlock (&memory, sizeof (memory)) == -1, ENOSYS,
                    "mlock");
        errno = 0;
        fails_with (t, munlock (&memory, sizeof (memory)) == -1, ENOSYS,
                    "munlock");
        errno = 0;
        fails_with (t, mlockall (MCL_CURRENT | MCL_FUTURE) == -1, ENOSYS,
                    "mlockall");
        errno = 0;
        fails_with (t, munlockall () == -1, ENOSYS, "munlockall");
      });

    // As above, for the named semaphores.
    ts.test ("Named semaphores", [] (auto& t)
      {
        errno = 0;
        fails_with (t, sem_open ("/s", O_CREAT, 0600, 1) == SEM_FAILED, ENOSYS,
                    "sem_open");
        errno = 0;
        fails_with (t, sem_close (nullptr) == -1, ENOSYS, "sem_close");
        errno = 0;
        fails_with (t, sem_unlink ("/s") == -1, ENOSYS, "sem_unlink");
      });

    // As above, for the message queues. A helper checks the result and errno
    // of each function.
    ts.test ("Message queues", [] (auto& t)
      {
        char msg[4] = {};
        mq_attr attr{};
        timespec abstime{};
        sigevent none{};
        none.sigev_notify = SIGEV_NONE;
        const mqd_t q = static_cast<mqd_t> (-1);
        auto stub = [&t] (char const* name, long result)
          {
            fails_with (t, result == -1, ENOSYS, name);
            errno = 0;
          };
        errno = 0;
        stub ("mq_open",
              static_cast<long> (mq_open ("/q", O_CREAT, 0600, &attr)));
        stub ("mq_close", mq_close (q));
        stub ("mq_unlink", mq_unlink ("/q"));
        stub ("mq_getattr", mq_getattr (q, &attr));
        stub ("mq_setattr", mq_setattr (q, &attr, nullptr));
        stub ("mq_send", mq_send (q, msg, sizeof (msg), 0));
        stub ("mq_receive",
              static_cast<long> (mq_receive (q, msg, sizeof (msg), nullptr)));
        stub ("mq_timedsend",
              mq_timedsend (q, msg, sizeof (msg), 0, &abstime));
        stub ("mq_timedreceive",
              static_cast<long> (
                  mq_timedreceive (q, msg, sizeof (msg), nullptr, &abstime)));
        stub ("mq_notify", mq_notify (q, &none));
      });
  }

  mt::static_suite ts_not_implemented{ "Not implemented", tr,
                                       check_not_implemented };
} // namespace

// ----------------------------------------------------------------------------
