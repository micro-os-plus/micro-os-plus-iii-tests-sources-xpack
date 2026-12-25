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
 * Functional tests specific to the Cortex-M port: the system calls from NMI,
 * the limits of the stacks, and the FPU registers. On the other architectures
 * the file is empty.
 */

// ----------------------------------------------------------------------------

#include "test-unit-cpp-api.h"

#include <cmsis-plus/rtos/os.h>

#include <array>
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

using namespace os;
using namespace os::rtos;

// ----------------------------------------------------------------------------

#if defined(__ARM_ARCH_PROFILE) && (__ARM_ARCH_PROFILE == 'M')

// The top of the interrupt stack, from the linker script.
extern "C" unsigned int __stack;

// The bottom of the interrupt stack, from the linker script.
extern "C" unsigned long int _Heap_Limit;

extern "C" void
NMI_Handler (void);

// ----------------------------------------------------------------------------

namespace
{
  // System calls are never valid from NMI (fixed priority, not masked by the
  // RTOS critical sections); record what the port says.
  bool volatile nmi_taken;
  bool volatile nmi_priority_valid;
} // namespace

// Overrides the weak default.
extern "C" void
NMI_Handler (void)
{
  nmi_priority_valid = port::interrupts::is_priority_valid ();
  nmi_taken = true;
}

// ----------------------------------------------------------------------------

namespace
{
// Armv8-M and Armv8.1-M Mainline (M33, M55, M85).
#if (__ARM_ARCH >= 8) && (__ARM_ARCH_ISA_THUMB == 2)

  // The PSPLIM that the port sets for a thread: after the stack magic word
  // at the bottom, rounded up to 8 bytes.
  uint32_t
  expected_psplim (thread& th)
  {
    return (reinterpret_cast<uint32_t> (th.stack ().bottom ())
            + static_cast<uint32_t> (sizeof (thread::stack::element_t)) + 7U)
           & ~7U;
  }

  uint32_t
  read_psplim (void)
  {
    uint32_t psplim;
    __asm__ volatile ("mrs %0, psplim" : "=r"(psplim));
    return psplim;
  }

  uint32_t volatile psplim_thread_value;
  uint32_t volatile psplim_thread_expected;

  void*
  psplim_func (void*)
  {
    psplim_thread_value = read_psplim ();
    psplim_thread_expected = expected_psplim (this_thread::thread ());
    return nullptr;
  }

#endif

  // --------------------------------------------------------------------------

  void
  check_stacks (mt::suite& ts)
  {
    // NMI is not masked by the critical sections, so system functions called
    // from it would corrupt the scheduler; the port must report its priority
    // as not valid. An NMI is raised by software.
    ts.test ("System calls are not valid from NMI", [] (auto& t)
      {
        nmi_taken = false;
        nmi_priority_valid = false;

        // Pend NMI (ICSR.NMIPENDSET, bit 31); the handler records whether
        // the port considers system calls valid from it.
        volatile uint32_t* const icsr
            = reinterpret_cast<volatile uint32_t*> (0xE000ED04);
        *icsr = (1UL << 31);
        __asm__ volatile ("dsb\n isb" ::: "memory");

        t.expect (nmi_taken) << "NMI taken";
        t.expect (!nmi_priority_valid) << "is_priority_valid()";
      });

#if !defined(OS_DISABLE_CORTEXM_SET_MSP_VIA_VTOR)
    // After the scheduler starts, the handlers use a separate stack; in thread
    // mode, MSP must be at its initial value, the top of that stack.
    ts.test ("The interrupt stack is at __stack", [] (auto& t)
      {
        uint32_t msp = __get_MSP ();
        t.expect (mt::eq (msp, reinterpret_cast<uint32_t> (&__stack)))
            << "MSP";
      });
#endif

// Armv8-M and Armv8.1-M Mainline (M33, M55, M85).
#if (__ARM_ARCH >= 8) && (__ARM_ARCH_ISA_THUMB == 2)
    // `_start()` sets the hardware limit of the interrupt stack to its
    // bottom, before anything else runs (the linker script aligns
    // `_Heap_Limit`). Only the Mainline can read it back as non-secure.
    ts.test ("MSPLIM is at the bottom of the interrupt stack", [] (auto& t)
      {
        uint32_t msplim;
        __asm__ volatile ("mrs %0, msplim" : "=r"(msplim));
        // The limit is that of the region reserved for the stack, at the end
        // of the heap.
        t.expect (mt::eq (msplim, reinterpret_cast<uint32_t> (&_Heap_Limit)))
            << "MSPLIM";
      });

    // The stack limit register detects overflows only if the port updates it
    // at each switch. It is read in the current thread, before and after
    // another thread ran, and in that thread. The current thread is the first
    // one entered.
    ts.test ("PSPLIM is at the bottom of the thread stacks", [] (auto& t)
      {
        thread& crt = this_thread::thread ();
        uint32_t expected = expected_psplim (crt);
        uint32_t psplim_before = read_psplim ();

        // Above the current thread, so that it runs, and switches, at once.
        thread::attributes attr;
        attr.th_priority = thread::priority::above_normal;
        thread th{ "th-psplim", psplim_func, nullptr, attr };
        th.join ();
        uint32_t psplim_after = read_psplim ();

        t.expect (mt::eq (psplim_before, expected)) << "the current thread";
        t.expect (mt::eq (psplim_thread_value, psplim_thread_expected))
            << "the other thread";
        // A limit which did not change would mean that the register is not
        // updated.
        t.expect (mt::ne (psplim_thread_value, psplim_after))
            << "the threads have different limits";
        t.expect (mt::eq (psplim_after, expected))
            << "the current thread, after the switches";
      });
#endif
  }
} // namespace

static mt::static_suite ts_stacks{ "Cortex-M - stacks and priorities", tr,
                                   check_stacks };

// ----------------------------------------------------------------------------

// With the FPU registers (M4F, M7F, M33F, M55, ...), used also by the vector
// extension (MVE).
#if defined(__ARM_FP) || defined(__ARM_FEATURE_MVE)

namespace
{
  // The values of the FPU registers of one thread, before and after the
  // context switches.
  struct fp_context
  {
    // The initial values are derived from it; different for each thread.
    uint32_t seed;
    // The vector predicates (VPR.P0); 16 bits, used only with MVE.
    uint32_t predicates;
    std::array<uint32_t, 32> before;
    std::array<uint32_t, 32> after;
  };

  // The number of context switches requested by each thread.
  constexpr uint32_t fp_context_switches = 100;

  // Fill all the FPU registers, request several context switches, then
  // store them. It is a single assembly block, so the compiler cannot use
  // these registers in between. The PendSV is requested directly, since a
  // function call would be allowed to change some of them.
  void*
  fp_context_func (void* args)
  {
    fp_context& ctx = *static_cast<fp_context*> (args);

    for (uint32_t i = 0; i < ctx.before.size (); ++i)
      {
        ctx.before[i] = ctx.seed + i;
      }

    uint32_t* before = ctx.before.data ();
    uint32_t* after = ctx.after.data ();
    uint32_t count = fp_context_switches;
    uint32_t predicates = ctx.seed & 0xFFFFu;

    __asm__ volatile (

        " vldmia %[before]!, {s0-s31} \n"
#if defined(__ARM_FEATURE_MVE)
        " vmsr p0, %[predicates] \n"
#endif
        "1: \n"
        // SCB->ICSR = SCB_ICSR_PENDSVSET_Msk;
        " str %[pendsvset], [%[icsr]] \n"
        " dsb \n"
        " isb \n"
        " subs %[count], #1 \n"
        " bne 1b \n"

#if defined(__ARM_FEATURE_MVE)
        " vmrs %[predicates], p0 \n"
#endif
        " vstmia %[after]!, {s0-s31} \n"

        : [before] "+r"(before), [after] "+r"(after), [count] "+l"(count),
          [predicates] "+r"(predicates) /* Outputs */
        : [icsr] "r"(0xE000ED04u), [pendsvset] "r"(1u << 28) /* Inputs */
        : "s0", "s1", "s2", "s3", "s4", "s5", "s6", "s7", "s8", "s9", "s10",
          "s11", "s12", "s13", "s14", "s15", "s16", "s17", "s18", "s19", "s20",
          "s21", "s22", "s23", "s24", "s25", "s26", "s27", "s28", "s29", "s30",
          "s31",
#if defined(__ARM_FEATURE_MVE)
#if defined(__clang__)
          "vpr",
#else
          "p0",
#endif
#endif
          "memory", "cc" /* Clobbers */
    );

    ctx.predicates = predicates;

    return nullptr;
  }

  // Two threads of the same priority alternate at each context switch, with
  // different values in the FPU registers; each must find its own.
  void
  check_fp_context (mt::suite& ts)
  {
    // The context switch must save and restore all the floating point
    // registers. Two threads fill them with different values, force many
    // switches, and read them back.
    ts.test ("The registers of two threads", [] (auto& t)
      {
        static fp_context ctx1;
        static fp_context ctx2;

        ctx1.seed = 0x11115A00u;
        ctx2.seed = 0x2222A500u;

        thread::attributes attr;
        attr.th_priority = thread::priority::below_normal;

        // Neither of them starts before both are created, since the priority
        // of the current thread is higher.
        thread th1{ "th-fp1", fp_context_func, &ctx1, attr };
        thread th2{ "th-fp2", fp_context_func, &ctx2, attr };

        th1.join ();
        th2.join ();

        for (const fp_context* ctx : { &ctx1, &ctx2 })
          {
            // One check for each register, to report its number; the arrays
            // are not copied to the small stack of the main thread.
            for (uint32_t i = 0; i < ctx->before.size (); ++i)
              {
                t.expect (mt::eq (ctx->after[i], ctx->before[i])) << "S" << i;
              }
            // The vector predication register is checked only where it exists;
            // otherwise the value is returned unchanged.
            t.expect (mt::eq (ctx->predicates, ctx->seed & 0xFFFFu))
                << "VPR.P0";
          }
      });
  }
} // namespace

static mt::static_suite ts_fp_context{ "Cortex-M - FPU registers", tr,
                                       check_fp_context };

#endif // defined(__ARM_FP) || defined(__ARM_FEATURE_MVE)

#endif // Cortex-M

// ----------------------------------------------------------------------------
