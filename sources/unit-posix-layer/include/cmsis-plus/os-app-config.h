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

#ifndef TEST_UNIT_POSIX_LAYER_OS_APP_CONFIG_H_
#define TEST_UNIT_POSIX_LAYER_OS_APP_CONFIG_H_

// ----------------------------------------------------------------------------

// Enable the POSIX layer, only for this test. The RTOS does not check this
// macro, so the test can link the objects library, compiled without it.
#define OS_INCLUDE_POSIX_LAYER

// The rest is the common configuration of the platform, with which the
// objects library is compiled; it must not be changed here.
#if defined(__GNUC__) // Both GCC and Clang, since Clang defines it too.
#pragma GCC diagnostic push
#endif // defined(__GNUC__)
#if defined(__clang__) // Clang only.
#pragma clang diagnostic ignored "-Wgnu-include-next"
#endif // defined(__clang__)
#include_next <cmsis-plus/os-app-config.h>
#if defined(__GNUC__) // Both GCC and Clang, since Clang defines it too.
#pragma GCC diagnostic pop
#endif // defined(__GNUC__)

// ----------------------------------------------------------------------------

#endif /* TEST_UNIT_POSIX_LAYER_OS_APP_CONFIG_H_ */

// ----------------------------------------------------------------------------
