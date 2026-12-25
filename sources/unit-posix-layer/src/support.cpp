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
 * The functions shared by the test suites.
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

// Add milliseconds to a time.
void
add_ms (timespec& t, long ms)
{
  t.tv_sec += ms / 1000;
  t.tv_nsec += (ms % 1000) * 1000000;
  if (t.tv_nsec >= 1000000000)
    {
      t.tv_nsec -= 1000000000;
      ++t.tv_sec;
    }
}

// The difference between two times, in milliseconds.
long
diff_ms (const timespec& a, const timespec& b)
{
  return static_cast<long> ((a.tv_sec - b.tv_sec) * 1000
                            + (a.tv_nsec - b.tv_nsec) / 1000000);
}

void
fails_with (mt::test_case& t, bool is_failed, int error, const char* what,
            const mt::reflection::source_location& sl)
{
  const int err = errno;
  t.expect (is_failed, sl) << what << ", failed";
  t.expect (mt::eq (err, error), sl) << what << ", errno";
}

void
errno_is (mt::test_case& t, bool is_ok, int error, const char* what,
          const mt::reflection::source_location& sl)
{
  const int err = errno;
  t.expect (is_ok, sl) << what << ", result";
  t.expect (mt::eq (err, error), sl) << what << ", errno";
}

int
current_priority (void)
{
  int policy = 0;
  sched_param param{};
  pthread_getschedparam (pthread_self (), &policy, &param);
  return param.sched_priority;
}

std::size_t
allocated_bytes (void)
{
#if defined(OS_IS_CROSS_BUILD)
  return estd::pmr::get_default_resource ()->allocated_bytes ();
#else
  return 0;
#endif // defined(OS_IS_CROSS_BUILD)
}

saved_realtime::saved_realtime ()
{
  clock_gettime (CLOCK_REALTIME, &realtime_);
  clock_gettime (CLOCK_MONOTONIC, &monotonic_);
}

saved_realtime::~saved_realtime ()
{
  timespec now{};
  clock_gettime (CLOCK_MONOTONIC, &now);
  add_ms (realtime_, diff_ms (now, monotonic_));
  clock_settime (CLOCK_REALTIME, &realtime_);
}

alignas (8) unsigned char test_stacks[3][test_stack_size_bytes];

pthread_t
create_thread_at (mt::test_case& t, int priority, void* (*func) (void*),
                  void* arg, void* stack)
{
  pthread_attr_t attr;
  pthread_attr_init (&attr);
  pthread_attr_setinheritsched (&attr, PTHREAD_EXPLICIT_SCHED);
  sched_param param{};
  param.sched_priority = priority;
  pthread_attr_setschedparam (&attr, &param);
  if (stack != nullptr)
    {
      pthread_attr_setstack (&attr, stack, test_stack_size_bytes);
    }
  pthread_t th{};
  int res = pthread_create (&th, &attr, func, arg);
  pthread_attr_destroy (&attr);

  // A thread which was not created would make the checks of the caller
  // meaningless.
  t.expect (mt::eq (res, 0)) << "create a thread at a priority";
  return th;
}

// ----------------------------------------------------------------------------
