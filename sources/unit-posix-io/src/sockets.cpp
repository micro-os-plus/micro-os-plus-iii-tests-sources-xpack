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
 * Functional tests of the POSIX I/O sockets, with a simulated network stack.
 */

// ----------------------------------------------------------------------------

#include "test-unit-posix-io.h"
#include "simulated-devices.h"

#include <cerrno>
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
#pragma GCC diagnostic push
#if defined(__clang__) // Clang only.
#pragma clang diagnostic ignored "-Wpadded"
#elif defined(__GNUC__) // GCC only, since Clang is handled above.
#pragma GCC diagnostic ignored "-Wpadded"
#endif // defined(__clang__)
  // A network stack, a listening socket, and two sockets to be accepted,
  // with file descriptors only for the first two sockets.
  struct sockets_fixture
  {
    sockets_fixture ()
        : listen_fd{ posix::file_descriptors_manager::allocate (&listen_sock) }
    {
    }

    sockets_fixture (const sockets_fixture&) = delete;
    sockets_fixture (sockets_fixture&&) = delete;
    sockets_fixture&
    operator= (const sockets_fixture&)
        = delete;
    sockets_fixture&
    operator= (sockets_fixture&&)
        = delete;

    ~sockets_fixture ()
    {
      listen_sock.close ();
    }

    // Return the descriptor of the accepted socket, or -1.
    int
    accept_descriptor (void)
    {
#if !defined(OS_USE_SEMIHOSTING_SYSCALLS)
      return __posix_accept (listen_fd, nullptr, nullptr);
#else
      class posix::socket* sock = listen_sock.accept (nullptr, nullptr);
      return (sock != nullptr) ? sock->file_descriptor () : -1;
#endif // !defined(OS_USE_SEMIHOSTING_SYSCALLS)
    }

    // The network interfaces cannot be constructed yet; the stack only
    // keeps a reference, which is not used.
    posix::net_interface&
    interface_reference (void)
    {
      void* storage = interface_storage;
      return *static_cast<posix::net_interface*> (storage);
    }

    posix::file_descriptors_manager fdm{ 2 };

    alignas (posix::net_interface) std::byte
        interface_storage[sizeof (posix::net_interface)]{};
    sim_net_stack_impl stack_impl{ interface_reference () };
    posix::net_stack stack{ stack_impl, "sim-net" };

    sim_socket_impl listen_impl;
    class posix::socket listen_sock{ listen_impl, stack };
    int listen_fd;

    sim_socket_impl new_impl1;
    class posix::socket new_sock1{ new_impl1, stack };
    sim_socket_impl new_impl2;
    class posix::socket new_sock2{ new_impl2, stack };
  };
#pragma GCC diagnostic pop

  // --------------------------------------------------------------------------

  // socket() and accept() return a null pointer, or -1, and set errno, if
  // there is no new socket.
  void
  check_sockets (mt::suite& ts)
  {
    // Until a network stack is registered, no address family is supported, so
    // socket() must fail with a clear error, not use a null stack. The
    // function is called directly.
    ts.test ("socket(), without a network stack", [] (auto& t)
      {
        errno = 0;
        class posix::socket* sock = posix::socket (1, 1, 0);
        int err = errno;
        t.expect (sock == nullptr) << "no socket";
        t.expect (mt::eq (err, EAFNOSUPPORT)) << "errno";
      });

#if !defined(OS_USE_SEMIHOSTING_SYSCALLS)
    // The C function has its own code to allocate a descriptor, which must
    // report the same failure and allocate nothing.
    ts.test ("__posix_socket(), without a network stack", [] (auto& t)
      {
        errno = 0;
        int fd = __posix_socket (1, 1, 0);
        int err = errno;
        t.expect (mt::eq (fd, -1)) << "no descriptor";
        t.expect (mt::eq (err, EAFNOSUPPORT)) << "errno";
      });
#endif // !defined(OS_USE_SEMIHOSTING_SYSCALLS)

    // An error of the network stack must reach the caller of accept(), through
    // both the C++ and the C functions. The simulated socket is told to fail
    // with a distinctive error.
    ts.test ("accept(), error of the implementation", [] (auto& t)
      {
        sockets_fixture f;
        f.listen_impl.error = ECONNABORTED;

        errno = 0;
        class posix::socket* sock = f.listen_sock.accept (nullptr, nullptr);
        int err = errno;

        // The listening socket must have a descriptor, or the calls below
        // would fail for another reason.
        t.expect (mt::ge (f.listen_fd, 0)) << "listening descriptor";
        t.expect (sock == nullptr) << "no socket";
        t.expect (mt::eq (err, ECONNABORTED)) << "errno";

#if !defined(OS_USE_SEMIHOSTING_SYSCALLS)
        errno = 0;
        int fd = __posix_accept (f.listen_fd, nullptr, nullptr);
        err = errno;
        t.expect (mt::eq (fd, -1)) << "__posix_accept()";
        t.expect (mt::eq (err, ECONNABORTED)) << "__posix_accept(), errno";
#endif // !defined(OS_USE_SEMIHOSTING_SYSCALLS)
      });

    // A successful accept() must give the new socket a descriptor which refers
    // to it. The simulated socket returns a prepared new socket.
    ts.test ("accept()", [] (auto& t)
      {
        sockets_fixture f;
        f.listen_impl.accepted = &f.new_sock1;

        int fd = f.accept_descriptor ();

        t.expect (mt::ge (fd, 0)) << "descriptor";
        t.expect (mt::eq (fd, f.new_sock1.file_descriptor ()))
            << "descriptor of the new socket";
        t.expect (posix::file_descriptors_manager::socket (fd) == &f.new_sock1)
            << "socket of the descriptor";

        f.new_sock1.close ();
      });

    // If no descriptor is free, the new socket must be closed, or it would be
    // lost. There are descriptors for only the listening socket and one
    // accepted socket, so the second accept() fails.
    ts.test ("accept(), no more descriptors", [] (auto& t)
      {
        sockets_fixture f;
        f.listen_impl.accepted = &f.new_sock1;
        int fd = f.accept_descriptor ();

        f.listen_impl.accepted = &f.new_sock2;
        errno = 0;
        class posix::socket* sock = f.listen_sock.accept (nullptr, nullptr);
        int err = errno;

        t.expect (mt::ge (fd, 0)) << "last descriptor";
        t.expect (sock == nullptr) << "no socket";
        t.expect (mt::eq (err, EMFILE)) << "errno";
        // The new socket, which has no descriptor, was closed once.
        t.expect (mt::eq (f.new_impl2.close_count, 1)) << "closed once";

        f.new_sock1.close ();
      });

    // A failed accept() must not keep a descriptor. There is a descriptor for
    // only one new socket, so if a failed call kept it, the last call would
    // fail.
    ts.test ("accept(), after errors", [] (auto& t)
      {
        sockets_fixture f;
        f.listen_impl.error = ECONNABORTED;
        class posix::socket* sock = f.listen_sock.accept (nullptr, nullptr);
        int fd_error = f.accept_descriptor ();

        f.listen_impl.accepted = &f.new_sock1;
        int fd = f.accept_descriptor ();

        t.expect (sock == nullptr) << "first call, error";
        t.expect (mt::eq (fd_error, -1)) << "second call, error";
        t.expect (mt::ge (fd, 0)) << "third call, descriptor";
        t.expect (mt::eq (fd, f.new_sock1.file_descriptor ()))
            << "descriptor of the new socket";
        t.expect (posix::file_descriptors_manager::socket (fd) == &f.new_sock1)
            << "socket of the descriptor";

        f.new_sock1.close ();
      });
  }

  mt::static_suite ts_sockets{ "Sockets", tr, check_sockets };
} // namespace

// ----------------------------------------------------------------------------
