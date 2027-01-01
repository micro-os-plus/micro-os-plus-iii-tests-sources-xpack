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

// ----------------------------------------------------------------------------

#ifndef TEST_UNIT_POSIX_LAYER_H_
#define TEST_UNIT_POSIX_LAYER_H_

// ----------------------------------------------------------------------------

// All the headers used by the tests are included here, since their order
// matters; the test files include only this header.

// The results, the states, and the priorities of the RTOS are unnamed
// enumerations; GCC warns when the framework writes them as integers.
#pragma GCC diagnostic push
#if defined(__GNUC__) && !defined(__clang__) // GCC only.
#pragma GCC diagnostic ignored "-Wsign-promo"
#endif // defined(__GNUC__) && !defined(__clang__)
#include "micro-os-plus/micro-test-plus.h"
#pragma GCC diagnostic pop

#include <cmsis-plus/rtos/os.h>
// After os.h, which it needs.
#include <cmsis-plus/estd/memory_resource>
#include <cmsis-plus/posix-layer/internal.h>

#include <cerrno>
#include <climits>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <new>

#include <sched.h>
#include <semaphore.h>
#include <signal.h>
#if defined(OS_IS_CROSS_BUILD)
#include <mqueue.h>
#endif // defined(OS_IS_CROSS_BUILD)
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/utsname.h>
#include <time.h>

#if defined(OS_IS_CROSS_BUILD)
// The headers of the layer define the standard names; the xcdl component of
// the test depends on the one with their folder.
#include <pthread.h>

#include <cmsis-plus/posix-layer/time.h>
#include <unistd.h>

#include <sys/time.h>
#else
// On a host, the C library defines the standard names, so they are mapped
// to the prefixed ones, with a header which must come after all the system
// headers.
#include <cmsis-plus/posix-layer/redefinitions.h>

#include <cmsis-plus/posix-io/char-device.h>
#include <cmsis-plus/posix-io/file-descriptors-manager.h>
#include <cmsis-plus/posix-io/types.h>
#endif // defined(OS_IS_CROSS_BUILD)

#pragma GCC diagnostic push
#if defined(__clang__) // Clang only.
#pragma clang diagnostic ignored "-Wc++98-compat"
#endif // defined(__clang__)

// ----------------------------------------------------------------------------

/**
 * @brief The test runner.
 *
 * @details
 * It is defined in `main.cpp`; the files with test suites register them
 * with it.
 */
extern micro_os_plus::micro_test_plus::runner tr;

// ----------------------------------------------------------------------------

/**
 * @brief The ticks added to the delays and to the timeouts of the tests.
 *
 * @details
 * QEMU, and a loaded host, may delay a tick, or deliver two in a row, so a
 * thread may not do in time what a test expects. The value is zero on the
 * physical boards, where the timings are exactly those written in the
 * tests.
 */
constexpr os::rtos::clock::duration_t extra_ticks
    = OS_INTEGER_TEST_EXTRA_TICKS;

/**
 * @brief True on the physical boards, where the timings must be strict.
 *
 * @details
 * It selects between the strict limit of an elapsed time, and the one that
 * also tolerates the stalls of QEMU and of a loaded host.
 */
constexpr bool has_strict_timing = (extra_ticks == 0);

/**
 * @brief The longest accepted delay after a deadline, in milliseconds.
 *
 * @details
 * On the physical boards, one tick for the rounding of the duration, and
 * the longest stall. Otherwise, it only shows that the wait did not last
 * much longer than requested.
 */
constexpr long max_late_ms
    = has_strict_timing
          ? static_cast<long> ((1 + OS_INTEGER_TEST_STALL_TICKS) * 1000
                               / os::rtos::clock_systick::frequency_hz)
          : 180;

/**
 * @brief Add milliseconds to a time.
 *
 * @param [in,out] t The time.
 * @param [in] ms The number of milliseconds, not negative.
 *
 * @details
 * The nanoseconds of the result are less than one second.
 */
void
add_ms (timespec& t, long ms);

/**
 * @brief Subtract two times.
 *
 * @param [in] a The later time.
 * @param [in] b The earlier time.
 *
 * @return The difference, in milliseconds.
 *
 * @details
 * The result is negative if the first time is the earlier one.
 */
long
diff_ms (const timespec& a, const timespec& b);

/**
 * @brief Check that the previous call failed, and set `errno`.
 *
 * @param [in] t The test case.
 * @param [in] is_failed The call returned the value which tells an error.
 * @param [in] error The expected value of `errno`.
 * @param [in] what The description of the call.
 * @param [in] sl The location of the check.
 *
 * @details
 * The call is made in the argument, so `errno` is read immediately after it,
 * before any check can change it.
 */
void
fails_with (
    micro_os_plus::micro_test_plus::test_case& t, bool is_failed, int error,
    const char* what,
    const micro_os_plus::micro_test_plus::reflection::source_location& sl
    = micro_os_plus::micro_test_plus::reflection::source_location::current ());

/**
 * @brief Check the result of the previous call, and the value of `errno`.
 *
 * @param [in] t The test case.
 * @param [in] is_ok The call returned the expected value.
 * @param [in] error The expected value of `errno`.
 * @param [in] what The description of the call.
 * @param [in] sl The location of the check.
 *
 * @details
 * It is similar to `fails_with()`, for the calls which do not return an
 * error.
 */
void
errno_is (
    micro_os_plus::micro_test_plus::test_case& t, bool is_ok, int error,
    const char* what,
    const micro_os_plus::micro_test_plus::reflection::source_location& sl
    = micro_os_plus::micro_test_plus::reflection::source_location::current ());

/**
 * @brief Get the priority of the current thread.
 *
 * @return The priority, as known by the POSIX functions.
 *
 * @details
 * The threads of the tests are created relative to this priority.
 */
int
current_priority (void);

/**
 * @brief The size of the stacks available to the tests, in bytes.
 *
 * @details
 * It is the default size of the port.
 */
constexpr std::size_t test_stack_size_bytes
    = os::rtos::port::stack::default_size_bytes;

/**
 * @brief Stacks for the tests with several threads at a time.
 *
 * @details
 * Such tests would otherwise need more system memory than some platforms
 * have. They are shared by all the test suites, which run one at a time.
 */
extern unsigned char test_stacks[3][test_stack_size_bytes];

/**
 * @brief Create a thread with a given priority.
 *
 * @param [in] t The test case, which checks that the thread is created.
 * @param [in] priority The priority of the thread.
 * @param [in] func The function of the thread.
 * @param [in] arg The argument of the function.
 * @param [in] stack One of the `test_stacks`, or a null pointer, for a stack
 *  allocated by the system.
 *
 * @return The identifier of the thread.
 *
 * @details
 * The other attributes have their default values. If the thread has a higher
 * priority than the current one, it runs before this function returns.
 */
pthread_t
create_thread_at (micro_os_plus::micro_test_plus::test_case& t, int priority,
                  void* (*func) (void*), void* arg, void* stack = nullptr);

/**
 * @brief Get the number of the bytes allocated by the system.
 *
 * @return The number of bytes; always zero on a host.
 *
 * @details
 * It is used to check that the memory is released. On a host, the system
 * allocator does not count the bytes. A check may allocate memory, so do not
 * make any between the two readings.
 */
std::size_t
allocated_bytes (void);

/**
 * @brief Restores the time of the day.
 *
 * @details
 * The constructor reads the realtime clock, and the destructor sets it back,
 * advanced with the time which passed on the monotonic clock. The tests
 * which set the realtime clock define an object of this class first.
 */
class saved_realtime
{
public:
  /**
   * @brief Read the clocks.
   *
   * @details
   * Both the realtime and the monotonic clocks are read.
   */
  saved_realtime ();

  /**
   * @cond ignore
   */
  saved_realtime (const saved_realtime&) = delete;
  saved_realtime (saved_realtime&&) = delete;
  saved_realtime&
  operator= (const saved_realtime&)
      = delete;
  saved_realtime&
  operator= (saved_realtime&&)
      = delete;
  /**
   * @endcond
   */

  /**
   * @brief Set the realtime clock back.
   *
   * @details
   * The precision is that of the monotonic clock.
   */
  ~saved_realtime ();

private:
  /**
   * @brief The time of the day when the object was constructed.
   *
   * @details
   * It is read from the realtime clock.
   */
  timespec realtime_{};

  /**
   * @brief The monotonic time when the object was constructed.
   *
   * @details
   * It is used to compute the time which passed.
   */
  timespec monotonic_{};
};

// ----------------------------------------------------------------------------

#pragma GCC diagnostic pop

// ----------------------------------------------------------------------------

#endif // TEST_UNIT_POSIX_LAYER_H_

// ----------------------------------------------------------------------------
