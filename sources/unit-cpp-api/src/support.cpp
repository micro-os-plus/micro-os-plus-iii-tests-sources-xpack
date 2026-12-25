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
 * The functions shared by several suites. The thread functions do not make
 * checks, they only record the results, which are checked by the test
 * cases.
 */

// ----------------------------------------------------------------------------

#include "test-unit-cpp-api.h"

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

void*
mutex_lock_func (void* args)
{
  mutex_wait_args* p = static_cast<mutex_wait_args*> (args);

  p->res = (p->timeout != 0) ? p->mx->timed_lock (p->timeout) : p->mx->lock ();
  if (p->res == result::ok)
    {
      p->mx->unlock ();
    }
  p->done = true;

  return nullptr;
}

void*
semaphore_wait_func (void* args)
{
  semaphore_wait_args* p = static_cast<semaphore_wait_args*> (args);

  p->res = p->sem->wait ();
  p->done = true;

  return nullptr;
}

void
wait_until_blocked (thread& th)
{
  for (int i = 0; i < 1000 && th.state () != thread::state::suspended; ++i)
    {
      sysclock.sleep_for (1);
    }
}

bool
wait_until_done (const bool volatile& done)
{
  for (int i = 0; i < 1000 && !done; ++i)
    {
      sysclock.sleep_for (1);
    }
  return done;
}

void
busy_wait (clock::duration_t ticks)
{
  clock::timestamp_t begin = sysclock.now ();
  while (sysclock.now () - begin < ticks)
    {
      __asm__ volatile ("" ::: "memory");
    }
}

// ----------------------------------------------------------------------------
