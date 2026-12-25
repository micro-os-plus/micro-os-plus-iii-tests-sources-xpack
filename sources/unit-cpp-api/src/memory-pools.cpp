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
 * Functional tests of the memory pools: the storage of the blocks.
 */

// ----------------------------------------------------------------------------

#include "test-unit-cpp-api.h"

#include <cmsis-plus/rtos/os.h>

#include <array>
#include <cstddef>
#include <cstdint>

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

namespace
{
  // At least a pointer, and not a multiple of a pointer (6 bytes on 32-bit,
  // 10 bytes on 64-bit).
  using block = std::array<std::uint8_t, sizeof (void*) + 2>;

  constexpr std::size_t blocks = 4;

  void
  check_memory_pools (mt::suite& ts)
  {
    // The free blocks hold the links of the free list, so they must be
    // aligned to a pointer, even when their size is not a multiple of the
    // size of a pointer; the storage must have room for each block, rounded
    // up.
    // GitHub issue micro-os-plus/micro-os-plus-iii-rtos-xpack#159.
    ts.test ("Aligned blocks", [] (auto& t)
      {
        memory_pool_inclusive<block, blocks> pool{ "mp-incl" };

        std::array<block*, blocks> allocated;
        for (auto&& p : allocated)
          {
            p = pool.try_alloc ();
          }
        for (auto&& p : allocated)
          {
            t.expect (p != nullptr) << "try_alloc()";
            // The address of each block must be a multiple of the alignment of
            // a pointer.
            t.expect (mt::eq (
                reinterpret_cast<std::uintptr_t> (p) % alignof (void*), 0U))
                << "the alignment";
          }
        for (auto&& p : allocated)
          {
            if (p != nullptr)
              {
                pool.free (p);
              }
          }
      });
  }
} // namespace

static mt::static_suite ts_memory_pools{ "Memory pools", tr,
                                         check_memory_pools };

// ----------------------------------------------------------------------------
