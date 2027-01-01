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
 * Functional tests of the order in which the read-write locks are acquired
 * by threads of several priorities.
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
  // What another thread does with a read-write lock.
  struct rw_call
  {
    pthread_rwlock_t* lock = nullptr;
    rtos::thread* thread = nullptr;
    int result = -1;
    int hold_ticks = 0;
  };

  // Release the lock, if it was acquired, after the given time.
  void*
  rw_finish (rw_call* call, int result)
  {
    if (result == 0)
      {
        if (call->hold_ticks != 0)
          {
            rtos::sysclock.sleep_for (
                static_cast<rtos::clock::duration_t> (call->hold_ticks));
          }
        pthread_rwlock_unlock (call->lock);
      }
    call->result = result;
    return nullptr;
  }

  void*
  rw_try_read (void* arg)
  {
    rw_call* call = static_cast<rw_call*> (arg);
    return rw_finish (call, pthread_rwlock_tryrdlock (call->lock));
  }

  void*
  rw_read (void* arg)
  {
    rw_call* call = static_cast<rw_call*> (arg);
    return rw_finish (call, pthread_rwlock_rdlock (call->lock));
  }

  void*
  rw_write (void* arg)
  {
    rw_call* call = static_cast<rw_call*> (arg);
    call->thread = &rtos::this_thread::thread ();
    return rw_finish (call, pthread_rwlock_wrlock (call->lock));
  }

  // Gives up after 60 ms.
  void*
  rw_timed_write (void* arg)
  {
    rw_call* call = static_cast<rw_call*> (arg);
    timespec abstime;
    clock_gettime (CLOCK_MONOTONIC, &abstime);
    add_ms (abstime, 60);
    return rw_finish (call, pthread_rwlock_clockwrlock (
                                call->lock, CLOCK_MONOTONIC, &abstime));
  }

  void*
  rw_unlock_of_another (void* arg)
  {
    rw_call* call = static_cast<rw_call*> (arg);
    call->result = pthread_rwlock_unlock (call->lock);
    return nullptr;
  }

  // The result of an operation done by a thread of a given priority.
  int
  run_at (mt::test_case& t, int priority, void* (*func) (void*),
          pthread_rwlock_t& lock)
  {
    rw_call call;
    call.lock = &lock;
    pthread_join (create_thread_at (t, priority, func, &call), nullptr);
    return call.result;
  }

  // --------------------------------------------------------------------------

  // Regressions: a thread which held a read lock deadlocked when it asked
  // for it again while a writer waited, and any waiting writer stopped a
  // reader, even one of higher priority.
  void
  check_waiting_writer (mt::test_case& t)
  {
    const int normal = current_priority ();
    const std::size_t allocated = allocated_bytes ();
    pthread_rwlock_t rw;
    pthread_rwlock_init (&rw, nullptr);
    int res_read = pthread_rwlock_rdlock (&rw);

    // A writer of lower priority waits.
    rw_call writer;
    writer.lock = &rw;
    pthread_t writer_thread
        = create_thread_at (t, normal - 2, rw_write, &writer);
    rtos::sysclock.sleep_for (5 + extra_ticks);

    int res_nested = pthread_rwlock_tryrdlock (&rw);
    if (res_nested == 0)
      {
        pthread_rwlock_unlock (&rw);
      }
    timespec abstime;
    clock_gettime (CLOCK_REALTIME, &abstime);
    add_ms (abstime, 30);
    int res_nested_timed = pthread_rwlock_timedrdlock (&rw, &abstime);
    if (res_nested_timed == 0)
      {
        pthread_rwlock_unlock (&rw);
      }

    int res_below = run_at (t, normal - 3, rw_try_read, rw);
    int res_equal = run_at (t, normal - 2, rw_try_read, rw);
    int res_above = run_at (t, normal - 1, rw_try_read, rw);
    int res_unlock = run_at (t, normal - 1, rw_unlock_of_another, rw);
    int res_writer = writer.result;
    pthread_rwlock_unlock (&rw);
    pthread_join (writer_thread, nullptr);
    int res_destroy = pthread_rwlock_destroy (&rw);
    const std::size_t allocated_after = allocated_bytes ();

    // The lock was held for reading before the writer arrived.
    t.expect (mt::eq (res_read, 0)) << "read";
    // POSIX allows a thread to hold several read locks of the same lock, so a
    // further one must not wait for the waiting writer, which itself waits for
    // this thread.
    t.expect (mt::eq (res_nested, 0)) << "nested tryrdlock";
    t.expect (mt::eq (res_nested_timed, 0)) << "nested timedrdlock";
    // A new reader must wait if a writer of a higher, or equal, priority
    // waits.
    t.expect (mt::eq (res_below, EBUSY)) << "reader below the writer";
    t.expect (mt::eq (res_equal, EBUSY)) << "reader equal to the writer";
    // A reader of a higher priority than the writer goes first.
    t.expect (mt::eq (res_above, 0)) << "reader above the writer";
    // A thread must not release the read lock of another one.
    t.expect (mt::eq (res_unlock, EPERM)) << "unlock of another reader";
    t.expect (mt::eq (res_writer, -1)) << "writer still waits";
    t.expect (mt::eq (writer.result, 0)) << "writer ran";
    t.expect (mt::eq (res_destroy, 0)) << "destroy";
    // The records allocated for the readers must all be freed.
    t.expect (mt::eq (allocated_after, allocated)) << "memory released";
  }

  // The same, with a writer above the reader, which would stop a reader that
  // does not hold the lock.
  void
  check_nested_below_writer (mt::test_case& t)
  {
    const int normal = current_priority ();
    pthread_rwlock_t rw;
    pthread_rwlock_init (&rw, nullptr);
    pthread_rwlock_rdlock (&rw);

    // It runs at once, and waits.
    rw_call writer;
    writer.lock = &rw;
    pthread_t writer_thread
        = create_thread_at (t, normal + 1, rw_write, &writer);
    int res_other = run_at (t, normal, rw_try_read, rw);
    int res_nested = pthread_rwlock_tryrdlock (&rw);
    if (res_nested == 0)
      {
        pthread_rwlock_unlock (&rw);
      }
    int res_writer = writer.result;
    pthread_rwlock_unlock (&rw);
    pthread_join (writer_thread, nullptr);
    pthread_rwlock_destroy (&rw);

    // Another reader is stopped by the writer of higher priority, while the
    // thread which already reads is not.
    t.expect (mt::eq (res_other, EBUSY)) << "another reader";
    t.expect (mt::eq (res_nested, 0)) << "nested tryrdlock";
    t.expect (mt::eq (res_writer, -1)) << "writer still waits";
    t.expect (mt::eq (writer.result, 0)) << "writer ran";
  }

  // A reader blocked by a writer is woken when that writer gives up, even
  // if a writer of lower priority still waits.
  void
  check_writer_gives_up (mt::test_case& t)
  {
    const int normal = current_priority ();
    const std::size_t allocated = allocated_bytes ();
    pthread_rwlock_t rw;
    pthread_rwlock_init (&rw, nullptr);

    pthread_rwlock_rdlock (&rw);
    rw_call high;
    rw_call low;
    rw_call middle;
    high.lock = low.lock = middle.lock = &rw;
    pthread_t high_thread = create_thread_at (t, normal - 1, rw_timed_write,
                                              &high, test_stacks[0]);
    pthread_t middle_thread
        = create_thread_at (t, normal - 2, rw_read, &middle, test_stacks[1]);
    pthread_t low_thread
        = create_thread_at (t, normal - 3, rw_write, &low, test_stacks[2]);
    rtos::sysclock.sleep_for (10);
    int res_blocked = middle.result;
    rtos::sysclock.sleep_for (100);
    int res_high = high.result;
    int res_woken = middle.result;
    pthread_rwlock_unlock (&rw);
    pthread_join (high_thread, nullptr);
    pthread_join (middle_thread, nullptr);
    pthread_join (low_thread, nullptr);
    int res_destroy = pthread_rwlock_destroy (&rw);
    const std::size_t allocated_after = allocated_bytes ();

    t.expect (mt::eq (res_blocked, -1)) << "reader blocked by the writer";
    // The high priority writer used a time out of 60 ms.
    t.expect (mt::eq (res_high, ETIMEDOUT)) << "high writer gave up";
    // The writer of priority below the reader does not stop it, so it must be
    // woken when the other one gives up.
    t.expect (mt::eq (res_woken, 0)) << "reader woken";
    t.expect (mt::eq (low.result, 0)) << "low writer ran";
    t.expect (mt::eq (res_destroy, 0)) << "destroy";
    t.expect (mt::eq (allocated_after, allocated)) << "memory released";
  }

  // Several readers at the same time.
  void
  check_two_readers (mt::test_case& t)
  {
    const int normal = current_priority ();
    const std::size_t allocated = allocated_bytes ();
    pthread_rwlock_t rw;
    pthread_rwlock_init (&rw, nullptr);

    rw_call first;
    rw_call second;
    first.lock = second.lock = &rw;
    // Both must still hold the lock when the writer tries to get it.
    first.hold_ticks = second.hold_ticks = 20 + static_cast<int> (extra_ticks);
    pthread_rwlock_rdlock (&rw);
    pthread_t first_thread = create_thread_at (t, normal + 1, rw_read, &first);
    pthread_t second_thread
        = create_thread_at (t, normal + 1, rw_read, &second);
    pthread_rwlock_unlock (&rw);
    int res_write = pthread_rwlock_trywrlock (&rw);
    pthread_join (first_thread, nullptr);
    pthread_join (second_thread, nullptr);
    int res_destroy = pthread_rwlock_destroy (&rw);
    const std::size_t allocated_after = allocated_bytes ();

    // A lock held for reading must refuse a writer.
    t.expect (mt::eq (res_write, EBUSY)) << "trywrlock with two readers";
    t.expect (mt::eq (first.result, 0)) << "first reader";
    t.expect (mt::eq (second.result, 0)) << "second reader";
    t.expect (mt::eq (res_destroy, 0)) << "destroy";
    t.expect (mt::eq (allocated_after, allocated)) << "memory released";
  }

  // A writer which is killed while it waits.
  void
  check_killed_writer (mt::test_case& t)
  {
    const int normal = current_priority ();
    const std::size_t allocated = allocated_bytes ();
    pthread_rwlock_t rw;
    pthread_rwlock_init (&rw, nullptr);

    pthread_rwlock_rdlock (&rw);
    rw_call victim;
    victim.lock = &rw;
    pthread_t victim_thread
        = create_thread_at (t, normal - 1, rw_write, &victim);
    rtos::sysclock.sleep_for (5 + extra_ticks);
    // The identifier is needed to kill the writer.
    t.require (victim.thread != nullptr) << "the writer to kill runs";
    victim.thread->kill ();
    pthread_join (victim_thread, nullptr);
    int res_reader = run_at (t, normal - 2, rw_try_read, rw);
    pthread_rwlock_unlock (&rw);
    int res_destroy = pthread_rwlock_destroy (&rw);
    const std::size_t allocated_after = allocated_bytes ();

    // A killed writer which remained in the waiting list would stop the reader
    // for ever.
    t.expect (mt::eq (res_reader, 0)) << "reader after the writer was killed";
    t.expect (mt::eq (res_destroy, 0)) << "destroy";
    t.expect (mt::eq (allocated_after, allocated)) << "memory released";
  }

  // Overwrites the stack when it is released, as another use of the memory
  // would do.
  class overwriting_allocator
  {
  public:
    using value_type = rtos::thread::stack::allocation_element_t;

    value_type*
    allocate (std::size_t elements)
    {
      return allocator_.allocate (elements);
    }

    void
    deallocate (value_type* stack, std::size_t elements)
    {
      std::memset (static_cast<void*> (stack), 0xEF,
                   elements * sizeof (value_type));
      allocator_.deallocate (stack, elements);
    }

  private:
    rtos::memory::allocator<value_type> allocator_;
  };

  // Regression: the list of the waiting threads is on their stacks, and a
  // killed writer was removed from it only after its stack was released, so
  // it remained in the list if the memory was overwritten.
  void
  check_killed_writer_stack (mt::test_case& t)
  {
    pthread_rwlock_t rw;
    pthread_rwlock_init (&rw, nullptr);
    pthread_rwlock_rdlock (&rw);

    rw_call victim;
    victim.lock = &rw;
    overwriting_allocator allocator;
    int res_reader = -1;
    {
      rtos::thread_allocated<overwriting_allocator> writer{
        "writer", rw_write, &victim, rtos::thread::initializer, allocator
      };
      // It has the same priority, and waits.
      rtos::sysclock.sleep_for (5 + extra_ticks);
      writer.kill ();
      // It checks all the waiting threads.
      res_reader = run_at (t, current_priority () - 1, rw_try_read, rw);
    }
    pthread_rwlock_unlock (&rw);
    int res_destroy = pthread_rwlock_destroy (&rw);

    // Guards against a test which passes without the writer having run.
    t.expect (victim.thread != nullptr) << "the writer ran";
    // It was killed while waiting, so the lock function never returned.
    t.expect (mt::eq (victim.result, -1)) << "the writer waited";
    t.expect (mt::eq (res_reader, 0)) << "reader after the writer was killed";
    t.expect (mt::eq (res_destroy, 0)) << "destroy";
  }

  // --------------------------------------------------------------------------

  void
  check_read_write_locks_priorities (mt::suite& ts)
  {
    // The priority rules of the read-write locks decide whether a new reader
    // must wait for a waiting writer. A writer of a lower priority waits, and
    // readers of various priorities try to lock.
    ts.test ("Readers while a writer waits", check_waiting_writer);
    // A thread which holds a read lock must get it again, even if a writer of
    // a higher priority waits.
    ts.test ("Nested reader below a waiting writer",
             check_nested_below_writer);
    // When a waiting writer gives up, the readers which it blocked must be
    // woken up, even if a writer of a lower priority still waits.
    ts.test ("Reader woken when a writer gives up", check_writer_gives_up);
    // Two readers must hold the lock at the same time, and both must be
    // accounted for, so that a writer is refused, and the memory is released.
    ts.test ("Two readers", check_two_readers);
    // A writer killed while waiting must be removed from the waiting list.
    ts.test ("Killed writer", check_killed_writer);
    // As above, with a stack which is overwritten when released, to detect a
    // list entry which outlives the thread.
    ts.test ("Killed writer, stack overwritten", check_killed_writer_stack);
  }

  mt::static_suite ts_read_write_locks_priorities{
    "Read-write locks - priorities", tr, check_read_write_locks_priorities
  };
} // namespace

// ----------------------------------------------------------------------------
