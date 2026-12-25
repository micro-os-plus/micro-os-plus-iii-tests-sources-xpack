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

// ----------------------------------------------------------------------------

#ifndef TEST_UNIT_POSIX_IO_H_
#define TEST_UNIT_POSIX_IO_H_

// ----------------------------------------------------------------------------

// The results, the states, and the priorities of the RTOS are unnamed
// enumerations; GCC warns when the framework writes them as integers.
#pragma GCC diagnostic push
#if defined(__GNUC__) && !defined(__clang__) // GCC only.
#pragma GCC diagnostic ignored "-Wsign-promo"
#endif // defined(__GNUC__) && !defined(__clang__)
#include "micro-os-plus/micro-test-plus.h"
#pragma GCC diagnostic pop

// ----------------------------------------------------------------------------

/**
 * @brief The test runner.
 *
 * @details
 * It is defined in `main.cpp`; the files with test suites register them
 * with it.
 */
extern micro_os_plus::micro_test_plus::runner tr;

// ----------------------------------------------------------------------------

#endif // TEST_UNIT_POSIX_IO_H_

// ----------------------------------------------------------------------------
