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
 * Functional tests of the C API of the message queues.
 */

// ----------------------------------------------------------------------------

#include "test-unit-c-api.h"

#include <cmsis-plus/rtos/os-c-api.h>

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

namespace
{
  // More than 255 messages, to use also the index 0xFF.
  constexpr std::size_t messages = 300;

  // The messages, two indices and one priority for each, and the alignment.
  std::uintptr_t queue_storage[(messages
                                * (sizeof (std::uintptr_t)
                                   + 2 * sizeof (os_mqueue_index_t)
                                   + sizeof (os_mqueue_prio_t)))
                                   / sizeof (std::uintptr_t)
                               + 4];

  // --------------------------------------------------------------------------

  void
  check_message_queues (mt::suite& ts)
  {
    // The size type of the C message queue must allow more than 255 messages;
    // the constant is compared with the maximum of a 16-bit index.
    ts.test ("os_mqueue_max_size", [] (auto& t)
      { t.expect (mt::eq (os_mqueue_max_size, 0xFFFF)) << "16 bits"; });

    // A queue with more than 255 messages uses also the index 0xFF, which
    // 8-bit indices reserve. The queue is filled with numbered messages, and
    // then emptied, to check that none is lost, repeated, or reordered.
    ts.test ("More than 255 messages", [] (auto& t)
      {
        os_mqueue_attr_t attr;
        os_mqueue_attr_init (&attr);
        attr.mq_queue_addr = queue_storage;
        attr.mq_queue_size_bytes = sizeof (queue_storage);

        os_mqueue_t queue;
        os_mqueue_construct (&queue, "long", messages, sizeof (std::uintptr_t),
                             &attr);

        std::uintptr_t sent = 0;
        while (sent < messages
               && os_mqueue_try_send (&queue, &sent, sizeof (sent),
                                      os_mqueue_default_priority)
                      == os_ok)
          {
            ++sent;
          }

        // Stop at the first message which is missing, or not in order.
        std::uintptr_t received = 0;
        while (received < messages)
          {
            std::uintptr_t message = 0;
            if (os_mqueue_try_receive (&queue, &message, sizeof (message),
                                       nullptr)
                    != os_ok
                || message != received)
              {
                break;
              }
            ++received;
          }

        bool is_empty = os_mqueue_is_empty (&queue);
        os_mqueue_destruct (&queue);

        t.expect (mt::eq (sent, messages)) << "sent";
        t.expect (mt::eq (received, messages)) << "received in order";
        // Nothing more than what was sent is in the queue.
        t.expect (is_empty) << "empty at the end";
      });
  }
} // namespace

static mt::static_suite ts_message_queues{ "Message queues", tr,
                                           check_message_queues };

// ----------------------------------------------------------------------------
