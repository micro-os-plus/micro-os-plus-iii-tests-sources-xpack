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
 * Functional tests of the ways in which the threads end, for the threads of
 * the layer and for those of the core.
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
  pthread_t early_thread{};
  sem_t early_started;
  int early_join_result = -1;

  void*
  early_joiner (void*)
  {
    sem_wait (&early_started);
    early_join_result = pthread_join (early_thread, nullptr);
    return nullptr;
  }

  void*
  early_target (void*)
  {
    sem_post (&early_started);
    return nullptr;
  }

  // --------------------------------------------------------------------------

  // Threads of the core, not created by the layer, one after the other in
  // the same memory.
  using native_thread = rtos::thread_inclusive<>;

  alignas (native_thread) unsigned char native_storage[sizeof (native_thread)];

  // How such a thread ends.
  enum class native_end : int
  {
    returns,
    exits,
    is_killed
  };

  struct native_call
  {
    pthread_t self{};
    pthread_key_t key{};
    native_end end = native_end::returns;
    int found = -1;
    int old_state = -1;
  };

  int native_destroyed = 0;

  void
  native_destructor (void*)
  {
    ++native_destroyed;
  }

  // Records what it finds, then leaves a value and a cancellation state.
  void*
  native_func (void* arg)
  {
    native_call* call = static_cast<native_call*> (arg);
    call->self = pthread_self ();
    call->found = pthread_getspecific (call->key) != nullptr ? 1 : 0;
    pthread_setcancelstate (PTHREAD_CANCEL_DISABLE, &call->old_state);
    pthread_setspecific (call->key, call);
    if (call->end == native_end::exits)
      {
        rtos::this_thread::exit (nullptr);
      }
    if (call->end == native_end::is_killed)
      {
        rtos::this_thread::suspend ();
      }
    return nullptr;
  }

  void*
  native_joined_func (void* arg)
  {
    *static_cast<pthread_t*> (arg) = pthread_self ();
    rtos::sysclock.sleep_for (20 + extra_ticks);
    return arg;
  }

  // A thread of the layer which ends with the function of the core.
  void*
  core_exit_func (void* arg)
  {
    pthread_setspecific (*static_cast<pthread_key_t*> (arg), arg);
    rtos::this_thread::exit (arg);
  }

  pthread_key_t killed_key{};

  // A thread of the layer which leaves a value, tells which core thread it
  // is, and waits to be killed.
  void*
  killed_func (void* arg)
  {
    pthread_setspecific (killed_key, arg);
    *static_cast<rtos::thread**> (arg) = &rtos::this_thread::thread ();
    rtos::this_thread::suspend ();
    return nullptr;
  }

  // --------------------------------------------------------------------------

  // Regression: a thread which terminated, and was joined, before
  // pthread_create() returned was never released.
  void
  check_early_join (mt::test_case& t)
  {
    const int priority = current_priority ();
    sched_param param{};

    sem_init (&early_started, 0, 0);
    pthread_attr_t attr;
    pthread_attr_init (&attr);
    pthread_attr_setinheritsched (&attr, PTHREAD_EXPLICIT_SCHED);

    // The joiner is above the new thread, which is above the creator.
    pthread_t joiner{};
    param.sched_priority = priority + 2;
    pthread_attr_setschedparam (&attr, &param);
    t.expect (
        mt::eq (pthread_create (&joiner, &attr, early_joiner, nullptr), 0))
        << "create the joiner";
    param.sched_priority = priority + 1;
    pthread_attr_setschedparam (&attr, &param);
    t.expect (mt::eq (
        pthread_create (&early_thread, &attr, early_target, nullptr), 0))
        << "create the joined thread";
    pthread_join (joiner, nullptr);

    t.expect (mt::eq (early_join_result, 0)) << "early join";
    // ESRCH shows that the record of the thread does not exist any more.
    t.expect (mt::eq (pthread_join (early_thread, nullptr), ESRCH))
        << "the thread joined early is released";

    pthread_attr_destroy (&attr);
    sem_destroy (&early_started);
  }

  // Regression: a thread of the core inherited the record of an older one at
  // the same address, with its thread-specific data and cancellation state,
  // and the destructors of the keys were not called.
  void
  check_native_thread (mt::test_case& t, native_end end)
  {
    pthread_key_t key{};
    pthread_key_create (&key, native_destructor);
    native_destroyed = 0;

    native_call calls[2];
    const std::size_t allocated = allocated_bytes ();
    for (auto& call : calls)
      {
        call.key = key;
        call.end = end;
        native_thread* th = new (native_storage)
            native_thread{ "th-posix-native", native_func, &call };
        if (end == native_end::is_killed)
          {
            rtos::sysclock.sleep_for (5 + extra_ticks);
            th->kill ();
          }
        else
          {
            th->join ();
          }
        th->native_thread::~native_thread ();
      }
    const std::size_t allocated_after = allocated_bytes ();
    pthread_key_delete (key);

    for (const auto& call : calls)
      {
        // The second thread uses the memory of the first one, and must not see
        // its data.
        t.expect (mt::eq (call.found, 0)) << "no inherited value";
        t.expect (mt::eq (call.old_state, PTHREAD_CANCEL_ENABLE))
            << "cancel state";
      }
    // A killed thread does not run destructors.
    t.expect (mt::eq (native_destroyed, end == native_end::is_killed ? 0 : 2))
        << "destructor calls";
    t.expect (mt::eq (allocated_after, allocated)) << "memory released";
  }

  void
  check_join_native (mt::test_case& t)
  {
    pthread_t self{};
    native_thread* th = new (native_storage)
        native_thread{ "th-posix-native", native_joined_func, &self };
    rtos::sysclock.sleep_for (5 + extra_ticks);
    void* value = nullptr;
    t.expect (mt::eq (pthread_join (self, &value), 0))
        << "join a native thread";
    t.expect (value == &self) << "its value";
    // A thread can be joined only once.
    t.expect (mt::eq (pthread_join (self, nullptr), ESRCH)) << "join it again";
    th->native_thread::~native_thread ();
  }

  // Regression: a thread of the layer which called this_thread::exit() did
  // not call the destructors of the keys, and never released its values.
  void
  check_core_exit (mt::test_case& t)
  {
    pthread_key_t key{};
    pthread_key_create (&key, native_destructor);
    native_destroyed = 0;

    const std::size_t allocated = allocated_bytes ();
    pthread_t th{};
    void* value = nullptr;
    int res_create = pthread_create (&th, nullptr, core_exit_func, &key);
    int res_join = pthread_join (th, &value);
    const std::size_t allocated_after = allocated_bytes ();
    pthread_key_delete (key);

    t.expect (mt::eq (res_create, 0)) << "create a thread which exits";
    t.expect (mt::eq (res_join, 0)) << "join it";
    t.expect (value == &key) << "exit value";
    t.expect (mt::eq (native_destroyed, 1)) << "destructor calls";
    t.expect (mt::eq (allocated_after, allocated)) << "memory released";
  }

  // Regression: the table of the values of a thread of the layer which was
  // killed was never released.
  void
  check_killed_thread (mt::test_case& t)
  {
    rtos::thread* victim = nullptr;
    pthread_key_create (&killed_key, native_destructor);
    native_destroyed = 0;

    const std::size_t allocated = allocated_bytes ();
    pthread_t th{};
    int res_create = pthread_create (&th, nullptr, killed_func, &victim);
    rtos::sysclock.sleep_for (5 + extra_ticks);
    // The thread stores its identifier, which is needed to kill it.
    t.require (victim != nullptr) << "the thread to kill runs";
    victim->kill ();
    int res_join = pthread_join (th, nullptr);
    const std::size_t allocated_after = allocated_bytes ();
    pthread_key_delete (killed_key);

    t.expect (mt::eq (res_create, 0)) << "create a thread to kill";
    t.expect (mt::eq (res_join, 0)) << "join the killed thread";
    // Killing a thread does not run its destructors, but its memory must still
    // be released.
    t.expect (mt::eq (native_destroyed, 0)) << "destructor calls";
    t.expect (mt::eq (allocated_after, allocated)) << "memory released";
  }

  // --------------------------------------------------------------------------

  void
  check_threads_lifetime (mt::suite& ts)
  {
    // A thread which ends, and is joined, before pthread_create() returns to
    // its creator must still be released. The priorities are chosen to force
    // this order.
    ts.test ("Joined before pthread_create() returns", check_early_join);
    // Threads created with the RTOS API can also use the functions of the
    // layer. Two of them, one after the other in the same memory, set a value
    // and a cancellation state; here they return from their function.
    ts.test ("Core thread, returns", check_native_thread, native_end::returns);
    // As above, ending with this_thread::exit().
    ts.test ("Core thread, exits", check_native_thread, native_end::exits);
    // As above, being killed.
    ts.test ("Core thread, is killed", check_native_thread,
             native_end::is_killed);
    // pthread_join() must also work for a thread created with the RTOS API.
    ts.test ("Core thread, joined", check_join_native);
    // A POSIX thread may end with the function of the RTOS; the destructors of
    // its values must still be called, and its memory released.
    ts.test ("Exits with the core function", check_core_exit);
    // A POSIX thread which is killed must not leak the memory of its values.
    ts.test ("Killed", check_killed_thread);
  }

  mt::static_suite ts_threads_lifetime{ "Threads - lifetime", tr,
                                        check_threads_lifetime };
} // namespace

// ----------------------------------------------------------------------------
