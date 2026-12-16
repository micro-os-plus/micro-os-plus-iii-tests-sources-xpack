# -----------------------------------------------------------------------------
# DO NOT EDIT! Automatically generated from template file:
# sources/instrumentation/xcdl-test.jsonc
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
# `add_subdirectory("sources/instrumentation")`
#
# This creates interface libraries that can be linked to a target with:
#
# ~~~
# target_link_libraries(your-target PUBLIC test::instrumentation)
# ~~~

# -----------------------------------------------------------------------------

message (VERBOSE "Processing 'tests/sources/instrumentation/'...")

# -----------------------------------------------------------------------------

if (CMAKE_VERSION VERSION_LESS 3.20)
  message (
    FATAL_ERROR
      "micro-os-plus-micro-os-plus-iii-tests requires CMake 3.20 or later;"
      "found ${CMAKE_VERSION}"
  )
endif ()

# -----------------------------------------------------------------------------

# https://cmake.org/cmake/help/v3.20/command/add_library.html?highlight=interface#interface-libraries
# Interface libraries are the main targets, which consumers (like embedded
# applications) link against. It defines the public API and properties of the
# library; sources are propagated to and compiled by each consumer.

# Visibility keywords: PRIVATE applies to the target itself; INTERFACE passes
# properties up to targets that link against it; PUBLIC does both.

# -----------------------------------------------------------------------------

# The source code for an instrumentation test.

# The XCDL definitions are split into two libraries, one public and one private.

# The public part.
add_library (test-instrumentation-public-interface INTERFACE EXCLUDE_FROM_ALL)

target_include_directories (
  test-instrumentation-public-interface INTERFACE "include"
)

target_link_libraries (
  test-instrumentation-public-interface
  INTERFACE "micro-os-plus-iii-public-interface"
)

# The private part.
add_library (test-instrumentation-private-interface INTERFACE EXCLUDE_FROM_ALL)

target_sources (
  test-instrumentation-private-interface
  INTERFACE "src/main.cpp" "src/SEGGER_SYSVIEW_Config.cpp"
)

# The full interface library.
add_library (test-instrumentation-interface INTERFACE EXCLUDE_FROM_ALL)

target_link_libraries (
  test-instrumentation-interface
  INTERFACE test-instrumentation-public-interface
            test-instrumentation-private-interface
)

target_link_libraries (
  test-instrumentation-interface INTERFACE "micro-os-plus::iii"
)

if (COMMAND xpack_display_target_lists)
  xpack_display_target_lists (test-instrumentation-public-interface)
  xpack_display_target_lists (test-instrumentation-private-interface)
  xpack_display_target_lists (test-instrumentation-interface)
endif ()

# -----------------------------------------------------------------------------
# Alias.

# Export an alias target using namespaced syntax (Project::Target). This is the
# canonical pattern for consumption via target_link_libraries(), whether the
# dependency is added via add_subdirectory(), FetchContent, or an installed
# package via find_package(). Using "::" lets CMake detect an invalid or
# misspelled target name at configure time, rather than silently passing it
# through to the linker as a plain string or flag. Note: alias targets are
# read-only; properties must be set on the underlying target, not on the alias
# itself.
# https://cmake.org/cmake/help/v3.20/command/add_library.html#alias-libraries
add_library (test::instrumentation ALIAS test-instrumentation-interface)
message (VERBOSE "> test::instrumentation -> test-instrumentation-interface")

# -----------------------------------------------------------------------------
