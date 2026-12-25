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
 * Functional tests of the message queues: the size of the buffer of a
 * receive, and the storage of the messages.
 */

// ----------------------------------------------------------------------------

#include "test-unit-cpp-api.h"

#include <cmsis-plus/rtos/os.h>

#include <algorithm>
#include <array>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <iterator>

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
  // The size of a message: at least a pointer, which holds the link of the
  // free list, and not a multiple of a pointer (6 bytes on 32-bit, 10 bytes
  // on 64-bit).
  constexpr std::size_t msg_size = sizeof (void*) + 2;

  using message = std::array<std::uint8_t, msg_size>;

  // The pattern of the free bytes of the buffers and of the storage.
  constexpr std::uint8_t fill_byte = 0xA5;

  // The content of message `index` of round `round`.
  message
  make_message (std::size_t index, std::size_t round = 0)
  {
    message msg;
    for (std::size_t j = 0; j < msg.size (); ++j)
      {
        msg[j] = static_cast<std::uint8_t> (0x10 * (index + 1) + j + round);
      }
    return msg;
  }

  // --------------------------------------------------------------------------

  // POSIX requires the buffer of a receive to be not smaller than the
  // messages of the queue; a larger one is accepted, and only the message
  // size is written (#2 of the POSIX compatibility review).

  using queue_type = message_queue_inclusive<message, 2>;

  // Larger than a message.
  using buffer = std::array<std::uint8_t, msg_size + 8>;

  // What a buffer must contain: `size_sent` bytes of the message, zeros up
  // to the message size, and the rest of the buffer untouched.
  buffer
  expected_buffer (std::size_t index, std::size_t size_sent)
  {
    message msg = make_message (index);
    buffer buf;
    buf.fill (fill_byte);
    for (std::size_t j = 0; j < msg.size (); ++j)
      {
        buf[j] = (j < size_sent) ? msg[j] : 0;
      }
    return buf;
  }

#pragma GCC diagnostic push
#if defined(__clang__) // Clang only.
#pragma clang diagnostic ignored "-Wpadded"
#elif defined(__GNUC__) // GCC only, since Clang is handled above.
#pragma GCC diagnostic ignored "-Wpadded"
#endif // defined(__clang__)

  struct receive_args
  {
    message_queue* queue;
    buffer* buf;
    result_t res;
    bool volatile done;
  };

#pragma GCC diagnostic pop

  void*
  receive_func (void* args)
  {
    receive_args* p = static_cast<receive_args*> (args);
    p->res = p->queue->receive (p->buf->data (), p->buf->size ());
    p->done = true;
    return nullptr;
  }

  // One of the receive functions.
  using receive_call
      = result_t (*) (message_queue& queue, void* buf, std::size_t size,
                      message_queue::priority_t* prio);

  // A full message, and a shorter one, padded with zeros.
  void
  check_larger_buffer (mt::test_case& t, receive_call receive)
  {
    queue_type queue{ "mq-rb" };
    // The functions with a size are those of the base class.
    message_queue& q = queue;

    for (std::size_t size_sent : { msg_size, msg_size - 2 })
      {
        message out = make_message (0);
        result_t sent = q.try_send (out.data (), size_sent, 3);

        buffer buf;
        buf.fill (fill_byte);
        message_queue::priority_t prio = 0;
        result_t res = ENOTRECOVERABLE;
        if (sent == result::ok)
          {
            res = receive (q, buf.data (), buf.size (), &prio);
          }

        // Both a message of the full size, and a shorter one.
        t.expect (mt::eq (sent, result::ok))
            << "try_send()" << size_sent << "bytes";
        t.expect (mt::eq (res, result::ok))
            << "receive" << size_sent << "bytes";
        t.expect (mt::eq (prio, 3)) << "the priority of the message";
        t.expect (mt::eq (buf, expected_buffer (0, size_sent)))
            << "the content of the buffer";
      }
  }

  void
  check_buffer_size (mt::suite& ts)
  {
    // A receive buffer larger than the messages must be accepted, and only the
    // message size written. The same check is run for each of the four receive
    // functions, here receive().
    ts.test ("receive(), larger", check_larger_buffer,
             [] (message_queue& queue, void* buf, std::size_t size,
                 message_queue::priority_t* prio)
      { return queue.receive (buf, size, prio); });
    // As above, for try_receive().
    ts.test ("try_receive(), larger", check_larger_buffer,
             [] (message_queue& queue, void* buf, std::size_t size,
                 message_queue::priority_t* prio)
      { return queue.try_receive (buf, size, prio); });
    // As above, for timed_receive().
    ts.test ("timed_receive(), larger", check_larger_buffer,
             [] (message_queue& queue, void* buf, std::size_t size,
                 message_queue::priority_t* prio)
      { return queue.timed_receive (buf, size, 5, prio); });
    // As above, for receive_until().
    ts.test ("receive_until(), larger", check_larger_buffer,
             [] (message_queue& queue, void* buf, std::size_t size,
                 message_queue::priority_t* prio)
      { return queue.receive_until (buf, size, sysclock.now () + 5, prio); });

    // The message is given to the thread directly; a short message is padded
    // up to the message size only.
    ts.test ("Larger, for a waiting thread", [] (auto& t)
      {
        queue_type queue{ "mq-rb" };
        message_queue& q = queue;
        buffer buf;
        buf.fill (fill_byte);
        receive_args w{ &q, &buf, ENOTRECOVERABLE, false };
        thread::attributes attr;
        attr.th_priority = thread::priority::below_normal;
        thread th{ "th-rb", receive_func, &w, attr };
        wait_until_blocked (th);

        message out = make_message (5);
        result_t sent = q.try_send (out.data (), msg_size - 2);
        if (sent != result::ok)
          {
            // End the waiter.
            th.interrupt ();
          }
        th.join ();

        // A message sent to a thread which is already waiting is copied
        // directly into its buffer, which is a separate path.
        t.expect (mt::eq (sent, result::ok)) << "try_send()";
        t.expect (w.done) << "the waiter ended";
        t.expect (mt::eq (w.res, result::ok)) << "receive() of the waiter";
        t.expect (mt::eq (buf, expected_buffer (5, msg_size - 2)))
            << "the content of the buffer";
      });

    // The message is sent again, with the size of the messages of the queue,
    // not with that of the buffer.
    ts.test ("Larger, for a killed thread", [] (auto& t)
      {
        queue_type queue{ "mq-rb" };
        message_queue& q = queue;
        buffer buf;
        buf.fill (fill_byte);
        receive_args w{ &q, &buf, ENOTRECOVERABLE, false };
        thread::attributes attr;
        attr.th_priority = thread::priority::below_normal;
        thread th{ "th-rb2", receive_func, &w, attr };
        wait_until_blocked (th);

        // The message goes to the waiter, which cannot run before it is
        // killed.
        message out = make_message (6);
        q.try_send (out.data (), out.size (), 4);
        th.kill ();

        buf.fill (fill_byte);
        message_queue::priority_t prio = 0;
        result_t res = q.try_receive (buf.data (), buf.size (), &prio);

        // The receiver was killed with the message already given to it.
        t.expect (!w.done) << "the killed thread did not continue";
        t.expect (mt::eq (res, result::ok)) << "try_receive()";
        t.expect (mt::eq (prio, 4)) << "the priority of the message";
        t.expect (mt::eq (buf, expected_buffer (6, msg_size)))
            << "the content of the buffer";
      });

#if defined(NDEBUG)
    // The message remains in the queue; in the debug builds this is an
    // assertion.
    ts.test ("Smaller, refused", [] (auto& t)
      {
        queue_type queue{ "mq-rb" };
        message_queue& q = queue;
        message out = make_message (7);
        q.try_send (out.data (), out.size (), 2);

        std::array<std::uint8_t, msg_size - 1> small;
        result_t res_receive = q.receive (small.data (), small.size ());
        result_t res_try = q.try_receive (small.data (), small.size ());
        result_t res_timed = q.timed_receive (small.data (), small.size (), 2);
        result_t res_until = q.receive_until (small.data (), small.size (),
                                              sysclock.now () + 2);

        buffer buf;
        buf.fill (fill_byte);
        message_queue::priority_t prio = 0;
        result_t res = q.try_receive (buf.data (), buf.size (), &prio);

        // All four receive functions must refuse a buffer smaller than the
        // messages.
        t.expect (mt::eq (res_receive, EMSGSIZE)) << "receive()";
        t.expect (mt::eq (res_try, EMSGSIZE)) << "try_receive()";
        t.expect (mt::eq (res_timed, EMSGSIZE)) << "timed_receive()";
        t.expect (mt::eq (res_until, EMSGSIZE)) << "receive_until()";
        t.expect (mt::eq (res, result::ok)) << "the message remains";
        t.expect (mt::eq (prio, 2)) << "the priority of the message";
        t.expect (mt::eq (buf, expected_buffer (7, msg_size)))
            << "the content of the buffer";
      });
#endif
  }

  // --------------------------------------------------------------------------

  // The messages hold the links of the free list, so they must be aligned to
  // a pointer, even when the storage given by the user is not aligned, and
  // when the size of a message is not a multiple of the size of a pointer.
  // The unaligned accesses fault on Armv6-M (Cortex-M0/M0+), and work,
  // slower, on the other cores.
  // GitHub issue micro-os-plus/micro-os-plus-iii-rtos-xpack#159.

  constexpr std::size_t messages = 4;

  // The storage of the queue, aligned to a pointer, larger than needed; it
  // is used from its second byte, so the queue must skip the first pointer
  // (3 or 7 bytes), and leave the last bytes free.
  using storage = std::array<std::uint8_t, 256>;
  alignas (void*) storage queue_area;

  void
  check_storage (mt::suite& ts)
  {
    // A user may give storage which is not aligned. The queue must align it,
    // and stay within it, which a pattern written around it shows. Messages
    // are sent and received twice.
    ts.test ("Unaligned, given by the user", [] (auto& t)
      {
        queue_area.fill (fill_byte);

        message_queue::attributes attr;
        attr.mq_queue_address = &queue_area[1];
        attr.mq_queue_size_bytes = queue_area.size () - 1;
        message_queue queue{ "mq-align", messages, msg_size, attr };

        std::size_t used_bytes
            = queue.compute_allocated_size_bytes<void*> (messages, msg_size);
        // Guards the test itself against writing outside its buffer.
        t.require (
            mt::le (used_bytes + 2 * sizeof (void*), queue_area.size ()))
            << "the storage is large enough for the test";

        // Two rounds, to also reuse the messages returned to the free list.
        for (std::size_t round = 0; round < 2; ++round)
          {
            // Fill the queue, with increasing priorities.
            for (std::size_t i = 0; i < messages; ++i)
              {
                message out = make_message (i, round);
                result_t res = queue.try_send (
                    out.data (), out.size (),
                    static_cast<message_queue::priority_t> (i + 1));
                t.expect (mt::eq (res, result::ok)) << "try_send()" << i;
              }

            message extra{};
            // One more message is refused, so the queue holds no more than the
            // requested number.
            t.expect (mt::eq (queue.try_send (extra.data (), extra.size ()),
                              EWOULDBLOCK))
                << "the queue is full";

            // Receive them in the order of the priorities, the last first.
            for (std::size_t i = messages; i > 0; --i)
              {
                message in{};
                message_queue::priority_t prio = 0;
                result_t res
                    = queue.try_receive (in.data (), in.size (), &prio);
                t.expect (mt::eq (res, result::ok)) << "try_receive()";
                t.expect (mt::eq (prio, i)) << "the priority";
                t.expect (mt::eq (in, make_message (i - 1, round)))
                    << "the content";
              }
          }

        // The bytes before the aligned address and after the used storage
        // must be untouched.
        auto is_used = [] (std::uint8_t value) { return value != fill_byte; };
        auto first = std::next (queue_area.begin ());
        auto aligned = std::next (
            queue_area.begin (), static_cast<std::ptrdiff_t> (sizeof (void*)));
        auto last
            = std::next (aligned, static_cast<std::ptrdiff_t> (used_bytes));
        // The bytes before the first aligned address.
        t.expect (mt::eq (std::count_if (first, aligned, is_used), 0))
            << "bytes used before the aligned storage";
        // And those after the computed size.
        t.expect (mt::eq (std::count_if (last, queue_area.end (), is_used), 0))
            << "bytes used after the storage";
      });

    // The storage must have room for each message, rounded up to a pointer.
    ts.test ("Included in the object", [] (auto& t)
      {
        message_queue_inclusive<message, messages> queue{ "mq-incl" };

        for (std::size_t i = 0; i < messages; ++i)
          {
            message out = make_message (i);
            t.expect (mt::eq (queue.try_send (&out), result::ok))
                << "try_send()" << i;
          }

        // Same priority, so the messages are received in the sent order.
        for (std::size_t i = 0; i < messages; ++i)
          {
            message in{};
            t.expect (mt::eq (queue.try_receive (&in), result::ok))
                << "try_receive()" << i;
            t.expect (mt::eq (in, make_message (i))) << "the content";
          }
      });
  }
} // namespace

static mt::static_suite ts_buffer_size{ "Message queues - buffer size", tr,
                                        check_buffer_size };

static mt::static_suite ts_storage{ "Message queues - storage", tr,
                                    check_storage };

// ----------------------------------------------------------------------------
