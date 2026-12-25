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
 * Functional tests of the stacks given to the threads.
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
  // A minimum stack size for the test, which is below the default one, and
  // large enough to run a thread.
  constexpr std::size_t small_stack_bytes
      = rtos::port::stack::min_size_bytes > 1792
            ? rtos::port::stack::min_size_bytes
            : 1792;

  // With room for a misaligned address.
  alignas (8) unsigned char small_stack[small_stack_bytes + 16];

  struct stack_probe
  {
    std::uintptr_t address = 0;
    std::size_t size = 0;
  };

  void*
  stack_probe_func (void* arg)
  {
    stack_probe* probe = static_cast<stack_probe*> (arg);
    volatile int local = 0;
    probe->address = reinterpret_cast<std::uintptr_t> (&local);
    probe->size = rtos::this_thread::thread ().stack ().size ();
    return nullptr;
  }

  // --------------------------------------------------------------------------

  // Regression: a stack of exactly the minimum size was ignored, and one of
  // the default size was used.
  void
  check_threads_stacks (mt::suite& ts)
  {
    // An application may give a stack of exactly the smallest size, which must
    // be used, not replaced by one of the default size. The global minimum is
    // lowered for the duration of the test, and a thread reports where it
    // runs.
    ts.test ("Stack of the application, minimum size", [] (auto& t)
      {
        const std::size_t minimum
            = rtos::thread::stack::min_size (small_stack_bytes);
        const auto low = reinterpret_cast<std::uintptr_t> (small_stack);

        pthread_attr_t attr;
        pthread_attr_init (&attr);
        // The unaligned buffer of the exact size becomes too small once
        // aligned.
        t.expect (mt::eq (
            pthread_attr_setstack (&attr, small_stack + 1, small_stack_bytes),
            EINVAL))
            << "setstack, misaligned";
        // With 8 bytes more, the aligned part is large enough.
        t.expect (mt::eq (pthread_attr_setstack (&attr, small_stack + 1,
                                                 small_stack_bytes + 8),
                          0))
            << "setstack, misaligned, with room";
        t.expect (mt::eq (
            pthread_attr_setstack (&attr, small_stack, small_stack_bytes), 0))
            << "setstack of the minimum size";

        pthread_t th{};
        stack_probe probe;
        t.expect (
            mt::eq (pthread_create (&th, &attr, stack_probe_func, &probe), 0))
            << "create on it";
        pthread_join (th, nullptr);
        // The address of a local variable must be inside the given stack.
        t.expect (mt::ge (probe.address, low)) << "runs on it";
        t.expect (mt::lt (probe.address, low + small_stack_bytes))
            << "runs on it";
        pthread_attr_destroy (&attr);

        rtos::thread::stack::min_size (minimum);
      });

    // As above, for a stack allocated by the system, of the requested size.
    ts.test ("Stack of the system, minimum size", [] (auto& t)
      {
        const std::size_t minimum
            = rtos::thread::stack::min_size (small_stack_bytes);
        pthread_attr_t attr;
        pthread_t th{};
        stack_probe probe;

        // A stack of this size allocated by the system.
        pthread_attr_init (&attr);
        t.expect (
            mt::eq (pthread_attr_setstacksize (&attr, small_stack_bytes), 0))
            << "setstacksize, minimum";
        probe = stack_probe{};
        t.expect (
            mt::eq (pthread_create (&th, &attr, stack_probe_func, &probe), 0))
            << "create with it";
        pthread_join (th, nullptr);
        // The thread reports the size of its stack.
        t.expect (mt::ne (probe.size, 0)) << "allocated with the minimum size";
        t.expect (mt::le (probe.size, small_stack_bytes))
            << "allocated with the minimum size";
        pthread_attr_destroy (&attr);

        rtos::thread::stack::min_size (minimum);
      });
  }

  mt::static_suite ts_threads_stacks{ "Threads - stacks", tr,
                                      check_threads_stacks };
} // namespace

// ----------------------------------------------------------------------------
