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
 * Functional tests of the RTOS: the behaviour of threads, the
 * synchronisation objects, timers and clocks in specific scenarios
 * (races, wake-ups, priority inheritance, interrupts), beyond the
 * presence of the API calls checked by the rtos-apis test.
 */

#if defined(OS_USE_OS_APP_CONFIG_H)
#include <cmsis-plus/os-app-config.h>
#endif

#include <cmsis-plus/rtos/os.h>

#include <algorithm>
#include <array>
#include <cinttypes>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cxxabi.h>
#include <exception>
#include <new>

#include <test-unit.h>

// ----------------------------------------------------------------------------

#if defined(__clang__)
#pragma clang diagnostic ignored "-Wc++98-compat"
#pragma clang diagnostic ignored "-Wformat-pedantic"
#if (__clang_major__ >= 20)
#pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
#endif // (__clang_major__ >= 20)
#elif defined(__GNUC__)
#pragma GCC diagnostic ignored "-Waggregate-return"
#pragma GCC diagnostic ignored "-Wuseless-cast"
#endif

// ----------------------------------------------------------------------------

// When non-zero, the clock monotonicity test only reports the backwards
// steps of the high resolution clock, without failing. It is 0 (strict:
// any step back fails the test) by default, for the native and the
// hardware platforms, where the clock is exact.
// QEMU raises the SysTick pending flag some time after the counter
// reloaded, so a read in between cannot detect the wrap and the clock
// steps back. The steps measured on QEMU range from a few cycles to more
// than one tick (up to 21385 cycles, with 16000 cycles per tick), so no
// tolerance can separate them from a real defect, which also steps back
// by about one tick; so it is 1 for the devices emulated by QEMU.
#if defined(MICRO_OS_PLUS_DEVICE_QEMU_CORTEXM)
#define OS_TEST_HRCLOCK_BACKWARDS_REPORT_ONLY 1
#else
#define OS_TEST_HRCLOCK_BACKWARDS_REPORT_ONLY 0
#endif

// ----------------------------------------------------------------------------

using namespace os;
using namespace os::rtos;

// ----------------------------------------------------------------------------

static const char* test_name = "Unit RTOS";

// ----------------------------------------------------------------------------

#if defined(__ARM_ARCH_PROFILE) && (__ARM_ARCH_PROFILE == 'M')

// Cortex-M only: system calls are never valid from NMI (fixed priority,
// not masked by the RTOS critical sections); record what the port says.
namespace
{
  bool volatile nmi_taken;
  bool volatile nmi_priority_valid;
} // namespace

// The top of the interrupt stack, from the linker script.
extern "C" unsigned int __stack;

// The bottom of the interrupt stack, from the linker script.
extern "C" unsigned long int _Heap_Limit;

extern "C" void
NMI_Handler (void);

// Overrides the weak default.
extern "C" void
NMI_Handler (void)
{
  nmi_priority_valid = port::interrupts::is_priority_valid ();
  nmi_taken = true;
}

#endif

// ----------------------------------------------------------------------------

namespace
{
  // A thread created by a static constructor, before the scheduler is
  // started (with interrupts already enabled by the startup code); it
  // must only become ready, and run after the scheduler is started.
  // Its stack is inside the object, so it does not use the heap for the
  // whole program.
  bool volatile static_thread_ran;
  bool volatile static_thread_ran_started;

  void*
  static_thread_func (void* args __attribute__ ((unused)))
  {
    static_thread_ran_started = scheduler::started ();
    static_thread_ran = true;
    return nullptr;
  }

#pragma GCC diagnostic push
#if defined(__clang__)
#pragma clang diagnostic ignored "-Wexit-time-destructors"
#pragma clang diagnostic ignored "-Wglobal-constructors"
#endif
  thread_inclusive<OS_INTEGER_RTOS_DEFAULT_STACK_SIZE_BYTES> static_thread{
    "th-static", static_thread_func, nullptr
  };

  // A static constructor which, like many others could, wakes the thread
  // (resume() requests a context switch outside a scheduler critical
  // section), still before the scheduler is started.
  struct static_thread_waker
  {
    static_thread_waker ()
    {
      static_thread.flags_raise (0x1);
    }
  };
  static_thread_waker static_waker;
#pragma GCC diagnostic pop
} // namespace

// ----------------------------------------------------------------------------

namespace
{
  // Lost wake-up stress test: a thread event flag raised from a timer
  // callback (an interrupt context) must wake a thread which is
  // entering flags_wait(), even if the interrupt arrives between the
  // flags test and the suspend. The window is a few instructions wide,
  // so the test cannot hit it deterministically; it varies the moment
  // the waiter enters flags_wait() around the timer tick, to make the
  // race likely to show if the implementation has it.

  constexpr flags::mask_t lost_wakeup_flag = 0x1;
  constexpr uint32_t lost_wakeup_iterations = 2000;
  // The waiter enters flags_wait() up to this many calibration loops
  // before the tick.
  constexpr uint32_t lost_wakeup_offsets = 16;

  uint32_t volatile lost_wakeup_progress;
  bool volatile lost_wakeup_done;

  void
  lost_wakeup_raise (void* args)
  {
    static_cast<thread*> (args)->flags_raise (lost_wakeup_flag);
  }

  // Busy wait for the next tick; return the number of loops.
  uint32_t
  lost_wakeup_wait_tick (void)
  {
    clock::timestamp_t begin = sysclock.now ();
    uint32_t loops = 0;
    while (sysclock.now () == begin)
      {
        ++loops;
      }
    return loops;
  }

  // Busy wait for the given number of loops, each the same as one
  // in lost_wakeup_wait_tick().
  void
  lost_wakeup_spin (uint32_t loops)
  {
    clock::timestamp_t begin = sysclock.now ();
    for (uint32_t i = 0; i < loops; ++i)
      {
        if (sysclock.now () != begin)
          {
            break;
          }
      }
  }

  void*
  lost_wakeup_func (void* args __attribute__ ((unused)))
  {
    timer tm{ "tm-lw", lost_wakeup_raise, &this_thread::thread () };

    // Calibrate: the number of loops in one tick.
    lost_wakeup_wait_tick ();
    uint32_t loops_per_tick = lost_wakeup_wait_tick ();
    for (int i = 0; i < 3; ++i)
      {
        loops_per_tick = std::min (loops_per_tick, lost_wakeup_wait_tick ());
      }
    uint32_t offsets = std::min (lost_wakeup_offsets, loops_per_tick);

    for (uint32_t i = 0; i < lost_wakeup_iterations; ++i)
      {
        this_thread::flags_clear (lost_wakeup_flag);

        // The waiter is normally just past a tick, either at the end of
        // the calibration or woken by the previous timer callback.
        // Raise the flag on the next tick, from the timer callback.
        tm.start (1);
        lost_wakeup_spin (loops_per_tick - (i % offsets));

        this_thread::flags_wait (lost_wakeup_flag);
        lost_wakeup_progress = lost_wakeup_progress + 1;
      }

    tm.stop ();
    lost_wakeup_done = true;

    return nullptr;
  }

  int
  test_lost_wakeup (const char* name)
  {
    // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
    printf ("\n%s - Thread event flags raised from interrupts\n", name);

    lost_wakeup_progress = 0;
    lost_wakeup_done = false;

    // Above the current thread, so that it is not delayed by it.
    thread::attributes attr;
    attr.th_priority = thread::priority::above_normal;
    thread th{ "th-lw", lost_wakeup_func, nullptr, attr };

    uint32_t lost = 0;
    while (!lost_wakeup_done)
      {
        uint32_t progress = lost_wakeup_progress;
        sysclock.sleep_for (20);
        if (!lost_wakeup_done && lost_wakeup_progress == progress
            && th.state () == thread::state::suspended)
          {
            // The flag was raised long ago, but the waiter sleeps.
            ++lost;
            th.flags_raise (lost_wakeup_flag);
          }
      }

    th.join ();

    if (lost != 0)
      {
        // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
        printf ("%s - %u lost wake-ups in %u iterations\n", name,
                static_cast<unsigned int> (lost),
                static_cast<unsigned int> (lost_wakeup_iterations));
        return 1;
      }

    // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
    printf ("%s - no lost wake-ups in %u iterations\n", name,
            static_cast<unsigned int> (lost_wakeup_iterations));
    return 0;
  }

  // --------------------------------------------------------------------------

#pragma GCC diagnostic push
#if defined(__clang__)
#pragma clang diagnostic ignored "-Wpadded"
#elif defined(__GNUC__)
#pragma GCC diagnostic ignored "-Wpadded"
#endif

  // Shared with the condition variable timed_wait() waiter.
  struct cv_timed_wait_args
  {
    mutex* mx;
    condition_variable* cv;
    clock::duration_t timeout;
    result_t res;
  };

#pragma GCC diagnostic pop

  // --------------------------------------------------------------------------

#pragma GCC diagnostic push
#if defined(__clang__)
#pragma clang diagnostic ignored "-Wpadded"
#elif defined(__GNUC__)
#pragma GCC diagnostic ignored "-Wpadded"
#endif

  // Shared with the mutex waiters.
  struct mx_wait_args
  {
    mutex* mx;
    clock::duration_t timeout;
    result_t res;
    bool volatile done;
  };

#pragma GCC diagnostic pop

  void*
  mx_timed_lock_func (void* args)
  {
    mx_wait_args* p = static_cast<mx_wait_args*> (args);

    p->res = p->mx->timed_lock (p->timeout);
    if (p->res == result::ok)
      {
        p->mx->unlock ();
      }
    p->done = true;

    return nullptr;
  }

  void*
  mx_lock_func (void* args)
  {
    mx_wait_args* p = static_cast<mx_wait_args*> (args);

    p->res = p->mx->lock ();
    if (p->res == result::ok)
      {
        p->mx->unlock ();
      }
    p->done = true;

    return nullptr;
  }

  // --------------------------------------------------------------------------

  // Waiters for the single wake-up tests: the releasing call wakes
  // only one waiter; if its deadline passes before it runs, it must still
  // get the object. If it is interrupted before it runs, the semaphore
  // token, the memory pool block, or the message, which are given directly
  // to it, must be kept.

  using lw_pool = memory_pool_inclusive<std::uintptr_t, 1>;
  using lw_queue = message_queue_inclusive<std::uintptr_t, 1>;

#pragma GCC diagnostic push
#if defined(__clang__)
#pragma clang diagnostic ignored "-Wpadded"
#elif defined(__GNUC__)
#pragma GCC diagnostic ignored "-Wpadded"
#endif

  struct lw_args
  {
    semaphore* sem;
    lw_pool* pool;
    lw_queue* queue;
    clock::duration_t timeout; // 0 for the untimed calls
    result_t res;
    std::uintptr_t* blk;
    std::uintptr_t msg;
    bool volatile done;
  };

#pragma GCC diagnostic pop

  void*
  lw_sem_func (void* args)
  {
    lw_args* p = static_cast<lw_args*> (args);
    p->res = (p->timeout != 0) ? p->sem->timed_wait (p->timeout)
                               : p->sem->wait ();
    p->done = true;
    return nullptr;
  }

  void*
  lw_pool_func (void* args)
  {
    lw_args* p = static_cast<lw_args*> (args);
    p->blk = (p->timeout != 0) ? p->pool->timed_alloc (p->timeout)
                               : p->pool->alloc ();
    p->res = result::ok;
    if (p->blk == nullptr)
      {
        p->res = this_thread::thread ().interrupted () ? EINTR : ETIMEDOUT;
      }
    p->done = true;
    return nullptr;
  }

  void*
  lw_queue_func (void* args)
  {
    lw_args* p = static_cast<lw_args*> (args);
    p->res = (p->timeout != 0) ? p->queue->timed_receive (&p->msg, p->timeout)
                               : p->queue->receive (&p->msg);
    p->done = true;
    return nullptr;
  }

  // Busy wait with the scheduler locked, so that a woken thread cannot
  // run until its deadline has passed.
  void
  lw_busy_wait (clock::duration_t ticks)
  {
    clock::timestamp_t begin = sysclock.now ();
    while (sysclock.now () - begin < ticks)
      {
        __asm__ volatile ("" ::: "memory");
      }
  }

  // The timeout of the first waiter of the single wake-up tests; it must
  // not expire before the main thread releases the object, even when the
  // main thread is delayed.
  constexpr clock::duration_t lw_timeout_ticks
      = 2 * OS_INTEGER_TEST_STALL_TICKS;

  // Long enough for any scenario; used to end it when the test fails.
  constexpr clock::duration_t late_rescue_ticks = 200;

  // The block allocated by the main thread in the pool test.
  std::uintptr_t* lw_main_blk;

  void
  lw_sem_release (lw_args& p)
  {
    p.sem->post ();
  }

  void
  lw_pool_release (lw_args& p)
  {
    p.pool->free (lw_main_blk);
  }

  void
  lw_queue_release (lw_args& p)
  {
    std::uintptr_t m = 42;
    // Non-blocking, it is called with the scheduler locked.
    p.queue->try_send (&m);
  }

  // Waiter A (high) and waiter C (above_normal) block with `func`. With
  // the scheduler locked, `release` wakes A, the head of the waiting
  // list, which cannot run. If the timeout of A expires, A must still get
  // the resource, and C only after another release. If A is interrupted,
  // with `is_handoff` (the resource was given to A) A must keep it, and C
  // get it only after another release; otherwise A must return EINTR, and
  // C must get the resource.
  int
  lw_run (const char* name, const char* what, void* (*func) (void*),
          void (*release) (lw_args&), lw_args& a, lw_args& c, bool interrupt,
          bool is_handoff)
  {
    // A gets the resource, and C must wait for another release.
    bool is_kept = !interrupt || is_handoff;

    thread::attributes attr;
    attr.th_priority = thread::priority::high;
    thread tha{ "th-lwa", func, &a, attr };
    attr.th_priority = thread::priority::above_normal;
    thread thc{ "th-lwc", func, &c, attr };
    // Let both run and block.
    sysclock.sleep_for (1);

    {
      // ----- Enter critical section -----------------------------------------
      scheduler::critical_section scs;

      release (a);
      if (interrupt)
        {
          tha.interrupt ();
        }
      else
        {
          lw_busy_wait (2 * a.timeout);
        }
      // ----- Exit critical section ------------------------------------------
    }

    // Let both waiters run.
    sysclock.sleep_for (2);

    bool early = false;
    if (is_kept)
      {
        early = c.done;
        // Used only by the pool test.
        lw_main_blk = a.blk;
        release (c);
        sysclock.sleep_for (2);
      }

    bool lost = !c.done;
    if (lost)
      {
        // Release the remaining waiter.
        thc.interrupt ();
      }
    tha.join ();
    thc.join ();

    result_t expected = is_kept ? result_t{ result::ok } : result_t{ EINTR };
    if (a.res != expected || early || lost || c.res != result::ok)
      {
        // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
        printf ("%s - %s: first waiter returned %d, next waiter %s\n", name,
                what, static_cast<int> (a.res),
                lost ? "not woken" : (early ? "woken too early" : "woken"));
        return 1;
      }

    // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
    printf ("%s - %s %s ok\n", name, what,
            !interrupt
                ? "gets the object late"
                : (is_handoff ? "keeps the object" : "passes the wake-up on"));
    return 0;
  }

  // --------------------------------------------------------------------------

  // Direct hand-off tests: `post()` and `free()` give the token or the block
  // to the first waiting thread. The waiters have a lower priority than the
  // main thread, so they run only when it sleeps.

  // Long enough for a woken waiter to run and end.
  constexpr clock::duration_t ho_run_ticks = 2;

  // Let a waiter, which has a lower priority than the main thread, run and
  // block. A fixed sleep is not enough when a tick is delayed or comes
  // twice in a row, so wait for the state of the thread.
  void
  ho_wait_blocked (thread& th)
  {
    for (int i = 0; i < 1000 && th.state () != thread::state::suspended; ++i)
      {
        sysclock.sleep_for (1);
      }
  }

  // The priority received by ho_receive_func().
  message_queue::priority_t ho_mprio;

  void*
  ho_receive_func (void* args)
  {
    lw_args* p = static_cast<lw_args*> (args);
    p->res = p->queue->receive (&p->msg, &ho_mprio);
    p->done = true;
    return nullptr;
  }

  void*
  ho_send_func (void* args)
  {
    lw_args* p = static_cast<lw_args*> (args);
    p->res = p->queue->send (&p->msg);
    p->done = true;
    return nullptr;
  }

  int
  test_handoff (const char* name)
  {
    thread::attributes attr;
    attr.th_priority = thread::priority::below_normal;

    // A higher priority thread cannot take a token given to a waiter.
    {
      semaphore sem{ "sem-ho1" };
      lw_args w{
        &sem, nullptr, nullptr, 0, ENOTRECOVERABLE, nullptr, 0, false
      };
      thread th{ "th-ho1", lw_sem_func, &w, attr };
      // Let the waiter run and block.
      ho_wait_blocked (th);

      sem.post ();
      result_t res = sem.try_wait ();

      // Let the waiter run.
      sysclock.sleep_for (ho_run_ticks);
      if (!w.done)
        {
          // The token was taken; post another one, to end the waiter.
          sem.post ();
        }
      th.join ();

      if (res != EWOULDBLOCK || w.res != result::ok || sem.value () != 0)
        {
          // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
          printf ("%s - semaphore try_wait() after post() returned %d, "
                  "the waiter %d\n",
                  name, static_cast<int> (res), static_cast<int> (w.res));
          return 1;
        }
      // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
      printf ("%s - semaphore post() gives the token to the waiter ok\n",
              name);
    }

    // A higher priority thread cannot take a block given to a waiter.
    {
      lw_pool pool{ "mp-ho1" };
      std::uintptr_t* blk = pool.alloc ();
      lw_args w{
        nullptr, &pool, nullptr, 0, ENOTRECOVERABLE, nullptr, 0, false
      };
      thread th{ "th-ho2", lw_pool_func, &w, attr };
      ho_wait_blocked (th);

      pool.free (blk);
      std::uintptr_t* p = pool.try_alloc ();

      sysclock.sleep_for (ho_run_ticks);
      if (!w.done)
        {
          // The block was taken; free it again, to end the waiter.
          pool.free (p);
        }
      th.join ();
      if (w.blk != nullptr)
        {
          pool.free (w.blk);
        }

      if (p != nullptr || w.blk != blk)
        {
          // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
          printf ("%s - memory pool try_alloc() after free() returned %p\n",
                  name, static_cast<void*> (p));
          return 1;
        }
      // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
      printf ("%s - memory pool free() gives the block to the waiter ok\n",
              name);
    }

    // A token given to a waiter which is killed goes to the next waiter.
    {
      semaphore sem{ "sem-ho2" };
      lw_args w1{
        &sem, nullptr, nullptr, 0, ENOTRECOVERABLE, nullptr, 0, false
      };
      lw_args w2{
        &sem, nullptr, nullptr, 0, ENOTRECOVERABLE, nullptr, 0, false
      };
      thread th1{ "th-ho3", lw_sem_func, &w1, attr };
      ho_wait_blocked (th1);
      thread th2{ "th-ho4", lw_sem_func, &w2, attr };
      ho_wait_blocked (th2);

      // The token goes to th1, which cannot run before it is killed.
      sem.post ();
      th1.kill ();

      sysclock.sleep_for (ho_run_ticks);
      bool lost = !w2.done;
      if (lost)
        {
          th2.interrupt ();
        }
      th2.join ();

      if (w1.done || lost || w2.res != result::ok || sem.value () != 0)
        {
          // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
          printf ("%s - semaphore token of a killed waiter %s\n", name,
                  lost ? "lost" : "not passed on");
          return 1;
        }
      // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
      printf ("%s - semaphore token of a killed waiter passed on ok\n", name);
    }

    // A block given to a waiter which is killed goes to the next waiter.
    {
      lw_pool pool{ "mp-ho2" };
      std::uintptr_t* blk = pool.alloc ();
      lw_args w1{ nullptr,         &pool,   nullptr, 0,
                  ENOTRECOVERABLE, nullptr, 0,       false };
      lw_args w2{ nullptr,         &pool,   nullptr, 0,
                  ENOTRECOVERABLE, nullptr, 0,       false };
      thread th1{ "th-ho5", lw_pool_func, &w1, attr };
      ho_wait_blocked (th1);
      thread th2{ "th-ho6", lw_pool_func, &w2, attr };
      ho_wait_blocked (th2);

      // The block goes to th1, which cannot run before it is killed.
      pool.free (blk);
      th1.kill ();

      sysclock.sleep_for (ho_run_ticks);
      bool lost = !w2.done;
      if (lost)
        {
          th2.interrupt ();
        }
      th2.join ();
      if (w2.blk != nullptr)
        {
          pool.free (w2.blk);
        }

      if (w1.done || lost || w2.blk != blk || pool.count () != 0)
        {
          // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
          printf ("%s - memory pool block of a killed waiter %s\n", name,
                  lost ? "lost" : "not passed on");
          return 1;
        }
      // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
      printf ("%s - memory pool block of a killed waiter passed on ok\n",
              name);
    }

    // A higher priority thread cannot take a message given to a waiting
    // receiver, which also receives its priority.
    {
      lw_queue queue{ "mq-ho1" };
      lw_args w{ nullptr,         nullptr, &queue, 0,
                 ENOTRECOVERABLE, nullptr, 0,      false };
      ho_mprio = 0;
      thread th{ "th-ho7", ho_receive_func, &w, attr };
      ho_wait_blocked (th);

      std::uintptr_t m = 7;
      queue.try_send (&m, 3);
      std::uintptr_t r = 0;
      result_t res = queue.try_receive (&r);

      sysclock.sleep_for (ho_run_ticks);
      if (!w.done)
        {
          // The message was taken; send another one, to end the waiter.
          m = 8;
          queue.try_send (&m);
        }
      th.join ();

      if (res != EWOULDBLOCK || w.res != result::ok || w.msg != 7
          || ho_mprio != 3)
        {
          // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
          printf ("%s - message queue try_receive() after send() returned "
                  "%d, the waiter %d, message %u, priority %u\n",
                  name, static_cast<int> (res), static_cast<int> (w.res),
                  static_cast<unsigned int> (w.msg),
                  static_cast<unsigned int> (ho_mprio));
          return 1;
        }
      // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
      printf ("%s - message queue send() gives the message to the waiter "
              "ok\n",
              name);
    }

    // A higher priority thread cannot take the room made for a waiting
    // sender.
    {
      lw_queue queue{ "mq-ho2" };
      std::uintptr_t m = 1;
      queue.try_send (&m);
      lw_args w{ nullptr,         nullptr, &queue, 0,
                 ENOTRECOVERABLE, nullptr, 2,      false };
      thread th{ "th-ho8", ho_send_func, &w, attr };
      ho_wait_blocked (th);

      std::uintptr_t r1 = 0;
      queue.try_receive (&r1);
      m = 3;
      result_t res = queue.try_send (&m);

      sysclock.sleep_for (ho_run_ticks);
      std::uintptr_t r2 = 0;
      queue.try_receive (&r2);
      // Let the waiter send, if the room was taken.
      sysclock.sleep_for (ho_run_ticks);
      th.join ();
      std::uintptr_t r3 = 0;
      queue.try_receive (&r3);

      if (res != EWOULDBLOCK || w.res != result::ok || r1 != 1 || r2 != 2)
        {
          // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
          printf ("%s - message queue try_send() after receive() returned "
                  "%d, the waiter %d, messages %u %u\n",
                  name, static_cast<int> (res), static_cast<int> (w.res),
                  static_cast<unsigned int> (r2),
                  static_cast<unsigned int> (r3));
          return 1;
        }
      // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
      printf ("%s - message queue receive() sends the message of the waiter "
              "ok\n",
              name);
    }

    // A message given to a receiver which is killed goes to the next
    // receiver.
    {
      lw_queue queue{ "mq-ho3" };
      lw_args w1{ nullptr,         nullptr, &queue, 0,
                  ENOTRECOVERABLE, nullptr, 0,      false };
      lw_args w2{ nullptr,         nullptr, &queue, 0,
                  ENOTRECOVERABLE, nullptr, 0,      false };
      thread th1{ "th-ho9", lw_queue_func, &w1, attr };
      ho_wait_blocked (th1);
      thread th2{ "th-ho10", lw_queue_func, &w2, attr };
      ho_wait_blocked (th2);

      // The message goes to th1, which cannot run before it is killed.
      std::uintptr_t m = 5;
      queue.try_send (&m);
      th1.kill ();

      sysclock.sleep_for (ho_run_ticks);
      bool lost = !w2.done;
      if (lost)
        {
          th2.interrupt ();
        }
      th2.join ();

      if (w1.done || lost || w2.res != result::ok || w2.msg != 5
          || queue.length () != 0)
        {
          // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
          printf ("%s - message of a killed receiver %s\n", name,
                  lost ? "lost" : "not passed on");
          return 1;
        }
      // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
      printf ("%s - message of a killed receiver passed on ok\n", name);
    }

    return 0;
  }

  // --------------------------------------------------------------------------

  // Pending interrupt tests: a wait entered with the interrupt flag
  // already set must return EINTR without blocking.

  constexpr clock::duration_t pi_timeout = 10;

  // Check the result, then clear the flag.
  bool
  pi_check (const char* name, const char* what, result_t res,
            clock::timestamp_t begin)
  {
    clock::duration_t elapsed
        = static_cast<clock::duration_t> (sysclock.now () - begin);
    this_thread::thread ().interrupt (false);
    // Without blocking: a wait which blocks ends with a timeout, or
    // succeeds, so the result is enough; the elapsed time is only reported,
    // since a stall of the emulator or of the host can make it long.
    if (res != EINTR)
      {
        // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
        printf ("%s - interrupted %s returned %d after %u ticks\n", name, what,
                static_cast<int> (res), static_cast<unsigned int> (elapsed));
        return false;
      }
    return true;
  }

  void*
  pi_mutex_owner_func (void* args)
  {
    mutex* mx = static_cast<mutex*> (args);
    mx->lock ();
    sysclock.sleep_for (2 * pi_timeout);
    mx->unlock ();
    return nullptr;
  }

  void*
  pi_post_func (void* args)
  {
    sysclock.sleep_for (pi_timeout / 2);
    static_cast<semaphore*> (args)->post ();
    return nullptr;
  }

  int
  test_pending_interrupt (const char* name)
  {
    // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
    printf ("\n%s - Pending interrupts\n", name);

    thread& crt = this_thread::thread ();
    clock::timestamp_t begin;
    result_t res;

    // Thread event flags.
    crt.interrupt ();
    begin = sysclock.now ();
    res = this_thread::flags_timed_wait (0x1, pi_timeout);
    if (!pi_check (name, "flags_timed_wait()", res, begin))
      {
        return 1;
      }

    // Clock sleep.
    crt.interrupt ();
    begin = sysclock.now ();
    res = sysclock.sleep_for (pi_timeout);
    if (!pi_check (name, "sleep_for()", res, begin))
      {
        return 1;
      }

    // Semaphore.
    semaphore sem{ "sem-pi" };
    crt.interrupt ();
    begin = sysclock.now ();
    res = sem.timed_wait (pi_timeout);
    if (!pi_check (name, "semaphore timed_wait()", res, begin))
      {
        return 1;
      }

    // A wait that completes without blocking still succeeds.
    sem.post ();
    crt.interrupt ();
    res = sem.timed_wait (pi_timeout);
    crt.interrupt (false);
    if (res != result::ok)
      {
        // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
        printf ("%s - interrupted semaphore timed_wait() with a token "
                "returned %d\n",
                name, static_cast<int> (res));
        return 1;
      }

    // After the flag is cleared, waits block again.
    res = sem.timed_wait (2);
    if (res != ETIMEDOUT)
      {
        // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
        printf ("%s - semaphore timed_wait() after interrupt(false) returned "
                "%d\n",
                name, static_cast<int> (res));
        return 1;
      }

    // Untimed: a helper posts later, so that a wait which blocks does
    // not hang the test.
    {
      thread th{ "th-pi-post", pi_post_func, &sem };
      crt.interrupt ();
      begin = sysclock.now ();
      res = sem.wait ();
      if (!pi_check (name, "semaphore wait()", res, begin))
        {
          return 1;
        }
      // The helper token is still delivered.
      res = sem.wait ();
      th.join ();
      if (res != result::ok)
        {
          // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
          printf ("%s - semaphore wait() after interrupt(false) returned "
                  "%d\n",
                  name, static_cast<int> (res));
          return 1;
        }
    }

    // Mutex owned by another thread.
    {
      mutex mx{ "mx-pi" };
      thread th{ "th-pi-mx", pi_mutex_owner_func, &mx };
      // Let the owner lock it; wait for it, instead of assuming that one
      // tick is enough.
      for (int i = 0; i < 1000 && mx.owner () == nullptr; ++i)
        {
          sysclock.sleep_for (1);
        }

      crt.interrupt ();
      begin = sysclock.now ();
      res = mx.timed_lock (pi_timeout);
      if (!pi_check (name, "mutex timed_lock()", res, begin))
        {
          return 1;
        }
      th.join ();
    }

    // Memory pool, no free block.
    {
      lw_pool pool{ "mp-pi" };
      std::uintptr_t* blk = pool.alloc ();
      crt.interrupt ();
      begin = sysclock.now ();
      std::uintptr_t* p = pool.timed_alloc (pi_timeout);
      res = (p == nullptr) ? static_cast<result_t> (EINTR)
                           : static_cast<result_t> (result::ok);
      if (!pi_check (name, "memory pool timed_alloc()", res, begin))
        {
          return 1;
        }
      pool.free (blk);
    }

    // Message queue, empty.
    {
      lw_queue queue{ "mq-pi" };
      std::uintptr_t msg;
      crt.interrupt ();
      begin = sysclock.now ();
      res = queue.timed_receive (&msg, pi_timeout);
      if (!pi_check (name, "message queue timed_receive()", res, begin))
        {
          return 1;
        }
    }

    // Event flags, not raised.
    {
      event_flags ev{ "ev-pi" };
      crt.interrupt ();
      begin = sysclock.now ();
      res = ev.timed_wait (0x1, pi_timeout);
      if (!pi_check (name, "event flags timed_wait()", res, begin))
        {
          return 1;
        }
    }

    // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
    printf ("%s - pending interrupts ok\n", name);
    return 0;
  }

  // --------------------------------------------------------------------------

  // A mutex created with mx_interruptible false ignores interrupt(), as
  // pthread_mutex_lock(), pthread_mutex_timedlock(), and
  // pthread_mutex_clocklock() must never return EINTR.

  void*
  um_interrupt_func (void* args)
  {
    sysclock.sleep_for (pi_timeout / 2);
    static_cast<thread*> (args)->interrupt ();
    return nullptr;
  }

  bool
  um_check (const char* name, const char* what, result_t expected,
            result_t res, clock::timestamp_t begin,
            clock::duration_t min_elapsed)
  {
    clock::duration_t elapsed
        = static_cast<clock::duration_t> (sysclock.now () - begin);
    thread& crt = this_thread::thread ();
    bool still_set = crt.interrupted ();
    crt.interrupt (false);
    if (res != expected || elapsed < min_elapsed || !still_set)
      {
        // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
        printf ("%s - uninterruptible mutex %s returned %d after %u ticks, "
                "flag %d\n",
                name, what, static_cast<int> (res),
                static_cast<unsigned int> (elapsed),
                static_cast<int> (still_set));
        return false;
      }
    return true;
  }

  int
  test_uninterruptible_mutex (const char* name)
  {
    // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
    printf ("\n%s - Uninterruptible mutex\n", name);

    thread& crt = this_thread::thread ();
    clock::timestamp_t begin;
    result_t res;

    mutex::attributes attr;
    attr.mx_interruptible = false;
    mutex mx{ "mx-um", attr };

    // A pending interrupt does not affect a free mutex.
    {
      crt.interrupt ();
      begin = sysclock.now ();
      res = mx.lock ();
      mx.unlock ();
      if (!um_check (name, "lock() of a free mutex", result::ok, res, begin,
                     0))
        {
          return 1;
        }

      crt.interrupt ();
      begin = sysclock.now ();
      res = mx.timed_lock (pi_timeout);
      mx.unlock ();
      if (!um_check (name, "timed_lock() of a free mutex", result::ok, res,
                     begin, 0))
        {
          return 1;
        }

      crt.interrupt ();
      begin = sysclock.now ();
      res = mx.lock_until (sysclock.now () + pi_timeout);
      mx.unlock ();
      if (!um_check (name, "lock_until() of a free mutex", result::ok, res,
                     begin, 0))
        {
          return 1;
        }
    }

    // A pending interrupt does not end the waits for a locked mutex; the
    // owner holds it for 2 * pi_timeout.
    {
      thread th{ "th-um-owner", pi_mutex_owner_func, &mx };
      // Let the owner lock it.
      sysclock.sleep_for (1);

      crt.interrupt ();
      begin = sysclock.now ();
      res = mx.timed_lock (pi_timeout / 2);
      if (!um_check (name, "timed_lock()", ETIMEDOUT, res, begin,
                     pi_timeout / 2 - 1))
        {
          return 1;
        }

      crt.interrupt ();
      begin = sysclock.now ();
      res = mx.lock_until (sysclock.now () + pi_timeout / 2);
      if (!um_check (name, "lock_until()", ETIMEDOUT, res, begin,
                     pi_timeout / 2 - 1))
        {
          return 1;
        }

      crt.interrupt ();
      begin = sysclock.now ();
      res = mx.lock ();
      mx.unlock ();
      // The owner still holds it for about pi_timeout ticks.
      if (!um_check (name, "lock() with a pending interrupt", result::ok, res,
                     begin, pi_timeout / 2))
        {
          return 1;
        }
      th.join ();
    }

    // An interrupt() while waiting does not end the wait either.
    {
      thread th{ "th-um-owner", pi_mutex_owner_func, &mx };
      sysclock.sleep_for (1);
      thread ti{ "th-um-interrupt", um_interrupt_func, &crt };

      begin = sysclock.now ();
      res = mx.lock ();
      mx.unlock ();
      // The interrupt arrives after pi_timeout / 2 ticks, the owner
      // releases the mutex after about 2 * pi_timeout - 1.
      if (!um_check (name, "lock() interrupted while waiting", result::ok, res,
                     begin, pi_timeout))
        {
          return 1;
        }
      ti.join ();
      th.join ();
    }

    // The default mutex still returns EINTR.
    {
      mutex dmx{ "mx-um-default" };
      thread th{ "th-um-owner", pi_mutex_owner_func, &dmx };
      sysclock.sleep_for (1);

      crt.interrupt ();
      begin = sysclock.now ();
      res = dmx.lock ();
      if (!pi_check (name, "default mutex lock()", res, begin))
        {
          return 1;
        }
      th.join ();
    }

    // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
    printf ("%s - uninterruptible mutex ok\n", name);
    return 0;
  }

  // --------------------------------------------------------------------------

  // Timer callback counter for the timers tests.
  uint32_t volatile tm_count;

  void
  tm_count_func (void* args __attribute__ ((unused)))
  {
    tm_count = tm_count + 1;
  }

  // --------------------------------------------------------------------------

  // The thread interrupted by the timer callback, and the result of the
  // check that the callback runs in an interrupt handler.
  thread* volatile interrupted_thread;
  bool volatile interrupted_in_handler;

  void
  interrupted_thread_func (void* args __attribute__ ((unused)))
  {
    interrupted_in_handler = interrupts::in_handler_mode ();
    interrupted_thread = scheduler::current_thread ();
  }

  // --------------------------------------------------------------------------

  // Threads for the kill() tests.
  void*
  kill_sleeper_func (void* args __attribute__ ((unused)))
  {
    sysclock.sleep_for (100);
    return nullptr;
  }

  void*
  kill_quick_func (void* args __attribute__ ((unused)))
  {
    return nullptr;
  }

  // --------------------------------------------------------------------------

  void*
  cv_timed_wait_func (void* args)
  {
    cv_timed_wait_args* p = static_cast<cv_timed_wait_args*> (args);

    p->mx->lock ();
    p->res = p->cv->timed_wait (*p->mx, p->timeout);
    p->mx->unlock ();

    return nullptr;
  }

  // --------------------------------------------------------------------------

// Armv8-M and Armv8.1-M Mainline (M33, M55, M85).
#if defined(__ARM_ARCH_PROFILE) && (__ARM_ARCH_PROFILE == 'M') \
    && (__ARM_ARCH >= 8) && (__ARM_ARCH_ISA_THUMB == 2)

  // The PSPLIM that the port sets for a thread: after the stack magic
  // word at the bottom, rounded up to 8 bytes.
  uint32_t
  expected_psplim (thread& th)
  {
    return (reinterpret_cast<uint32_t> (th.stack ().bottom ())
            + static_cast<uint32_t> (sizeof (thread::stack::element_t)) + 7U)
           & ~7U;
  }

  uint32_t
  read_psplim (void)
  {
    uint32_t psplim;
    __asm__ volatile ("mrs %0, psplim" : "=r"(psplim));
    return psplim;
  }

  uint32_t volatile psplim_thread_value;
  uint32_t volatile psplim_thread_expected;

  void*
  psplim_func (void* args __attribute__ ((unused)))
  {
    psplim_thread_value = read_psplim ();
    psplim_thread_expected = expected_psplim (this_thread::thread ());
    return nullptr;
  }

#endif

  // --------------------------------------------------------------------------

  // The storage of the message queues and of the memory pools: the
  // messages and the blocks hold the links of the free lists, so they
  // must be aligned to a pointer, even when the storage given by the
  // user is not aligned, and when the size of a message or of a block is
  // not a multiple of the size of a pointer. The unaligned accesses fault
  // on Armv6-M (Cortex-M0/M0+), and work, slower, on the other cores.
  // GitHub issue micro-os-plus/micro-os-plus-iii-rtos-xpack#159.

  // The size of a message (and of a block): at least a pointer, which
  // holds the link of the free list, and not a multiple of a pointer
  // (6 bytes on 32-bit, 10 bytes on 64-bit).
  constexpr std::size_t storage_msg_size = sizeof (void*) + 2;
  constexpr std::size_t storage_msgs = 4;

  // The pattern of the free bytes of the storage.
  constexpr std::uint8_t storage_fill = 0xA5;

  // The content of message `i` of round `round`.
  std::uint8_t
  storage_msg_byte (std::size_t i, std::size_t j, unsigned int round)
  {
    return static_cast<std::uint8_t> (0x10 * (i + 1) + j + round);
  }

  // The message type, for the inclusive objects.
  struct storage_msg_t
  {
    std::array<std::uint8_t, storage_msg_size> bytes;
  };

  // The storage of the queue, aligned to a pointer, larger than needed;
  // it is used from its second byte, so the queue must skip the first
  // pointer (3 or 7 bytes), and leave the last bytes free.
  alignas (void*) std::array<std::uint8_t, 256> storage_queue_area;

  // Absolute timeouts: the `*_until()` functions wait until a deadline
  // given as a time stamp of a clock.

  using ab_queue = message_queue_inclusive<std::uintptr_t, 1>;

  struct ab_args
  {
    semaphore* sem;
    mutex* mtx;
    condition_variable* cv;
    lw_pool* pool;
    ab_queue* queue;
    event_flags* evf;
    thread* thr;
    // The block that the pool case frees.
    std::uintptr_t* blk;
    // 0 semaphore, 1 mutex, 2 condition variable, 3 pool, 4 queue send,
    // 5 queue receive, 6 event flags, 7 thread flags, 8 rtclock offset.
    int kind;
    clock::duration_t delay;
  };

  // Does the action that satisfies the wait, after the delay.
  void*
  ab_func (void* args)
  {
    ab_args* p = static_cast<ab_args*> (args);
    sysclock.sleep_for (p->delay);
    std::uintptr_t msg = 0;
    switch (p->kind)
      {
      case 0:
        p->sem->post ();
        break;
      case 1:
        p->mtx->unlock ();
        break;
      case 2:
        // The main thread holds the mutex until it waits, so the signal
        // cannot come before the wait, even if the main thread is delayed.
        p->mtx->lock ();
        p->cv->signal ();
        p->mtx->unlock ();
        break;
      case 3:
        p->pool->free (p->blk);
        break;
      case 4:
        p->queue->try_receive (&msg);
        break;
      case 5:
        p->queue->send (&msg);
        break;
      case 6:
        p->evf->raise (0x1);
        break;
      case 7:
        p->thr->flags_raise (0x1);
        break;
      case 8:
        rtclock.offset (1000);
        break;
      default:
        break;
      }
    return nullptr;
  }

  // The result of an allocation: a timeout if there is no block.
  result_t
  ab_result (const void* p)
  {
    if (p == nullptr)
      {
        return ETIMEDOUT;
      }
    return result::ok;
  }

  // The elapsed ticks must be in [min, max].
  bool
  ab_check (const char* name, const char* what, result_t res,
            result_t expected, clock::timestamp_t start, clock::duration_t min,
            clock::duration_t max)
  {
    clock::timestamp_t elapsed = sysclock.now () - start;
    if (res != expected || elapsed < min || elapsed > max)
      {
        // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
        printf ("%s - %s returned %d after %u ticks, expected %d in %u..%u\n",
                name, what, static_cast<int> (res),
                static_cast<unsigned int> (elapsed),
                static_cast<int> (expected), static_cast<unsigned int> (min),
                static_cast<unsigned int> (max));
        return false;
      }
    // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
    printf ("%s - %s ok\n", name, what);
    return true;
  }

  int
  test_absolute_timeouts (const char* name)
  {
    // The waiters are woken by a thread which runs while this one blocks.
    thread::attributes attr;
    attr.th_priority = thread::priority::above_normal;

    // Avoid a deadline that wraps, as `now () - 1` would at startup.
    sysclock.sleep_for (3);

    semaphore sem{ "sem-ab" };
    mutex mtx{ "mtx-ab" };
    condition_variable cv{ "cv-ab" };
    lw_pool pool{ "mp-ab" };
    ab_queue queue{ "mq-ab" };
    event_flags evf{ "ev-ab" };
    constexpr clock::duration_t span = 5;
    // The ticks that a check tolerates in addition to the expected time:
    // on a slow emulated target, creating a thread or a stall of the host
    // may last a tick or more, and the clock has only a resolution of a
    // tick. A deadline in the past that is waited for, or lost, takes much
    // longer, up to the deadline, so it is still detected.
    constexpr clock::duration_t max_stall = OS_INTEGER_TEST_STALL_TICKS;
    std::uintptr_t msg = 7;
    std::uintptr_t rmsg = 0;
    flags::mask_t ofl = 0;
    clock::timestamp_t start;

    // ----- The deadline already passed, nothing available: no wait. -------
    start = sysclock.now ();
    if (!ab_check (name, "semaphore wait_until() in the past",
                   sem.wait_until (start - 1), ETIMEDOUT, start, 0, max_stall))
      return 1;

    {
      lw_pool full{ "mp-ab2" };
      std::uintptr_t* blk = full.alloc ();
      start = sysclock.now ();
      void* p = full.alloc_until (start - 1);
      if (!ab_check (name, "pool alloc_until() in the past", ab_result (p),
                     ETIMEDOUT, start, 0, max_stall))
        return 1;
      full.free (blk);
      // A block available: the deadline in the past does not matter.
      start = sysclock.now ();
      blk = static_cast<std::uintptr_t*> (full.alloc_until (start - 1));
      if (blk == nullptr)
        {
          // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
          printf ("%s - pool alloc_until() with a free block failed\n", name);
          return 1;
        }
      full.free (blk);
    }

    start = sysclock.now ();
    if (!ab_check (name, "queue receive_until() in the past",
                   queue.receive_until (&rmsg, start - 1), ETIMEDOUT, start, 0,
                   max_stall))
      return 1;
    if (queue.try_send (&msg) != result::ok)
      return 1;
    start = sysclock.now ();
    if (!ab_check (name, "queue send_until() full, in the past",
                   queue.send_until (&msg, start - 1), ETIMEDOUT, start, 0,
                   max_stall))
      return 1;
    if (!ab_check (name, "queue receive_until() with a message",
                   queue.receive_until (&rmsg, sysclock.now () - 1),
                   result::ok, start, 0, max_stall))
      return 1;
    start = sysclock.now ();
    if (!ab_check (name, "queue send_until() with space",
                   queue.send_until (&msg, start - 1), result::ok, start, 0,
                   max_stall))
      return 1;
    queue.try_receive (&rmsg);

    start = sysclock.now ();
    if (!ab_check (name, "event flags wait_until() in the past",
                   evf.wait_until (0x1, start - 1, &ofl), ETIMEDOUT, start, 0,
                   max_stall))
      return 1;
    evf.raise (0x1);
    start = sysclock.now ();
    if (!ab_check (name, "event flags wait_until() with the flag raised",
                   evf.wait_until (0x1, start - 1, &ofl), result::ok, start, 0,
                   max_stall))
      return 1;

    start = sysclock.now ();
    if (!ab_check (name, "thread flags wait_until() in the past",
                   this_thread::flags_wait_until (0x1, start - 1), ETIMEDOUT,
                   start, 0, max_stall))
      return 1;

    sem.post ();
    start = sysclock.now ();
    if (!ab_check (name, "semaphore wait_until() with a token, in the past",
                   sem.wait_until (start - 1), result::ok, start, 0,
                   max_stall))
      return 1;

    // ----- The deadline is reached. ----------------------------------------
    start = sysclock.now ();
    if (!ab_check (name, "semaphore wait_until() timeout",
                   sem.wait_until (start + span), ETIMEDOUT, start, span,
                   span + max_stall))
      return 1;
    start = sysclock.now ();
    if (!ab_check (name, "semaphore wait_until() on sysclock timeout",
                   sem.wait_until (start + span, sysclock), ETIMEDOUT, start,
                   span, span + max_stall))
      return 1;
    start = sysclock.now ();
    if (!ab_check (name, "queue receive_until() timeout",
                   queue.receive_until (&rmsg, start + span), ETIMEDOUT, start,
                   span, span + max_stall))
      return 1;
    start = sysclock.now ();
    if (!ab_check (name, "event flags wait_until() timeout",
                   evf.wait_until (0x1, start + span, &ofl), ETIMEDOUT, start,
                   span, span + max_stall))
      return 1;
    start = sysclock.now ();
    if (!ab_check (name, "thread flags wait_until() timeout",
                   this_thread::flags_wait_until (0x1, start + span),
                   ETIMEDOUT, start, span, span + max_stall))
      return 1;
    start = sysclock.now ();
    {
      lw_pool full{ "mp-ab3" };
      std::uintptr_t* blk = full.alloc ();
      void* p = full.alloc_until (start + span);
      if (!ab_check (name, "pool alloc_until() timeout", ab_result (p),
                     ETIMEDOUT, start, span, span + max_stall))
        return 1;
      full.free (blk);
    }
    // Condition variable and mutex: the timeout re-locks the mutex.
    mtx.lock ();
    start = sysclock.now ();
    if (!ab_check (name, "condition variable wait_until() timeout",
                   cv.wait_until (mtx, start + span), ETIMEDOUT, start, span,
                   span + max_stall))
      return 1;
    mtx.unlock ();

    // ----- The wait is satisfied before the deadline. ----------------------
    constexpr clock::duration_t delay = 2;
    ab_args a{
      &sem,    &mtx, &cv,  &pool, &queue, &evf, &this_thread::thread (),
      nullptr, 0,    delay
    };
    constexpr int kinds = 8;
    for (int k = 0; k < kinds; ++k)
      {
        a.kind = k;
        sem.try_wait ();
        evf.clear (0x1);
        this_thread::flags_clear (0x1);
        if (k == 1)
          {
            // The mutex has its own case, below.
            continue;
          }
        a.blk = nullptr;
        if (k == 3)
          {
            a.blk = pool.try_alloc ();
          }
        if (k == 4)
          {
            queue.try_send (&msg);
          }
        if (k == 2)
          {
            // Locked before the thread starts; see ab_func().
            mtx.lock ();
          }
        thread th{ "th-ab", ab_func, &a, attr };
        start = sysclock.now ();
        clock::timestamp_t deadline = start + 10 * span;
        result_t res = ENOTRECOVERABLE;
        const char* what = "";
        switch (k)
          {
          case 0:
            what = "semaphore wait_until() satisfied";
            res = sem.wait_until (deadline);
            break;
          case 2:
            what = "condition variable wait_until() signalled";
            res = cv.wait_until (mtx, deadline);
            mtx.unlock ();
            break;
          case 3:
            what = "pool alloc_until() satisfied";
            {
              void* p = pool.alloc_until (deadline);
              res = ab_result (p);
              if (p != nullptr)
                {
                  pool.free (static_cast<std::uintptr_t*> (p));
                }
            }
            break;
          case 4:
            what = "queue send_until() satisfied";
            res = queue.send_until (&msg, deadline);
            break;
          case 5:
            what = "queue receive_until() satisfied";
            res = queue.receive_until (&rmsg, deadline);
            break;
          case 6:
            what = "event flags wait_until() satisfied";
            res = evf.wait_until (0x1, deadline, &ofl);
            break;
          case 7:
            what = "thread flags wait_until() satisfied";
            res = this_thread::flags_wait_until (0x1, deadline);
            break;
          default:
            break;
          }
        th.join ();
        if (!ab_check (name, what, res, result::ok, start, 0, 5 * span))
          return 1;
        // Drain the objects for the next case.
        queue.try_receive (&rmsg);
      }

    // ----- A mutex held by another thread. ---------------------------------
    {
      // Takes the mutex, and keeps it until the gate is posted or, without
      // a gate, for two ticks.
      struct locker
      {
        mutex* m;
        semaphore* gate;
        static void*
        func (void* args)
        {
          locker* l = static_cast<locker*> (args);
          l->m->lock ();
          if (l->gate != nullptr)
            {
              l->gate->wait ();
            }
          else
            {
              sysclock.sleep_for (2);
            }
          l->m->unlock ();
          return nullptr;
        }
      };
      locker l1{ &mtx, nullptr };
      thread th{ "th-ab-mtx", locker::func, &l1, attr };
      // Let the thread take the mutex.
      sysclock.sleep_for (1);
      start = sysclock.now ();
      result_t res = mtx.lock_until (start + 10 * span);
      if (res == result::ok)
        {
          mtx.unlock ();
        }
      th.join ();
      if (!ab_check (name, "mutex lock_until() satisfied", res, result::ok,
                     start, 0, max_stall + 2))
        return 1;

      // The mutex stays locked until the gate is posted, so that the
      // check does not depend on the timing.
      semaphore gate{ "sem-ab-gate" };
      locker l2{ &mtx, &gate };
      thread th2{ "th-ab-mtx2", locker::func, &l2, attr };
      sysclock.sleep_for (1);
      start = sysclock.now ();
      res = mtx.lock_until (start);
      if (res == result::ok)
        {
          mtx.unlock ();
        }
      gate.post ();
      th2.join ();
      if (!ab_check (name, "mutex lock_until() in the past, held", res,
                     ETIMEDOUT, start, 0, max_stall))
        return 1;
    }

    // ----- An adjustable clock: an offset change moves the deadline. -------
    {
      ab_args b{ &sem, &mtx,    &cv,     &pool, &queue,
                 &evf, nullptr, nullptr, 8,     delay };
      // The deadline is computed before the thread changes the offset.
      clock::timestamp_t far_deadline = rtclock.now () + 500;
      thread th{ "th-ab-rtc", ab_func, &b, attr };
      start = sysclock.now ();
      // The deadline is far away, until the offset is changed.
      result_t res = sem.wait_until (far_deadline, rtclock);
      th.join ();
      rtclock.offset (0);
      if (!ab_check (name, "wait_until() on rtclock, offset moves it", res,
                     ETIMEDOUT, start, 0, 5 * span))
        return 1;
    }

    return 0;
  }

  // The size of the buffer of a receive: POSIX requires it to be not
  // smaller than the messages of the queue; a larger one is accepted, and
  // only the message size is written (#2 of the POSIX compatibility review).

  using rs_queue = message_queue_inclusive<storage_msg_t, 2>;

  constexpr std::size_t rs_extra = 8;

  using rs_buffer
      = std::array<std::uint8_t, sizeof (storage_msg_t) + rs_extra>;

  struct rs_args
  {
    message_queue* queue;
    rs_buffer* buf;
    result_t res;
    int done;
  };

  void*
  rs_receive_func (void* args)
  {
    auto* p = static_cast<rs_args*> (args);
    p->res = p->queue->receive (p->buf->data (), p->buf->size ());
    p->done = 1;
    return nullptr;
  }

  // The first `size` bytes must be the message, `size_sent` bytes of
  // message and zeros, and the rest of the buffer untouched.
  bool
  rs_same (const rs_buffer& buf, unsigned int index, std::size_t size_sent)
  {
    bool same = true;
    for (std::size_t j = 0; j < sizeof (storage_msg_t); ++j)
      {
        std::uint8_t expected
            = (j < size_sent) ? storage_msg_byte (index, j, 0) : 0;
        same = same && (buf[j] == expected);
      }
    for (std::size_t j = sizeof (storage_msg_t); j < buf.size (); ++j)
      {
        same = same && (buf[j] == storage_fill);
      }
    return same;
  }

  int
  test_receive_buffer_size (const char* name)
  {
    rs_queue queue{ "mq-rb" };
    message_queue& q = queue;
    constexpr std::size_t size = sizeof (storage_msg_t);
    rs_buffer big;

    // A larger buffer, in each of the receive functions, with a full
    // message, and with a shorter one, padded with zeros.
    for (unsigned int form = 0; form < 8; ++form)
      {
        std::size_t size_sent = (form < 4) ? size : size - 2;

        storage_msg_t out;
        for (std::size_t j = 0; j < size; ++j)
          {
            out.bytes[j] = storage_msg_byte (form % 4, j, 0);
          }
        if (q.try_send (&out, size_sent, 3) != result::ok)
          {
            // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
            printf ("%s - message queue try_send() %u failed\n", name, form);
            return 1;
          }

        big.fill (storage_fill);
        message_queue::priority_t prio = 0;
        result_t res;
        switch (form % 4)
          {
          case 0:
            res = q.receive (big.data (), big.size (), &prio);
            break;
          case 1:
            res = q.try_receive (big.data (), big.size (), &prio);
            break;
          case 2:
            res = q.timed_receive (big.data (), big.size (), 5, &prio);
            break;
          default:
            res = q.receive_until (big.data (), big.size (),
                                   sysclock.now () + 5, &prio);
            break;
          }

        if (res != result::ok || prio != 3
            || !rs_same (big, form % 4, size_sent))
          {
            // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
            printf ("%s - message queue receive %u with a larger buffer "
                    "returned %d, priority %u, wrong content\n",
                    name, form, static_cast<int> (res),
                    static_cast<unsigned int> (prio));
            return 1;
          }
      }
    // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
    printf ("%s - message queue receive with a larger buffer ok\n", name);

    // A larger buffer, for a thread which waits for the message, which is
    // given to it directly; a short message is padded up to the message
    // size only.
    {
      thread::attributes attr;
      attr.th_priority = thread::priority::below_normal;

      big.fill (storage_fill);
      rs_args w{ &q, &big, ENOTRECOVERABLE, 0 };
      thread th{ "th-rb", rs_receive_func, &w, attr };
      ho_wait_blocked (th);

      storage_msg_t out;
      for (std::size_t j = 0; j < size; ++j)
        {
          out.bytes[j] = storage_msg_byte (5, j, 0);
        }
      result_t sent = q.try_send (&out, size - 2);
      th.join ();

      if (sent != result::ok || w.done == 0 || w.res != result::ok
          || !rs_same (big, 5, size - 2))
        {
          // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
          printf ("%s - message queue send() to a waiter with a larger "
                  "buffer returned %d, the waiter %d, wrong content\n",
                  name, static_cast<int> (sent), static_cast<int> (w.res));
          return 1;
        }
      // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
      printf ("%s - message queue send() to a waiter with a larger buffer "
              "ok\n",
              name);
    }

    // A killed waiter with a larger buffer: the message is sent again, with
    // the size of the messages of the queue, not with that of the buffer.
    {
      thread::attributes attr;
      attr.th_priority = thread::priority::below_normal;

      big.fill (storage_fill);
      rs_args w{ &q, &big, ENOTRECOVERABLE, 0 };
      thread th{ "th-rb2", rs_receive_func, &w, attr };
      ho_wait_blocked (th);

      // The message goes to the waiter, which cannot run before it is
      // killed.
      storage_msg_t out;
      for (std::size_t j = 0; j < size; ++j)
        {
          out.bytes[j] = storage_msg_byte (6, j, 0);
        }
      q.try_send (&out, size, 4);
      th.kill ();

      big.fill (storage_fill);
      message_queue::priority_t prio = 0;
      result_t res = q.try_receive (big.data (), big.size (), &prio);
      if (w.done != 0 || res != result::ok || prio != 4
          || !rs_same (big, 6, size))
        {
          // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
          printf ("%s - message of a killed receiver with a larger buffer "
                  "%s, try_receive() returned %d, priority %u\n",
                  name, w.done != 0 ? "was received" : "not sent again",
                  static_cast<int> (res), static_cast<unsigned int> (prio));
          return 1;
        }
      // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
      printf ("%s - message of a killed receiver with a larger buffer sent "
              "again ok\n",
              name);
    }

#if defined(NDEBUG)
    // A smaller buffer is refused, and the message remains in the queue;
    // in the debug builds this is an assertion.
    {
      storage_msg_t out;
      for (std::size_t j = 0; j < size; ++j)
        {
          out.bytes[j] = storage_msg_byte (7, j, 0);
        }
      q.try_send (&out, size, 2);

      std::array<std::uint8_t, size - 1> small;
      result_t r0 = q.receive (small.data (), small.size ());
      result_t r1 = q.try_receive (small.data (), small.size ());
      result_t r2 = q.timed_receive (small.data (), small.size (), 2);
      result_t r3 = q.receive_until (small.data (), small.size (),
                                     sysclock.now () + 2);

      big.fill (storage_fill);
      message_queue::priority_t prio = 0;
      result_t res = q.try_receive (big.data (), big.size (), &prio);
      if (r0 != EMSGSIZE || r1 != EMSGSIZE || r2 != EMSGSIZE || r3 != EMSGSIZE
          || res != result::ok || prio != 2 || !rs_same (big, 7, size))
        {
          // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
          printf ("%s - message queue receive with a smaller buffer "
                  "returned %d, %d, %d, %d, the message %d\n",
                  name, static_cast<int> (r0), static_cast<int> (r1),
                  static_cast<int> (r2), static_cast<int> (r3),
                  static_cast<int> (res));
          return 1;
        }
      // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
      printf ("%s - message queue receive with a smaller buffer ok\n", name);
    }
#endif

    return 0;
  }

  int
  test_storage_alignment (const char* name)
  {
    // A message queue with a storage given by the user at an unaligned
    // address.
    {
      storage_queue_area.fill (storage_fill);

      message_queue::attributes attr;
      attr.mq_queue_address = &storage_queue_area[1];
      attr.mq_queue_size_bytes = sizeof (storage_queue_area) - 1;

      message_queue queue{ "mq-align", storage_msgs, storage_msg_size, attr };

      std::size_t storage_queue_bytes
          = queue.compute_allocated_size_bytes<void*> (storage_msgs,
                                                       storage_msg_size);
      if (storage_queue_bytes + 2 * sizeof (void*)
          > sizeof (storage_queue_area))
        {
          printf ("%s - unaligned message queue needs %u bytes\n", name,
                  static_cast<unsigned int> (storage_queue_bytes));
          return 1;
        }

      // Two rounds, to also reuse the messages returned to the free list.
      for (unsigned int round = 0; round < 2; ++round)
        {
          // Fill the queue, with increasing priorities.
          for (std::size_t i = 0; i < storage_msgs; ++i)
            {
              storage_msg_t out;
              for (std::size_t j = 0; j < storage_msg_size; ++j)
                {
                  out.bytes[j] = storage_msg_byte (i, j, round);
                }
              result_t res = queue.try_send (
                  &out, sizeof (out),
                  static_cast<message_queue::priority_t> (i + 1));
              if (res != result::ok)
                {
                  printf ("%s - unaligned message queue try_send() %u "
                          "returned %d\n",
                          name, static_cast<unsigned int> (i),
                          static_cast<int> (res));
                  return 1;
                }
            }

          storage_msg_t extra{};
          if (queue.try_send (&extra, sizeof (extra)) != EWOULDBLOCK)
            {
              printf ("%s - unaligned message queue not full\n", name);
              return 1;
            }

          // Receive them in the order of the priorities, the last first.
          for (std::size_t i = storage_msgs; i > 0; --i)
            {
              storage_msg_t in{};
              message_queue::priority_t prio = 0;
              result_t res = queue.try_receive (&in, sizeof (in), &prio);
              bool same = (res == result::ok) && (prio == i);
              for (std::size_t j = 0; j < storage_msg_size; ++j)
                {
                  same
                      = same
                        && (in.bytes[j] == storage_msg_byte (i - 1, j, round));
                }
              if (!same)
                {
                  printf ("%s - unaligned message queue try_receive() "
                          "returned %d, priority %u, wrong content\n",
                          name, static_cast<int> (res),
                          static_cast<unsigned int> (prio));
                  return 1;
                }
            }
        }

      // The bytes before the aligned address and after the used storage
      // must be untouched.
      for (std::size_t k = 1; k < sizeof (void*); ++k)
        {
          if (storage_queue_area[k] != storage_fill)
            {
              printf ("%s - unaligned message queue used byte %u, before "
                      "the aligned storage\n",
                      name, static_cast<unsigned int> (k));
              return 1;
            }
        }
      for (std::size_t k = sizeof (void*) + storage_queue_bytes;
           k < sizeof (storage_queue_area); ++k)
        {
          if (storage_queue_area[k] != storage_fill)
            {
              printf ("%s - unaligned message queue used byte %u, after "
                      "the storage\n",
                      name, static_cast<unsigned int> (k));
              return 1;
            }
        }

      printf ("%s - message queue with unaligned storage ok\n", name);
    }

    // A message queue and a memory pool with the storage included in the
    // object; the storage must have room for each message, or block,
    // rounded up to a pointer.
    {
      message_queue_inclusive<storage_msg_t, storage_msgs> queue{ "mq-incl" };

      for (std::size_t i = 0; i < storage_msgs; ++i)
        {
          storage_msg_t out;
          for (std::size_t j = 0; j < storage_msg_size; ++j)
            {
              out.bytes[j] = storage_msg_byte (i, j, 0);
            }
          if (queue.try_send (&out) != result::ok)
            {
              printf ("%s - inclusive message queue try_send() %u failed\n",
                      name, static_cast<unsigned int> (i));
              return 1;
            }
        }

      // Same priority, so the messages are received in the sent order.
      for (std::size_t i = 0; i < storage_msgs; ++i)
        {
          storage_msg_t in{};
          bool same = (queue.try_receive (&in) == result::ok);
          for (std::size_t j = 0; j < storage_msg_size; ++j)
            {
              same = same && (in.bytes[j] == storage_msg_byte (i, j, 0));
            }
          if (!same)
            {
              printf ("%s - inclusive message queue try_receive() %u "
                      "failed\n",
                      name, static_cast<unsigned int> (i));
              return 1;
            }
        }

      printf ("%s - message queue with %u bytes messages ok\n", name,
              static_cast<unsigned int> (storage_msg_size));
    }

    {
      memory_pool_inclusive<storage_msg_t, storage_msgs> pool{ "mp-incl" };

      std::array<storage_msg_t*, storage_msgs> blocks;
      for (std::size_t i = 0; i < storage_msgs; ++i)
        {
          blocks[i] = pool.try_alloc ();
          if (blocks[i] == nullptr
              || (reinterpret_cast<std::uintptr_t> (blocks[i])
                  % alignof (void*))
                     != 0)
            {
              printf ("%s - inclusive memory pool try_alloc() %u failed\n",
                      name, static_cast<unsigned int> (i));
              return 1;
            }
        }
      for (std::size_t i = 0; i < storage_msgs; ++i)
        {
          pool.free (blocks[i]);
        }

      printf ("%s - memory pool with %u bytes blocks ok\n", name,
              static_cast<unsigned int> (storage_msg_size));
    }

    return 0;
  }
} // namespace

// ----------------------------------------------------------------------------

// Cortex-M with the FPU registers (M4, M7, M33F, M55, ...), used also by
// the vector extension (MVE).
#if defined(__ARM_ARCH_PROFILE) && (__ARM_ARCH_PROFILE == 'M') \
    && (defined(__ARM_FP) || defined(__ARM_FEATURE_MVE))

namespace
{
  // The values of the FPU registers of one thread, before and after the
  // context switches.
  struct fp_context_s
  {
    // The initial values are derived from it; different for each thread.
    uint32_t seed;
    // The vector predicates (VPR.P0); 16 bits, used only with MVE.
    uint32_t predicates;
    std::array<uint32_t, 32> before;
    std::array<uint32_t, 32> after;
  };

  // The number of context switches requested by each thread.
  constexpr uint32_t fp_context_switches = 100;

  // Fill all the FPU registers, request several context switches, then
  // store them. It is a single assembly block, so the compiler cannot use
  // these registers in between. The PendSV is requested directly, since a
  // function call would be allowed to change some of them.
  void*
  fp_context_func (void* args)
  {
    fp_context_s& ctx = *static_cast<fp_context_s*> (args);

    for (uint32_t i = 0; i < ctx.before.size (); ++i)
      {
        ctx.before[i] = ctx.seed + i;
      }

    uint32_t* before = ctx.before.data ();
    uint32_t* after = ctx.after.data ();
    uint32_t count = fp_context_switches;
    uint32_t predicates = ctx.seed & 0xFFFFu;

    __asm__ volatile (

        " vldmia %[before]!, {s0-s31} \n"
#if defined(__ARM_FEATURE_MVE)
        " vmsr p0, %[predicates] \n"
#endif
        "1: \n"
        // SCB->ICSR = SCB_ICSR_PENDSVSET_Msk;
        " str %[pendsvset], [%[icsr]] \n"
        " dsb \n"
        " isb \n"
        " subs %[count], #1 \n"
        " bne 1b \n"

#if defined(__ARM_FEATURE_MVE)
        " vmrs %[predicates], p0 \n"
#endif
        " vstmia %[after]!, {s0-s31} \n"

        : [before] "+r"(before), [after] "+r"(after), [count] "+l"(count),
          [predicates] "+r"(predicates) /* Outputs */
        : [icsr] "r"(0xE000ED04u), [pendsvset] "r"(1u << 28) /* Inputs */
        : "s0", "s1", "s2", "s3", "s4", "s5", "s6", "s7", "s8", "s9", "s10",
          "s11", "s12", "s13", "s14", "s15", "s16", "s17", "s18", "s19", "s20",
          "s21", "s22", "s23", "s24", "s25", "s26", "s27", "s28", "s29", "s30",
          "s31",
#if defined(__ARM_FEATURE_MVE)
#if defined(__clang__)
          "vpr",
#else
          "p0",
#endif
#endif
          "memory", "cc" /* Clobbers */
    );

    ctx.predicates = predicates;

    return nullptr;
  }

  // Two threads of the same priority alternate at each context switch,
  // with different values in the FPU registers; each must find its own.
  int
  test_fp_context (const char* name)
  {
    static fp_context_s ctx1;
    static fp_context_s ctx2;

    ctx1.seed = 0x11115A00u;
    ctx2.seed = 0x2222A500u;

    thread::attributes attr;
    attr.th_priority = thread::priority::below_normal;

    // Neither of them starts before both are created, since the priority
    // of the current thread is higher.
    thread th1{ "th-fp1", fp_context_func, &ctx1, attr };
    thread th2{ "th-fp2", fp_context_func, &ctx2, attr };

    th1.join ();
    th2.join ();

    for (const fp_context_s* ctx : { &ctx1, &ctx2 })
      {
        for (uint32_t i = 0; i < ctx->before.size (); ++i)
          {
            if (ctx->after[i] != ctx->before[i])
              {
                printf ("%s - S%u %08X, expected %08X, after the switches\n",
                        name, static_cast<unsigned int> (i),
                        static_cast<unsigned int> (ctx->after[i]),
                        static_cast<unsigned int> (ctx->before[i]));
                return 1;
              }
          }
        if (ctx->predicates != (ctx->seed & 0xFFFFu))
          {
            printf ("%s - VPR.P0 %04X, expected %04X, after the switches\n",
                    name, static_cast<unsigned int> (ctx->predicates),
                    static_cast<unsigned int> (ctx->seed & 0xFFFFu));
            return 1;
          }
      }
#if defined(__ARM_FEATURE_MVE)
    printf ("%s - the FPU and MVE registers of the threads ok\n", name);
#else
    printf ("%s - the FPU registers of the threads ok\n", name);
#endif
    return 0;
  }
} // namespace

#endif

// ----------------------------------------------------------------------------

namespace
{
  // Switch tests: a thread which must run is not delayed. The tests
  // which would hang, or last too long, with a wrong implementation are
  // ended by a timer, and then fail.

  constexpr clock::duration_t sw_rescue_ticks = 50;
  constexpr flags::mask_t sw_flag = 0x1;

#pragma GCC diagnostic push
#if defined(__clang__)
#pragma clang diagnostic ignored "-Wpadded"
#elif defined(__GNUC__)
#pragma GCC diagnostic ignored "-Wpadded"
#endif
  struct sw_raise_args
  {
    event_flags* evf;
    std::array<thread* volatile, 2> waiter;
    std::array<result_t volatile, 2> res;
    uint32_t volatile entered;
    uint32_t volatile done;
    bool volatile rescued;
  };
#pragma GCC diagnostic pop

  // The two waiters compete for the same flag; only one can have it.
  void*
  sw_raise_func (void* args)
  {
    sw_raise_args& a = *static_cast<sw_raise_args*> (args);
    uint32_t i = a.entered;
    a.entered = i + 1;
    a.waiter[i] = &this_thread::thread ();
    a.res[i] = a.evf->wait (sw_flag, nullptr,
                            flags::mode::all | flags::mode::clear);
    a.done = a.done + 1;
    return nullptr;
  }

  void
  sw_raise_rescue (void* args)
  {
    sw_raise_args& a = *static_cast<sw_raise_args*> (args);
    a.rescued = true;
    a.waiter[0]->interrupt ();
    a.waiter[1]->interrupt ();
  }

  // raise() must wake up each waiter once. The second waiter does not find
  // the flag, cleared by the first one, and waits again in the same list;
  // if it is woken up again by the same raise(), and it has a higher
  // priority than the caller, raise() never returns.
  int
  sw_test_raise (const char* name)
  {
    event_flags evf{ "sw-evf" };
    sw_raise_args a{};
    a.evf = &evf;

    thread::attributes attr;
    attr.th_priority = thread::priority::above_normal;
    // Both run at once, and block.
    thread th1{ "th-sw1", sw_raise_func, &a, attr };
    thread th2{ "th-sw2", sw_raise_func, &a, attr };

    timer tm{ "sw-tm", sw_raise_rescue, &a };
    tm.start (sw_rescue_ticks);
    evf.raise (sw_flag);
    uint32_t first = a.done;
    evf.raise (sw_flag);
    uint32_t second = a.done;
    tm.stop ();

    if (second < 2)
      {
        // Let the waiters end.
        th1.interrupt ();
        th2.interrupt ();
      }
    th1.join ();
    th2.join ();

    if (a.rescued || first != 1 || second != 2 || a.res[0] != result::ok
        || a.res[1] != result::ok)
      {
        // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
        printf ("%s - event_flags raise() with two waiters: %s, %u then %u "
                "waiters done, results %d %d\n",
                name, a.rescued ? "did not return" : "returned",
                static_cast<unsigned int> (first),
                static_cast<unsigned int> (second),
                static_cast<int> (a.res[0]), static_cast<int> (a.res[1]));
        return 1;
      }
    // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
    printf ("%s - event_flags raise() with two waiters ok\n", name);
    return 0;
  }

  // --------------------------------------------------------------------------

#pragma GCC diagnostic push
#if defined(__clang__)
#pragma clang diagnostic ignored "-Wpadded"
#elif defined(__GNUC__)
#pragma GCC diagnostic ignored "-Wpadded"
#endif
  struct sw_unlock_args
  {
    semaphore* sem;
    uint32_t volatile count;
  };
#pragma GCC diagnostic pop

  constexpr uint32_t sw_unlock_iterations = 5;

  void*
  sw_unlock_func (void* args)
  {
    sw_unlock_args& a = *static_cast<sw_unlock_args*> (args);
    for (uint32_t i = 0; i < sw_unlock_iterations; ++i)
      {
        a.sem->wait ();
        a.count = a.count + 1;
      }
    return nullptr;
  }

  // While it owns a mutex with a priority ceiling, the main thread runs at
  // the ceiling. When unlock() lowers the priority back, a thread with a
  // priority in between, which became ready meanwhile, must run before
  // unlock() returns, not at the next tick. The tick can hide the delay,
  // but not in several consecutive iterations.
  int
  sw_test_unlock (const char* name)
  {
    semaphore_binary sem{ "sw-sem", 0 };
    sw_unlock_args a{};
    a.sem = &sem;

    mutex::attributes mx_attr;
    mx_attr.mx_protocol = mutex::protocol::protect;
    mx_attr.mx_priority_ceiling = thread::priority::high;
    mutex mx{ "sw-mx", mx_attr };

    thread::attributes attr;
    attr.th_priority = thread::priority::above_normal;
    thread th{ "th-sw", sw_unlock_func, &a, attr };

    uint32_t early = 0;
    uint32_t late = 0;
    for (uint32_t i = 0; i < sw_unlock_iterations; ++i)
      {
        mx.lock ();
        sem.post ();
        if (a.count != i)
          {
            ++early;
          }
        mx.unlock ();
        if (a.count != i + 1)
          {
            ++late;
            // Let it run.
            sysclock.sleep_for (2);
          }
      }
    th.join ();

    if (early != 0 || late != 0)
      {
        // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
        printf ("%s - mutex unlock() with a lowered priority: of %u, %u "
                "switches too early, %u too late\n",
                name, static_cast<unsigned int> (sw_unlock_iterations),
                static_cast<unsigned int> (early),
                static_cast<unsigned int> (late));
        return 1;
      }
    // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
    printf ("%s - mutex unlock() with a lowered priority ok\n", name);
    return 0;
  }

  // --------------------------------------------------------------------------

  bool volatile sw_busy_stop;

  void*
  sw_busy_func (void* args __attribute__ ((unused)))
  {
    // The idle thread has a lower priority, so it does not run; the yield is
    // necessary only for the ports without preemption.
    while (!sw_busy_stop)
      {
        this_thread::yield ();
      }
    return nullptr;
  }

  void
  sw_busy_rescue (void* args __attribute__ ((unused)))
  {
    sw_busy_stop = true;
  }

  void*
  sw_join_func (void* args)
  {
    clock::duration_t ticks = *static_cast<const clock::duration_t*> (args);
    if (ticks > 0)
      {
        sysclock.sleep_for (ticks);
      }
    return args;
  }

  // join() must not wait for the idle thread, which does not run while any
  // other thread is busy, not even for one with a lower priority than the
  // caller. Join a thread which already terminated, then one which
  // terminates later.
  int
  sw_test_join (const char* name)
  {
    sw_busy_stop = false;
    thread::attributes attr;
    attr.th_priority = thread::priority::below_normal;
    thread busy{ "th-sw-busy", sw_busy_func, nullptr, attr };

    timer tm{ "sw-tm", sw_busy_rescue, nullptr };
    tm.start (sw_rescue_ticks);

    const std::array<clock::duration_t, 2> delays{ 0, 2 };
    std::array<clock::duration_t, 2> elapsed{ 0, 0 };
    bool values_ok = true;
    attr.th_priority = thread::priority::above_normal;
    for (std::size_t i = 0; i < 2; ++i)
      {
        clock::duration_t delay = delays[i];
        // Runs at once, until it ends, or sleeps.
        thread th{ "th-sw-join", sw_join_func, &delay, attr };

        clock::timestamp_t begin = sysclock.now ();
        void* value = nullptr;
        result_t res = th.join (&value);
        elapsed[i] = static_cast<clock::duration_t> (sysclock.now () - begin);
        if (res != result::ok || value != &delay
            || th.state () != thread::state::destroyed)
          {
            values_ok = false;
          }
      }

    tm.stop ();
    bool rescued = sw_busy_stop;
    sw_busy_stop = true;
    busy.join ();

    if (rescued || !values_ok)
      {
        // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
        printf (
            "%s - join() with a busy thread: %u and %u ticks, results %s\n",
            name, static_cast<unsigned int> (elapsed[0]),
            static_cast<unsigned int> (elapsed[1]),
            values_ok ? "ok" : "wrong");
        return 1;
      }
    // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
    printf ("%s - join() with a busy thread ok\n", name);
    return 0;
  }

  // --------------------------------------------------------------------------

  // The exceptions need the state of each thread. The native builds use that
  // of the host threads, so the POSIX port variant which runs all the
  // threads on a single host thread (the one which does not define
  // OS_HAS_PORT_CONTEXT_DESTROY) cannot separate them.
#if defined(__cpp_exceptions) \
    && (defined(OS_IS_CROSS_BUILD) || defined(OS_HAS_PORT_CONTEXT_DESTROY))

#define TEST_HAS_THREAD_EXCEPTIONS

  struct sw_throw_args
  {
    semaphore_binary* caught_sem;
    semaphore_binary* again_sem;
    int thrown;
    int caught;
    int caught_again;
    int uncaught;
  };

  // Count the exceptions that this thread did not catch yet, while the
  // stack is unwound.
  class sw_throw_guard
  {
  public:
    explicit sw_throw_guard (sw_throw_args& args) : args_{ args }
    {
    }

    ~sw_throw_guard ()
    {
      args_.uncaught = std::uncaught_exceptions ();
    }

    sw_throw_guard (const sw_throw_guard&) = delete;
    sw_throw_guard (sw_throw_guard&&) = delete;
    sw_throw_guard&
    operator= (const sw_throw_guard&)
        = delete;
    sw_throw_guard&
    operator= (sw_throw_guard&&)
        = delete;

  private:
    sw_throw_args& args_;
  };

  // Throw and catch an exception, switch to the other thread while it is
  // handled, then throw it again.
  void*
  sw_throw_func (void* args)
  {
    sw_throw_args& a = *static_cast<sw_throw_args*> (args);
    try
      {
        sw_throw_guard guard{ a };
        throw a.thrown;
      }
    catch (int value)
      {
        a.caught = value;
        a.caught_sem->post ();
        a.again_sem->wait ();
        try
          {
            throw;
          }
        catch (int value_again)
          {
            a.caught_again = value_again;
          }
      }
    return nullptr;
  }

  // Each thread must find its own exceptions after a context switch in a
  // `catch` block.
  int
  sw_test_throw (const char* name)
  {
    semaphore_binary caught_sem{ "sw-s1", 0 };
    semaphore_binary again_sem{ "sw-s2", 0 };
    sw_throw_args a1{ &caught_sem, &again_sem, 1, 0, 0, 0 };
    sw_throw_args a2{ &caught_sem, &again_sem, 2, 0, 0, 0 };

    thread::attributes attr;
    attr.th_priority = thread::priority::above_normal;
    // For the unwinder; static, since the heap may be too small for them.
    using stack_array
        = std::array<thread::stack::allocation_element_t,
                     2 * port::stack::default_size_bytes
                         / sizeof (thread::stack::allocation_element_t)>;
    static stack_array stack1;
    static stack_array stack2;
    attr.th_stack_size_bytes = sizeof (stack_array);

    // Both stop in the `catch` block, the second one last, then they
    // continue in the order they started, not in the reverse one, as for
    // nested blocks.
    attr.th_stack_address = stack1.data ();
    thread th1{ "th-sw1", sw_throw_func, &a1, attr };
    attr.th_stack_address = stack2.data ();
    thread th2{ "th-sw2", sw_throw_func, &a2, attr };
    caught_sem.wait ();
    again_sem.post ();
    again_sem.post ();
    th1.join ();
    th2.join ();

    int ret = 0;
    for (const sw_throw_args* a : { &a1, &a2 })
      {
        if (a->caught != a->thrown || a->caught_again != a->thrown
            || a->uncaught != 1)
          {
            // #pragma clang diagnostic ignored
            // "-Wunsafe-buffer-usage-in-libc-call"
            printf ("%s - exceptions in two threads: thrown %d, caught %d, "
                    "then %d, uncaught %d\n",
                    name, a->thrown, a->caught, a->caught_again, a->uncaught);
            ret = 1;
          }
      }
    if (ret == 0)
      {
        // #pragma clang diagnostic ignored
        // "-Wunsafe-buffer-usage-in-libc-call"
        printf ("%s - exceptions in two threads ok\n", name);
      }
    return ret;
  }

#endif

  // --------------------------------------------------------------------------

  // The native builds use the guards of the host library.
#if defined(OS_IS_CROSS_BUILD)

  struct sw_guard_args
  {
    abi::__guard guard;
    int volatile value;
    int must_abort;
  };

  // What the compiler generates for a local static object, with a
  // constructor which lasts several ticks. The functions are called
  // explicitly since the tests are built with `-fno-threadsafe-statics`.
  void*
  sw_guard_func (void* args)
  {
    sw_guard_args& a = *static_cast<sw_guard_args*> (args);
    if (abi::__cxa_guard_acquire (&a.guard) != 0)
      {
        sysclock.sleep_for (3);
        if (a.must_abort != 0)
          {
            abi::__cxa_guard_abort (&a.guard);
          }
        else
          {
            a.value = a.value + 1;
            abi::__cxa_guard_release (&a.guard);
          }
      }
    return nullptr;
  }

  // While a thread initialises a local static object, the others must wait;
  // if it fails, one of them must do it.
  int
  sw_test_guard (const char* name)
  {
    int ret = 0;
    for (bool must_abort : { false, true })
      {
        static sw_guard_args a;
        a.guard = 0;
        a.value = 0;
        a.must_abort = must_abort ? 1 : 0;

        thread::attributes attr;
        attr.th_priority = thread::priority::above_normal;
        thread th{ "th-sw", sw_guard_func, &a, attr };

        // The pending interruption must neither prevent the wait, nor be
        // lost.
        this_thread::thread ().interrupt ();
        int must_init = abi::__cxa_guard_acquire (&a.guard);
        bool interrupted = this_thread::thread ().interrupt (false);
        int value = a.value;
        if (must_init != 0)
          {
            abi::__cxa_guard_release (&a.guard);
          }
        th.join ();

        // The compiler generates a test of the first byte, or, with the Arm
        // EABI, of bit 0; they are the same for little endian.
        bool is_done = (a.guard & 1) != 0;
        if (must_init != (must_abort ? 1 : 0) || value != (must_abort ? 0 : 1)
            || !interrupted || !is_done
            || abi::__cxa_guard_acquire (&a.guard) != 0)
          {
            // #pragma clang diagnostic ignored
            // "-Wunsafe-buffer-usage-in-libc-call"
            printf ("%s - local static object, %s: acquire %d, value %d, "
                    "interrupted %d, done %d\n",
                    name, must_abort ? "aborted" : "initialised", must_init,
                    value, interrupted, is_done);
            ret = 1;
          }
      }
    if (ret == 0)
      {
        // #pragma clang diagnostic ignored
        // "-Wunsafe-buffer-usage-in-libc-call"
        printf ("%s - local static objects in two threads ok\n", name);
      }
    return ret;
  }

#endif

  // --------------------------------------------------------------------------

  // Newlib, configured to allow the application to supply the locks.
#if defined(OS_IS_CROSS_BUILD) && defined(_RETARGETABLE_LOCKING)

#define TEST_HAS_LIBC_LOCKS

  struct sw_file_state
  {
    uint32_t volatile active;
    uint32_t volatile overlaps;
    uint32_t volatile writes;
  };

  // A slow device.
  ssize_t
  sw_file_write (void* cookie, const char* buf __attribute__ ((unused)),
                 std::size_t nbyte)
  {
    sw_file_state& state = *static_cast<sw_file_state*> (cookie);
    if (state.active != 0)
      {
        state.overlaps = state.overlaps + 1;
      }
    state.active = state.active + 1;
    sysclock.sleep_for (2);
    state.active = state.active - 1;
    state.writes = state.writes + 1;
    return static_cast<ssize_t> (nbyte);
  }

  void*
  sw_file_func (void* args)
  {
    FILE* file = static_cast<FILE*> (args);
    for (int i = 0; i < 3; ++i)
      {
        fputs ("abc", file);
      }
    return nullptr;
  }

  // Two threads write to the same stream; the library must lock it.
  int
  sw_test_file (const char* name)
  {
    sw_file_state state{ 0, 0, 0 };
    cookie_io_functions_t functions{ nullptr, sw_file_write, nullptr,
                                     nullptr };
    FILE* file = fopencookie (&state, "w", functions);
    if (file == nullptr)
      {
        // #pragma clang diagnostic ignored
        // "-Wunsafe-buffer-usage-in-libc-call"
        printf ("%s - fopencookie() failed\n", name);
        return 1;
      }
    setvbuf (file, nullptr, _IONBF, 0);

    thread::attributes attr;
    attr.th_priority = thread::priority::above_normal;
    thread th{ "th-sw", sw_file_func, file, attr };
    // The pending interruption must neither prevent the wait, nor be lost.
    this_thread::thread ().interrupt ();
    sw_file_func (file);
    bool interrupted = this_thread::thread ().interrupt (false);
    th.join ();

    // Without the scheduler, the streams must not be locked.
    scheduler::state_t locked = scheduler::lock ();
    int res = fputc ('\n', stdout);
    scheduler::locked (locked);

    fclose (file);

    if (state.overlaps != 0 || state.writes != 6 || !interrupted
        || res != '\n')
      {
        // #pragma clang diagnostic ignored
        // "-Wunsafe-buffer-usage-in-libc-call"
        printf ("%s - stream used by two threads: %u writes, %u overlapped, "
                "interrupted %d\n",
                name, static_cast<unsigned int> (state.writes),
                static_cast<unsigned int> (state.overlaps), interrupted);
        return 1;
      }
    // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
    printf ("%s - stream used by two threads ok\n", name);
    return 0;
  }

#endif

  // --------------------------------------------------------------------------

  struct sw_kill_args
  {
    event_flags* evf;
    thread* victim;
    std::size_t res;
  };

  void*
  sw_kill_raise_func (void* args)
  {
    static_cast<sw_kill_args*> (args)->evf->raise (sw_flag);
    return nullptr;
  }

  void*
  sw_kill_wait_func (void* args)
  {
    sw_kill_args& a = *static_cast<sw_kill_args*> (args);
    a.res = a.evf->timed_wait (sw_flag, sw_rescue_ticks, nullptr,
                               flags::mode::all);
    if (a.victim != nullptr)
      {
        a.victim->kill ();
      }
    return nullptr;
  }

  // The first thread woken up kills the one which wakes them up; the others
  // must also wake up, and not use the stack of the killed thread.
  int
  sw_test_raise_killed (const char* name)
  {
    event_flags evf{ "sw-evf" };
    thread::attributes attr;

    // It does not start yet, the current thread has a higher priority.
    attr.th_priority = thread::priority::below_normal;
    sw_kill_args a0{ &evf, nullptr, 0 };
    thread th0{ "th-sw0", sw_kill_raise_func, &a0, attr };

    attr.th_priority = thread::priority::above_normal;
    sw_kill_args a1{ &evf, &th0, 0 };
    sw_kill_args a2{ &evf, nullptr, 0 };
    thread th1{ "th-sw1", sw_kill_wait_func, &a1, attr };
    thread th2{ "th-sw2", sw_kill_wait_func, &a2, attr };

    th1.join ();
    th2.join ();
    th0.join ();

    if (a1.res != result::ok || a2.res != result::ok)
      {
        // #pragma clang diagnostic ignored
        // "-Wunsafe-buffer-usage-in-libc-call"
        printf ("%s - event_flags raise() by a killed thread: results %u %u\n",
                name, static_cast<unsigned int> (a1.res),
                static_cast<unsigned int> (a2.res));
        return 1;
      }
    // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
    printf ("%s - event_flags raise() by a killed thread ok\n", name);
    return 0;
  }

  // --------------------------------------------------------------------------

  uint32_t volatile nt_calls;
  uint32_t volatile nt_active;
  uint32_t volatile nt_nested;

  // Enable the interrupts in the tick handler, as `try_receive()` does, and
  // remain there long enough for the next tick.
  void
  nt_timer_func (void* args __attribute__ ((unused)))
  {
    if (nt_active != 0)
      {
        nt_nested = nt_nested + 1;
        return;
      }
    nt_calls = nt_calls + 1;
    if (nt_calls > 3)
      {
        // Let the threads run.
        return;
      }
    nt_active = 1;
    {
      interrupts::uncritical_section iucs;

      // The high resolution clock may stop when the ticks are not
      // processed, so limit also the number of tests.
      clock::timestamp_t begin = hrclock.now ();
      clock::timestamp_t ticks2 = 2 * hrclock.input_clock_frequency_hz ()
                                  / clock_systick::frequency_hz;
      for (uint32_t i = 0; i < 100000 && hrclock.now () - begin < ticks2; ++i)
        {
          __asm__ volatile ("" ::: "memory");
        }
    }
    nt_active = 0;
  }

  // The tick cannot interrupt its own handler.
  int
  sw_test_nested_ticks (const char* name)
  {
    nt_calls = 0;
    nt_active = 0;
    nt_nested = 0;

    timer tm{ "nt-tm", nt_timer_func, nullptr, timer::periodic_initializer };
    tm.start (1);
    sysclock.sleep_for (10);
    tm.stop ();
    if (tm.stop () != EAGAIN)
      {
        // #pragma clang diagnostic ignored
        // "-Wunsafe-buffer-usage-in-libc-call"
        printf ("%s - a stopped timer was stopped again\n", name);
        return 1;
      }

    if (nt_nested != 0 || nt_calls < 3)
      {
        // #pragma clang diagnostic ignored
        // "-Wunsafe-buffer-usage-in-libc-call"
        printf ("%s - %u nested ticks, %u calls\n", name,
                static_cast<unsigned int> (nt_nested),
                static_cast<unsigned int> (nt_calls));
        return 1;
      }
    // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
    printf ("%s - no nested ticks ok\n", name);
    return 0;
  }

  // --------------------------------------------------------------------------

#pragma GCC diagnostic push
#if defined(__clang__)
#pragma clang diagnostic ignored "-Wpadded"
#elif defined(__GNUC__)
#pragma GCC diagnostic ignored "-Wpadded"
#endif
  struct sw_deferred_args
  {
    semaphore* sem;
    bool volatile ran;
  };
#pragma GCC diagnostic pop

  void*
  sw_deferred_func (void* args)
  {
    sw_deferred_args& a = *static_cast<sw_deferred_args*> (args);
    a.sem->wait ();
    a.ran = true;
    return nullptr;
  }

  // While the scheduler is locked, a switch requested by the thread remains
  // pending, and it is done before the scheduler is unlocked.
  int
  sw_test_deferred (const char* name)
  {
    semaphore_binary sem{ "sw-sem", 0 };
    sw_deferred_args a{};
    a.sem = &sem;

    thread::attributes attr;
    attr.th_priority = thread::priority::above_normal;
    thread th{ "th-sw", sw_deferred_func, &a, attr };

    bool ran_locked;
    bool pending_locked;
    {
      scheduler::critical_section scs;
      sem.post ();
      ran_locked = a.ran;
      pending_locked = scheduler::is_reschedule_pending ();
    }
    bool ran_unlocked = a.ran;
    bool pending_unlocked = scheduler::is_reschedule_pending ();
    th.join ();

    if (ran_locked || !pending_locked || !ran_unlocked || pending_unlocked)
      {
        // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
        printf ("%s - switch requested with the scheduler locked: locked, ran "
                "%d, pending %d; unlocked, ran %d, pending %d\n",
                name, ran_locked, pending_locked, ran_unlocked,
                pending_unlocked);
        return 1;
      }
    // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
    printf ("%s - switch requested with the scheduler locked ok\n", name);
    return 0;
  }

  // --------------------------------------------------------------------------

  using sw_queue = message_queue_inclusive<std::uintptr_t, 1>;

#pragma GCC diagnostic push
#if defined(__clang__)
#pragma clang diagnostic ignored "-Wpadded"
#elif defined(__GNUC__)
#pragma GCC diagnostic ignored "-Wpadded"
#endif
  struct sw_queue_args
  {
    sw_queue* queue;
    bool is_timed;
    result_t volatile first_res;
    result_t volatile second_res;
    bool volatile second_done;
    bool volatile in_order;
  };
#pragma GCC diagnostic pop

  // The first thread, with the lower priority, waits until it can receive,
  // or send; when it does, it wakes up the second one.
  void*
  sw_queue_receive_func (void* args)
  {
    sw_queue_args& a = *static_cast<sw_queue_args*> (args);
    std::uintptr_t msg;
    a.first_res = a.is_timed ? a.queue->timed_receive (&msg, sw_rescue_ticks)
                             : a.queue->receive (&msg);
    a.in_order = a.second_done;
    return nullptr;
  }

  void*
  sw_queue_send_func (void* args)
  {
    sw_queue_args& a = *static_cast<sw_queue_args*> (args);
    std::uintptr_t msg = 1;
    a.first_res = a.is_timed ? a.queue->timed_send (&msg, sw_rescue_ticks)
                             : a.queue->send (&msg);
    a.in_order = a.second_done;
    return nullptr;
  }

  void*
  sw_queue_second_send_func (void* args)
  {
    sw_queue_args& a = *static_cast<sw_queue_args*> (args);
    std::uintptr_t msg = 2;
    a.second_res = a.queue->timed_send (&msg, sw_rescue_ticks);
    a.second_done = true;
    return nullptr;
  }

  void*
  sw_queue_second_receive_func (void* args)
  {
    sw_queue_args& a = *static_cast<sw_queue_args*> (args);
    std::uintptr_t msg;
    a.second_res = a.queue->timed_receive (&msg, sw_rescue_ticks);
    a.second_done = true;
    return nullptr;
  }

  // A thread which waits for a message, receives it, and by this allows a
  // thread with a higher priority to send, must be preempted before
  // receive() returns; the same for send(), with the roles exchanged.
  int
  sw_test_queue (const char* name)
  {
    int ret = 0;
    for (int i = 0; i < 4; ++i)
      {
        bool is_send = (i & 1) != 0;

        sw_queue queue{ "sw-mq" };
        sw_queue_args a{};
        a.queue = &queue;
        a.is_timed = (i & 2) != 0;

        std::uintptr_t msg = 0;
        if (is_send)
          {
            queue.try_send (&msg);
          }

        // It starts to wait while this thread sleeps.
        thread::attributes attr;
        attr.th_priority = thread::priority::below_normal;
        thread first{ "th-sw-1",
                      is_send ? sw_queue_send_func : sw_queue_receive_func, &a,
                      attr };
        sysclock.sleep_for (2);

        // Make the first thread ready; it cannot run yet.
        result_t res
            = is_send ? queue.try_receive (&msg) : queue.try_send (&msg);

        // The second thread finds the queue as before, so it waits.
        attr.th_priority = thread::priority::above_normal;
        thread second{ "th-sw-2",
                       is_send ? sw_queue_second_receive_func
                               : sw_queue_second_send_func,
                       &a, attr };

        first.join ();
        second.join ();

        if (res != result::ok || a.first_res != result::ok
            || a.second_res != result::ok || !a.in_order)
          {
            // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
            printf ("%s - message queue %s%s() after a wait: results %d, %d, "
                    "%d, the thread woken up ran %s\n",
                    name, a.is_timed ? "timed_" : "",
                    is_send ? "send" : "receive", static_cast<int> (res),
                    static_cast<int> (a.first_res),
                    static_cast<int> (a.second_res),
                    a.in_order ? "in time" : "too late");
            ret = 1;
          }
      }
    if (ret == 0)
      {
        // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
        printf ("%s - message queue switches after a wait ok\n", name);
      }
    return ret;
  }

  // --------------------------------------------------------------------------

#pragma GCC diagnostic push
#if defined(__clang__)
#pragma clang diagnostic ignored "-Wpadded"
#elif defined(__GNUC__)
#pragma GCC diagnostic ignored "-Wpadded"
#endif

  using sw_pool = memory_pool_inclusive<std::uintptr_t, 1>;

  // Not a scoped enumeration, to allow a default case.
  enum : uint8_t
  {
    sw_next_mutex_lock,
    sw_next_semaphore_wait,
    sw_next_queue_receive,
    sw_next_queue_send,
    sw_next_pool_alloc,
    // Killed before it runs.
    sw_next_condvar_wait,
    // Killed while it waits for the mutex, after it was signalled.
    sw_next_condvar_relock
  };

  struct sw_next_objects
  {
    mutex mx{ "sw-k-mx" };
    condition_variable cv{ "sw-k-cv" };
    semaphore_counting sem{ "sw-k-sem", 2, 0 };
    sw_queue receive_queue{ "sw-k-mqr" };
    sw_queue send_queue{ "sw-k-mqs" };
    sw_pool pool{ "sw-k-mp" };
  };

  struct sw_next_args
  {
    sw_next_objects* objects;
    uint8_t kind;
    result_t volatile res;
  };

  struct sw_next_case
  {
    uint8_t kind;
    const char* what;
  };
#pragma GCC diagnostic pop

  void*
  sw_next_func (void* args)
  {
    sw_next_args& a = *static_cast<sw_next_args*> (args);
    sw_next_objects& o = *a.objects;
    std::uintptr_t msg = 1;
    switch (a.kind)
      {
      case sw_next_mutex_lock:
        a.res = o.mx.timed_lock (sw_rescue_ticks);
        if (a.res == result::ok)
          {
            o.mx.unlock ();
          }
        break;

      case sw_next_semaphore_wait:
        a.res = o.sem.timed_wait (sw_rescue_ticks);
        break;

      case sw_next_queue_receive:
        a.res = o.receive_queue.timed_receive (&msg, sw_rescue_ticks);
        break;

      case sw_next_queue_send:
        // Different from the message that fills the queue.
        msg = 2;
        a.res = o.send_queue.timed_send (&msg, sw_rescue_ticks);
        break;

      case sw_next_pool_alloc:
        {
          std::uintptr_t* block = o.pool.timed_alloc (sw_rescue_ticks);
          a.res = (block != nullptr) ? result_t{ result::ok }
                                     : result_t{ ETIMEDOUT };
          if (block != nullptr)
            {
              o.pool.free (block);
            }
        }
        break;

      // The condition variables.
      default:
        o.mx.lock ();
        a.res = o.cv.timed_wait (o.mx, sw_rescue_ticks);
        o.mx.unlock ();
        break;
      }
    return nullptr;
  }

  // Make the object available, which resumes a single thread.
  void
  sw_next_resume (sw_next_objects& o, uint8_t kind, std::uintptr_t*& block)
  {
    std::uintptr_t msg = 1;
    switch (kind)
      {
      case sw_next_mutex_lock:
        o.mx.unlock ();
        break;

      case sw_next_semaphore_wait:
        o.sem.post ();
        break;

      case sw_next_queue_receive:
        o.receive_queue.try_send (&msg);
        break;

      case sw_next_queue_send:
        o.send_queue.try_receive (&msg);
        break;

      case sw_next_pool_alloc:
        o.pool.free (block);
        block = nullptr;
        break;

      // The condition variables.
      default:
        o.cv.signal ();
        break;
      }
  }

  // unlock(), post(), and the other functions that resume a single thread;
  // if that thread is killed before it uses the object, the next one must be
  // resumed, or must receive the object given to the killed one, otherwise
  // it waits for an object which is available. A waiting sender is an
  // exception: try_receive() already sent its message, which must remain in
  // the queue after it is killed.
  int
  sw_test_next (const char* name)
  {
    const sw_next_case cases[] = {
      { sw_next_mutex_lock, "mutex lock()" },
      { sw_next_semaphore_wait, "semaphore wait()" },
      { sw_next_queue_receive, "message queue receive()" },
      { sw_next_queue_send, "message queue send()" },
      { sw_next_pool_alloc, "memory pool alloc()" },
      { sw_next_condvar_wait, "condition variable wait()" },
      { sw_next_condvar_relock, "condition variable wait(), locking" },
    };

    int ret = 0;
    for (auto&& c : cases)
      {
        sw_next_objects o;
        std::uintptr_t msg = 1;
        std::uintptr_t* block = nullptr;

        // Make the object not available.
        o.mx.lock ();
        o.send_queue.try_send (&msg);
        block = o.pool.try_alloc ();

        sw_next_args args1{ &o, c.kind, ENOTRECOVERABLE };
        sw_next_args args2{ &o, c.kind, ENOTRECOVERABLE };

        bool is_condvar = c.kind == sw_next_condvar_wait
                          || c.kind == sw_next_condvar_relock;
        if (is_condvar)
          {
            o.mx.unlock ();
          }

        // Both start to wait while this thread sleeps, in this order.
        thread::attributes attr;
        attr.th_priority = thread::priority::below_normal;
        thread first{ "th-sw-k1", sw_next_func, &args1, attr };
        thread second{ "th-sw-k2", sw_next_func, &args2, attr };
        sysclock.sleep_for (3);

        if (c.kind == sw_next_condvar_relock)
          {
            o.mx.lock ();
            o.cv.signal ();
            // Let it wait for the mutex.
            sysclock.sleep_for (2);
            first.kill ();
            o.mx.unlock ();
          }
        else
          {
            // ----- Enter critical section ---------------------------------
            scheduler::critical_section scs;

            // Make the first thread ready; it cannot run yet.
            sw_next_resume (o, c.kind, block);
            first.kill ();
            // ----- Exit critical section ----------------------------------
          }

        bool is_sent = true;
        if (c.kind == sw_next_queue_send)
          {
            // Take out the message of the killed thread, to make room for
            // the next one.
            std::uintptr_t m = 0;
            is_sent
                = (o.send_queue.try_receive (&m) == result::ok) && (m == 2);
          }
        second.join ();

        if (block != nullptr)
          {
            o.pool.free (block);
          }
        if (!is_condvar && c.kind != sw_next_mutex_lock)
          {
            o.mx.unlock ();
          }

        if (args1.res != ENOTRECOVERABLE || args2.res != result::ok
            || !is_sent)
          {
            // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
            printf ("%s - %s of the thread next to the killed one returned "
                    "%d (the killed one %d%s)\n",
                    name, c.what, static_cast<int> (args2.res),
                    static_cast<int> (args1.res),
                    is_sent ? "" : ", its message not in the queue");
            ret = 1;
          }
      }
    if (ret == 0)
      {
        // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
        printf ("%s - wake-up of a killed thread passed on ok\n", name);
      }
    return ret;
  }

  // --------------------------------------------------------------------------

  void*
  sw_joiner_func (void* args)
  {
    static_cast<thread*> (args)->join ();
    return nullptr;
  }

  // Wait to be resumed, but not by the thread that ends.
  void*
  sw_suspend_func (void* args)
  {
    this_thread::suspend ();
    *static_cast<bool volatile*> (args) = true;
    return nullptr;
  }

  // If a thread that waits in join() is killed, the other thread must not use
  // it when it ends; another thread may exist at the same address.
  int
  sw_test_join_killed (const char* name)
  {
    clock::duration_t delay = 5;
    bool volatile resumed = false;

    thread target{ "th-sw-jk-target", sw_join_func, &delay };

    alignas (thread) std::byte storage[sizeof (thread)];
    void* address = storage;

    thread* joiner
        = new (address) thread{ "th-sw-jk-joiner", sw_joiner_func, &target };
    sysclock.sleep_for (2);
    joiner->kill ();
    joiner->~thread ();

    thread* other = new (address) thread{ "th-sw-jk-other", sw_suspend_func,
                                          const_cast<bool*> (&resumed) };

    // Let the target end before joining it, otherwise the new join() would
    // replace the killed thread.
    sysclock.sleep_for (delay + 5);
    bool was_resumed = resumed;

    // The thread can still be joined.
    void* value = nullptr;
    result_t res = target.join (&value);

    other->resume ();
    other->join ();
    bool is_ended = resumed;
    other->~thread ();

    if (was_resumed || !is_ended || res != result::ok || value != &delay)
      {
        // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
        printf ("%s - thread killed in join(): another one was %s, join() "
                "returned %d\n",
                name, was_resumed ? "resumed" : "not resumed",
                static_cast<int> (res));
        return 1;
      }
    // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
    printf ("%s - thread killed in join() ok\n", name);
    return 0;
  }

  // --------------------------------------------------------------------------

  int
  test_switches (const char* name)
  {
    // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
    printf ("\n%s - Context switches\n", name);

    int (*const tests[]) (const char*) = {
      sw_test_raise, sw_test_raise_killed, sw_test_unlock,
      sw_test_join,  sw_test_nested_ticks, sw_test_deferred,
      sw_test_queue, sw_test_next,         sw_test_join_killed,
#if defined(TEST_HAS_THREAD_EXCEPTIONS)
      sw_test_throw,
#endif
#if defined(OS_IS_CROSS_BUILD)
      sw_test_guard,
#endif
#if defined(TEST_HAS_LIBC_LOCKS)
      sw_test_file,
#endif
    };
    // Run all of them, to report all the failures.
    int ret = 0;
    for (auto test : tests)
      {
        if (test (name) != 0)
          {
            ret = 1;
          }
      }
    return ret;
  }
} // namespace

// ----------------------------------------------------------------------------
// A robust mutex tells its next owner that the previous one terminated.

namespace
{
#pragma GCC diagnostic push
#if defined(__clang__)
#pragma clang diagnostic ignored "-Wpadded"
#elif defined(__GNUC__)
#pragma GCC diagnostic ignored "-Wpadded"
#endif

  struct rb_args
  {
    mutex* mx;
    int locks;
    bool must_exit;
    result_t volatile lock_res;
    result_t volatile unlock_res;
  };

#pragma GCC diagnostic pop

  // The waits expire, to report a failure instead of blocking the test.
  constexpr clock::duration_t rb_rescue_ticks = 100;

  // Lock the mutex, possibly several times, then either end while owning it,
  // or wait to be killed.
  void*
  rb_owner_func (void* args)
  {
    rb_args& a = *static_cast<rb_args*> (args);
    for (int i = 0; i < a.locks; ++i)
      {
        a.lock_res = a.mx->timed_lock (rb_rescue_ticks);
      }
    while (!a.must_exit)
      {
        sysclock.sleep_for (1000);
      }
    return nullptr;
  }

  // Wait for the mutex, and unlock it without calling consistent().
  void*
  rb_waiter_func (void* args)
  {
    rb_args& a = *static_cast<rb_args*> (args);
    a.lock_res = a.mx->timed_lock (rb_rescue_ticks);
    if (a.lock_res == result::ok || a.lock_res == EOWNERDEAD)
      {
        a.unlock_res = a.mx->unlock ();
      }
    return nullptr;
  }

  bool
  rb_check (const char* name, const char* what, result_t res,
            result_t expected)
  {
    if (res == expected)
      {
        return true;
      }
    // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
    printf ("%s - robust mutex, %s returned %d, expected %d\n", name, what,
            static_cast<int> (res), static_cast<int> (expected));
    return false;
  }

  // The owner is killed, nobody waits; the state is then made consistent.
  bool
  rb_test_consistent (const char* name, mutex& mx, int locks)
  {
    rb_args a{ &mx, locks, false, result::ok, result::ok };

    // Above the current thread, so it runs at once, until it sleeps.
    thread::attributes attr;
    attr.th_priority = thread::priority::above_normal;
    // The second owner terminates too, without calling consistent().
    for (int i = 0; i < 2; ++i)
      {
        thread th{ "th-rb-1", rb_owner_func, &a, attr };
        th.kill ();

        // The second lock of a recursive mutex does not report it again.
        if (!rb_check (name, "lock() by the thread to be killed", a.lock_res,
                       (i == 0 || locks > 1) ? result_t{ result::ok }
                                             : result_t{ EOWNERDEAD }))
          {
            return false;
          }
      }

    return rb_check (name, "timed_lock() after kill()",
                     mx.timed_lock (rb_rescue_ticks), EOWNERDEAD)
           && rb_check (name, "consistent()", mx.consistent (), result::ok)
           && rb_check (name, "unlock() after consistent()", mx.unlock (),
                        result::ok)
           && rb_check (name, "try_lock() when consistent", mx.try_lock (),
                        result::ok)
           && rb_check (name, "unlock() when consistent", mx.unlock (),
                        result::ok);
  }

  // The owner ends by itself; the next owner must not wait for the idle
  // thread to destroy it.
  bool
  rb_test_exit (const char* name, mutex& mx)
  {
    rb_args a{ &mx, 1, true, result::ok, result::ok };

    thread::attributes attr;
    attr.th_priority = thread::priority::above_normal;
    thread th{ "th-rb-2", rb_owner_func, &a, attr };

    result_t res = mx.try_lock ();
    if (res == result::ok || res == EOWNERDEAD)
      {
        if (res == EOWNERDEAD)
          {
            mx.consistent ();
          }
        mx.unlock ();
      }
    th.join ();
    return rb_check (name, "try_lock() after exit()", res, EOWNERDEAD);
  }

  // The owner is killed while two threads wait. The first one gets the
  // mutex, and abandons it; the second one must not wait for ever.
  bool
  rb_test_waiters (const char* name, mutex& mx)
  {
    rb_args owner_args{ &mx, 1, false, result::ok, result::ok };
    rb_args args1{ &mx, 0, false, result::ok, result::ok };
    rb_args args2{ &mx, 0, false, result::ok, result::ok };

    thread::attributes attr;
    attr.th_priority = thread::priority::high;
    thread owner{ "th-rb-3", rb_owner_func, &owner_args, attr };
    attr.th_priority = thread::priority::above_normal;
    thread th1{ "th-rb-4", rb_waiter_func, &args1, attr };
    thread th2{ "th-rb-5", rb_waiter_func, &args2, attr };
    // Be sure that both wait.
    sysclock.sleep_for (2);

    owner.kill ();
    th1.join ();
    th2.join ();

    bool ok = rb_check (name, "timed_lock() of the first waiter",
                        args1.lock_res, EOWNERDEAD)
              && rb_check (name, "unlock() of the first waiter",
                           args1.unlock_res, ENOTRECOVERABLE)
              && rb_check (name, "timed_lock() of the second waiter",
                           args2.lock_res, ENOTRECOVERABLE)
              && rb_check (name, "lock() when unusable", mx.lock (),
                           ENOTRECOVERABLE)
              && rb_check (name, "try_lock() when unusable", mx.try_lock (),
                           ENOTRECOVERABLE);

    // It can be used again after a reset.
    mx.reset ();
    return rb_check (name, "try_lock() after reset()", mx.try_lock (),
                     result::ok)
           && rb_check (name, "unlock() after reset()", mx.unlock (),
                        result::ok)
           && ok;
  }

  // A stalled recursive mutex of a killed thread remains locked, without an
  // owner.
  bool
  rb_test_stalled (const char* name)
  {
    mutex_recursive mx{ "rb-mx-s" };
    rb_args a{ &mx, 2, false, result::ok, result::ok };

    thread::attributes attr;
    attr.th_priority = thread::priority::above_normal;
    thread th{ "th-rb-6", rb_owner_func, &a, attr };
    th.kill ();

    bool ok = rb_check (name, "timed_lock() of a stalled mutex",
                        mx.timed_lock (rb_rescue_ticks), ETIMEDOUT)
              && rb_check (name, "try_lock() of a stalled mutex",
                           mx.try_lock (), EWOULDBLOCK)
              && rb_check (name, "unlock() of a stalled mutex", mx.unlock (),
                           EPERM);
    if (mx.owner () != nullptr)
      {
        printf ("%s - robust mutex, a stalled mutex kept its owner\n", name);
        ok = false;
      }

    // It can be used again after a reset.
    mx.reset ();
    return rb_check (name, "try_lock() after reset()", mx.try_lock (),
                     result::ok)
           && rb_check (name, "unlock() after reset()", mx.unlock (),
                        result::ok)
           && ok;
  }

  int
  test_robust_mutexes (const char* name)
  {
    // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
    printf ("\n%s - Robust mutexes\n", name);

    bool ok = true;
    for (auto protocol : { mutex::protocol::none, mutex::protocol::inherit,
                           mutex::protocol::protect })
      {
        mutex::attributes attr;
        attr.mx_robustness = mutex::robustness::robust;
        attr.mx_protocol = protocol;
        mutex mx{ "rb-mx", attr };

        // Use all of them, to report all the failures.
        ok = rb_test_consistent (name, mx, 1) && ok;
        mx.reset ();
        ok = rb_test_exit (name, mx) && ok;
        mx.reset ();
        ok = rb_test_waiters (name, mx) && ok;
        mx.reset ();

        mutex::attributes_recursive attr_recursive;
        attr_recursive.mx_robustness = mutex::robustness::robust;
        attr_recursive.mx_protocol = protocol;
        mutex mx_recursive{ "rb-mx-r", attr_recursive };
        ok = rb_test_consistent (name, mx_recursive, 2) && ok;
        mx_recursive.reset ();
      }
    ok = rb_test_stalled (name) && ok;

    if (ok)
      {
        // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
        printf ("%s - robust mutexes ok\n", name);
      }
    return ok ? 0 : 1;
  }

  // --------------------------------------------------------------------------

  // The waiting lists are ordered by priority; when the priority of a waiting
  // thread is changed, it must be moved.
  int
  pi_test_order (const char* name)
  {
    const sw_next_case cases[] = {
      { sw_next_mutex_lock, "mutex" },
      { sw_next_semaphore_wait, "semaphore" },
      { sw_next_queue_receive, "message queue (receive)" },
      { sw_next_queue_send, "message queue (send)" },
      { sw_next_pool_alloc, "memory pool" },
      { sw_next_condvar_wait, "condition variable" },
    };

    int ret = 0;
    for (auto&& c : cases)
      {
        sw_next_objects o;
        std::uintptr_t msg = 1;

        // Make the object not available.
        o.mx.lock ();
        o.send_queue.try_send (&msg);
        std::uintptr_t* block = o.pool.try_alloc ();

        sw_next_args args1{ &o, c.kind, ENOTRECOVERABLE };
        sw_next_args args2{ &o, c.kind, ENOTRECOVERABLE };

        if (c.kind == sw_next_condvar_wait)
          {
            o.mx.unlock ();
          }

        // Both start to wait while this thread sleeps, in this order.
        thread::attributes attr;
        attr.th_priority = thread::priority::low;
        thread first{ "th-pi-o1", sw_next_func, &args1, attr };
        thread second{ "th-pi-o2", sw_next_func, &args2, attr };
        sysclock.sleep_for (3);

        second.priority (thread::priority::below_normal);

        thread::state_t state1;
        thread::state_t state2;
        {
          // ----- Enter critical section -----------------------------------
          scheduler::critical_section scs;

          // Make one thread ready; it cannot run yet.
          sw_next_resume (o, c.kind, block);
          state1 = first.state ();
          state2 = second.state ();
          // ----- Exit critical section ------------------------------------
        }

        // Release the other one too; the mutex and the block are released by
        // the first one which gets them.
        sysclock.sleep_for (2);
        if (c.kind != sw_next_mutex_lock && c.kind != sw_next_pool_alloc)
          {
            sw_next_resume (o, c.kind, block);
          }
        first.join ();
        second.join ();

        if (block != nullptr)
          {
            o.pool.free (block);
          }
        if (c.kind != sw_next_mutex_lock && c.kind != sw_next_condvar_wait)
          {
            o.mx.unlock ();
          }

        if (state1 != thread::state::suspended
            || state2 != thread::state::ready || args1.res != result::ok
            || args2.res != result::ok)
          {
            // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
            printf ("%s - %s: the thread whose priority was raised is not the "
                    "first one resumed (states %u, %u, returned %d, %d)\n",
                    name, c.what, static_cast<unsigned int> (state1),
                    static_cast<unsigned int> (state2),
                    static_cast<int> (args1.res),
                    static_cast<int> (args2.res));
            ret = 1;
          }
      }
    if (ret == 0)
      {
        // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
        printf ("%s - order of the waiting threads ok\n", name);
      }
    return ret;
  }

  // --------------------------------------------------------------------------

#pragma GCC diagnostic push
#if defined(__clang__)
#pragma clang diagnostic ignored "-Wpadded"
#elif defined(__GNUC__)
#pragma GCC diagnostic ignored "-Wpadded"
#endif

  // Long enough for any scenario; used to end it when the test fails.
  constexpr clock::duration_t pi_rescue_ticks = 200;

  // A thread which owns a mutex, and waits for another one.
  struct pi_link_args
  {
    // Locked first; may be nullptr.
    mutex* owned;
    mutex* wanted;
    // Between the two locks.
    clock::duration_t delay;
    clock::duration_t timeout;
    result_t volatile res;
  };
#pragma GCC diagnostic pop

  void*
  pi_link_func (void* args)
  {
    pi_link_args& a = *static_cast<pi_link_args*> (args);
    if (a.owned != nullptr)
      {
        a.owned->lock ();
      }
    if (a.delay != 0)
      {
        sysclock.sleep_for (a.delay);
      }
    a.res = a.wanted->timed_lock (a.timeout);
    if (a.res == result::ok)
      {
        a.wanted->unlock ();
      }
    if (a.owned != nullptr)
      {
        a.owned->unlock ();
      }
    return nullptr;
  }

  void*
  pi_try_lock_func (void* args)
  {
    pi_link_args& a = *static_cast<pi_link_args*> (args);
    a.res = a.wanted->try_lock ();
    return nullptr;
  }

  int
  pi_check (const char* name, const char* what, thread& th,
            thread::priority_t expected)
  {
    thread::priority_t prio = th.priority ();
    if (prio == expected)
      {
        return 0;
      }
    // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
    printf ("%s - %s: the priority of %s is %u, expected %u\n", name, what,
            th.name (), static_cast<unsigned int> (prio),
            static_cast<unsigned int> (expected));
    return 1;
  }

  int
  pi_check_result (const char* name, const char* what, result_t res,
                   result_t expected)
  {
    if (res == expected)
      {
        return 0;
      }
    // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
    printf ("%s - %s: returned %d, expected %d\n", name, what,
            static_cast<int> (res), static_cast<int> (expected));
    return 1;
  }

  // This thread owns m1; the others wait for m1, m2, and m3, and the priority
  // of the last one must reach this thread.
  int
  pi_test_chain (const char* name)
  {
    thread& crt = this_thread::thread ();
    thread::priority_t prio = crt.priority ();
    mutex m1{ "pi-m1" };
    mutex m2{ "pi-m2" };
    mutex m3{ "pi-m3" };
    pi_link_args a1{ &m2, &m1, 0, pi_rescue_ticks, ENOTRECOVERABLE };
    pi_link_args a2{ &m3, &m2, 0, pi_rescue_ticks, ENOTRECOVERABLE };
    pi_link_args a3{ nullptr, &m3, 0, pi_rescue_ticks, ENOTRECOVERABLE };
    int ret = 0;

    m1.lock ();

    // Each has a higher priority than this thread, and starts at once.
    thread::attributes attr;
    attr.th_priority = thread::priority::above_normal;
    thread th1{ "th-pi-c1", pi_link_func, &a1, attr };
    attr.th_priority = thread::priority::high;
    thread th2{ "th-pi-c2", pi_link_func, &a2, attr };
    ret |= pi_check (name, "two mutexes", crt, thread::priority::high);
    attr.th_priority = thread::priority::realtime;
    thread th3{ "th-pi-c3", pi_link_func, &a3, attr };
    ret |= pi_check (name, "three mutexes", th2, thread::priority::realtime);
    ret |= pi_check (name, "three mutexes", th1, thread::priority::realtime);
    ret |= pi_check (name, "three mutexes", crt, thread::priority::realtime);

    m1.unlock ();
    ret |= pi_check (name, "three mutexes, after unlock()", crt, prio);
    th3.join ();
    th2.join ();
    th1.join ();
    ret |= pi_check_result (name, "three mutexes", a1.res, result::ok);
    ret |= pi_check_result (name, "three mutexes", a2.res, result::ok);
    ret |= pi_check_result (name, "three mutexes", a3.res, result::ok);
    return ret;
  }

#pragma GCC diagnostic push
#if defined(__GNUC__) // Both GCC and Clang, since Clang defines it too.
#pragma GCC diagnostic ignored "-Wpadded"
#endif // defined(__GNUC__)

  // A case of pi_test_chain_broken(): its name, and the result expected
  // from the thread in the middle of the chain.
  struct pi_chain_case
  {
    const char* what;
    result_t expected;
  };

#pragma GCC diagnostic pop

  // The thread in the middle of the chain no longer waits; this thread must
  // no longer inherit the priority of the last one.
  int
  pi_test_chain_broken (const char* name)
  {
    const pi_chain_case cases[] = {
      { "timeout in a chain", ETIMEDOUT },
      { "interrupt() in a chain", EINTR },
      { "kill() in a chain", ENOTRECOVERABLE },
      { "kill() at the end of a chain", result::ok },
    };
    constexpr clock::duration_t short_ticks = 5;

    int ret = 0;
    unsigned int i = 0;
    for (auto&& c : cases)
      {
        thread& crt = this_thread::thread ();
        thread::priority_t prio = crt.priority ();
        mutex m1{ "pi-m1" };
        mutex m2{ "pi-m2" };
        pi_link_args a1{ &m2, &m1, 0, (i == 0) ? short_ticks : pi_rescue_ticks,
                         ENOTRECOVERABLE };
        pi_link_args a2{ nullptr, &m2, 0, pi_rescue_ticks, ENOTRECOVERABLE };

        m1.lock ();
        thread::attributes attr;
        attr.th_priority = thread::priority::above_normal;
        thread th1{ "th-pi-b1", pi_link_func, &a1, attr };
        attr.th_priority = thread::priority::high;
        thread th2{ "th-pi-b2", pi_link_func, &a2, attr };
        ret |= pi_check (name, c.what, crt, thread::priority::high);

        thread::priority_t after = prio;
        switch (i)
          {
          case 0:
            sysclock.sleep_for (2 * short_ticks);
            break;

          case 1:
            th1.interrupt ();
            // The main thread still has the inherited priority, so th1
            // runs only while it sleeps; a tick that comes twice in a row
            // can end the sleep before th1 finishes, so wait for the
            // priority.
            for (int k = 0; k < 100 && crt.priority () != after; ++k)
              {
                sysclock.sleep_for (1);
              }
            break;

          case 2:
            th1.kill ();
            break;

          // The thread in the middle still waits.
          default:
            th2.kill ();
            after = thread::priority::above_normal;
            ret |= pi_check (name, c.what, th1, after);
            break;
          }
        ret |= pi_check (name, c.what, crt, after);

        m1.unlock ();
        th1.join ();
        th2.join ();
        ret |= pi_check (name, c.what, crt, prio);
        ret |= pi_check_result (name, c.what, a1.res, c.expected);
        // The mutex of the killed thread in case 2 remains locked, and the
        // wait for it times out.
        ret |= pi_check_result (name, c.what, a2.res,
                                (i == 3)   ? result_t{ ENOTRECOVERABLE }
                                : (i == 2) ? result_t{ ETIMEDOUT }
                                           : result_t{ result::ok });
        ++i;
      }
    return ret;
  }

  // Two threads wait for each other; the priority of a third one must go
  // around the circle only once.
  int
  pi_test_deadlock (const char* name)
  {
    mutex m1{ "pi-m1" };
    mutex m2{ "pi-m2" };
    // The timeout of the first thread ends the deadlock; it must not expire
    // before the checks, even if the main thread is delayed.
    pi_link_args a1{ &m1, &m2, 2, 5 * OS_INTEGER_TEST_STALL_TICKS + 5,
                     ENOTRECOVERABLE };
    pi_link_args a2{ &m2, &m1, 2, pi_rescue_ticks, ENOTRECOVERABLE };
    pi_link_args a3{ nullptr, &m1, 0, pi_rescue_ticks, ENOTRECOVERABLE };
    int ret = 0;

    thread::attributes attr;
    attr.th_priority = thread::priority::above_normal;
    thread th1{ "th-pi-d1", pi_link_func, &a1, attr };
    thread th2{ "th-pi-d2", pi_link_func, &a2, attr };
    // Let the deadlock form.
    sysclock.sleep_for (OS_INTEGER_TEST_STALL_TICKS + 2);
    attr.th_priority = thread::priority::high;
    thread th3{ "th-pi-d3", pi_link_func, &a3, attr };
    ret |= pi_check (name, "deadlock", th1, thread::priority::high);
    ret |= pi_check (name, "deadlock", th2, thread::priority::high);

    // The timeout of the first thread ends the deadlock.
    th1.join ();
    th2.join ();
    th3.join ();
    ret |= pi_check_result (name, "deadlock", a1.res, ETIMEDOUT);
    ret |= pi_check_result (name, "deadlock", a2.res, result::ok);
    ret |= pi_check_result (name, "deadlock", a3.res, result::ok);
    return ret;
  }

  // The owner inherits the new priority of a waiting thread, also when it
  // is lowered.
  int
  pi_test_priority (const char* name)
  {
    thread& crt = this_thread::thread ();
    thread::priority_t prio = crt.priority ();
    mutex m1{ "pi-m1" };
    mutex m2{ "pi-m2" };
    pi_link_args a1{ &m2, &m1, 0, pi_rescue_ticks, ENOTRECOVERABLE };
    pi_link_args a2{ nullptr, &m2, 0, pi_rescue_ticks, ENOTRECOVERABLE };
    int ret = 0;

    m1.lock ();
    thread::attributes attr;
    attr.th_priority = thread::priority::above_normal;
    thread th1{ "th-pi-p1", pi_link_func, &a1, attr };
    attr.th_priority = thread::priority::high;
    thread th2{ "th-pi-p2", pi_link_func, &a2, attr };

    th2.priority (thread::priority::realtime);
    ret |= pi_check (name, "priority() raised", crt,
                     thread::priority::realtime);
    th2.priority (thread::priority::low);
    ret |= pi_check (name, "priority() lowered", crt,
                     thread::priority::above_normal);
    th1.priority (thread::priority::low);
    ret |= pi_check (name, "priority() lowered below the owner", crt, prio);

    m1.unlock ();
    th1.join ();
    th2.join ();
    ret |= pi_check_result (name, "priority()", a1.res, result::ok);
    ret |= pi_check_result (name, "priority()", a2.res, result::ok);
    return ret;
  }

  int
  pi_check_value (const char* name, const char* what,
                  thread::priority_t actual, thread::priority_t expected)
  {
    if (actual == expected)
      {
        return 0;
      }
    // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
    printf ("%s - %s: the value is %u, expected %u\n", name, what,
            static_cast<unsigned int> (actual),
            static_cast<unsigned int> (expected));
    return 1;
  }

  // The assigned priority is not changed by the priority inheritance, and
  // `priority (prio)` changes only the assigned one (#19 of the POSIX
  // compatibility review).
  int
  pi_test_assigned (const char* name)
  {
    thread& crt = this_thread::thread ();
    thread::priority_t prio = crt.priority_assigned ();
    mutex m1{ "pi-m1" };
    pi_link_args a1{ nullptr, &m1, 0, pi_rescue_ticks, ENOTRECOVERABLE };
    int ret = 0;

    ret |= pi_check_value (name, "assigned, no inheritance",
                           crt.priority_assigned (), prio);

    m1.lock ();
    thread::attributes attr;
    attr.th_priority = thread::priority::high;
    thread th1{ "th-pi-a1", pi_link_func, &a1, attr };

    // The waiting thread gives its priority to this one.
    ret |= pi_check (name, "assigned, inherited", crt, thread::priority::high);
    ret |= pi_check_value (name, "assigned, inherited priority",
                           crt.priority_inherited (), thread::priority::high);
    ret |= pi_check_value (name, "assigned, while boosted",
                           crt.priority_assigned (), prio);
    ret |= pi_check_value (name, "assigned, C function",
                           os_thread_get_priority_assigned (
                               reinterpret_cast<os_thread_t*> (&crt)),
                           prio);

    // A new assigned priority, lower than the inherited one.
    crt.priority (thread::priority::low);
    ret |= pi_check_value (name, "assigned, set while boosted",
                           crt.priority_assigned (), thread::priority::low);
    ret |= pi_check (name, "assigned, set while boosted", crt,
                     thread::priority::high);

    m1.unlock ();
    th1.join ();
    ret |= pi_check_value (name, "assigned, after unlock",
                           crt.priority_assigned (), thread::priority::low);
    ret |= pi_check (name, "assigned, after unlock", crt,
                     thread::priority::low);
    ret |= pi_check_value (name, "assigned, inherited after unlock",
                           crt.priority_inherited (), thread::priority::none);
    crt.priority (prio);
    ret |= pi_check_result (name, "assigned", a1.res, result::ok);
    return ret;
  }

  // prio_ceiling (prio, old) does not adhere to the protect protocol: the
  // caller may have a priority higher than the present ceiling, and the
  // function never returns EINTR (#15 of the POSIX compatibility review).
  int
  pi_test_ceiling (const char* name)
  {
    thread& crt = this_thread::thread ();
    thread::priority_t prio = crt.priority ();
    int ret = 0;

    mutex::attributes attr;
    attr.mx_protocol = mutex::protocol::protect;
    attr.mx_priority_ceiling = thread::priority::low;
    mutex m1{ "pi-m1", attr };

    // This thread has a priority higher than the ceiling.
    thread::priority_t old_ceiling = thread::priority::none;
    result_t res = m1.prio_ceiling (thread::priority::high, &old_ceiling);
    ret |= pi_check_result (name, "prio_ceiling() above the ceiling", res,
                            result::ok);
    ret |= pi_check_value (name, "prio_ceiling() old value", old_ceiling,
                           thread::priority::low);
    ret |= pi_check_value (name, "prio_ceiling() new value",
                           m1.prio_ceiling (), thread::priority::high);
    ret |= pi_check (name, "prio_ceiling() priority", crt, prio);

    // A pending interrupt does not end the function.
    crt.interrupt ();
    res = m1.prio_ceiling (thread::priority::realtime, &old_ceiling);
    bool still_set = crt.interrupted ();
    crt.interrupt (false);
    ret |= pi_check_result (name, "prio_ceiling() interrupted", res,
                            result::ok);
    ret |= pi_check_value (name, "prio_ceiling() interrupted old value",
                           old_ceiling, thread::priority::high);
    ret |= pi_check_value (name, "prio_ceiling() flag", still_set ? 1 : 0, 1);
    return ret;
  }

  // Only a thread which blocks gives its priority to the owner.
  int
  pi_test_try_lock (const char* name)
  {
    thread& crt = this_thread::thread ();
    thread::priority_t prio = crt.priority ();
    mutex m1{ "pi-m1" };
    pi_link_args a1{ nullptr, &m1, 0, 0, ENOTRECOVERABLE };

    m1.lock ();
    thread::attributes attr;
    attr.th_priority = thread::priority::high;
    thread th1{ "th-pi-t1", pi_try_lock_func, &a1, attr };
    int ret = pi_check (name, "try_lock()", crt, prio);
    m1.unlock ();
    th1.join ();
    ret |= pi_check_result (name, "try_lock()", a1.res, EWOULDBLOCK);
    return ret;
  }

  // A thread which locks a mutex, for which others already wait, inherits
  // their priority.
  int
  pi_test_new_owner (const char* name)
  {
    thread& crt = this_thread::thread ();
    thread::priority_t prio = crt.priority ();
    mutex m1{ "pi-m1" };
    pi_link_args a1{ nullptr, &m1, 0, pi_rescue_ticks, ENOTRECOVERABLE };
    pi_link_args a2{ nullptr, &m1, 0, pi_rescue_ticks, ENOTRECOVERABLE };
    int ret = 0;

    m1.lock ();
    thread::attributes attr;
    attr.th_priority = thread::priority::above_normal;
    thread th1{ "th-pi-n1", pi_link_func, &a1, attr };
    attr.th_priority = thread::priority::high;
    thread th2{ "th-pi-n2", pi_link_func, &a2, attr };
    {
      // ----- Enter critical section ---------------------------------------
      scheduler::critical_section scs;

      // Resume the second thread, and lock again before it runs; the first
      // thread still waits.
      m1.unlock ();
      ret |= pi_check (name, "after unlock()", crt, prio);
      ret |= pi_check_result (name, "locked while others wait", m1.try_lock (),
                              result::ok);
      ret |= pi_check (name, "locked while others wait", crt,
                       thread::priority::above_normal);
      // ----- Exit critical section ----------------------------------------
    }
    // The second thread ran, and waits again.
    ret |= pi_check (name, "locked while others wait", crt,
                     thread::priority::high);
    m1.unlock ();
    ret |= pi_check (name, "after the last unlock()", crt, prio);
    th1.join ();
    th2.join ();
    ret |= pi_check_result (name, "new owner", a1.res, result::ok);
    ret |= pi_check_result (name, "new owner", a2.res, result::ok);
    return ret;
  }

  // Reset by its owner, which then ends.
  void*
  pi_reset_func (void* args)
  {
    pi_link_args& a = *static_cast<pi_link_args*> (args);
    thread& crt = this_thread::thread ();
    a.wanted->lock ();
    // Let the other thread start to wait.
    sysclock.sleep_for (a.delay);
    bool was_raised = crt.priority () == thread::priority::high;
    a.wanted->reset ();
    a.res = (was_raised && crt.priority () == thread::priority::above_normal)
                ? result_t{ result::ok }
                : result_t{ EINVAL };
    return nullptr;
  }

  // After reset(), the previous owner neither owns the mutex, nor inherits
  // the priority of the waiting threads, which are resumed.
  int
  pi_test_reset (const char* name)
  {
    mutex m1{ "pi-m1" };
    pi_link_args a1{ nullptr, &m1, 3, 0, ENOTRECOVERABLE };
    pi_link_args a2{ nullptr, &m1, 0, pi_rescue_ticks, ENOTRECOVERABLE };

    thread::attributes attr;
    attr.th_priority = thread::priority::above_normal;
    thread th1{ "th-pi-r1", pi_reset_func, &a1, attr };
    attr.th_priority = thread::priority::high;
    thread th2{ "th-pi-r2", pi_link_func, &a2, attr };
    th1.join ();
    th2.join ();
    int ret = pi_check_result (name, "priority of the owner after reset()",
                               a1.res, result::ok);
    ret |= pi_check_result (name, "lock() after reset()", a2.res, result::ok);
    return ret;
  }

  // A thread may end before the threads that it created, which then continue
  // without a parent (#16 of the POSIX compatibility review).

  struct or_args
  {
    semaphore* created;
    semaphore* gate;
    semaphore* go; // Posted to let the parent end.
    thread* child; // Constructed by the parent, in this storage.
  };

  void*
  or_child_func (void* args)
  {
    static_cast<semaphore*> (args)->wait ();
    return nullptr;
  }

  void*
  or_parent_func (void* args)
  {
    or_args* a = static_cast<or_args*> (args);
    new (a->child) thread{ "th-or-child", or_child_func, a->gate };
    a->created->post ();
    // Wait to be let go, or to be killed.
    a->go->wait ();
    return nullptr;
  }

  bool
  or_is_in (thread::threads_list& list, const thread* th)
  {
    for (auto&& t : list)
      {
        if (&t == th)
          {
            return true;
          }
      }
    return false;
  }

  int
  or_test (const char* name, bool end)
  {
    alignas (thread) std::byte storage[sizeof (thread)];
    thread* child = static_cast<thread*> (static_cast<void*> (storage));
    semaphore created{ "sem-or-created" };
    semaphore gate{ "sem-or-gate" };
    semaphore go{ "sem-or-go" };
    or_args a{ &created, &gate, &go, child };
    int ret = 0;

    {
      thread parent{ "th-or-parent", or_parent_func, &a };
      created.wait ();
      ret |= pi_check_value (
          name, "child linked to the parent",
          or_is_in (scheduler::children_threads (&parent), child) ? 1 : 0, 1);
      if (end)
        {
          go.post ();
          parent.join ();
        }
      else
        {
          parent.kill ();
        }
      ret |= pi_check_value (
          name, "child removed from the parent",
          or_is_in (scheduler::children_threads (&parent), child) ? 1 : 0, 0);
      ret |= pi_check_value (
          name, "child in the top list",
          or_is_in (scheduler::children_threads (nullptr), child) ? 1 : 0, 1);
      // The parent object is destroyed here, before the child ends.
    }

    gate.post ();
    child->join ();
    ret |= pi_check_value (name, "child ended after the parent",
                           child->state () == thread::state::destroyed ? 1 : 0,
                           1);
    child->~thread ();
    return ret;
  }

  int
  test_orphan_threads (const char* name)
  {
    // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
    printf ("\n%s - Threads that end before their children\n", name);

    int ret = or_test (name, true);
    ret |= or_test (name, false);
    if (ret == 0)
      {
        // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
        printf ("%s - threads that end before their children ok\n", name);
      }
    return ret;
  }

  int
  test_priority_inheritance (const char* name)
  {
    // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
    printf ("\n%s - Priority inheritance\n", name);

    int (*const tests[]) (const char*)
        = { pi_test_order,    pi_test_chain,    pi_test_chain_broken,
            pi_test_deadlock, pi_test_priority, pi_test_assigned,
            pi_test_ceiling,  pi_test_try_lock, pi_test_new_owner,
            pi_test_reset };
    // Run all of them, to report all the failures.
    int ret = 0;
    for (auto test : tests)
      {
        if (test (name) != 0)
          {
            ret = 1;
          }
      }
    if (ret == 0)
      {
        // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
        printf ("%s - priority inheritance ok\n", name);
      }
    return ret;
  }

  // --------------------------------------------------------------------------

#pragma GCC diagnostic push
#if defined(__clang__)
#pragma clang diagnostic ignored "-Wpadded"
#elif defined(__GNUC__)
#pragma GCC diagnostic ignored "-Wpadded"
#endif

  struct rl_wait_args
  {
    mutex* mx;
    condition_variable* cv;
    // Zero for wait().
    clock::duration_t timeout;
    result_t volatile res;
    bool volatile is_owner;
    bool volatile is_interrupted;
    bool volatile done;
  };

  // What happens while the thread waits.
  enum class rl_event : uint8_t
  {
    interrupt_free,
    interrupt_owned,
    signal_interrupt,
    timeout_interrupt,
    above_ceiling
  };

  struct rl_case
  {
    const char* what;
    rl_event event;
    clock::duration_t timeout;
    result_t expected;
  };
#pragma GCC diagnostic pop

  void*
  rl_wait_func (void* args)
  {
    rl_wait_args& a = *static_cast<rl_wait_args*> (args);
    thread& crt = this_thread::thread ();
    a.mx->lock ();
    a.res = (a.timeout == 0) ? a.cv->wait (*a.mx)
                             : a.cv->timed_wait (*a.mx, a.timeout);
    a.is_owner = a.mx->owner () == &crt;
    // Set by interrupt(), and not cleared by the wait.
    a.is_interrupted = crt.interrupted ();
    if (a.is_owner)
      {
        a.mx->unlock ();
      }
    a.done = true;
    return nullptr;
  }

  // A wait on a condition variable returns with the mutex owned, regardless
  // what happens while the thread waits for the mutex.
  int
  test_condvar_relock (const char* name)
  {
    // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
    printf ("\n%s - Mutexes locked again by the waits\n", name);

    const rl_case cases[] = {
      { "wait(), interrupt() when the mutex is free", rl_event::interrupt_free,
        0, result::ok },
      { "wait(), interrupt() when the mutex is owned",
        rl_event::interrupt_owned, 0, result::ok },
      { "wait(), interrupt() after signal()", rl_event::signal_interrupt, 0,
        result::ok },
      { "timed_wait(), interrupt() when the mutex is owned",
        rl_event::interrupt_owned, 200, result::ok },
      { "timed_wait(), interrupt() after signal()", rl_event::signal_interrupt,
        200, result::ok },
      { "timed_wait(), interrupt() after the timeout",
        rl_event::timeout_interrupt, 5, ETIMEDOUT },
      { "wait(), priority above the ceiling", rl_event::above_ceiling, 0,
        result::ok },
      { "timed_wait(), priority above the ceiling", rl_event::above_ceiling,
        200, result::ok },
    };

    int ret = 0;
    for (auto&& c : cases)
      {
        mutex::attributes mx_attr;
        if (c.event == rl_event::above_ceiling)
          {
            mx_attr.mx_protocol = mutex::protocol::protect;
            mx_attr.mx_priority_ceiling = thread::priority::high;
          }
        mutex mx{ "rl-mx", mx_attr };
        condition_variable cv{ "rl-cv" };
        rl_wait_args a{ &mx,   &cv,   c.timeout, ENOTRECOVERABLE,
                        false, false, false };

        // Above this thread, so it starts at once, and waits.
        thread::attributes attr;
        attr.th_priority = thread::priority::above_normal;
        thread th{ "th-rl", rl_wait_func, &a, attr };

        bool is_interrupt = c.event != rl_event::above_ceiling;
        bool is_early = false;
        if (c.event == rl_event::interrupt_free)
          {
            th.interrupt ();
          }
        else if (c.event == rl_event::above_ceiling)
          {
            th.priority (thread::priority::realtime);
            cv.signal ();
          }
        else
          {
            mx.lock ();
            if (c.event == rl_event::signal_interrupt)
              {
                cv.signal ();
              }
            else if (c.event == rl_event::timeout_interrupt)
              {
                sysclock.sleep_for (2 * c.timeout);
              }
            // Twice, since the thread must continue to wait each time.
            th.interrupt ();
            sysclock.sleep_for (2);
            th.interrupt ();
            sysclock.sleep_for (2);
            is_early = a.done;
            mx.unlock ();
          }
        th.join ();

        if (is_early || a.res != c.expected || !a.is_owner
            || a.is_interrupted != is_interrupt)
          {
            // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
            printf (
                "%s - %s: returned %d, expected %d, %s%s, interrupted %d\n",
                name, c.what, static_cast<int> (a.res),
                static_cast<int> (c.expected),
                a.is_owner ? "mutex owned" : "mutex not owned",
                is_early ? ", too early" : "", a.is_interrupted ? 1 : 0);
            ret = 1;
          }
      }
    if (ret == 0)
      {
        // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
        printf ("%s - mutexes locked again by the waits ok\n", name);
      }
    return ret;
  }

  // --------------------------------------------------------------------------

#pragma GCC diagnostic push
#if defined(__clang__)
#pragma clang diagnostic ignored "-Wpadded"
#elif defined(__GNUC__)
#pragma GCC diagnostic ignored "-Wpadded"
#endif

  // Not a scoped enumeration, to allow a default case.
  enum : uint8_t
  {
    late_mutex_lock,
    late_semaphore_wait,
    late_queue_receive,
    late_queue_send,
    late_pool_alloc,
    late_event_flags_wait,
    late_thread_flags_wait
  };

  struct late_objects
  {
    mutex mx{ "lt-mx" };
    semaphore_counting sem{ "lt-sem", 2, 0 };
    sw_queue receive_queue{ "lt-mqr" };
    sw_queue send_queue{ "lt-mqs" };
    sw_pool pool{ "lt-mp" };
    event_flags ev{ "lt-ev" };
  };

  struct late_args
  {
    late_objects* objects;
    uint8_t kind;
    clock::duration_t timeout;
    result_t volatile res;
  };

  struct late_case
  {
    uint8_t kind;
    const char* what;
  };
#pragma GCC diagnostic pop

  void*
  late_func (void* args)
  {
    late_args& a = *static_cast<late_args*> (args);
    late_objects& o = *a.objects;
    std::uintptr_t msg = 1;
    switch (a.kind)
      {
      case late_mutex_lock:
        a.res = o.mx.timed_lock (a.timeout);
        if (a.res == result::ok)
          {
            o.mx.unlock ();
          }
        break;

      case late_semaphore_wait:
        a.res = o.sem.timed_wait (a.timeout);
        break;

      case late_queue_receive:
        a.res = o.receive_queue.timed_receive (&msg, a.timeout);
        break;

      case late_queue_send:
        a.res = o.send_queue.timed_send (&msg, a.timeout);
        break;

      case late_pool_alloc:
        {
          std::uintptr_t* block = o.pool.timed_alloc (a.timeout);
          a.res = (block != nullptr) ? result_t{ result::ok }
                                     : result_t{ ETIMEDOUT };
          if (block != nullptr)
            {
              o.pool.free (block);
            }
        }
        break;

      case late_event_flags_wait:
        a.res = o.ev.timed_wait (1, a.timeout);
        break;

      case late_thread_flags_wait:
      default:
        a.res = this_thread::flags_timed_wait (1, a.timeout);
        break;
      }
    return nullptr;
  }

  // The object becomes available while the thread waits, but the thread runs
  // only after the deadline, so it must get the object. When the object is
  // not available, the function must fail with a timeout, also when the
  // timeout is zero.
  int
  test_late_waits (const char* name)
  {
    // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
    printf ("\n%s - Timed waits satisfied before the deadline\n", name);

    const late_case cases[] = {
      { late_mutex_lock, "mutex timed_lock()" },
      { late_semaphore_wait, "semaphore timed_wait()" },
      { late_queue_receive, "message queue timed_receive()" },
      { late_queue_send, "message queue timed_send()" },
      { late_pool_alloc, "memory pool timed_alloc()" },
      { late_event_flags_wait, "event flags timed_wait()" },
      { late_thread_flags_wait, "thread flags_timed_wait()" },
    };
    constexpr clock::duration_t ticks = 5;

    int ret = 0;
    for (auto&& c : cases)
      {
        // Available, not available, and not available with a zero timeout.
        for (int i = 0; i < 3; ++i)
          {
            bool is_available = i == 0;
            late_objects o;
            std::uintptr_t msg = 1;

            // Make the object not available.
            o.mx.lock ();
            o.send_queue.try_send (&msg);
            std::uintptr_t* block = o.pool.try_alloc ();

            late_args a{ &o, c.kind, (i == 2) ? 0 : ticks, ENOTRECOVERABLE };
            thread::priority_t prio = this_thread::thread ().priority ();

            // Above this thread, so it starts at once, and waits.
            thread::attributes attr;
            attr.th_priority = thread::priority::high;
            thread th{ "th-late", late_func, &a, attr };

            {
              // ----- Enter critical section -------------------------------
              scheduler::critical_section scs;

              if (is_available)
                {
                  switch (c.kind)
                    {
                    case late_mutex_lock:
                      o.mx.unlock ();
                      break;

                    case late_semaphore_wait:
                      o.sem.post ();
                      break;

                    case late_queue_receive:
                      o.receive_queue.try_send (&msg);
                      break;

                    case late_queue_send:
                      o.send_queue.try_receive (&msg);
                      break;

                    case late_pool_alloc:
                      o.pool.free (block);
                      block = nullptr;
                      break;

                    case late_event_flags_wait:
                      o.ev.raise (1);
                      break;

                    case late_thread_flags_wait:
                    default:
                      th.flags_raise (1);
                      break;
                    }
                }
              lw_busy_wait (2 * ticks);
              // ----- Exit critical section --------------------------------
            }
            th.join ();

            bool is_restored = this_thread::thread ().priority () == prio;
            if (block != nullptr)
              {
                o.pool.free (block);
              }
            if (o.mx.owner () == &this_thread::thread ())
              {
                o.mx.unlock ();
              }

            result_t expected = is_available ? result_t{ result::ok }
                                             : result_t{ ETIMEDOUT };
            if (a.res != expected || !is_restored)
              {
                // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
                printf (
                    "%s - %s, %s, timeout %u: returned %d, expected %d%s\n",
                    name, c.what, is_available ? "available" : "not available",
                    static_cast<unsigned int> (a.timeout),
                    static_cast<int> (a.res), static_cast<int> (expected),
                    is_restored ? "" : ", priority not restored");
                ret = 1;
              }
          }
      }

    // A zero timeout waits for the next tick; otherwise a loop would not let
    // the threads with lower priorities run.
    {
      semaphore_counting sem{ "lt-zero", 1, 0 };
      constexpr unsigned int calls = 10;
      clock::timestamp_t begin = sysclock.now ();
      for (unsigned int i = 0; i < calls; ++i)
        {
          sem.timed_wait (0);
        }
      unsigned int elapsed
          = static_cast<unsigned int> (sysclock.now () - begin);
      if (elapsed < calls - 1)
        {
          // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
          printf ("%s - %u calls of timed_wait (0) took only %u ticks\n", name,
                  calls, elapsed);
          ret = 1;
        }
    }

    if (ret == 0)
      {
        // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
        printf ("%s - timed waits satisfied before the deadline ok\n", name);
      }
    return ret;
  }

  // --------------------------------------------------------------------------

#pragma GCC diagnostic push
#if defined(__clang__)
#pragma clang diagnostic ignored "-Wpadded"
#elif defined(__GNUC__)
#pragma GCC diagnostic ignored "-Wpadded"
#endif

  enum class ceil_call : uint8_t
  {
    lock,
    timed_lock,
    try_lock
  };

  struct ceil_args
  {
    mutex* mx;
    ceil_call call;
    result_t volatile res;
    bool volatile done;
  };
#pragma GCC diagnostic pop

  const char*
  ceil_name (ceil_call call)
  {
    return (call == ceil_call::lock)         ? "lock()"
           : (call == ceil_call::timed_lock) ? "timed_lock()"
                                             : "try_lock()";
  }

  void*
  ceil_func (void* args)
  {
    ceil_args& a = *static_cast<ceil_args*> (args);
    a.res = (a.call == ceil_call::lock)         ? a.mx->lock ()
            : (a.call == ceil_call::timed_lock) ? a.mx->timed_lock (200)
                                                : a.mx->try_lock ();
    if (a.res == result::ok)
      {
        a.mx->unlock ();
      }
    a.done = true;
    return nullptr;
  }

  // The priority ceiling is checked when a function is called, even if
  // another thread owns the mutex, but not after a wait; a thread refused
  // after the wait would leave the next one blocked, with the mutex free.
  int
  test_mutex_ceiling (const char* name)
  {
    // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
    printf ("\n%s - Priority ceilings\n", name);

    int ret = 0;

    mutex::attributes mx_attr;
    mx_attr.mx_protocol = mutex::protocol::protect;
    mx_attr.mx_priority_ceiling = thread::priority::high;

    // The priority of the first of two waiting threads is raised above the
    // ceiling; both must lock the mutex.
    for (auto call : { ceil_call::lock, ceil_call::timed_lock })
      {
        mutex mx{ "cl-mx", mx_attr };
        mx.lock ();

        ceil_args a1{ &mx, call, ENOTRECOVERABLE, false };
        ceil_args a2{ &mx, call, ENOTRECOVERABLE, false };
        thread::attributes attr;
        attr.th_priority = thread::priority::above_normal;
        thread th1{ "th-cl1", ceil_func, &a1, attr };
        thread th2{ "th-cl2", ceil_func, &a2, attr };
        // Let them wait.
        sysclock.sleep_for (3);
        bool is_early = a1.done || a2.done;

        th1.priority (thread::priority::realtime);
        mx.unlock ();
        sysclock.sleep_for (3);

        bool is_blocked = !a2.done;
        if (is_blocked)
          {
            // Wake the second thread, to end the test.
            mx.lock ();
            mx.unlock ();
          }
        th1.join ();
        th2.join ();

        if (is_early || is_blocked || a1.res != result::ok
            || a2.res != result::ok)
          {
            // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
            printf ("%s - %s, raised above the ceiling: returned %d and %d, "
                    "expected 0%s%s\n",
                    name, ceil_name (call), static_cast<int> (a1.res),
                    static_cast<int> (a2.res), is_early ? ", too early" : "",
                    is_blocked ? ", the second thread remained blocked" : "");
            ret = 1;
          }
      }

    // A thread above the ceiling is refused at once, with the mutex owned by
    // another thread, or free.
    for (auto call :
         { ceil_call::lock, ceil_call::timed_lock, ceil_call::try_lock })
      {
        for (bool is_owned : { true, false })
          {
            mutex mx{ "cl-mx", mx_attr };
            if (is_owned)
              {
                mx.lock ();
              }

            ceil_args a{ &mx, call, ENOTRECOVERABLE, false };
            thread::attributes attr;
            attr.th_priority = thread::priority::realtime;
            // Above this thread, so it runs at once.
            thread th{ "th-cl", ceil_func, &a, attr };
            bool is_late = !a.done;
            if (is_owned)
              {
                mx.unlock ();
              }
            th.join ();

            if (is_late || a.res != EINVAL || mx.owner () != nullptr)
              {
                // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
                printf ("%s - %s above the ceiling, mutex %s: returned %d, "
                        "expected %d%s\n",
                        name, ceil_name (call), is_owned ? "owned" : "free",
                        static_cast<int> (a.res), EINVAL,
                        is_late ? ", after a wait" : "");
                ret = 1;
              }
          }
      }

    // The owner may lock a recursive mutex again, even if its priority was
    // raised above the ceiling meanwhile.
    {
      mx_attr.mx_type = mutex::type::recursive;
      mutex mx{ "cl-mx", mx_attr };
      thread& crt = this_thread::thread ();
      thread::priority_t prio = crt.priority ();

      mx.lock ();
      crt.priority (thread::priority::realtime);
      result_t res1 = mx.lock ();
      result_t res2 = mx.try_lock ();
      if (res2 == result::ok)
        {
          mx.unlock ();
        }
      if (res1 == result::ok)
        {
          mx.unlock ();
        }
      mx.unlock ();
      crt.priority (prio);

      if (res1 != result::ok || res2 != result::ok || mx.owner () != nullptr
          || crt.priority () != prio)
        {
          // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
          printf ("%s - recursive mutex, owner above the ceiling: returned %d "
                  "and %d, expected 0\n",
                  name, static_cast<int> (res1), static_cast<int> (res2));
          ret = 1;
        }
    }

    if (ret == 0)
      {
        // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
        printf ("%s - priority ceilings ok\n", name);
      }
    return ret;
  }
} // namespace

// ----------------------------------------------------------------------------
// The order of the threads with the same priority, as required by POSIX for
// SCHED_FIFO and SCHED_RR: a thread which becomes ready goes after the others
// of its priority, a preempted thread goes before them, and only yield() and
// the end of the time slice move the running thread after them.

namespace
{
#pragma GCC diagnostic push
#if defined(__clang__)
#pragma clang diagnostic ignored "-Wpadded"
#elif defined(__GNUC__)
#pragma GCC diagnostic ignored "-Wpadded"
#endif

  struct so_args
  {
    // The identifiers of the threads, one hexadecimal digit each, in the
    // order in which they ran.
    unsigned int volatile* order;
    // Wait for it first, if not null.
    semaphore* sem;
    unsigned int id;
  };

  struct so_busy_args
  {
    bool volatile* must_stop;
    unsigned int volatile count;
  };

#pragma GCC diagnostic pop

  void
  so_append (unsigned int volatile* order, unsigned int id)
  {
    *order = (*order << 4) | id;
  }

  void*
  so_func (void* args)
  {
    so_args& a = *static_cast<so_args*> (args);
    if (a.sem != nullptr)
      {
        a.sem->wait ();
      }
    so_append (a.order, a.id);
    return nullptr;
  }

  void*
  so_busy_func (void* args)
  {
    so_busy_args& a = *static_cast<so_busy_args*> (args);
    while (!*a.must_stop)
      {
        a.count = a.count + 1;
      }
    return nullptr;
  }

  bool
  so_check (const char* name, const char* what, unsigned int order,
            unsigned int expected)
  {
    if (order == expected)
      {
        return true;
      }
    // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
    printf ("%s - %s: the threads ran in the order %x, expected %x\n", name,
            what, order, expected);
    return false;
  }

  // The running thread (1) wakes up a thread of its priority (2), and
  // continues until it yields.
  bool
  so_test_post (const char* name, thread::priority_t prio)
  {
    unsigned int volatile order = 0;
    semaphore sem{ "so-sem" };
    so_args args{ &order, &sem, 2 };

    thread::attributes attr;
    attr.th_priority = prio;
    thread th{ "th-so-post", so_func, &args, attr };
    // Let it wait.
    this_thread::yield ();

    sem.post ();
    so_append (&order, 1);
    this_thread::yield ();
    th.join ();

    return so_check (name, "post() to a thread of the same priority", order,
                     0x12);
  }

  // The running thread (1) is preempted by a thread with a higher priority
  // (3), and continues before another thread of its priority (2), which was
  // already ready.
  bool
  so_test_preempted (const char* name, thread::priority_t prio)
  {
    unsigned int volatile order = 0;
    semaphore sem_peer{ "so-sem-peer" };
    semaphore sem_high{ "so-sem-high" };
    so_args peer_args{ &order, &sem_peer, 2 };
    so_args high_args{ &order, &sem_high, 3 };

    thread::attributes attr;
    attr.th_priority = prio;
    thread peer{ "th-so-peer", so_func, &peer_args, attr };
    attr.th_priority = static_cast<thread::priority_t> (prio + 1);
    thread high{ "th-so-high", so_func, &high_args, attr };
    // Let both wait.
    this_thread::yield ();

    {
      // ----- Enter critical section -----------------------------------------
      scheduler::critical_section scs;

      // The peer becomes ready first, then the thread with the higher
      // priority, which runs when the scheduler is unlocked.
      sem_peer.post ();
      sem_high.post ();
      // ----- Exit critical section ------------------------------------------
    }
    so_append (&order, 1);
    this_thread::yield ();
    peer.join ();
    high.join ();

    return so_check (name, "preempted thread", order, 0x312);
  }

  // The creator (1) continues before the new thread of its priority (2).
  bool
  so_test_create (const char* name, thread::priority_t prio)
  {
    unsigned int volatile order = 0;
    so_args args{ &order, nullptr, 2 };

    thread::attributes attr;
    attr.th_priority = prio;
    thread th{ "th-so-new", so_func, &args, attr };
    so_append (&order, 1);
    this_thread::yield ();
    th.join ();

    return so_check (name, "new thread of the same priority", order, 0x12);
  }

  // A ready thread whose priority is lowered (4) goes before the others of
  // its new priority (2, 3); one whose priority is raised (5) goes after
  // them.
  bool
  so_test_priority (const char* name, thread::priority_t prio)
  {
    unsigned int volatile order = 0;
    so_args args2{ &order, nullptr, 2 };
    so_args args3{ &order, nullptr, 3 };
    so_args args4{ &order, nullptr, 4 };
    so_args args5{ &order, nullptr, 5 };

    // The stacks are static, since the default allocator of the stacks may
    // be too small for four of them; the thread objects are allocated
    // dynamically, since the main thread has a small stack on the cross
    // builds.
    using stack_array
        = std::array<thread::stack::allocation_element_t,
                     port::stack::default_size_bytes
                         / sizeof (thread::stack::allocation_element_t)>;
    static std::array<stack_array, 4> stacks;

    // All below the running thread, so none runs yet.
    thread::priority_t low = static_cast<thread::priority_t> (prio - 2);
    thread::attributes attr;
    attr.th_stack_size_bytes = sizeof (stack_array);
    attr.th_priority = low;
    attr.th_stack_address = stacks[0].data ();
    thread* th2 = new thread{ "th-so-2", so_func, &args2, attr };
    attr.th_stack_address = stacks[1].data ();
    thread* th3 = new thread{ "th-so-3", so_func, &args3, attr };
    attr.th_priority = static_cast<thread::priority_t> (low + 1);
    attr.th_stack_address = stacks[2].data ();
    thread* th4 = new thread{ "th-so-4", so_func, &args4, attr };
    attr.th_priority = static_cast<thread::priority_t> (low - 1);
    attr.th_stack_address = stacks[3].data ();
    thread* th5 = new thread{ "th-so-5", so_func, &args5, attr };

    th4->priority (low);
    th5->priority (low);
    th2->join ();
    th3->join ();
    th4->join ();
    th5->join ();
    delete th2;
    delete th3;
    delete th4;
    delete th5;

    return so_check (name, "priority() of ready threads", order, 0x4235);
  }

  // The running thread (1) lowers its priority to that of a ready thread
  // (2), and continues until it yields.
  bool
  so_test_priority_running (const char* name, thread::priority_t prio)
  {
    unsigned int volatile order = 0;
    so_args args{ &order, nullptr, 2 };

    thread::priority_t low = static_cast<thread::priority_t> (prio - 2);
    thread::attributes attr;
    attr.th_priority = low;
    thread th{ "th-so-low", so_func, &args, attr };

    thread& crt = this_thread::thread ();
    crt.priority (low);
    so_append (&order, 1);
    this_thread::yield ();
    crt.priority (prio);
    th.join ();

    return so_check (name, "priority() of the running thread", order, 0x12);
  }

  // Two threads of the same priority, which never wait, share the
  // processor at the ticks; the running thread, which sleeps, runs again.
  bool
  so_test_round_robin (const char* name, thread::priority_t prio)
  {
    bool volatile must_stop = false;
    so_busy_args args1{ &must_stop, 0 };
    so_busy_args args2{ &must_stop, 0 };

    bool was_preemptive = scheduler::preemptive (true);

    thread::attributes attr;
    attr.th_priority = prio;
    thread th1{ "th-so-busy-1", so_busy_func, &args1, attr };
    thread th2{ "th-so-busy-2", so_busy_func, &args2, attr };
    sysclock.sleep_for (10);
    must_stop = true;
    th1.join ();
    th2.join ();

    scheduler::preemptive (was_preemptive);

    if (args1.count == 0 || args2.count == 0)
      {
        // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
        printf ("%s - round-robin: the busy threads counted to %u and %u\n",
                name, args1.count, args2.count);
        return false;
      }
    return true;
  }

  struct so_slice_args
  {
    // The tick when the thread started to run.
    clock::timestamp_t volatile begin;
    // Not a bool, to avoid the padding of the structure.
    clock::timestamp_t volatile is_done;
  };

  void*
  so_slice_func (void* args)
  {
    so_slice_args* a = static_cast<so_slice_args*> (args);

    // Run across one tick, without waiting.
    clock::timestamp_t begin = sysclock.now ();
    a->begin = begin;
    while (sysclock.now () == begin)
      {
        __asm__ volatile ("" ::: "memory");
      }
    a->is_done = 1;
    return nullptr;
  }

  // A thread (2) which starts during a tick period is not moved after the
  // running thread (1) at the next tick, but runs until the end of the
  // following period; otherwise a thread which just started could be moved
  // at once.
  //
  // The test is valid only if the thread starts in the same tick period as
  // the one in which the test thread woke up. If a tick occurs before that,
  // for example because the emulator or the host stalled, the thread can
  // legitimately be started by a rotation, at the beginning of a period,
  // and is moved at the next tick, since it completed its slice. So such an
  // attempt is discarded, and repeated. The same for an attempt in which
  // two ticks passed before the thread ran again (see below).
  bool
  so_test_time_slice (const char* name, thread::priority_t prio)
  {
    constexpr int max_attempts = 20;

    bool was_preemptive = scheduler::preemptive (true);
    bool result = false;
    bool valid = false;

    for (int attempt = 0; attempt < max_attempts && !valid; ++attempt)
      {
        so_slice_args args;
        args.begin = 0;
        args.is_done = 0;

        // This thread does not run at the next tick, so it does not own
        // the time slice.
        sysclock.sleep_for (1);
        clock::timestamp_t woke = sysclock.now ();

        thread::attributes attr;
        attr.th_priority = prio;
        thread th{ "th-so-slice", so_slice_func, &args, attr };
        this_thread::yield ();
        bool was_done = args.is_done != 0;
        clock::timestamp_t resumed = sysclock.now ();
        th.join ();

        // The attempt counts only if the thread started in the period of
        // the wake-up. If it did not finish, the attempt is a failure only
        // if this thread resumed within one tick; after two ticks, which
        // can occur back to back when the emulator or the host stalls in
        // an interrupt handler, the thread legitimately completed its
        // slice at the second one, before it could notice the first.
        if (args.begin == woke && (was_done || resumed - woke <= 1))
          {
            valid = true;
            result = was_done;
          }
      }

    scheduler::preemptive (was_preemptive);

    if (!valid)
      {
        // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
        printf ("%s - time slice: no attempt started in the tick of the "
                "wake-up\n",
                name);
        return false;
      }

    if (!result)
      {
        // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
        printf ("%s - time slice: a thread which just started was moved at "
                "the next tick\n",
                name);
        return false;
      }
    return true;
  }

  int
  test_sched_order (const char* name)
  {
    // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
    printf ("\n%s - Order of the threads with the same priority\n", name);

    thread::priority_t prio = this_thread::thread ().priority ();

    // Without time slices, a tick cannot move the running thread between
    // two steps; the order is otherwise the same.
    bool was_preemptive = scheduler::preemptive (false);

    bool ok = so_test_post (name, prio);
    ok = so_test_preempted (name, prio) && ok;
    ok = so_test_create (name, prio) && ok;
    ok = so_test_priority (name, prio) && ok;
    ok = so_test_priority_running (name, prio) && ok;

    scheduler::preemptive (was_preemptive);

    ok = so_test_round_robin (name, prio) && ok;
    ok = so_test_time_slice (name, prio) && ok;

    if (!ok)
      {
        return 1;
      }
    // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
    printf ("%s - order of the threads with the same priority ok\n", name);
    return 0;
  }
} // namespace

// ----------------------------------------------------------------------------

int
test_unit_rtos (void)
{
  // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
  printf ("\n%s - started\n", test_name);

  // ==========================================================================

  // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
  printf ("\n%s - Threads\n", test_name);

  {
    // The thread created by a static constructor.
    static_thread.join ();
    if (!static_thread_ran || !static_thread_ran_started)
      {
        // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
        printf ("%s - thread created by a static constructor ran %s the "
                "scheduler was started\n",
                test_name,
                static_thread_ran ? "before" : "neither before nor after");
        return 1;
      }
    // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
    printf ("%s - thread created by a static constructor ok\n", test_name);
  }

  {
    // A thread with a small stack, above the port minimum (twice the
    // minimum: 512 bytes on Cortex-M, where debug builds used to reject
    // any stack up to 548 bytes).
    thread::attributes attr;
    attr.th_stack_size_bytes = thread::stack::min_size () * 2;
#if defined(TRACE) \
    && (defined(OS_TRACE_RTOS_THREAD) \
        || defined(OS_TRACE_RTOS_THREAD_CONTEXT) \
        || defined(OS_TRACE_RTOS_THREAD_FLAGS) \
        || defined(OS_TRACE_RTOS_SCHEDULER) || defined(OS_TRACE_RTOS_LISTS))
    // The minimum does not include the RTOS trace: with these options
    // the thread calls trace::printf() on its own stack while starting
    // and exiting (about 800 bytes in debug builds, for the buffer and
    // vsnprintf()); allow 1 KB more (the 548 bytes check is then not
    // exercised).
    attr.th_stack_size_bytes += 1024;
#endif
    thread th{ "th-small-stack", kill_quick_func, nullptr, attr };
    th.join ();
    // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
    printf ("%s - thread with a %u bytes stack ok\n", test_name,
            static_cast<unsigned int> (attr.th_stack_size_bytes));
  }

  {
    // A thread created inside an interrupts critical section must run
    // with the interrupts (the clock) enabled, once the critical section
    // is left. On POSIX the context used to inherit the blocked clock
    // signal from its creator (checks
    // micro-os-plus/micro-os-plus-iii-posix-arch#4); the thread
    // busy-waits for 5 ticks, at most 1 second. The elapsed high
    // resolution cycles are not computed when the clock is read below
    // the start value (it may step back, see
    // OS_TEST_HRCLOCK_BACKWARDS_REPORT_ONLY), since the unsigned
    // difference would wrap and end the wait at once.
    static clock::timestamp_t ticks_seen;
    ticks_seen = 0;
    thread* pth;
    {
      interrupts::critical_section ics;
      pth = new thread{ "th-created-in-ics", [] (void*) -> void*
        {
          clock::timestamp_t t0 = sysclock.now ();
          clock::timestamp_t h0 = hrclock.now ();
          clock::timestamp_t limit = hrclock.input_clock_frequency_hz ();
          for (;;)
            {
              if ((sysclock.now () - t0) >= 5)
                {
                  break;
                }
              clock::timestamp_t h = hrclock.now ();
              if (h > h0 && (h - h0) >= limit)
                {
                  break;
                }
            }
          ticks_seen = sysclock.now () - t0;
          return nullptr;
        }, nullptr };
    }
    pth->join ();
    delete pth;
    if (ticks_seen < 5)
      {
        // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
        printf ("%s - thread created in a critical section saw %u ticks\n",
                test_name, static_cast<unsigned int> (ticks_seen));
        return 1;
      }
    // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
    printf ("%s - thread created in a critical section ok\n", test_name);
  }

  {
    // kill() a thread blocked in a wait.
    thread th{ "th-kill1", kill_sleeper_func, nullptr };
    // Let it start and block in sleep_for().
    sysclock.sleep_for (1);

    result_t res = th.kill ();
    if (res != result::ok || th.state () != thread::state::destroyed)
      {
        // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
        printf ("%s - kill() of a waiting thread returned %d, state %u\n",
                test_name, static_cast<int> (res),
                static_cast<unsigned int> (th.state ()));
        return 1;
      }
  }

  {
    // kill() a thread which terminated itself, before the idle thread
    // destroys it. Above the current thread, so it runs to completion
    // at once; idle cannot run meanwhile.
    thread::attributes attr;
    attr.th_priority = thread::priority::above_normal;
    thread th{ "th-kill2", kill_quick_func, nullptr, attr };

    if (th.state () != thread::state::terminated)
      {
        // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
        printf ("%s - self-terminated thread state %u\n", test_name,
                static_cast<unsigned int> (th.state ()));
        return 1;
      }

    result_t res = th.kill ();
    if (res != result::ok || th.state () != thread::state::destroyed)
      {
        // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
        printf ("%s - kill() of a terminated thread returned %d, state %u\n",
                test_name, static_cast<int> (res),
                static_cast<unsigned int> (th.state ()));
        return 1;
      }

    // Already destroyed.
    res = th.kill ();
    if (res != result::ok)
      {
        // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
        printf ("%s - kill() of a destroyed thread returned %d\n", test_name,
                static_cast<int> (res));
        return 1;
      }

    // Let idle run; the thread is no longer on the terminated list, so
    // it must not be destroyed again.
    sysclock.sleep_for (2);

    // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
    printf ("%s - kill() ok\n", test_name);
  }

  // ==========================================================================

  // Thread event flags (prints its own title).
  if (test_lost_wakeup (test_name) != 0)
    {
      return 1;
    }

  // ==========================================================================

  // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
  printf ("\n%s - Condition variables\n", test_name);

  {
    // A wait with a mutex not owned by the caller fails in unlock(),
    // after the thread was linked to the condition variable and marked
    // suspended. It must return the error with the thread running;
    // a thread left `suspended` would be lost at the next context
    // switch, so the state is checked before yielding.
    mutex::attributes attr;
    attr.mx_type = mutex::type::errorcheck;
    mutex mx{ "mx-ec", attr };
    condition_variable cv{ "cv-ec" };

    result_t res = cv.wait (mx);
    if (res != EPERM
        || this_thread::thread ().state () != thread::state::running)
      {
        // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
        printf ("%s - wait() with a mutex not owned returned %d, state %u\n",
                test_name, static_cast<int> (res),
                static_cast<unsigned int> (this_thread::thread ().state ()));
        return 1;
      }

    res = cv.timed_wait (mx, 10);
    if (res != EPERM
        || this_thread::thread ().state () != thread::state::running)
      {
        // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
        printf (
            "%s - timed_wait() with a mutex not owned returned %d, state %u\n",
            test_name, static_cast<int> (res),
            static_cast<unsigned int> (this_thread::thread ().state ()));
        return 1;
      }

    // Still scheduled.
    this_thread::yield ();
    sysclock.sleep_for (1);

    // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
    printf ("%s - wait() with a mutex not owned ok\n", test_name);
  }

  {
    mutex mx{ "mx-tw" };
    condition_variable cv{ "cv-tw" };

    // Not signalled: the timeout expires, and the mutex is re-acquired.
    mx.lock ();
    result_t res = cv.timed_wait (mx, 2);
    if (res != ETIMEDOUT || mx.owner () != &this_thread::thread ())
      {
        // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
        printf ("%s - timed_wait() not signalled returned %d\n", test_name,
                static_cast<int> (res));
        return 1;
      }
    mx.unlock ();

    // Signalled before the deadline, but the mutex is held past it: the
    // result must be ok, the signal was consumed.
    cv_timed_wait_args args{ &mx, &cv, 5, ENOTRECOVERABLE };

    // Above the current thread, so it starts at once, locks the mutex
    // and blocks in timed_wait(), which releases the mutex.
    thread::attributes attr;
    attr.th_priority = thread::priority::above_normal;
    thread th{ "th-tw", cv_timed_wait_func, &args, attr };

    mx.lock ();
    // The waiter wakes and blocks re-acquiring the mutex.
    cv.signal ();
    // Hold the mutex past the waiter deadline.
    sysclock.sleep_for (2 * args.timeout);
    mx.unlock ();

    th.join ();

    if (args.res != result::ok)
      {
        // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
        printf ("%s - timed_wait() signalled before the deadline returned "
                "%d\n",
                test_name, static_cast<int> (args.res));
        return 1;
      }

    // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
    printf ("%s - timed_wait() ok\n", test_name);
  }

  // ==========================================================================

  // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
  printf ("\n%s - Mutexes\n", test_name);

  {
    // Priority inheritance after a timed_lock() timeout. The waiters
    // are above the current thread, so they start at once and block.
    mutex::attributes mx_attr;
    mx_attr.mx_protocol = mutex::protocol::inherit;
    mutex mx{ "mx-pi", mx_attr };

    thread& crt = this_thread::thread ();
    thread::priority_t prio = crt.priority ();
    thread::attributes th_attr;

    // The only waiter times out: the boost must be undone.
    {
      mx.lock ();
      mx_wait_args a{ &mx, 5, ENOTRECOVERABLE, false };
      th_attr.th_priority = thread::priority::high;
      thread th{ "th-pi0", mx_timed_lock_func, &a, th_attr };
      if (crt.priority () != thread::priority::high)
        {
          // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
          printf ("%s - mutex owner not boosted (%u)\n", test_name,
                  static_cast<unsigned int> (crt.priority ()));
          return 1;
        }

      sysclock.sleep_for (2 * a.timeout);
      if (a.res != ETIMEDOUT || crt.priority () != prio)
        {
          // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
          printf ("%s - timed_lock() timeout returned %d, owner prio %u\n",
                  test_name, static_cast<int> (a.res),
                  static_cast<unsigned int> (crt.priority ()));
          return 1;
        }
      mx.unlock ();
      th.join ();
    }

    // One of two waiters times out: the owner inherits the remaining
    // waiter priority, and its assigned priority is not changed.
    {
      mx.lock ();
      mx_wait_args a1{ &mx, 5, ENOTRECOVERABLE, false };
      mx_wait_args a2{ &mx, 100, ENOTRECOVERABLE, false };
      th_attr.th_priority = thread::priority::high;
      thread th1{ "th-pi1", mx_timed_lock_func, &a1, th_attr };
      th_attr.th_priority = thread::priority::above_normal;
      thread th2{ "th-pi2", mx_timed_lock_func, &a2, th_attr };
      // The owner is boosted above th2; let th2 run and block.
      sysclock.sleep_for (1);

      sysclock.sleep_for (2 * a1.timeout);
      if (a1.res != ETIMEDOUT
          || crt.priority () != thread::priority::above_normal)
        {
          // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
          printf ("%s - timed_lock() timeout returned %d, owner prio %u\n",
                  test_name, static_cast<int> (a1.res),
                  static_cast<unsigned int> (crt.priority ()));
          return 1;
        }

      mx.unlock ();
      th1.join ();
      th2.join ();
      if (a2.res != result::ok || crt.priority () != prio)
        {
          // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
          printf ("%s - after unlock() waiter returned %d, owner prio %u\n",
                  test_name, static_cast<int> (a2.res),
                  static_cast<unsigned int> (crt.priority ()));
          return 1;
        }
    }

    // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
    printf ("%s - timed_lock() priority inheritance ok\n", test_name);
  }

  {
    // unlock() wakes a single waiter; if the deadline passes before that
    // waiter runs, it must still get the mutex, then the next waiter.
    mutex mx{ "mx-lw" };
    thread::attributes th_attr;

    mx.lock ();
    mx_wait_args a{ &mx, 5, ENOTRECOVERABLE, false };
    mx_wait_args c{ &mx, 0, ENOTRECOVERABLE, false };
    th_attr.th_priority = thread::priority::high;
    thread tha{ "th-lwa", mx_timed_lock_func, &a, th_attr };
    th_attr.th_priority = thread::priority::above_normal;
    thread thc{ "th-lwc", mx_lock_func, &c, th_attr };
    // The owner is boosted above thc; let thc run and block.
    sysclock.sleep_for (1);

    {
      // ----- Enter critical section -----------------------------------------
      scheduler::critical_section scs;

      // Wakes the head of the waiting list, the higher priority one,
      // which cannot run yet.
      mx.unlock ();

      // Busy wait past its deadline.
      clock::timestamp_t begin = sysclock.now ();
      while (sysclock.now () - begin < 2 * a.timeout)
        {
          __asm__ volatile ("" ::: "memory");
        }
      // ----- Exit critical section ------------------------------------------
    }

    // Let both waiters run.
    sysclock.sleep_for (2);

    bool lost = !c.done;
    if (lost)
      {
        // Release the remaining waiter.
        mx.lock ();
        mx.unlock ();
      }
    tha.join ();
    thc.join ();

    if (a.res != result::ok || lost || c.res != result::ok)
      {
        // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
        printf ("%s - late waiter returned %d, next waiter %s\n", test_name,
                static_cast<int> (a.res), lost ? "not woken" : "woken");
        return 1;
      }

    // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
    printf ("%s - timed_lock() timeout gets the mutex late ok\n", test_name);
  }

  {
    // lock() interrupted: the boost given to the owner must be undone.
    mutex mx{ "mx-intr" };
    thread& crt = this_thread::thread ();
    thread::priority_t prio = crt.priority ();
    thread::attributes th_attr;

    mx.lock ();
    mx_wait_args a{ &mx, 0, ENOTRECOVERABLE, false };
    th_attr.th_priority = thread::priority::high;
    thread tha{ "th-intr", mx_lock_func, &a, th_attr };
    // The waiter starts at once, and blocks; this also gives time to a port
    // which starts it later.
    sysclock.sleep_for (1);
    if (crt.priority () != thread::priority::high)
      {
        // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
        printf ("%s - mutex owner not boosted (%u)\n", test_name,
                static_cast<unsigned int> (crt.priority ()));
        return 1;
      }

    tha.interrupt ();
    // Let the waiter run and leave.
    sysclock.sleep_for (1);

    if (!a.done || a.res != EINTR || crt.priority () != prio
        || mx.owner () != &crt)
      {
        // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
        printf ("%s - interrupted lock() returned %d, owner prio %u\n",
                test_name, static_cast<int> (a.res),
                static_cast<unsigned int> (crt.priority ()));
        return 1;
      }
    mx.unlock ();
    tha.join ();

    // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
    printf ("%s - interrupted lock() priority inheritance ok\n", test_name);
  }

  {
    // lock() interrupted after unlock() woke it: the wake-up must be
    // passed to the next waiter.
    mutex mx{ "mx-intr2" };
    thread::attributes th_attr;

    mx.lock ();
    mx_wait_args a{ &mx, 0, ENOTRECOVERABLE, false };
    mx_wait_args c{ &mx, 0, ENOTRECOVERABLE, false };
    th_attr.th_priority = thread::priority::high;
    thread tha{ "th-intra", mx_lock_func, &a, th_attr };
    th_attr.th_priority = thread::priority::above_normal;
    thread thc{ "th-intrc", mx_lock_func, &c, th_attr };
    // The owner is boosted above thc; let thc run and block.
    sysclock.sleep_for (1);

    {
      // ----- Enter critical section -----------------------------------------
      scheduler::critical_section scs;

      // Wake the head of the waiting list, then interrupt it before it
      // can run.
      mx.unlock ();
      tha.interrupt ();
      // ----- Exit critical section ------------------------------------------
    }

    // Let both waiters run.
    sysclock.sleep_for (2);

    bool lost = !c.done;
    if (lost)
      {
        // Release the remaining waiter.
        mx.lock ();
        mx.unlock ();
      }
    tha.join ();
    thc.join ();

    if (a.res != EINTR || lost || c.res != result::ok)
      {
        // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
        printf ("%s - interrupted waiter returned %d, next waiter %s\n",
                test_name, static_cast<int> (a.res),
                lost ? "not woken" : "woken");
        return 1;
      }

    // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
    printf ("%s - interrupted lock() passes the wake-up on ok\n", test_name);
  }

  // ==========================================================================

  // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
  printf ("\n%s - Semaphores, memory pools and message queues\n", test_name);

  // A waiter woken by a single wake-up gets the object even if its deadline
  // passes before it runs. If it is interrupted, it keeps the semaphore
  // token, the memory pool block, or the message given to it.
  {
    semaphore sem{ "sem-lw1" };
    lw_args a{ &sem,    nullptr, nullptr, lw_timeout_ticks, ENOTRECOVERABLE,
               nullptr, 0,       false };
    lw_args c{ &sem, nullptr, nullptr, 0, ENOTRECOVERABLE, nullptr, 0, false };
    if (lw_run (test_name, "semaphore timed_wait() timeout", lw_sem_func,
                lw_sem_release, a, c, false, true)
        != 0)
      {
        return 1;
      }
  }

  {
    semaphore sem{ "sem-lw2" };
    lw_args a{ &sem, nullptr, nullptr, 0, ENOTRECOVERABLE, nullptr, 0, false };
    lw_args c{ &sem, nullptr, nullptr, 0, ENOTRECOVERABLE, nullptr, 0, false };
    if (lw_run (test_name, "semaphore wait() interrupted", lw_sem_func,
                lw_sem_release, a, c, true, true)
        != 0)
      {
        return 1;
      }
  }

  {
    lw_pool pool{ "mp-lw" };
    lw_main_blk = pool.alloc ();
    lw_args a{ nullptr,         &pool,   nullptr, lw_timeout_ticks,
               ENOTRECOVERABLE, nullptr, 0,       false };
    lw_args c{
      nullptr, &pool, nullptr, 0, ENOTRECOVERABLE, nullptr, 0, false
    };
    if (lw_run (test_name, "memory pool timed_alloc() timeout", lw_pool_func,
                lw_pool_release, a, c, false, true)
        != 0)
      {
        return 1;
      }
    pool.free (c.blk);
  }

  {
    lw_pool pool{ "mp-lw2" };
    lw_main_blk = pool.alloc ();
    lw_args a{ nullptr,         &pool,   nullptr, late_rescue_ticks,
               ENOTRECOVERABLE, nullptr, 0,       false };
    lw_args c{
      nullptr, &pool, nullptr, 0, ENOTRECOVERABLE, nullptr, 0, false
    };
    if (lw_run (test_name, "memory pool timed_alloc() interrupted",
                lw_pool_func, lw_pool_release, a, c, true, true)
        != 0)
      {
        return 1;
      }
    pool.free (c.blk);
  }

  {
    lw_queue queue{ "mq-lw2" };
    lw_args a{ nullptr,         nullptr, &queue, late_rescue_ticks,
               ENOTRECOVERABLE, nullptr, 0,      false };
    lw_args c{
      nullptr, nullptr, &queue, 0, ENOTRECOVERABLE, nullptr, 0, false
    };
    if (lw_run (test_name, "message queue timed_receive() interrupted",
                lw_queue_func, lw_queue_release, a, c, true, true)
        != 0)
      {
        return 1;
      }
  }

  {
    lw_queue queue{ "mq-lw" };
    lw_args a{ nullptr,         nullptr, &queue, lw_timeout_ticks,
               ENOTRECOVERABLE, nullptr, 0,      false };
    lw_args c{
      nullptr, nullptr, &queue, 0, ENOTRECOVERABLE, nullptr, 0, false
    };
    if (lw_run (test_name, "message queue timed_receive() timeout",
                lw_queue_func, lw_queue_release, a, c, false, true)
        != 0)
      {
        return 1;
      }
  }

  if (test_handoff (test_name) != 0)
    {
      return 1;
    }

  if (test_absolute_timeouts (test_name) != 0)
    {
      return 1;
    }

  if (test_receive_buffer_size (test_name) != 0)
    {
      return 1;
    }

  if (test_storage_alignment (test_name) != 0)
    {
      return 1;
    }

  // ==========================================================================

  // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
  printf ("\n%s - Cooperative scheduler and timers\n", test_name);

  {
    // Cooperative mode: while this thread sleeps, idle runs; the tick
    // interrupt that ends the sleep cannot switch context, so only
    // idle's yield() can bring this thread back. If idle does not
    // yield when exactly one thread is ready, this hangs.
    bool was_preemptive = scheduler::preemptive (false);

    clock::timestamp_t begin = sysclock.now ();
    sysclock.sleep_for (2);
    clock::timestamp_t end = sysclock.now ();

    scheduler::preemptive (was_preemptive);

    if (end - begin < 2)
      {
        // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
        printf ("%s - cooperative sleep_for(2) returned after %u ticks\n",
                test_name, static_cast<unsigned int> (end - begin));
        return 1;
      }
    // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
    printf ("%s - cooperative sleep_for() ok\n", test_name);
  }

  {
    // Periodic timer: called on each period, and no more after stop().
    timer tm{ "tm-per", tm_count_func, nullptr, timer::periodic_initializer };
    tm_count = 0;
    sysclock.sleep_for (1); // Sync
    tm.start (2);
    sysclock.sleep_for (11);

    uint32_t count = tm_count;
    result_t res = tm.stop ();
    if (count < 4 || res != result::ok)
      {
        // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
        printf ("%s - periodic timer called %u times, stop() returned %d\n",
                test_name, static_cast<unsigned int> (count),
                static_cast<int> (res));
        return 1;
      }

    sysclock.sleep_for (10);
    res = tm.stop ();
    if (tm_count != count || res != EAGAIN)
      {
        // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
        printf ("%s - stopped periodic timer called %u more times, stop() "
                "returned %d\n",
                test_name, static_cast<unsigned int> (tm_count - count),
                static_cast<int> (res));
        return 1;
      }
  }

  {
    // One-shot timer: called once, then completed.
    timer tm{ "tm-once", tm_count_func, nullptr };
    tm_count = 0;
    sysclock.sleep_for (1); // Sync
    tm.start (2);
    sysclock.sleep_for (10);

    result_t res = tm.stop ();
    if (tm_count != 1 || res != EAGAIN)
      {
        // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
        printf ("%s - one-shot timer called %u times, stop() returned %d\n",
                test_name, static_cast<unsigned int> (tm_count),
                static_cast<int> (res));
        return 1;
      }

    // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
    printf ("%s - periodic and one-shot timers ok\n", test_name);
  }

  {
    // Periodic timer with a first expiration different from the interval.
    timer tm{ "tm-first", tm_count_func, nullptr,
              timer::periodic_initializer };
    tm_count = 0;
    sysclock.sleep_for (1); // Sync
    tm.start (8, 3);
    sysclock.sleep_for (5);
    uint32_t count_before = tm_count;
    sysclock.sleep_for (5);
    uint32_t count_first = tm_count;
    sysclock.sleep_for (8);
    uint32_t count_later = tm_count;
    result_t res = tm.stop ();
    // Nothing before the first expiration (a plain period of 3 would have
    // fired), then the first one, then every 3 ticks.
    if (count_before != 0 || count_first < 1 || count_first > 2
        || count_later < 3 || res != result::ok)
      {
        // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
        printf ("%s - timer start (8, 3) called %u, %u, and %u times, stop() "
                "returned %d\n",
                test_name, static_cast<unsigned int> (count_before),
                static_cast<unsigned int> (count_first),
                static_cast<unsigned int> (count_later),
                static_cast<int> (res));
        return 1;
      }

    // A zero interval: a single expiration, then completed, and the same
    // timer can be started again.
    tm_count = 0;
    sysclock.sleep_for (1); // Sync
    tm.start (3, 0);
    sysclock.sleep_for (10);
    uint32_t count_once = tm_count;
    res = tm.stop ();
    if (count_once != 1 || res != EAGAIN)
      {
        // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
        printf ("%s - periodic timer start (3, 0) called %u times, stop() "
                "returned %d\n",
                test_name, static_cast<unsigned int> (count_once),
                static_cast<int> (res));
        return 1;
      }
    tm.start (2, 0);
    sysclock.sleep_for (8);
    if (tm_count != 2)
      {
        // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
        printf ("%s - periodic timer started again called %u times in "
                "total\n",
                test_name, static_cast<unsigned int> (tm_count));
        return 1;
      }

    // A one-shot timer ignores the interval.
    timer once{ "tm-first-once", tm_count_func, nullptr };
    tm_count = 0;
    sysclock.sleep_for (1); // Sync
    once.start (3, 2);
    sysclock.sleep_for (10);
    if (tm_count != 1)
      {
        // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
        printf ("%s - one-shot timer start (3, 2) called %u times\n",
                test_name, static_cast<unsigned int> (tm_count));
        return 1;
      }

    // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
    printf ("%s - timers with a first expiration ok\n", test_name);
  }

  {
    // scheduler::current_thread() must return this thread when called from
    // it, and the interrupted thread when called from an interrupt: first
    // this one, which runs until the callback is called, and then another
    // one (idle), while this thread sleeps.
    thread* self = &this_thread::thread ();
    if (scheduler::current_thread () != self)
      {
        printf ("%s - current_thread() is not this thread\n", test_name);
        return 1;
      }

    timer tm{ "tm-crt", interrupted_thread_func, nullptr };

    interrupted_thread = nullptr;
    tm.start (2);
    clock::timestamp_t begin = sysclock.now ();
    while (interrupted_thread == nullptr && sysclock.now () - begin < 100)
      {
        // Busy wait, to be interrupted.
      }
    if (interrupted_thread != self || !interrupted_in_handler)
      {
        printf ("%s - current_thread() in a handler returned %p, expected "
                "%p, in handler %d\n",
                test_name, static_cast<void*> (interrupted_thread),
                static_cast<void*> (self), interrupted_in_handler);
        return 1;
      }

    interrupted_thread = nullptr;
    tm.start (2);
    sysclock.sleep_for (10);
    if (interrupted_thread == nullptr || interrupted_thread == self)
      {
        printf ("%s - current_thread() in a handler, while this thread "
                "sleeps, returned %p, this thread is %p\n",
                test_name, static_cast<void*> (interrupted_thread),
                static_cast<void*> (self));
        return 1;
      }

    printf ("%s - current_thread() ok\n", test_name);
  }

  // ==========================================================================

  // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
  printf ("\n%s - Clocks\n", test_name);

  {
    // The high resolution clock must be monotonic, also when read in a
    // critical section while the tick interrupt is held pending (the
    // counter wrapped, but the tick was not yet accounted). Only one
    // wrap can be detected by the hardware, so each round keeps the
    // critical section for less than one tick: a tick already pending
    // when the round starts (delayed by the interrupt latency) has just
    // wrapped, so no second wrap can follow within the round.
    const clock::timestamp_t cycles_per_tick
        = hrclock.input_clock_frequency_hz ()
          / OS_INTEGER_SYSTICK_FREQUENCY_HZ;
    uint32_t backwards = 0;
    uint32_t crossed = 0;
    // The backwards steps only reported, and the largest one, in cycles.
    uint32_t reported = 0;
    clock::timestamp_t largest_step = 0;
    // The values of the last failure, to be printed for diagnostics.
    int fail_round = 0;
    clock::timestamp_t fail_prev = 0;
    clock::timestamp_t fail_now = 0;
    for (int round = 0; round < 20; ++round)
      {
        clock::timestamp_t ticks_before = sysclock.now ();
        {
          // ----- Enter critical section -------------------------------------
          interrupts::critical_section ics;

          clock::timestamp_t begin = hrclock.now ();
          clock::timestamp_t prev = begin;
          // The iterations limit ends the round if the clock is broken.
          for (uint32_t i = 0; i < 2000000; ++i)
            {
              clock::timestamp_t now = hrclock.now ();
              if (now < prev)
                {
#if OS_TEST_HRCLOCK_BACKWARDS_REPORT_ONLY
                  // Report the step; keep the largest value seen, so
                  // that the steps do not add up.
                  ++reported;
                  largest_step = std::max (largest_step, prev - now);
#else
                  ++backwards;
                  fail_round = round;
                  fail_prev = prev;
                  fail_now = now;
                  break;
#endif
                }
              else
                {
                  prev = now;
                }
              if (prev - begin >= (cycles_per_tick * 3) / 4)
                {
                  break;
                }
            }
          // ----- Exit critical section --------------------------------------
        }
        // The pending tick is processed here; a round exercises the
        // case only if a tick occurred while it was masked.
        if (sysclock.now () != ticks_before)
          {
            ++crossed;
          }
      }

    if (backwards != 0)
      {
        // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
        printf ("%s - hrclock went backwards %u times\n", test_name,
                static_cast<unsigned int> (backwards));
        // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
        printf ("%s - round %d, previous %" PRIu64 ", now %" PRIu64
                ", cycles per tick %" PRIu64 "\n",
                test_name, fail_round, static_cast<uint64_t> (fail_prev),
                static_cast<uint64_t> (fail_now),
                static_cast<uint64_t> (cycles_per_tick));
        return 1;
      }
    if (crossed == 0)
      {
        // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
        printf ("%s - hrclock monotonic, but no tick was held pending\n",
                test_name);
      }
    else
      {
        // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
        printf ("%s - hrclock monotonic ok (%u rounds over a tick)\n",
                test_name, static_cast<unsigned int> (crossed));
      }
    if (reported != 0)
      {
        // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
        printf ("%s - %u backwards steps reported, the largest %u cycles "
                "(of %u per tick)\n",
                test_name, static_cast<unsigned int> (reported),
                static_cast<unsigned int> (largest_step),
                static_cast<unsigned int> (cycles_per_tick));
      }
  }

  // ==========================================================================

  // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
  printf ("\n%s - Scheduler lock\n", test_name);

  {
    // A higher priority thread woken while the scheduler is locked must
    // run as soon as the scheduler is unlocked, not at the next tick.
    // mutex::unlock() wakes the waiter in a scheduler critical section.
    mutex::attributes mx_attr;
    mx_attr.mx_protocol = mutex::protocol::none;
    mutex mx{ "mx-sl", mx_attr };
    mx.lock ();
    mx_wait_args a{ &mx, 0, ENOTRECOVERABLE, false };
    thread::attributes th_attr;
    th_attr.th_priority = thread::priority::high;
    // Above the current thread, so it starts at once and blocks.
    thread th{ "th-sl", mx_lock_func, &a, th_attr };

    mx.unlock ();
    bool at_once = a.done;
    th.join ();
    if (!at_once)
      {
        // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
        printf ("%s - waiter woken by unlock() did not run at once\n",
                test_name);
        return 1;
      }
  }

  {
    // The same with an explicit scheduler critical section.
    semaphore sem{ "sem-sl" };
    lw_args a{ &sem, nullptr, nullptr, 0, ENOTRECOVERABLE, nullptr, 0, false };
    thread::attributes th_attr;
    th_attr.th_priority = thread::priority::high;
    thread th{ "th-sl2", lw_sem_func, &a, th_attr };

    {
      // ----- Enter critical section -----------------------------------------
      scheduler::critical_section scs;

      sem.post ();
      // ----- Exit critical section ------------------------------------------
    }
    bool at_once = a.done;
    th.join ();
    if (!at_once)
      {
        // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
        printf ("%s - thread woken in a scheduler critical section did not "
                "run at once\n",
                test_name);
        return 1;
      }

    // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
    printf ("%s - deferred context switch at unlock ok\n", test_name);
  }

  // ==========================================================================

#if defined(__ARM_ARCH_PROFILE) && (__ARM_ARCH_PROFILE == 'M')

  printf ("\n%s - Interrupt priorities\n", test_name);

  {
    // Pend NMI (ICSR.NMIPENDSET, bit 31); the handler records whether
    // the port considers system calls valid from it.
    volatile uint32_t* const icsr
        = reinterpret_cast<volatile uint32_t*> (0xE000ED04);
    *icsr = (1UL << 31);
    __asm__ volatile ("dsb\n isb" ::: "memory");

    if (!nmi_taken || nmi_priority_valid)
      {
        printf ("%s - NMI %s, is_priority_valid() %s\n", test_name,
                nmi_taken ? "taken" : "not taken",
                nmi_priority_valid ? "true" : "false");
        return 1;
      }
    printf ("%s - system calls not valid from NMI ok\n", test_name);
  }

#if !defined(OS_DISABLE_CORTEXM_SET_MSP_VIA_VTOR)
  {
    // In Thread mode no handler is active, so MSP is at the base of
    // the interrupt stack, set by the scheduler start.
    uint32_t msp = __get_MSP ();
    if (msp != reinterpret_cast<uint32_t> (&__stack))
      {
        printf (
            "%s - MSP %08X, __stack %08X\n", test_name,
            static_cast<unsigned int> (msp),
            static_cast<unsigned int> (reinterpret_cast<uint32_t> (&__stack)));
        return 1;
      }
    printf ("%s - interrupt stack at __stack ok\n", test_name);
  }
#endif

// Armv8-M and Armv8.1-M, Baseline and Mainline (M23, M33, M55, M85).
#if (__ARM_ARCH >= 8) && (__ARM_ARCH_ISA_THUMB == 2)
  {
    // `_start()` sets the hardware limit of the interrupt stack to its
    // bottom, before anything else runs (the linker script aligns
    // `_Heap_Limit`). Only the Mainline can read it back as non-secure.
    uint32_t msplim;
    __asm__ volatile ("mrs %0, msplim" : "=r"(msplim));
    uint32_t expected = reinterpret_cast<uint32_t> (&_Heap_Limit);
    if (msplim != expected)
      {
        printf ("%s - MSPLIM %08X, _Heap_Limit %08X\n", test_name,
                static_cast<unsigned int> (msplim),
                static_cast<unsigned int> (expected));
        return 1;
      }
    printf ("%s - MSPLIM at the bottom of the interrupt stack ok\n",
            test_name);
  }

  {
    // The port sets PSPLIM from the bottom of the stack of the running
    // thread, when entering the first thread and at every context switch.
    // The current thread (the first one entered, running here) must
    // have its own limit, and must get it back after other threads ran.
    thread& crt = this_thread::thread ();
    if (read_psplim () != expected_psplim (crt))
      {
        printf ("%s - PSPLIM %08X, expected %08X\n", test_name,
                static_cast<unsigned int> (read_psplim ()),
                static_cast<unsigned int> (expected_psplim (crt)));
        return 1;
      }

    // Above the current thread, so that it runs, and switches, at once.
    thread::attributes attr;
    attr.th_priority = thread::priority::above_normal;
    thread th{ "th-psplim", psplim_func, nullptr, attr };
    th.join ();

    if (psplim_thread_value != psplim_thread_expected)
      {
        printf ("%s - thread PSPLIM %08X, expected %08X\n", test_name,
                static_cast<unsigned int> (psplim_thread_value),
                static_cast<unsigned int> (psplim_thread_expected));
        return 1;
      }
    if (psplim_thread_value == read_psplim ())
      {
        printf ("%s - the threads have the same PSPLIM %08X\n", test_name,
                static_cast<unsigned int> (psplim_thread_value));
        return 1;
      }
    if (read_psplim () != expected_psplim (crt))
      {
        printf ("%s - PSPLIM %08X, expected %08X, after the switches\n",
                test_name, static_cast<unsigned int> (read_psplim ()),
                static_cast<unsigned int> (expected_psplim (crt)));
        return 1;
      }
    printf ("%s - PSPLIM at the bottom of the thread stacks ok\n", test_name);
  }
#endif

#endif

  // ==========================================================================

#if defined(__ARM_ARCH_PROFILE) && (__ARM_ARCH_PROFILE == 'M') \
    && (defined(__ARM_FP) || defined(__ARM_FEATURE_MVE))
  if (test_fp_context (test_name) != 0)
    {
      return 1;
    }
#endif

  // ==========================================================================

  if (test_uninterruptible_mutex (test_name) != 0)
    {
      return 1;
    }

  if (test_pending_interrupt (test_name) != 0)
    {
      return 1;
    }

  // ==========================================================================

  if (test_switches (test_name) != 0)
    {
      return 1;
    }

  // ==========================================================================

  if (test_robust_mutexes (test_name) != 0)
    {
      return 1;
    }

  // ==========================================================================

  if (test_priority_inheritance (test_name) != 0)
    {
      return 1;
    }

  if (test_orphan_threads (test_name) != 0)
    {
      return 1;
    }

  // ==========================================================================

  if (test_condvar_relock (test_name) != 0)
    {
      return 1;
    }

  // ==========================================================================

  if (test_late_waits (test_name) != 0)
    {
      return 1;
    }

  // ==========================================================================

  if (test_mutex_ceiling (test_name) != 0)
    {
      return 1;
    }

  // ==========================================================================

  if (test_sched_order (test_name) != 0)
    {
      return 1;
    }

  // #pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
  printf ("\n%s - done\n", test_name);

  return 0;
}

// ----------------------------------------------------------------------------
