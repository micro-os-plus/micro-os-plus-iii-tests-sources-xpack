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
 * Functional tests of the C API of the memory resources.
 */

// ----------------------------------------------------------------------------

#include "test-unit-c-api.h"

#include <cmsis-plus/rtos/os-c-api.h>

#include <cstddef>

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

namespace
{
  void
  check_memory (mt::suite& ts)
  {
    // The C wrapper must give access to the name of a memory resource; the
    // default one is queried, since it always exists.
    ts.test ("os_memory_get_name()", [] (auto& t)
      {
        const char* name = os_memory_get_name (os_memory_get_default ());
        t.expect (name != nullptr) << "the default resource has a name";
      });

    // The statistics of a memory resource are exposed by separate C wrappers,
    // any of which can read the wrong counter. One block is allocated and
    // released, and the change of each counter is compared with this single
    // operation.
    ts.test ("Statistics", [] (auto& t)
      {
        os_memory_t* memory = os_memory_get_default ();

        // Other threads must not use the memory resource meanwhile.
        os_sched_state_t state = os_sched_lock ();

        std::size_t allocations = os_memory_get_allocations (memory);
        std::size_t deallocations = os_memory_get_deallocations (memory);
#if defined(__ARM_ARCH_PROFILE) && (__ARM_ARCH_PROFILE == 'M')
        std::size_t chunks = os_memory_get_allocated_chunks (memory);
#endif

        void* block = os_memory_allocate (memory, 32, sizeof (void*));

        allocations = os_memory_get_allocations (memory) - allocations;
#if defined(__ARM_ARCH_PROFILE) && (__ARM_ARCH_PROFILE == 'M')
        chunks = os_memory_get_allocated_chunks (memory) - chunks;
#endif
        std::size_t allocated = os_memory_get_allocated_bytes (memory);
        std::size_t max_allocated = os_memory_get_max_allocated_bytes (memory);

        os_memory_deallocate (memory, block, 32, sizeof (void*));
        deallocations = os_memory_get_deallocations (memory) - deallocations;

        os_sched_set_locked (state);

        t.expect (block != nullptr) << "allocated";
        // The maximum is read while the block is allocated, so it cannot be
        // lower.
        t.expect (mt::ge (max_allocated, allocated)) << "maximum";
#if defined(__ARM_ARCH_PROFILE) && (__ARM_ARCH_PROFILE == 'M')
        // Checked only on Cortex-M, since the host memory resource does not
        // count the chunks and the bytes.
        t.expect (mt::ge (max_allocated, 32U)) << "maximum bytes";
        t.expect (mt::eq (chunks, 1U)) << "chunks";
#endif
        t.expect (mt::eq (allocations, 1U)) << "allocations";
        t.expect (mt::eq (deallocations, 1U)) << "deallocations";
      });
  }
} // namespace

static mt::static_suite ts_memory{ "Memory", tr, check_memory };

// ----------------------------------------------------------------------------
