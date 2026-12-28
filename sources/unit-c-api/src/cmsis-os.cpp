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
 * Functional tests of the legacy CMSIS RTOS API: the status codes, which must
 * remain those of CMSIS when the results of the RTOS functions change.
 */

// ----------------------------------------------------------------------------

#include "test-unit-c-api.h"

#include <cmsis-plus/legacy/cmsis_os.h>
#include <cmsis-plus/rtos/os-c-api.h>

#include <cerrno>
#include <cstdint>

namespace mt = micro_os_plus::micro_test_plus;

// ----------------------------------------------------------------------------

#if defined(__GNUC__) // Both GCC and Clang, since Clang defines it too.
#pragma GCC diagnostic ignored "-Waggregate-return"
// The definition macros of the CMSIS header are written for C.
#pragma GCC diagnostic ignored "-Wold-style-cast"
#pragma GCC diagnostic ignored "-Wzero-as-null-pointer-constant"
#endif // defined(__GNUC__)

#if defined(__clang__) // Clang only.
#pragma clang diagnostic ignored "-Wc++98-compat"
#pragma clang diagnostic ignored "-Wc++98-compat-bind-to-temporary-copy"
#pragma clang diagnostic ignored "-Wexit-time-destructors"
#pragma clang diagnostic ignored "-Wglobal-constructors"
#endif // defined(__clang__)

// ----------------------------------------------------------------------------

// ----------------------------------------------------------------------------

namespace
{
  osMutexDef (cmsis_mutex);

  osMutexId mutex_id;
  osStatus volatile status_try;
  osStatus volatile status_timed;

  // Called by a thread which does not own the mutex.
  void
  wait_func (const void*)
  {
    status_try = osMutexWait (mutex_id, 0);
    status_timed = osMutexWait (mutex_id, 2);
  }

  osThreadDef (wait_func, osPriorityAboveNormal, 1, 0);

  osSemaphoreDef (cmsis_semaphore);

  // --------------------------------------------------------------------------

  void
  check_cmsis_os (mt::suite& ts)
  {
    // CMSIS defines `osErrorResource` for a mutex which cannot be obtained
    // without a timeout, and `osErrorTimeoutResource` for one which cannot be
    // obtained in the given time. A thread of a higher priority tries both
    // while the current thread owns the mutex.
    ts.test ("osMutexWait(), locked", [] (auto& t)
      {
        mutex_id = osMutexCreate (osMutex (cmsis_mutex));
        status_try = osOK;
        status_timed = osOK;

        osStatus status_owner = osMutexWait (mutex_id, 0);
        osThreadId th = osThreadCreate (osThread (wait_func), nullptr);
        // Let the thread wait, and end.
        for (int i = 0; i < 1000 && status_timed == osOK; ++i)
          {
            os_sysclock_sleep_for (1);
          }
        os_sysclock_sleep_for (1);
        osStatus status_release = osMutexRelease (mutex_id);
        osMutexDelete (mutex_id);

        t.expect (th != nullptr) << "osThreadCreate()";
        t.expect (mt::eq (static_cast<int> (status_owner), osOK))
            << "the owner";
        t.expect (mt::eq (static_cast<int> (status_try), osErrorResource))
            << "without a timeout";
        t.expect (
            mt::eq (static_cast<int> (status_timed), osErrorTimeoutResource))
            << "with a timeout";
        t.expect (mt::eq (static_cast<int> (status_release), osOK))
            << "osMutexRelease()";
      });

    // CMSIS defines `osErrorResource` for a semaphore which has all its
    // tokens. The semaphore is created full; one token is taken, and two are
    // released.
    ts.test ("osSemaphoreRelease(), full", [] (auto& t)
      {
        osSemaphoreId id
            = osSemaphoreCreate (osSemaphore (cmsis_semaphore), 2);

        osStatus status_full = osSemaphoreRelease (id);
        int32_t tokens = osSemaphoreWait (id, 0);
        osStatus status_taken = osSemaphoreRelease (id);
        osStatus status_again = osSemaphoreRelease (id);
        osSemaphoreDelete (id);

        t.expect (mt::eq (static_cast<int> (status_full), osErrorResource))
            << "created full";
        t.expect (mt::eq (tokens, 2)) << "osSemaphoreWait()";
        t.expect (mt::eq (static_cast<int> (status_taken), osOK))
            << "one token was taken";
        t.expect (mt::eq (static_cast<int> (status_again), osErrorResource))
            << "full again";
      });

    // CMSIS defines `osEventTimeout` for a completed delay.
    ts.test ("osDelay()", [] (auto& t)
      {
        osStatus status = osDelay (2);

        t.expect (mt::eq (static_cast<int> (status), osEventTimeout))
            << "completed";
      });
  }
} // namespace

static mt::static_suite ts_cmsis_os{ "CMSIS RTOS", tr, check_cmsis_os };

// ----------------------------------------------------------------------------
