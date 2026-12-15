// Copyright OpenFX and contributors to the OpenFX project.
// SPDX-License-Identifier: BSD-3-Clause

#pragma once

// Every openfx-cpp header puts its contents between OPENFX_HIDDEN_BEGIN and
// OPENFX_HIDDEN_END, after its #includes. On GCC and Clang, this gives the
// bindings' classes, functions and static state hidden visibility, whatever
// visibility the rest of the code is built with, so neither a plugin nor a
// host exports them. Each binary that uses the bindings then keeps its own
// copy, such as its own Logger, even when one loads the other. A Windows DLL
// exports only what is marked dllexport, so there the macros do nothing.
#if defined(__GNUC__) && !defined(_WIN32)
#  define OPENFX_HIDDEN_BEGIN _Pragma("GCC visibility push(hidden)")
#  define OPENFX_HIDDEN_END   _Pragma("GCC visibility pop")
#else
#  define OPENFX_HIDDEN_BEGIN
#  define OPENFX_HIDDEN_END
#endif
