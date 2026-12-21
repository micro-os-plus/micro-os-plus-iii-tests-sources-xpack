/*
 * This file is part of the µOS++ project (https://micro-os-plus.github.io/).
 * Copyright (c) 2016-2026 Liviu Ionescu. All rights reserved.
 *
 * Permission to use, copy, modify, and/or distribute this software for any
 * purpose is hereby granted, under the terms of the MIT license.
 *
 * If a copy of the license was not distributed with this file, it can be
 * obtained from https://opensource.org/licenses/mit.
 */

#ifndef CMSIS_PLUS_RTOS_OS_APP_CONFIG_H_
#define CMSIS_PLUS_RTOS_OS_APP_CONFIG_H_

#include "cmsis-plus/platform.h"

// ----------------------------------------------------------------------------

#define OS_INTEGER_SYSTICK_FREQUENCY_HZ (1000)

// Cortex-M.
#if defined(__ARM_ARCH_PROFILE) && (__ARM_ARCH_PROFILE == 'M')

// With 4 bits NVIC, there are 16 levels, 0 = highest, 15 = lowest

// Mainline (v7-M, v7E-M, v8-M Main, v8.1-M) has BASEPRI.
#if (__ARM_ARCH_ISA_THUMB == 2)
// Disable all interrupts from 15 to 4, keep 3-2-1 enabled
#define OS_INTEGER_RTOS_CRITICAL_SECTION_INTERRUPT_PRIORITY (4)
#endif // (__ARM_ARCH_ISA_THUMB == 2)

#define OS_INTEGER_RTOS_MAIN_STACK_SIZE_BYTES (4000)

// ----------------------------------------------------------------------------

#elif defined(__APPLE__) || defined(__linux__)

#define OS_INCLUDE_LIBUCONTEXT

#define OS_INTEGER_RTOS_MAIN_STACK_SIZE_BYTES \
  (4 * os::rtos::port::stack::default_size_bytes)

#endif // architecture

// ----------------------------------------------------------------------------

#endif /* CMSIS_PLUS_RTOS_OS_APP_CONFIG_H_ */
