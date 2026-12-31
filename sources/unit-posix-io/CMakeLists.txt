# -----------------------------------------------------------------------------
# DO NOT EDIT! Automatically generated from xcdl file:
# sources/unit-posix-io/xcdl-library.jsonc
#
# This file is part of the µOS++ project (https://micro-os-plus.github.io/).
# Copyright (c) 2021-2026 Liviu Ionescu. All rights reserved.
#
# Permission to use, copy, modify, and/or distribute this software for any
# purpose is hereby granted, under the terms of the MIT license.
#
# If a copy of the license was not distributed with this file, it can be
# obtained from https://opensource.org/licenses/mit.
#
# -----------------------------------------------------------------------------

# This file is intended to be used by applications via:
#
# `add_subdirectory("sources/unit-posix-io")`
#
# This creates libraries that can be linked to a target with:
#
# ~~~
# target_link_libraries(your-target PUBLIC test::unit-posix-io)
# ~~~

# -----------------------------------------------------------------------------

message (VERBOSE "Processing 'sources/unit-posix-io/'...")

# -----------------------------------------------------------------------------

if (CMAKE_VERSION VERSION_LESS 3.20)
  message (
    FATAL_ERROR
      "@micro-os-plus/micro-os-plus-iii-tests-sources requires CMake 3.20 or later;"
      "found ${CMAKE_VERSION}"
  )
endif ()

# -----------------------------------------------------------------------------

# https://cmake.org/cmake/help/v3.20/command/add_library.html?highlight=interface#interface-libraries
# Interface libraries are the main targets, which consumers (like embedded
# applications) link against. It defines the public API and properties of the
# library; sources are propagated to and compiled by each consumer.
#
# When the XCDL component requests them in `cdlArtefacts`, an objects library
# and/or a static library are also defined, each built independently from the
# same public and private parts, so that the sources are compiled once for all
# the consumers, with their private settings, which do not reach them.
#
# The objects and static libraries carry no configuration of their own (the
# target options, the application configuration headers); the consumer must
# provide it to each of them that it uses (for example by prepending the
# compile options common to all its targets).

# Visibility keywords: PRIVATE applies to the target itself; INTERFACE passes
# properties up to targets that link against it; PUBLIC does both.

# -----------------------------------------------------------------------------

# The source code for the unit test of the µOS++ POSIX I/O.

# The XCDL definitions are split into two libraries, one public and one private.

# The public part: the definitions also needed by the consumers, and the
# public parts of the dependencies.
add_library (test-unit-posix-io-public-interface INTERFACE EXCLUDE_FROM_ALL)

target_include_directories (
  test-unit-posix-io-public-interface INTERFACE "include"
)

target_link_libraries (
  test-unit-posix-io-public-interface
  INTERFACE "micro-os-plus-iii-rtos-public-interface"
            "micro-os-plus-micro-test-plus-public-interface"
)

# The private part: the sources, and the definitions used only to compile
# them.
add_library (test-unit-posix-io-private-interface INTERFACE EXCLUDE_FROM_ALL)

target_sources (
  test-unit-posix-io-private-interface
  INTERFACE "src/main.cpp"
            "src/block-devices.cpp"
            "src/errno.cpp"
            "src/file-systems.cpp"
            "src/simulated-devices.cpp"
            "src/sockets.cpp"
            "src/writev.cpp"
)

# The full interface library: the public and the private parts, and the full
# interface libraries of the dependencies; the sources are compiled by each
# consumer.
add_library (test-unit-posix-io-interface INTERFACE EXCLUDE_FROM_ALL)

target_link_libraries (
  test-unit-posix-io-interface INTERFACE test-unit-posix-io-public-interface
                                         test-unit-posix-io-private-interface
)

target_link_libraries (
  test-unit-posix-io-interface
  INTERFACE "micro-os-plus::iii-rtos-objects-library"
            "micro-os-plus::micro-test-plus-static-library"
)

if (COMMAND xpack_display_target_lists)
  xpack_display_target_lists (test-unit-posix-io-public-interface)
  xpack_display_target_lists (test-unit-posix-io-private-interface)
  xpack_display_target_lists (test-unit-posix-io-interface)
endif ()

# -----------------------------------------------------------------------------
# Aliases.

# Export an alias target using namespaced syntax (Project::Target). This is the
# canonical pattern for consumption via target_link_libraries(), whether the
# dependency is added via add_subdirectory(), FetchContent, or an installed
# package via find_package(). Using "::" lets CMake detect an invalid or
# misspelled target name at configure time, rather than silently passing it
# through to the linker as a plain string or flag. Note: alias targets are
# read-only; properties must be set on the underlying target, not on the alias
# itself.
# https://cmake.org/cmake/help/v3.20/command/add_library.html#alias-libraries

add_library (
  test::unit-posix-io-public ALIAS test-unit-posix-io-public-interface
)
message (VERBOSE
         "a> test::unit-posix-io-public -> test-unit-posix-io-public-interface"
)

add_library (test::unit-posix-io ALIAS test-unit-posix-io-interface)
message (VERBOSE "a> test::unit-posix-io -> test-unit-posix-io-interface")

# -----------------------------------------------------------------------------
