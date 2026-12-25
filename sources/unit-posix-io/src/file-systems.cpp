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
 * Functional tests of the file systems: the mount points, the operations
 * which select a file system by a path, and the file objects.
 */

// ----------------------------------------------------------------------------

#include "test-unit-posix-io.h"
#include "simulated-devices.h"

#include <cerrno>
#include <cstring>
#include <ctime>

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
  struct lookup_case
  {
    const char* path;
    // The index of the file system, or -1.
    int index;
    const char* adjusted;
  };

  struct rename_case
  {
    const char* existing_name;
    const char* new_name;
    // The index of the file system, or -1 if it fails.
    int index;
    int error;
    const char* adjusted_existing;
    const char* adjusted_new;
  };

  // Two mount points with a common prefix, with and without a trailing
  // separator, and a nested one; the root is mounted only by some tests.
  struct file_systems_fixture
  {
    file_systems_fixture ()
        : mount_result{ fs0.mount ("/ram") + fs1.mount ("/ramdisk/")
                        + fs2.mount ("/ram/sub") }
    {
    }

    file_systems_fixture (const file_systems_fixture&) = delete;
    file_systems_fixture (file_systems_fixture&&) = delete;
    file_systems_fixture&
    operator= (const file_systems_fixture&)
        = delete;
    file_systems_fixture&
    operator= (file_systems_fixture&&)
        = delete;

    ~file_systems_fixture ()
    {
      dev.impl ().is_opened = true;
      // The root must be the last.
      for (auto* fs : all)
        {
          fs->impl ().umount_error = 0;
          if (fs->mounted_path () != nullptr)
            {
              fs->umount ();
            }
        }
    }

    posix::block_device_implementable<sim_block_impl> dev{ "sim-block" };
    sim_fs fs0{ "fs0", dev };
    sim_fs fs1{ "fs1", dev };
    sim_fs fs2{ "fs2", dev };
    sim_fs fs3{ "fs3", dev };
    sim_fs* const all[4] = { &fs0, &fs1, &fs2, &fs3 };
    int mount_result;
  };
#pragma GCC diagnostic pop

  // --------------------------------------------------------------------------

  bool
  is_same (const char* s1, const char* s2)
  {
    if (s1 == nullptr || s2 == nullptr)
      {
        return s1 == s2;
      }
    return std::strcmp (s1, s2) == 0;
  }

  const char*
  printable (const char* str)
  {
    return (str != nullptr) ? str : "(null)";
  }

  // Return true if the path belongs to the file system.
  bool
  is_found (const char* path, const posix::file_system& fs)
  {
    return posix::file_system::identify_mounted (&path) == &fs;
  }

  // --------------------------------------------------------------------------

  // The longest mount point is used, and it must end at a separator.
  void
  check_lookup (mt::test_case& t, const lookup_case& c)
  {
    file_systems_fixture f;

    const char* path = c.path;
    posix::file_system* fs = posix::file_system::identify_mounted (&path);
    posix::file_system* expected = (c.index >= 0) ? f.all[c.index] : nullptr;

    // The fixture mounted its file systems; without them, the lookup proves
    // nothing.
    t.expect (mt::eq (f.mount_result, 0)) << "mount()";
    t.expect (fs == expected)
        << "found " << ((fs != nullptr) ? fs->name () : "none");
    // The path must be left relative to the mount point.
    t.expect (is_same (path, c.adjusted))
        << "adjusted path '" << printable (path) << "'";
  }

  // A file cannot be renamed to another file system.
  void
  check_rename (mt::test_case& t, const rename_case& c)
  {
    file_systems_fixture f;

    errno = 0;
    int res = posix::rename (c.existing_name, c.new_name);
    int err = errno;

    t.expect (mt::eq (res, (c.index >= 0) ? 0 : -1)) << "result";
    t.expect (mt::eq (err, c.error)) << "errno";

    const char* existing_name = nullptr;
    const char* new_name = nullptr;
    int index = -1;
    int count = 0;
    for (int i = 0; i < 4; ++i)
      {
        const sim_fs_impl& impl = f.all[i]->impl ();
        if (impl.existing_name != nullptr)
          {
            existing_name = impl.existing_name;
            new_name = impl.new_name;
            index = i;
            ++count;
          }
      }
    // The request must reach the file system of the path, once, and no file
    // system on error.
    t.expect (mt::eq (index, c.index)) << "file system";
    t.expect (mt::eq (count, (c.index >= 0) ? 1 : 0))
        << "file systems involved";
    t.expect (is_same (existing_name, c.adjusted_existing))
        << "existing name '" << printable (existing_name) << "'";
    t.expect (is_same (new_name, c.adjusted_new))
        << "new name '" << printable (new_name) << "'";
  }

  // With a null pointer, the times are set to the current time.
  void
  check_utime_null (mt::test_case& t, bool is_member)
  {
    file_systems_fixture f;
    const sim_fs_impl& impl = f.fs0.impl ();

    const std::time_t before = std::time (nullptr);
    errno = 0;
    int res = is_member ? f.fs0.utime ("/a", nullptr)
                        : posix::utime ("/ram/a", nullptr);
    int err = errno;
    const std::time_t after = std::time (nullptr);

    t.expect (mt::eq (res, 0)) << "result, errno " << err;
    t.expect (mt::ge (impl.access_time, before)) << "not before the call";
    t.expect (mt::le (impl.access_time, after)) << "not after the call";
    t.expect (mt::eq (impl.access_time, impl.modification_time))
        << "same times";
  }

  // If umount() fails, the file system remains mounted, and a later call can
  // succeed.
  void
  check_umount_error (mt::test_case& t, bool is_opened, int expected)
  {
    file_systems_fixture f;
    f.dev.impl ().is_opened = is_opened;
    f.fs0.impl ().umount_error = EIO;

    errno = 0;
    int res = f.fs0.umount ();
    int err = errno;

    // The device closed, or the error of the implementation, prevents the
    // unmount.
    t.expect (mt::eq (res, -1)) << "result";
    t.expect (mt::eq (err, expected)) << "errno";
    t.expect (is_found ("/ram/x", f.fs0)) << "still mounted";
    t.expect (is_same (f.fs0.mounted_path (), "/ram")) << "mounted path";

    // Without the error.
    f.dev.impl ().is_opened = true;
    f.fs0.impl ().umount_error = 0;
    // Without the cause of the failure, the unmount must succeed, so the
    // failure must not leave the file system in a broken state.
    t.expect (mt::eq (f.fs0.umount (), 0)) << "retry, result";
    t.expect (f.fs0.mounted_path () == nullptr) << "retry, no mounted path";
    t.expect (!is_found ("/ram/x", f.fs0)) << "retry, no longer mounted";
  }

  // --------------------------------------------------------------------------

  void
  check_file_systems (mt::suite& ts)
  {
    const lookup_case lookups[] = {
      { "/ram/a", 0, "/a" },
      { "/ram//a/b", 0, "/a/b" },
      { "/ram/", 0, "/" },
      { "/ram", 0, "/" },
      { "/ramdisk/a", 1, "/a" },
      { "/ramdisk", 1, "/" },
      { "/ram/sub/a", 2, "/a" },
      { "/ram/sub", 2, "/" },
      { "/ram/subway", 0, "/subway" },
      { "/rams/a", -1, "/rams/a" },
      { "/r", -1, "/r" },
    };
    for (const auto& c : lookups)
      {
        // A path must be assigned to the mount point which matches it longest,
        // ending at a separator, so that "/ram" does not take "/ramdisk" or
        // "/subway". Each case of the table resolves one path, and checks the
        // file system found and the rest of the path.
        ts.test (c.path, check_lookup, c);
      }

    // A rename within one file system must pass both paths to it, relative to
    // the mount point. The simulated file system records what it receives.
    ts.test ("rename()", check_rename,
             rename_case{ "/ram/a", "/ram/b", 0, 0, "/a", "/b" });
    // As above, with a new name in a folder, and a repeated separator, which
    // must be removed from the path passed to the file system.
    ts.test ("rename(), folder", check_rename,
             rename_case{ "/ram/a", "/ram//d/b", 0, 0, "/a", "/d/b" });
    // A mount point which is a prefix of another must not take its paths; a
    // rename between the two is refused with EXDEV.
    ts.test (
        "rename(), common prefix", check_rename,
        rename_case{ "/ram/a", "/ramdisk/b", -1, EXDEV, nullptr, nullptr });
    // As above, in the other direction, since only one of the two names could
    // be resolved wrongly.
    ts.test (
        "rename(), common prefix, reversed", check_rename,
        rename_case{ "/ramdisk/a", "/ram/b", -1, EXDEV, nullptr, nullptr });
    // A nested mount point is a different file system, so a rename into it is
    // refused.
    ts.test (
        "rename(), nested mount point", check_rename,
        rename_case{ "/ram/a", "/ram/sub/b", -1, EXDEV, nullptr, nullptr });
    // A new name outside all mount points is refused with ENOENT.
    ts.test ("rename(), new name not mounted", check_rename,
             rename_case{ "/ram/a", "/b", -1, ENOENT, nullptr, nullptr });
    // An existing name outside all mount points is refused with ENOENT.
    ts.test ("rename(), existing name not mounted", check_rename,
             rename_case{ "/a", "/ram/b", -1, ENOENT, nullptr, nullptr });

    // A null pointer to utime() means the current time, and must not be
    // dereferenced. The POSIX function is used.
    ts.test ("utime(), current time", check_utime_null, false);
    // The member function of the file system has the same rule, but its own
    // code.
    ts.test ("utime(), current time, member function", check_utime_null, true);

    // The times given by the caller must reach the file system unchanged.
    // Distinct values are used, so that swapped members are detected.
    ts.test ("utime()", [] (auto& t)
      {
        file_systems_fixture f;
        /* struct */ utimbuf times{};
        times.actime = 1;
        times.modtime = 2;

        int res = posix::utime ("/ram/a", &times);

        t.expect (mt::eq (res, 0)) << "result";
        t.expect (mt::eq (f.fs0.impl ().access_time, 1)) << "access time";
        t.expect (mt::eq (f.fs0.impl ().modification_time, 2))
            << "modification time";
      });

    // The root cannot be unmounted while other file systems are mounted below
    // it; it must stay mounted, and be unmountable later.
    ts.test ("umount() of the root, busy", [] (auto& t)
      {
        file_systems_fixture f;
        f.fs3.mount ("/");

        errno = 0;
        int res = f.fs3.umount ();
        int err = errno;

        t.expect (mt::eq (res, -1)) << "result";
        t.expect (mt::eq (err, EBUSY)) << "errno";
        t.expect (is_found ("/x", f.fs3)) << "still mounted";
        t.expect (is_same (f.fs3.mounted_path (), "/")) << "mounted path";

        // The root is no longer busy.
        f.fs0.umount ();
        f.fs1.umount ();
        f.fs2.umount ();
        t.expect (mt::eq (f.fs3.umount (), 0)) << "retry, result";
        t.expect (f.fs3.mounted_path () == nullptr)
            << "retry, no mounted path";
      });

    // A file system whose device is closed cannot be unmounted, and must
    // remain mounted; the shared function then retries without the cause.
    ts.test ("umount(), the device is closed", check_umount_error, false,
             EBADF);
    // An error of the file system implementation must be reported, and leave
    // it mounted.
    ts.test ("umount(), error of the implementation", check_umount_error, true,
             EIO);

    // Unmounting every file system must succeed, when the root is last, and
    // nothing must then be found.
    ts.test ("umount()", [] (auto& t)
      {
        file_systems_fixture f;
        f.fs3.mount ("/");

        for (auto* fs : f.all)
          {
            int res = fs->umount ();
            t.expect (mt::eq (res, 0)) << fs->name () << ", result";
            t.expect (fs->mounted_path () == nullptr)
                << fs->name () << ", no mounted path";
          }
        const char* path = "/ram/x";
        t.expect (posix::file_system::identify_mounted (&path) == nullptr)
            << "no longer mounted";
      });

    // If there are no more file descriptors, the file is closed, and its
    // object is reused, not lost. There is one descriptor, so the second and
    // third open() fail; the simulated file counts opened files and existing
    // objects.
    ts.test ("open(), no more descriptors", [] (auto& t)
      {
        file_systems_fixture f;
        posix::file_descriptors_manager fdm{ 1 };

        posix::io* f1 = posix::open ("/ram/f1", 0);
        errno = 0;
        posix::io* f2 = posix::open ("/ram/f2", 0);
        int err = errno;
        posix::io* f3 = posix::open ("/ram/f3", 0);
        int opened = sim_file_impl::opened;
        int objects = sim_file_impl::objects;

        if (f1 != nullptr)
          {
            f1->close ();
          }
        f.fs0.deallocate_files<sim_file> ();

        t.expect (f1 != nullptr) << "first file";
        t.expect (f2 == nullptr) << "second file";
        t.expect (mt::eq (err, EMFILE)) << "second file, errno";
        t.expect (f3 == nullptr) << "third file";
        t.expect (mt::eq (opened, 1)) << "opened files";
        // One object is in use, and one is kept for reuse.
        t.expect (mt::eq (objects, 2)) << "file objects";
        // After the objects are released, none remains, so none was lost.
        t.expect (mt::eq (sim_file_impl::objects, 0)) << "no objects lost";
      });
  }

  mt::static_suite ts_file_systems{ "File systems", tr, check_file_systems };
} // namespace

// ----------------------------------------------------------------------------
