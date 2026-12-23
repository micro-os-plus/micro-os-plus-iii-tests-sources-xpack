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

#include <errno.h>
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

static os_thread_t worker;

// ----------------------------------------------------------------------------

static volatile bool yield_stop;
static volatile unsigned int yield_count;

static void*
yield_func (void* args __attribute__ ((unused)))
{
  while (!yield_stop)
    {
      yield_count = yield_count + 1;
      os_this_thread_yield ();
    }
  return NULL;
}

static int
test_yield (void)
{
  yield_stop = false;
  yield_count = 0;
  os_thread_construct (&worker, "yield", yield_func, NULL, NULL);

  os_clock_timestamp_t begin = os_sysclock_now ();

  // Each yield must run the other thread, which has the same priority.
  for (int i = 0; i < 100; ++i)
    {
      os_this_thread_yield ();
    }
  unsigned int count = yield_count;
  unsigned int ticks = (unsigned int)(os_sysclock_now () - begin);

  yield_stop = true;
  os_thread_join (&worker, NULL);
  os_thread_destruct (&worker);

  // A tick may interrupt the other thread before it counts.
  CHECK (count + ticks >= 99);

  printf ("%s - yield ok\n", test_name);
  return 0;
}

// ----------------------------------------------------------------------------

static volatile os_result_t interrupt_first;
static volatile os_result_t interrupt_pending;
static volatile os_result_t interrupt_cleared;
static volatile bool interrupt_seen;
static volatile bool interrupt_previous;

static void*
interrupt_func (void* args __attribute__ ((unused)))
{
  interrupt_first = os_sysclock_sleep_for (1000);
  interrupt_seen = os_thread_is_interrupted (os_this_thread ());

  // The flag is still set, so a new wait returns immediately.
  interrupt_pending = os_sysclock_sleep_for (1000);

  interrupt_previous = os_thread_interrupt (os_this_thread (), false);
  interrupt_cleared = os_sysclock_sleep_for (1);
  return NULL;
}

static int
test_interrupt (void)
{
  os_clock_timestamp_t begin = os_sysclock_steady_now ();

  os_thread_construct (&worker, "interrupt", interrupt_func, NULL, NULL);
  os_sysclock_sleep_for (3);
  CHECK (!os_thread_is_interrupted (&worker));
  CHECK (!os_thread_interrupt (&worker, true));

  os_thread_join (&worker, NULL);
  os_thread_destruct (&worker);

  CHECK (interrupt_first == EINTR);
  CHECK (interrupt_seen);
  CHECK (interrupt_pending == EINTR);
  CHECK (interrupt_previous);
  CHECK (interrupt_cleared == ETIMEDOUT);
  CHECK (os_sysclock_steady_now () - begin < 1000);

  printf ("%s - thread interruption ok\n", test_name);
  return 0;
}

// ----------------------------------------------------------------------------

static void*
flags_func (void* args __attribute__ ((unused)))
{
  os_this_thread_flags_wait (0x8, NULL,
                             os_flags_mode_all | os_flags_mode_clear);
  return NULL;
}

static bool
is_child (os_thread_t* parent, os_thread_t* child)
{
  os_iterator_t end = os_children_threads_iter_end (parent);
  for (os_iterator_t it = os_children_threads_iter_begin (parent); it != end;
       it = os_children_threads_iter_next (it))
    {
      if (os_children_threads_iter_get (it) == child)
        {
          return true;
        }
    }
  return false;
}

static int
test_thread_functions (void)
{
  static int args;

  os_thread_construct (&worker, "flags", flags_func, &args, NULL);
  os_sysclock_sleep_for (2);

  CHECK (os_thread_get_function_args (&worker) == &args);

  // The flags of another thread, while it waits for a different flag.
  os_thread_flags_raise (&worker, 0x5, NULL);
  // The worker, which has the same priority, is resumed to check its
  // flags; let it wait again now, otherwise it does it at the next tick,
  // which may change its statistics below.
  os_this_thread_yield ();
  CHECK (os_thread_flags_get (&worker, 0x4, 0) == 0x4);
  CHECK (os_thread_flags_get (&worker, 0x4, os_flags_mode_clear) == 0x4);
  CHECK (os_thread_flags_get (&worker, 0, 0) == 0x1);

  // A detached thread is no longer a child of the thread that created it.
  CHECK (is_child (os_this_thread (), &worker));
  CHECK (os_thread_detach (&worker) == os_ok);
  CHECK (!is_child (os_this_thread (), &worker));
  CHECK (is_child (NULL, &worker));

#if defined(OS_INCLUDE_RTOS_STATISTICS_THREAD_CONTEXT_SWITCHES)
  // The worker is suspended, so its statistics do not change.
  CHECK (os_thread_stat_get_context_switches (&worker) > 0);
  os_thread_stat_clear (&worker);
  CHECK (os_thread_stat_get_context_switches (&worker) == 0);

  {
    // No context switches in the critical section.
    os_irq_state_t state = os_irq_critical_enter ();
    os_statistics_counter_t before = os_sched_stat_get_context_switches ();
    os_sched_stat_clear ();
    os_statistics_counter_t after = os_sched_stat_get_context_switches ();
    os_irq_critical_exit (state);

    CHECK (before > 0);
    CHECK (after == 0);
  }
#endif

  os_thread_flags_raise (&worker, 0x8, NULL);
  os_sysclock_sleep_for (5);
  CHECK (os_thread_get_state (&worker) == os_thread_state_destroyed);
  CHECK (os_thread_detach (&worker) == EINVAL);
  os_thread_destruct (&worker);

  printf ("%s - thread functions ok\n", test_name);
  return 0;
}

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

static os_mutex_t inherit_mutex;
static volatile os_thread_prio_t inherit_before;
static volatile os_thread_prio_t inherit_during;
static volatile os_thread_prio_t inherit_after;

static void*
inherit_func (void* args __attribute__ ((unused)))
{
  os_mutex_lock (&inherit_mutex);
  inherit_before = os_thread_get_priority_inherited (os_this_thread ());
  // Wait for the main thread to wait for the mutex, and inherit its
  // priority; a fixed sleep is not enough if a tick is delayed.
  for (int i = 0; i < 100
                  && os_thread_get_priority_inherited (os_this_thread ())
                         == os_thread_priority_none;
       ++i)
    {
      os_sysclock_sleep_for (1);
    }
  inherit_during = os_thread_get_priority_inherited (os_this_thread ());
  os_mutex_unlock (&inherit_mutex);
  inherit_after = os_thread_get_priority_inherited (os_this_thread ());
  return NULL;
}

static int
test_priority_inherited (void)
{
  const os_thread_prio_t sentinel = (os_thread_prio_t)0xFF;
  inherit_before = sentinel;
  os_mutex_construct (&inherit_mutex, "inherit", NULL);

  os_thread_attr_t attr;
  os_thread_attr_init (&attr);
  attr.th_priority = os_thread_priority_below_normal;
  os_thread_construct (&worker, "inherit", inherit_func, NULL, &attr);

  // Let the worker lock the mutex.
  for (int i = 0; i < 100 && inherit_before == sentinel; ++i)
    {
      os_sysclock_sleep_for (1);
    }
  os_mutex_lock (&inherit_mutex);
  os_mutex_unlock (&inherit_mutex);

  os_thread_join (&worker, NULL);
  os_thread_destruct (&worker);
  os_mutex_destruct (&inherit_mutex);

  CHECK (inherit_before == os_thread_priority_none);
  CHECK (inherit_during == os_thread_get_priority (os_this_thread ()));
  CHECK (inherit_after == os_thread_priority_none);

  printf ("%s - inherited priority ok\n", test_name);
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

  // No ticks are counted in the critical section.
  os_irq_state_t state = os_irq_critical_enter ();
  before = os_sysclock_steady_now ();
  generic = os_clock_update_for_slept_time (os_clock_get_sysclock (), 10);
  after = os_sysclock_steady_now ();
  os_irq_critical_exit (state);

  CHECK (generic == before + 10);
  CHECK (after == before + 10);

  CHECK (os_hrclock_get_input_clock_frequency_hz ()
         >= OS_INTEGER_SYSTICK_FREQUENCY_HZ);

  printf ("%s - clocks ok\n", test_name);
  return 0;
}

// ----------------------------------------------------------------------------

static int
test_memory (void)
{
  os_memory_t* memory = os_memory_get_default ();

  CHECK (os_memory_get_name (memory) != NULL);

  os_sched_state_t state = os_sched_lock ();

  size_t allocations = os_memory_get_allocations (memory);
  size_t deallocations = os_memory_get_deallocations (memory);
#if defined(__ARM_ARCH_PROFILE) && (__ARM_ARCH_PROFILE == 'M')
  size_t chunks = os_memory_get_allocated_chunks (memory);
#endif

  void* block = os_memory_allocate (memory, 32, sizeof (void*));

  allocations = os_memory_get_allocations (memory) - allocations;
#if defined(__ARM_ARCH_PROFILE) && (__ARM_ARCH_PROFILE == 'M')
  chunks = os_memory_get_allocated_chunks (memory) - chunks;
#endif
  size_t allocated = os_memory_get_allocated_bytes (memory);
  size_t max_allocated = os_memory_get_max_allocated_bytes (memory);

  os_memory_deallocate (memory, block, 32, sizeof (void*));
  deallocations = os_memory_get_deallocations (memory) - deallocations;

  os_sched_set_locked (state);

  CHECK (block != NULL);
  CHECK (max_allocated >= allocated);
#if defined(__ARM_ARCH_PROFILE) && (__ARM_ARCH_PROFILE == 'M')
  // The host memory resource does not count the chunks and the bytes.
  CHECK (max_allocated >= 32);
  CHECK (chunks == 1);
#endif
  CHECK (allocations == 1);
  CHECK (deallocations == 1);

  printf ("%s - memory statistics ok\n", test_name);
  return 0;
}

// ----------------------------------------------------------------------------

static void
tmfunc_links (void* args __attribute__ ((unused)))
{
}

// The members of the C structures must be those of the C++ objects.
static int
test_structures (void)
{
  os_semaphore_t semaphore;
  os_semaphore_counting_construct (&semaphore, "counting", 7, 3);
  os_semaphore_wait (&semaphore);
  os_semaphore_count_t max_count = semaphore.max_count;
  os_semaphore_count_t initial_count = semaphore.initial_count;
  os_semaphore_count_t count = semaphore.count;
  os_semaphore_destruct (&semaphore);

  CHECK (max_count == 7);
  CHECK (initial_count == 3);
  CHECK (count == 2);

  os_mutex_t mutex;
  os_mutex_construct (&mutex, "acquired", NULL);
  size_t acquired = os_this_thread ()->acquired_mutexes;
  os_mutex_lock (&mutex);
  acquired = os_this_thread ()->acquired_mutexes - acquired;
  os_mutex_unlock (&mutex);
  os_mutex_destruct (&mutex);

  CHECK (acquired == 1);

  os_mutex_attr_t mutex_attr;
  os_mutex_attr_init (&mutex_attr);
  CHECK (mutex_attr.mx_max_count == os_mutex_max_count);

#if !defined(OS_USE_RTOS_PORT_TIMER)
  os_timer_t timer;
  os_timer_construct (&timer, "links", tmfunc_links, NULL, NULL);
  CHECK (timer.state == os_timer_state_initialized);
  os_timer_start (&timer, 1000);

  // The next node of the list must point back to the node of the timer.
  os_irq_state_t state = os_irq_critical_enter ();
  os_internal_double_list_links_t* next
      = (os_internal_double_list_links_t*)timer.clock_node.next;
  bool is_linked = (next->prev == (void*)&timer.clock_node.prev);
  bool is_running = (timer.state == os_timer_state_running);
  os_irq_critical_exit (state);

  os_timer_stop (&timer);
  bool is_stopped = (timer.state == os_timer_state_stopped);
  os_timer_destruct (&timer);

  CHECK (is_linked);
  CHECK (is_running);
  CHECK (is_stopped);
#endif

  printf ("%s - structures ok\n", test_name);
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

  if (test_yield () != 0 || test_interrupt () != 0
      || test_thread_functions () != 0 || test_idle_priority () != 0
      || test_priority_inherited () != 0 || test_clocks () != 0
      || test_memory () != 0 || test_structures () != 0
      || test_long_queue () != 0)
    {
      return 1;
    }

  printf ("\n%s - done\n", test_name);

  return 0;
}

// ----------------------------------------------------------------------------
