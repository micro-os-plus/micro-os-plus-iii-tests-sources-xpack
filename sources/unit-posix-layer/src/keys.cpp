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
 * Functional tests of the thread-specific data.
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
  pthread_key_t key1;
  volatile int destructor_calls = 0;

  void* volatile destructor_value = nullptr;

  void
  key_destructor (void* value)
  {
    destructor_calls = destructor_calls + 1;
    destructor_value = value;
  }

  int key_marker = 0;

  // Stores a value in the key, and checks it.
  void*
  key_thread (void*)
  {
    void* seen = pthread_getspecific (key1);
    pthread_setspecific (key1, &key_marker);
    return (seen == nullptr && pthread_getspecific (key1) == &key_marker)
               ? &key_marker
               : nullptr;
  }

  // --------------------------------------------------------------------------

  void
  check_keys (mt::suite& ts)
  {
    // The life cycle of a key, and the main purpose of the thread specific
    // data: each thread sees its own value. A value is set in the main thread,
    // another one in a second thread, and the key is then deleted.
    ts.test ("Values", [] (auto& t)
      {
        int main_marker = 0;

        t.expect (mt::eq (pthread_key_create (&key1, key_destructor), 0))
            << "key_create";
        // A new key has no value.
        t.expect (pthread_getspecific (key1) == nullptr) << "initial value";
        t.expect (mt::eq (pthread_setspecific (key1, &main_marker), 0))
            << "setspecific";
        t.expect (pthread_getspecific (key1) == &main_marker) << "getspecific";

        // Each thread has its own value, and its destructor is called when it
        // terminates.
        pthread_t th;
        void* res = nullptr;
        destructor_calls = 0;
        pthread_create (&th, nullptr, key_thread, nullptr);
        pthread_join (th, &res);
        // The thread saw no value at the beginning, then its own one.
        t.expect (res == &key_marker) << "value private to the thread";
        t.expect (mt::eq (destructor_calls, 1)) << "destructor called once";
        // The destructor receives the value of the terminating thread.
        t.expect (destructor_value == &key_marker) << "destructor value";
        t.expect (pthread_getspecific (key1) == &main_marker)
            << "main value kept";

        t.expect (mt::eq (pthread_key_delete (key1), 0)) << "key_delete";
        t.expect (pthread_getspecific (key1) == nullptr)
            << "deleted key value";
        t.expect (mt::eq (pthread_setspecific (key1, &main_marker), EINVAL))
            << "setspecific deleted";
        t.expect (mt::eq (pthread_key_delete (key1), EINVAL))
            << "key_delete again";
        // pthread_key_delete() must not call destructors, so the count remains
        // that of the terminated thread.
        t.expect (mt::eq (destructor_calls, 1))
            << "destructors not called by delete";
        t.expect (mt::eq (pthread_key_create (nullptr, nullptr), EINVAL))
            << "key_create null";
      });

    // The number of keys is fixed at build time, so running out must be
    // reported (EAGAIN). Keys are created until the first failure, and then
    // deleted; the table has one slot more than the limit, to be sure to reach
    // it.
    ts.test ("Too many keys", [] (auto& t)
      {
        pthread_key_t keys[OS_INTEGER_POSIX_LAYER_KEYS_MAX + 1];
        int created = 0;
        int res_create = 0;
        for (size_t i = 0; i < sizeof (keys) / sizeof (keys[0]); ++i)
          {
            res_create = pthread_key_create (&keys[i], nullptr);
            if (res_create != 0)
              {
                break;
              }
            ++created;
          }
        t.expect (mt::eq (res_create, EAGAIN)) << "table full";
        for (int i = 0; i < created; ++i)
          {
            pthread_key_delete (keys[i]);
          }
      });
  }

  mt::static_suite ts_keys{ "Keys", tr, check_keys };
} // namespace

// ----------------------------------------------------------------------------
