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

#ifndef TEST_UNIT_CPP_API_H_
#define TEST_UNIT_CPP_API_H_

// ----------------------------------------------------------------------------

// The results, the states, and the priorities of the RTOS are unnamed
// enumerations; GCC warns when the framework writes them as integers.
#pragma GCC diagnostic push
#if defined(__GNUC__) && !defined(__clang__) // GCC only.
#pragma GCC diagnostic ignored "-Wsign-promo"
#endif // defined(__GNUC__) && !defined(__clang__)
#include "micro-os-plus/micro-test-plus.h"
#pragma GCC diagnostic pop

#include <cmsis-plus/rtos/os.h>

// ----------------------------------------------------------------------------

#if defined(__clang__) // Clang only.
#pragma clang diagnostic push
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

#pragma GCC diagnostic push
#if defined(__clang__) // Clang only.
#pragma clang diagnostic ignored "-Wpadded"
#elif defined(__GNUC__) // GCC only, since Clang is handled above.
#pragma GCC diagnostic ignored "-Wpadded"
#endif // defined(__clang__)

/**
 * @brief The arguments and the results of `mutex_lock_func()`.
 */
struct mutex_wait_args
{
  /** @brief The mutex to lock. */
  os::rtos::mutex* mx;
  /** @brief The timeout, in ticks, or 0 to wait forever. */
  os::rtos::clock::duration_t timeout;
  /** @brief The result of the lock function. */
  os::rtos::result_t res;
  /** @brief True when the thread is about to end. */
  bool volatile done;
};

/**
 * @brief The arguments and the results of `semaphore_wait_func()`.
 */
struct semaphore_wait_args
{
  /** @brief The semaphore to wait for. */
  os::rtos::semaphore* sem;
  /** @brief The result of `wait()`. */
  os::rtos::result_t res;
  /** @brief True when the thread is about to end. */
  bool volatile done;
};

#pragma GCC diagnostic pop

/**
 * @brief A thread function that locks and unlocks a mutex.
 *
 * @param [in,out] args Pointer to `mutex_wait_args`.
 * @return Always `nullptr`; the result is in the arguments.
 */
void*
mutex_lock_func (void* args);

/**
 * @brief A thread function that waits for a semaphore.
 *
 * @param [in,out] args Pointer to `semaphore_wait_args`.
 * @return Always `nullptr`; the result is in the arguments.
 */
void*
semaphore_wait_func (void* args);

/**
 * @brief Wait until a thread is blocked.
 *
 * @details
 * Used to let a thread, which has a priority not higher than that of the
 * current one, run and block. A fixed sleep is not enough when a tick is
 * delayed or comes twice in a row, so the state of the thread is polled, for
 * at most 1000 ticks.
 *
 * @param [in] th The thread to wait for.
 */
void
wait_until_blocked (os::rtos::thread& th);

/**
 * @brief Wait until a thread reports that it is done.
 *
 * @details
 * The flag is polled, for at most 1000 ticks, for the same reasons as in
 * `wait_until_blocked()`. If the thread was not woken, the flag remains
 * false, and the caller must release the thread.
 *
 * @param [in] done The flag set by the thread before it ends.
 * @return The value of the flag.
 */
bool
wait_until_done (const bool volatile& done);

/**
 * @brief Busy wait, without allowing other threads to run.
 *
 * @details
 * It does not block, so it can be used with the scheduler locked, to
 * prevent a thread that was woken from running until its deadline passed.
 *
 * @param [in] ticks The number of system clock ticks.
 */
void
busy_wait (os::rtos::clock::duration_t ticks);

// ----------------------------------------------------------------------------

#if defined(__clang__) // Clang only.
#pragma clang diagnostic pop
#endif // defined(__clang__)

// ----------------------------------------------------------------------------

#endif // TEST_UNIT_CPP_API_H_

// ----------------------------------------------------------------------------
