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
 * Functional tests of the C and C++ libraries used by several threads: the
 * exceptions, the local static objects, and the streams.
 */

// ----------------------------------------------------------------------------

#include "test-unit-cpp-api.h"

#include <cmsis-plus/rtos/os.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cxxabi.h>
#include <exception>

namespace mt = micro_os_plus::micro_test_plus;

// ----------------------------------------------------------------------------

#if defined(__GNUC__) // Both GCC and Clang, since Clang defines it too.
#pragma GCC diagnostic ignored "-Waggregate-return"
#endif // defined(__GNUC__)

#if defined(__clang__) // Clang only.
#pragma clang diagnostic ignored "-Wc++98-compat"
#pragma clang diagnostic ignored "-Wc++98-compat-bind-to-temporary-copy"
#pragma clang diagnostic ignored "-Wexit-time-destructors"
#pragma clang diagnostic ignored "-Wglobal-constructors"
#endif // defined(__clang__)

// ----------------------------------------------------------------------------

using namespace os;
using namespace os::rtos;

// ----------------------------------------------------------------------------

// The exceptions need the state of each thread. The native builds use that
// of the host threads, so the POSIX port variant which runs all the
// threads on a single host thread (the one which does not define
// OS_HAS_PORT_CONTEXT_DESTROY) cannot separate them.
#if defined(__cpp_exceptions) \
    && (defined(OS_IS_CROSS_BUILD) || defined(OS_HAS_PORT_CONTEXT_DESTROY))
#define TEST_HAS_THREAD_EXCEPTIONS
#endif

// Newlib, configured to allow the application to supply the locks.
#if defined(OS_IS_CROSS_BUILD) && defined(_RETARGETABLE_LOCKING)
#define TEST_HAS_LIBC_LOCKS
#endif

// ----------------------------------------------------------------------------

namespace
{
#if defined(TEST_HAS_THREAD_EXCEPTIONS)

  struct throw_args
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
  class throw_guard
  {
  public:
    explicit throw_guard (throw_args& args) : args_{ args }
    {
    }

    ~throw_guard ()
    {
      args_.uncaught = std::uncaught_exceptions ();
    }

    throw_guard (const throw_guard&) = delete;
    throw_guard (throw_guard&&) = delete;
    throw_guard&
    operator= (const throw_guard&)
        = delete;
    throw_guard&
    operator= (throw_guard&&)
        = delete;

  private:
    throw_args& args_;
  };

  // Throw and catch an exception, switch to the other thread while it is
  // handled, then throw it again.
  void*
  throw_func (void* args)
  {
    throw_args& a = *static_cast<throw_args*> (args);
    try
      {
        throw_guard guard{ a };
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
  void
  check_exceptions (mt::test_case& t)
  {
    semaphore_binary caught_sem{ "sw-s1", 0 };
    semaphore_binary again_sem{ "sw-s2", 0 };
    throw_args a1{ &caught_sem, &again_sem, 1, 0, 0, 0 };
    throw_args a2{ &caught_sem, &again_sem, 2, 0, 0, 0 };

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

    // Both stop in the `catch` block, the second one last, then they continue
    // in the order they started, not in the reverse one, as for nested
    // blocks.
    attr.th_stack_address = stack1.data ();
    thread th1{ "th-sw1", throw_func, &a1, attr };
    attr.th_stack_address = stack2.data ();
    thread th2{ "th-sw2", throw_func, &a2, attr };
    caught_sem.wait ();
    again_sem.post ();
    again_sem.post ();
    th1.join ();
    th2.join ();

    for (const throw_args* a : { &a1, &a2 })
      {
        // Each thread found its own exception, not the one of the other
        // thread.
        t.expect (mt::eq (a->caught, a->thrown)) << "caught";
        t.expect (mt::eq (a->caught_again, a->thrown)) << "caught again";
        // Counted while the stack was unwound, so only the exception of the
        // thread itself.
        t.expect (mt::eq (a->uncaught, 1)) << "uncaught exceptions";
      }
  }

#endif

  // --------------------------------------------------------------------------

  // The native builds use the guards of the host library.
#if defined(OS_IS_CROSS_BUILD)

  struct guard_args
  {
    abi::__guard guard;
    int volatile value;
    int must_abort;
  };

  // What the compiler generates for a local static object, with a
  // constructor which lasts several ticks. The functions are called
  // explicitly since the tests are built with `-fno-threadsafe-statics`.
  void*
  guard_func (void* args)
  {
    guard_args& a = *static_cast<guard_args*> (args);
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
  void
  check_local_static (mt::test_case& t, bool must_abort)
  {
    static guard_args a;
    a.guard = 0;
    a.value = 0;
    a.must_abort = must_abort ? 1 : 0;

    thread::attributes attr;
    attr.th_priority = thread::priority::above_normal;
    thread th{ "th-sw", guard_func, &a, attr };

    // The pending interruption must neither prevent the wait, nor be lost.
    this_thread::thread ().interrupt ();
    int must_init = abi::__cxa_guard_acquire (&a.guard);
    bool interrupted = this_thread::thread ().interrupt (false);
    int value = a.value;
    if (must_init != 0)
      {
        abi::__cxa_guard_release (&a.guard);
      }
    th.join ();

    // The compiler generates a test of the first byte, or, with the Arm EABI,
    // of bit 0; they are the same for little endian.
    bool is_done = (a.guard & 1) != 0;
    int must_init_again = abi::__cxa_guard_acquire (&a.guard);

    // The test thread must initialise the object only if the other one failed.
    t.expect (mt::eq (must_init, must_abort ? 1 : 0)) << "acquire";
    t.expect (mt::eq (value, must_abort ? 0 : 1)) << "the value";
    t.expect (interrupted) << "the interruption is not lost";
    t.expect (is_done) << "the object is initialised";
    t.expect (mt::eq (must_init_again, 0)) << "acquire again";
  }

#endif

  // --------------------------------------------------------------------------

#if defined(TEST_HAS_LIBC_LOCKS)

  struct file_state
  {
    uint32_t volatile active;
    uint32_t volatile overlaps;
    uint32_t volatile writes;
  };

  // A slow device.
  ssize_t
  file_write (void* cookie, const char*, std::size_t nbyte)
  {
    file_state& state = *static_cast<file_state*> (cookie);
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
  file_func (void* args)
  {
    FILE* file = static_cast<FILE*> (args);
    for (int i = 0; i < 3; ++i)
      {
        fputs ("abc", file);
      }
    return nullptr;
  }

  // Two threads write to the same stream; the library must lock it.
  void
  check_stream (mt::test_case& t)
  {
    file_state state{ 0, 0, 0 };
    cookie_io_functions_t functions{ nullptr, file_write, nullptr, nullptr };
    FILE* file = fopencookie (&state, "w", functions);
    // The stream cannot be created, so nothing can be tested.
    t.require (file != nullptr) << "fopencookie()";
    setvbuf (file, nullptr, _IONBF, 0);

    thread::attributes attr;
    attr.th_priority = thread::priority::above_normal;
    thread th{ "th-sw", file_func, file, attr };
    // The pending interruption must neither prevent the wait, nor be lost.
    this_thread::thread ().interrupt ();
    file_func (file);
    bool interrupted = this_thread::thread ().interrupt (false);
    th.join ();

    // With the scheduler locked, a thread cannot wait for a stream, but the
    // write must still be done. This writes an empty line in the report,
    // which is harmless.
    scheduler::state_t locked = scheduler::lock ();
    int res = fputc ('\n', stdout);
    scheduler::locked (locked);

    fclose (file);

    // A second call of the write function while the first one sleeps would
    // mean that the stream was not locked.
    t.expect (mt::eq (state.overlaps, 0U)) << "overlapped writes";
    // Three writes from each of the two threads.
    t.expect (mt::eq (state.writes, 6U)) << "writes";
    t.expect (interrupted) << "the interruption is not lost";
    t.expect (mt::eq (res, '\n')) << "fputc() with the scheduler locked";
  }

#endif

  // --------------------------------------------------------------------------

  // Empty when no test is available, for example in the builds without
  // exceptions.
  void
  check_runtime_library ([[maybe_unused]] mt::suite& ts)
  {
#if defined(TEST_HAS_THREAD_EXCEPTIONS)
    // The C++ runtime keeps the exceptions being handled in global data, which
    // must be per thread. Two threads switch inside their catch blocks.
    ts.test ("Exceptions in two threads", check_exceptions);
#endif

#if defined(OS_IS_CROSS_BUILD)
    // The guards of the local static objects must use the RTOS, so that a
    // second thread waits for the initialisation. A thread initialises slowly,
    // while the test thread requests the same object.
    ts.test ("Local static object, initialised", check_local_static, false);
    // As above, with an initialisation which fails, and is then done by the
    // waiting thread.
    ts.test ("Local static object, aborted", check_local_static, true);
#endif

#if defined(TEST_HAS_LIBC_LOCKS)
    // The C library must lock its streams, otherwise the output of two threads
    // is mixed, or the buffers are corrupted. Two threads write to a stream
    // with a slow device.
    ts.test ("Stream used by two threads", check_stream);
#endif
  }
} // namespace

static mt::static_suite ts_runtime_library{ "Runtime library", tr,
                                            check_runtime_library };

// ----------------------------------------------------------------------------
