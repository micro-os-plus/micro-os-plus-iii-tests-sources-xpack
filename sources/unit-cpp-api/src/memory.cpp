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
 * Functional tests of the memory allocators.
 */

// ----------------------------------------------------------------------------

#include "test-unit-cpp-api.h"

#include <cmsis-plus/memory/block-pool.h>
#include <cmsis-plus/memory/lifo.h>
#include <cmsis-plus/rtos/os.h>

#include <cstdlib>
#include <cstring>
#include <string_view>

#if defined(OS_IS_CROSS_BUILD)
// The µOS++ malloc() family, including malloc_usable_size(), is used
// only in cross builds; native builds use the host C library (macOS
// has neither <malloc.h> nor malloc_usable_size()).
#include <malloc.h>
#endif // defined(OS_IS_CROSS_BUILD)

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
#if (__clang_major__ >= 20)
#pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
#endif // (__clang_major__ >= 20)
#endif // defined(__clang__)

// ----------------------------------------------------------------------------

namespace
{
  struct mem_test_item
  {
    char data[24];
  };

  // Two blocks can be allocated, and nothing remains allocated after they
  // are returned.
  void
  check_two_blocks (mt::test_case& t,
                    os::rtos::memory::memory_resource& resource)
  {
    void* p1 = resource.allocate (16);
    void* p2 = resource.allocate (16);
    resource.deallocate (p1, 16);
    resource.deallocate (p2, 16);

    // The checks are made after the blocks are returned, since the messages
    // may allocate memory.
    t.expect (p1 != nullptr) << "first block allocated";
    t.expect (p2 != nullptr) << "second block allocated";
    t.expect (mt::ne (p1, p2)) << "the blocks are different";
    // Zero allocated bytes shows that both blocks were returned to the arena.
    t.expect (mt::eq (resource.allocated_bytes (), 0U)) << "all returned";
  }

  void
  check_memory (mt::suite& ts)
  {
    // Regression (#137): realloc() copied nothing when the memory resource
    // could not tell the size of a block. The default resource used here
    // knows it, so only the usual path is tested, not that defect.
    ts.test ("A growing realloc() preserves the contents", [] (auto& t)
      {
        constexpr std::string_view text{ "realloc() keeps the contents" };

        char* p = static_cast<char*> (std::malloc (text.size ()));
        // The following calls would write through a null pointer.
        t.require (p != nullptr) << "malloc()";
        std::memcpy (p, text.data (), text.size ());

#if defined(OS_IS_CROSS_BUILD)
        // The µOS++ function asks the default memory resource, which must
        // report at least the requested size.
        t.expect (mt::ge (malloc_usable_size (p), text.size ()))
            << "malloc_usable_size()";
        t.expect (mt::eq (malloc_usable_size (nullptr), 0U))
            << "malloc_usable_size (nullptr)";
#endif // defined(OS_IS_CROSS_BUILD)

        char* q = static_cast<char*> (std::realloc (p, 4 * text.size ()));
        if (q == nullptr)
          {
            std::free (p);
          }
        // The original block was already released on failure.
        t.require (q != nullptr) << "realloc()";

        t.expect (mt::eq (std::string_view{ q, text.size () }, text))
            << "contents";
        std::free (q);
      });

    // A block pool must report the size of its blocks as the usable size of an
    // allocation, which callers need to know how much they can write.
    ts.test ("A block pool knows the size of its blocks", [] (auto& t)
      {
        os::memory::block_pool_typed_inclusive<mem_test_item, 2> pool{
          "pool"
        };

        void* b = pool.allocate (sizeof (mem_test_item));
        // A null block cannot be queried.
        t.require (b != nullptr) << "allocate()";

        // A pool has blocks of a single size.
        t.expect (mt::eq (pool.usable_size (b), sizeof (mem_test_item)))
            << "usable_size()";
        pool.deallocate (b, sizeof (mem_test_item));
      });

    // The constructor with a name was declared, but not defined, so they
    // failed to link.
    ts.test ("The named LIFO allocators have their own arena", [] (auto& t)
      {
        // A LIFO allocator which includes its arena in the object.
        t.test ("Inclusive", [] (auto& nt)
          {
            os::memory::lifo_inclusive<200> lifo{ "lifo" };
            check_two_blocks (nt, lifo);
          });

        // As above, for the allocator which obtains its arena dynamically.
        t.test ("Allocated", [] (auto& nt)
          {
            os::memory::lifo_allocated<> lifo{ "lifo-alloc", 200 };
            check_two_blocks (nt, lifo);
          });
      });
  }
} // namespace

static mt::static_suite ts_memory{ "Memory", tr, check_memory };

// ----------------------------------------------------------------------------
