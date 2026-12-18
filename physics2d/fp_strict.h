// SPDX-License-Identifier: MIT
// fp_strict.h: stops the build when the floating-point settings would make
// physics2d's results differ between compilers or machines. Included by
// collision2d.h and det.h, so a game file that uses either is checked too.
//
// Refused: fast maths (-ffast-math, -Ofast, /fp:fast), MSVC /fp:contract, and
// float maths done at higher precision (FLT_EVAL_METHOD other than 0, as in
// 32-bit x86 x87 builds or -mfpmath=387).
//
// Not detectable here: GCC and Clang fuse multiply-add unless built with
// -ffp-contract=off. That flag is required; the module's .cpp files also turn
// contraction off for themselves where the compiler has a pragma for it.

#pragma once

#include <cfloat>

#if defined(__FAST_MATH__) || defined(_M_FP_FAST)
#error "physics2d needs strict floating point: remove -ffast-math / -Ofast / /fp:fast"
#endif

#if defined(_M_FP_CONTRACT)
#error "physics2d needs strict floating point: remove /fp:contract (it fuses multiply-add)"
#endif

#if defined(FLT_EVAL_METHOD) && FLT_EVAL_METHOD != 0
#error "physics2d needs float maths done in float (FLT_EVAL_METHOD 0): x87 builds (32-bit x86, -mfpmath=387) are not supported"
#endif
