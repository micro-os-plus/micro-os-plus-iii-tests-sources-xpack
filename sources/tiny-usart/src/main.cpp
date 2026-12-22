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

#include <cmsis-plus/rtos/os.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>

// The USART is defined in the platform.
#include "test-tiny-usart.h"

// ----------------------------------------------------------------------------

// The output must match `expected-output.txt` when started with the default
// number of lines.
int
os_main (int argc, char* argv[])
{
  unsigned int lines
      = (argc > 1) ? static_cast<unsigned int> (std::atoi (argv[1])) : 3;

  os::trace::printf ("os_main() started with %u lines.\n", lines);

  test_usart usart;

  usart.open ();

  char buf[32];
  for (unsigned int i = 1; i <= lines; ++i)
    {
      int len = std::snprintf (buf, sizeof (buf), "USART line %u\n", i);
      usart.write (buf, static_cast<std::size_t> (len));
    }

  static const char done[] = "USART done\n";
  usart.write (done, sizeof (done) - 1);

  usart.close ();

  return 0;
}

// ----------------------------------------------------------------------------
