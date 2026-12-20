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
 * Functional tests of the C API.
 */

#include <cmsis-plus/rtos/os-c-api.h>

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <test-unit.h>

// ----------------------------------------------------------------------------

#if defined(__clang__)
#pragma clang diagnostic ignored "-Wdeclaration-after-statement"
#endif

static const char* test_name = "Unit C API";

// Counts the timer callbacks, to check one-shot and periodic timers.
static volatile unsigned int tm_count;

static void
tmfunc_count (void* args __attribute__ ((unused)))
{
  ++tm_count;
}

// Stops the test function with an error if the condition is false.
#define CHECK(condition) \
  do \
    { \
      if (!(condition)) \
        { \
          printf ("%s - line %d, failed: %s\n", test_name, __LINE__, \
                  #condition); \
          return 1; \
        } \
    } \
  while (0)

// ----------------------------------------------------------------------------

static int
test_idle_priority (void)
{
#if OS_BOOL_RTOS_THREAD_IDLE_PRIORITY_BELOW_IDLE
  const os_thread_prio_t expected = os_thread_priority_idle - 1;
#else
  const os_thread_prio_t expected = os_thread_priority_idle;
#endif

  // The idle thread sets its priority when it first runs.
  os_sysclock_sleep_for (2);

  os_iterator_t end = os_children_threads_iter_end (NULL);
  os_iterator_t it = os_children_threads_iter_begin (NULL);
  while (it != end
         && strcmp (os_thread_get_name (os_children_threads_iter_get (it)),
                    "idle")
                != 0)
    {
      it = os_children_threads_iter_next (it);
    }

  CHECK (it != end);
  CHECK (os_thread_get_priority (os_children_threads_iter_get (it))
         == expected);

  printf ("%s - idle thread priority ok\n", test_name);
  return 0;
}

// ----------------------------------------------------------------------------

static int
test_clocks (void)
{
  // The shortcut must read the same counter as the generic function.
  os_clock_timestamp_t before = os_sysclock_steady_now ();
  os_clock_timestamp_t generic
      = os_clock_steady_now (os_clock_get_sysclock ());
  os_clock_timestamp_t after = os_sysclock_steady_now ();

  CHECK (generic >= before && generic <= after);

  os_sysclock_sleep_for (2);
  CHECK (os_sysclock_steady_now () >= before + 2);

  printf ("%s - clocks ok\n", test_name);
  return 0;
}

// ----------------------------------------------------------------------------

// More than 255 messages, to use also the index 0xFF.
#define QUEUE_MESSAGES (300u)

// The messages, two indices and one priority for each, and the alignment.
static uintptr_t
    queue_storage[(QUEUE_MESSAGES
                   * (sizeof (uintptr_t) + 2 * sizeof (os_mqueue_index_t)
                      + sizeof (os_mqueue_prio_t)))
                      / sizeof (uintptr_t)
                  + 4];

static int
test_long_queue (void)
{
  CHECK (os_mqueue_max_size == 0xFFFF);

  os_mqueue_attr_t attr;
  os_mqueue_attr_init (&attr);
  attr.mq_queue_addr = queue_storage;
  attr.mq_queue_size_bytes = sizeof (queue_storage);

  os_mqueue_t queue;
  os_mqueue_construct (&queue, "long", QUEUE_MESSAGES, sizeof (uintptr_t),
                       &attr);

  uintptr_t sent;
  for (sent = 0; sent < QUEUE_MESSAGES; ++sent)
    {
      if (os_mqueue_try_send (&queue, &sent, sizeof (sent),
                              os_mqueue_default_priority)
          != os_ok)
        {
          break;
        }
    }

  uintptr_t received;
  for (received = 0; received < QUEUE_MESSAGES; ++received)
    {
      uintptr_t message = 0;
      if (os_mqueue_try_receive (&queue, &message, sizeof (message), NULL)
              != os_ok
          || message != received)
        {
          break;
        }
    }

  bool is_empty = os_mqueue_is_empty (&queue);
  os_mqueue_destruct (&queue);

  if (sent != QUEUE_MESSAGES || received != QUEUE_MESSAGES || !is_empty)
    {
      printf ("%s - long queue: sent %u, received %u of %u\n", test_name,
              (unsigned int)sent, (unsigned int)received, QUEUE_MESSAGES);
      return 1;
    }

  printf ("%s - long message queue ok\n", test_name);
  return 0;
}

// ----------------------------------------------------------------------------

int
test_unit_c_api (void)
{
  printf ("\n%s - started\n", test_name);

  printf ("\n%s - Timers\n", test_name);

  {
    // NULL attributes create a one-shot timer, as in C++.
    os_timer_t tm4;
    os_timer_construct (&tm4, "tm4", tmfunc_count, NULL, NULL);

    tm_count = 0;
    os_sysclock_sleep_for (1); // Sync
    os_timer_start (&tm4, 1);

    os_sysclock_sleep_for (5);

    os_timer_stop (&tm4); // EAGAIN if already expired.
    os_timer_destruct (&tm4);

    if (tm_count != 1)
      {
        printf ("%s - default timer fired %u times, expected 1\n", test_name,
                tm_count);
        return 1;
      }
  }

  {
    // An explicit periodic attribute repeats.
    os_timer_t tm5;
    os_timer_construct (&tm5, "tm5", tmfunc_count, NULL,
                        os_timer_attr_get_periodic ());

    tm_count = 0;
    os_sysclock_sleep_for (1); // Sync
    os_timer_start (&tm5, 1);

    os_sysclock_sleep_for (5);

    os_timer_stop (&tm5);
    os_timer_destruct (&tm5);

    if (tm_count < 2)
      {
        printf ("%s - periodic timer fired %u times, expected at least 2\n",
                test_name, tm_count);
        return 1;
      }
  }

  printf ("%s - default one-shot and periodic timers ok\n", test_name);

  printf ("\n%s - Functions\n", test_name);

  if (test_idle_priority () != 0 || test_clocks () != 0
      || test_long_queue () != 0)
    {
      return 1;
    }

  printf ("\n%s - done\n", test_name);

  return 0;
}

// ----------------------------------------------------------------------------
