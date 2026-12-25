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
 * Functional tests of the layer when there is no memory.
 *
 * This suite must run before any other one which creates a timer with the
 * notification SIGEV_THREAD, since it needs the notification thread not to be
 * started yet. The suites run in the order of their names, and the names of
 * those with timers follow.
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
  void*
  echo_thread (void* arg)
  {
    return arg;
  }

  // Create a thread and join it.
  void
  check_create (mt::test_case& t)
  {
    pthread_t th{};
    void* res = nullptr;
    const int created = pthread_create (&th, nullptr, echo_thread, &th);
    if (created == 0)
      {
        pthread_join (th, &res);
      }
    // A failed creation must leave the layer usable, so a thread is created
    // and joined again.
    t.expect (mt::eq (created, 0)) << "create after the failure";
    t.expect (res == &th) << "its value";
  }

#if defined(OS_IS_CROSS_BUILD)

  // --------------------------------------------------------------------------

  // The blocks which exhaust a memory resource, the last allocated first.
  struct memory_block
  {
    memory_block* next;
    std::size_t size;
  };

  memory_block* memory_blocks = nullptr;

  // Large blocks first, then small ones, for what remains, since the records
  // of the layer are small. The handler is removed only here, so that the
  // functions under test run with it, as in an application.
  void
  exhaust_memory (rtos::memory::memory_resource* resource)
  {
    rtos::scheduler::critical_section scs;
    auto handler = resource->out_of_memory_handler (nullptr);
    for (std::size_t size : { std::size_t{ 64 }, sizeof (memory_block) })
      {
        while (void* p = resource->allocate (size))
          {
            memory_block* block = static_cast<memory_block*> (p);
            block->next = memory_blocks;
            block->size = size;
            memory_blocks = block;
          }
      }
    resource->out_of_memory_handler (handler);
  }

  bool
  release_memory_block (rtos::memory::memory_resource* resource)
  {
    memory_block* block = memory_blocks;
    if (block == nullptr)
      {
        return false;
      }
    memory_blocks = block->next;
    resource->deallocate (block, block->size);
    return true;
  }

  void
  release_memory (rtos::memory::memory_resource* resource)
  {
    while (release_memory_block (resource))
      {
      }
  }

  void
  unused_timer_func (sigval)
  {
  }

  // --------------------------------------------------------------------------

  // Release the memory of a resource block by block, so that, in turn, each
  // allocation from it fails. The checks may allocate memory, so they are
  // made at the end.
  void
  check_create_exhausted (mt::test_case& t,
                          rtos::memory::memory_resource* resource)
  {
    pthread_t th{};
    void* value = nullptr;
    int count = 0;
    int res;
    auto handler = resource->out_of_memory_handler ();

    exhaust_memory (resource);
    while ((res = pthread_create (&th, nullptr, echo_thread, &th)) == EAGAIN
           && release_memory_block (resource))
      {
        ++count;
      }
    if (res == 0)
      {
        pthread_join (th, &value);
      }
    release_memory (resource);

    // The creation is repeated, releasing one block after each failure, until
    // it succeeds. This makes each of the allocations of pthread_create() fail
    // in turn.
    t.expect (mt::eq (res, 0)) << "create with little memory";
    // Otherwise the failures were not exercised at all.
    t.expect (mt::gt (count, 0)) << "create failed first";
    // The memory functions must not leave their handler removed.
    t.expect (resource->out_of_memory_handler () == handler)
        << "handler restored";
    check_create (t);
  }

  // The same for timer_create(), which also starts the notification
  // thread, if there is none.
  void
  check_timer_create_exhausted (mt::test_case& t,
                                rtos::memory::memory_resource* resource)
  {
    auto handler = resource->out_of_memory_handler ();
    sigevent sev{};
    sev.sigev_notify = SIGEV_THREAD;
    sev.sigev_notify_function = unused_timer_func;
    timer_t id{};

    exhaust_memory (resource);
    const int res_none = timer_create (CLOCK_MONOTONIC, &sev, &id);
    const int err_none = errno;
    release_memory (resource);

    // Start the notification thread while the memory is free: it exists
    // until the end, and the lifo resource of the system memory would not
    // use the memory above it, if it were allocated in the middle.
    const int res_free = timer_create (CLOCK_MONOTONIC, &sev, &id);
    if (res_free == 0)
      {
        timer_delete (id);
      }

    exhaust_memory (resource);
    int count = 0;
    int res;
    while ((res = timer_create (CLOCK_MONOTONIC, &sev, &id)) == -1
           && errno == EAGAIN && release_memory_block (resource))
      {
        ++count;
      }
    if (res == 0)
      {
        timer_delete (id);
      }
    release_memory (resource);

    // With no memory at all, the notification thread cannot be started.
    t.expect (mt::eq (res_none, -1)) << "timer_create without memory";
    t.expect (mt::eq (err_none, EAGAIN))
        << "timer_create without memory, errno";
    t.expect (mt::eq (res_free, 0)) << "timer_create after the failure";
    // As for the threads, each allocation fails in turn.
    t.expect (mt::eq (res, 0)) << "timer_create with little memory";
    t.expect (mt::gt (count, 0)) << "timer_create failed first";
    t.expect (resource->out_of_memory_handler () == handler)
        << "handler restored";
  }

  // --------------------------------------------------------------------------

  // A thread which uses a key, and asks for its identifier, when told.
  struct specific_call
  {
    rtos::semaphore_binary start{ 0 };
    pthread_key_t key{};
    int result = -1;
    int self_is_null = 0;
    pthread_rwlock_t* read_lock = nullptr;
    int read_result = -1;
    int reserved = 0;
  };

  void*
  use_key_later (void* arg)
  {
    specific_call* call = static_cast<specific_call*> (arg);
    call->start.wait ();
    call->result = pthread_setspecific (call->key, call);
    call->self_is_null = pthread_self () == pthread_t{} ? 1 : 0;
    if (call->read_lock != nullptr)
      {
        call->read_result = pthread_rwlock_rdlock (call->read_lock);
        if (call->read_result == 0)
          {
            pthread_rwlock_unlock (call->read_lock);
          }
      }
    return nullptr;
  }

  // Static, since the stack of the main thread is small on some platforms.
  using core_thread = rtos::thread_inclusive<>;
  alignas (core_thread) unsigned char core_storage[sizeof (core_thread)];

  // The other objects of the layer, all in the application memory.
  void
  check_objects (mt::test_case& t)
  {
    rtos::memory::memory_resource* resource
        = estd::pmr::get_default_resource ();

    // A thread of the layer, which has no values yet, and a thread of the
    // core, which has no record in the layer.
    specific_call layer_call;
    specific_call core_call;
    pthread_key_create (&layer_call.key, nullptr);
    core_call.key = layer_call.key;
    pthread_t th{};
    pthread_create (&th, nullptr, use_key_later, &layer_call);
    core_thread* core = new (core_storage)
        core_thread{ "th-posix-core", use_key_later, &core_call };

    pthread_barrier_t barrier;
    pthread_rwlock_t rwlock;
    pthread_rwlock_t lazy_rwlock = PTHREAD_RWLOCK_INITIALIZER;

    // A lock which already has a reader.
    pthread_rwlock_t held_lock;
    pthread_rwlock_init (&held_lock, nullptr);
    pthread_rwlock_rdlock (&held_lock);
    core_call.read_lock = &held_lock;

    exhaust_memory (resource);
    const int barrier_result = pthread_barrier_init (&barrier, nullptr, 1);
    const int rwlock_result = pthread_rwlock_init (&rwlock, nullptr);
    const int static_result = pthread_rwlock_rdlock (&lazy_rwlock);
    layer_call.start.post ();
    core_call.start.post ();
    // The core thread first: the join of the other one frees its memory,
    // which must not happen before all the checks without memory are done.
    core->join ();
    pthread_join (th, nullptr);
    while (release_memory_block (resource))
      {
      }
    core->core_thread::~core_thread ();

    // All the results are collected while there is no memory, and checked
    // after it is released.
    t.expect (mt::eq (barrier_result, ENOMEM))
        << "barrier_init without memory";
    t.expect (mt::eq (rwlock_result, ENOMEM)) << "rwlock_init without memory";
    t.expect (mt::eq (static_result, ENOMEM))
        << "static rwlock without memory";
    t.expect (mt::eq (layer_call.result, ENOMEM))
        << "setspecific without memory";
    t.expect (mt::eq (core_call.result, ENOMEM))
        << "setspecific of a core thread without memory";
    // pthread_self() must still return an identifier, even if the record of
    // the thread cannot be allocated.
    t.expect (mt::eq (core_call.self_is_null, 0))
        << "self of a core thread without memory";

    // A second reader needs a record of its own.
    t.expect (mt::eq (core_call.read_result, EAGAIN))
        << "further reader without memory";
    pthread_rwlock_unlock (&held_lock);
    pthread_rwlock_destroy (&held_lock);

    // The failed first use must not leave the static object unusable.
    t.expect (mt::eq (pthread_rwlock_rdlock (&lazy_rwlock), 0))
        << "static rwlock after the failure";
    pthread_rwlock_unlock (&lazy_rwlock);
    pthread_rwlock_destroy (&lazy_rwlock);
    pthread_key_delete (layer_call.key);
  }

#endif // defined(OS_IS_CROSS_BUILD)

  // --------------------------------------------------------------------------

  void
  check_no_memory (mt::suite& ts)
  {
    // A stack size which cannot be satisfied must be refused with EAGAIN,
    // without an overflow in the computation of the size. Two extreme values
    // are used.
    ts.test_each ("Huge stack", { SIZE_MAX / 4, SIZE_MAX },
                  [] (auto& t, std::size_t size)
      {
        pthread_t th{};
        pthread_attr_t attr;
        pthread_attr_init (&attr);
        t.expect (mt::eq (pthread_attr_setstacksize (&attr, size), 0))
            << "huge stack size";
        t.expect (
            mt::eq (pthread_create (&th, &attr, echo_thread, nullptr), EAGAIN))
            << "create without memory for the stack";
        pthread_attr_destroy (&attr);
        check_create (t);
      });

#if defined(OS_IS_CROSS_BUILD)
    // pthread_create() allocates several blocks; a failure of any of them must
    // be reported, and must release the other ones. The system memory, with
    // the object and the stack of the thread, is exhausted.
    ts.test ("pthread_create(), system memory", [] (auto& t)
      { check_create_exhausted (t, rtos::memory::get_default_resource ()); });
    // As above, for timer_create(), which also starts the notification thread.
    ts.test ("timer_create(), system memory", [] (auto& t) {
        check_timer_create_exhausted (t,
                                      rtos::memory::get_default_resource ());
      });
    // As above, with the application memory exhausted, which holds the records
    // of the layer.
    ts.test ("pthread_create(), application memory", [] (auto& t)
      { check_create_exhausted (t, estd::pmr::get_default_resource ()); });
    // As above, for the timers.
    ts.test ("timer_create(), application memory", [] (auto& t) {
        check_timer_create_exhausted (t, estd::pmr::get_default_resource ());
      });
    // The other objects and functions which allocate memory on demand. They
    // are all called while the application memory is exhausted.
    ts.test ("Other objects", check_objects);
#endif // defined(OS_IS_CROSS_BUILD)
  }

  mt::static_suite ts_no_memory{ "No memory", tr, check_no_memory };
} // namespace

// ----------------------------------------------------------------------------
